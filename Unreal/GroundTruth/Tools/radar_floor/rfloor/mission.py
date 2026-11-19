"""Build one mission's radar floor: rasters (FOBHGT1), GLB meshes (LOD0 + LOD1) and the JSON header.

Mission config (JSON), all lengths in metres:

  {
   "mission_id": "...", "aircraft_id": "PETREL", "illustrative": true,
   "terrain": {"kind": "synthetic", "type": "fjord", "seed": 23, "dem_cell_m": 5}
            | {"kind": "fobhgt1" | "geotiff", "path": "dem/x.fobhgt", "source": "...", "attribution": "..."},
   "box":    {"size_m": 2400, "cell_m": 5, "center_lat": .., "center_lon": ..}   (center optional for synthetic),
   "radar":  {"lat": .., "lon": .., "antenna_height_m": 12, "max_range_m": null}
             or {"enu": [x, y], ...} relative to the box centre (handy for synthetic terrain),
   "curvature": {"earth_radius_m": 6371000, "refraction_k": 0.0},
   "mesh":   {"cell_m": 10, "lod_factor": 4, "agl_ref_m": 100},
   "step_m": null, "origin_height_m": null
  }

Frames. The box centre defines the ENU tangent frame F ("mesh origin"). All horizontal geometry is evaluated in the
tangent plane of F (the horizontal difference to a per-point plane is below a metre inside the supported box sizes).
The earth-curvature drop is measured from the ANTENNA for the line-of-sight test (viewshed.py) and from the frame
origin for the mesh (the mesh vertex is the true 3-D point expressed in F, so its `up` includes d^2/2R).
"""
import hashlib
import json
import math
from pathlib import Path

import numpy as np

from . import dem_io, fobhgt, gates as gates_mod, geo, glb, route_tools, synthetic, trench, viewshed
from .fobhgt import Dem

GENERATOR = {"name": "groundtruth radar_floor", "version": "1.0.0"}
SCHEMA = "groundtruth.radar_floor/1"
CONTACT_EPS_M = 0.5


def load_config(path):
    path = Path(path)
    cfg = json.loads(path.read_text())
    cfg["_base_dir"] = str(path.parent)
    return cfg


def export_grid(frame, size_m, cell_m):
    """Lon/lat node grid inscribed in a size_m square about the frame origin. Returns (lons, lats, bounds, cell info).
    Rows run north to south (row 0 = north), matching FOBHGT1."""
    m_lon, m_lat = frame.metres_per_degree()
    half = size_m / 2.0
    south, north = frame.lat - half / m_lat, frame.lat + half / m_lat
    lat_eq = south if abs(south) < abs(north) else north
    m_lon_eq = geo.EnuFrame(lat_eq, frame.lon, 0.0).metres_per_degree()[0]
    west, east = frame.lon - half / m_lon_eq, frame.lon + half / m_lon_eq
    n = int(round(size_m / cell_m)) + 1
    if n < 2 or n > fobhgt.MAX_DIM:
        raise ValueError("Grid of %d x %d is outside the FOBHGT1 limits" % (n, n))
    lons = np.linspace(west, east, n)
    lats = np.linspace(north, south, n)
    cell_e = (east - west) / (n - 1) * m_lon
    cell_n = (north - south) / (n - 1) * m_lat
    return lons, lats, (west, south, east, north), (cell_e, cell_n)


def _work_grid(dem, frame, bbox, cell, r_earth):
    """ENU ground raster for ray marching, sampled from the DEM at the true ground positions (two-pass u estimate)."""
    x0, y0 = math.floor(bbox[0] / cell) * cell - 2 * cell, math.floor(bbox[1] / cell) * cell - 2 * cell
    nx = int(math.ceil((bbox[2] - x0) / cell)) + 3
    ny = int(math.ceil((bbox[3] - y0) / cell)) + 3
    X, Y = np.meshgrid(x0 + np.arange(nx) * cell, y0 + np.arange(ny) * cell)
    d2 = X * X + Y * Y
    u0 = np.zeros_like(X)
    lat, lon, _ = frame.enu_to_llh(X, Y, u0)
    g = dem.sample(lon, lat)
    if np.any(np.isnan(g)):
        raise ValueError("The terrain raster does not cover the mission box plus a margin of about %.0f m; "
                         "extend the DEM" % (3 * cell))
    u1 = g - frame.h - d2 / (2.0 * r_earth)
    lat, lon, _ = frame.enu_to_llh(X, Y, u1)
    g = dem.sample(lon, lat)
    if np.any(np.isnan(g)):
        raise ValueError("The terrain raster does not cover the mission box plus a margin; extend the DEM")
    return viewshed.GroundGrid(x0, y0, cell, g)


def _sha(path):
    return dem_io.sha256_file(path)


def enu_for_cap(frame, lat, lon, floor, ground, cap_agl_m):
    """ENU positions of the floor with its height clamped to ground + cap_agl_m (display only)."""
    if not cap_agl_m > 0:
        raise ValueError("mesh.display_cap_agl_m must be positive")
    capped = np.minimum(floor, ground + cap_agl_m)
    x, y, z = frame.llh_to_enu(lat, lon, capped)
    return np.stack([x, y, z], axis=-1)


def write_display_meshes(out, mid, enu, agl, agl_ref, stride0, stride1, copyright_text=""):
    """Write <mid>_floor_display_lod0/1.glb from a clamped ENU grid. Colour still comes from the TRUE floor AGL."""
    out = Path(out)
    for lod, stride in ((0, stride0), (1, stride1)):
        pos, nor, col, idx, _mr, _mc = glb.build_mesh(enu, agl, agl_ref, CONTACT_EPS_M, stride)
        glb.write_glb(out / ("%s_floor_display_lod%d.glb" % (mid, lod)), pos, nor, col, idx, "%s_RadarFloorDisplay_LOD%d" % (mid, lod),
                      copyright_text=copyright_text)


def build(cfg, out_dir, quiet=True):
    """Generate all outputs into out_dir; returns the header dict (also written as <id>_floor.json)."""
    mid = cfg["mission_id"]
    out = Path(out_dir)
    out.mkdir(parents=True, exist_ok=True)
    box = cfg["box"]
    size_m, cell_m = float(box["size_m"]), float(box["cell_m"])
    curv = cfg.get("curvature", {})
    r_earth = curv.get("earth_radius_m", geo.EARTH_RADIUS_M)
    k_ref = float(curv.get("refraction_k", 0.0))
    r_eff = geo.effective_radius(r_earth, k_ref)
    r_mean = geo.EARTH_RADIUS_M if r_earth is None else float(r_earth)

    dem, tinfo, terr, tframe = dem_io.load(cfg["terrain"], cfg.get("_base_dir"))

    # frame at the box centre
    if "center_lat" in box:
        clat, clon = float(box["center_lat"]), float(box["center_lon"])
    elif terr is not None:
        clat, clon = cfg["terrain"].get("origin_lat", terr.nominal_lat), cfg["terrain"].get("origin_lon", terr.nominal_lon)
    else:
        raise ValueError("box.center_lat / box.center_lon are required for real terrain")
    g_centre = float(dem.sample(clon, clat))
    if math.isnan(g_centre):
        raise ValueError("The box centre is outside the terrain raster")
    h0 = cfg.get("origin_height_m")
    h0 = round(g_centre, 2) if h0 is None else float(h0)
    frame = geo.EnuFrame(clat, clon, h0)

    lons, lats, bounds, (cell_e, cell_n) = export_grid(frame, size_m, cell_m)
    LON, LAT = np.meshgrid(lons, lats)
    ground = dem.sample(LON, LAT)
    if np.any(np.isnan(ground)):
        raise ValueError("The terrain raster does not cover the mission box")
    ge, gn, _ = frame.llh_to_enu(LAT, LON, ground)

    # radar
    rad = cfg["radar"]
    if "enu" in rad:
        rlat, rlon, _ = frame.enu_to_llh(float(rad["enu"][0]), float(rad["enu"][1]), 0.0)
        rlat, rlon = float(rlat), float(rlon)
    else:
        rlat, rlon = float(rad["lat"]), float(rad["lon"])
    r_ground = float(dem.sample(rlon, rlat))
    if math.isnan(r_ground):
        raise ValueError("The radar position is outside the terrain raster")
    ant_h = float(rad["antenna_height_m"])
    antenna_abs = r_ground + ant_h
    re_, rn_, _ = frame.llh_to_enu(rlat, rlon, antenna_abs)
    max_range = rad.get("max_range_m")

    # work grid (ray-march surface)
    bb = (min(ge.min(), re_), min(gn.min(), rn_), max(ge.max(), re_), max(gn.max(), rn_))
    wcell = float(cfg.get("work_cell_m", cell_m))
    grid = _work_grid(dem, frame, bb, wcell, r_mean)
    step = cfg.get("step_m")
    step = None if step is None else float(step)

    # the floor at every export node
    floor = viewshed.compute_floor(grid, (re_, rn_), antenna_abs, ge, gn, ground, r_eff=r_eff, step_m=step)
    agl = floor - ground

    # outputs: rasters
    f_floor = out / ("%s_floor.fobhgt" % mid)
    f_ground = out / ("%s_ground.fobhgt" % mid)
    fobhgt.write(f_floor, Dem(*bounds, floor.astype(np.float32)))
    fobhgt.write(f_ground, Dem(*bounds, ground.astype(np.float32)))

    # outputs: meshes
    mesh_cfg = cfg.get("mesh", {})
    mesh_cell = float(mesh_cfg.get("cell_m", 25.0))
    lod_factor = int(mesh_cfg.get("lod_factor", 4))
    agl_ref = float(mesh_cfg.get("agl_ref_m", 200.0))
    stride0 = max(1, int(round(mesh_cell / ((cell_e + cell_n) / 2.0))))
    stride1 = stride0 * max(lod_factor, 2)
    label_text = "ILLUSTRATIVE radar floor" if cfg.get("illustrative", True) else "radar floor"
    attribution = dem_io.attribution_text(tinfo)
    copyright_text = label_text + ((". Terrain: " + attribution) if attribution else "")
    fx, fy, fz = frame.llh_to_enu(LAT, LON, floor)
    enu = np.stack([fx, fy, fz], axis=-1)
    files = {"floor": f_floor, "ground": f_ground}
    meshes = {}
    for lod, stride in ((0, stride0), (1, stride1)):
        pos, nor, col, idx, mr, mc = glb.build_mesh(enu, agl, agl_ref, CONTACT_EPS_M, stride)
        path = out / ("%s_floor_lod%d.glb" % (mid, lod))
        glb.write_glb(path, pos, nor, col, idx, "%s_RadarFloor_LOD%d" % (mid, lod), copyright_text=copyright_text)
        files["mesh_lod%d" % lod] = path
        meshes["lod%d" % lod] = {"stride": stride, "vertex_rows": mr, "vertex_cols": mc,
                                 "vertices": int(pos.shape[0]), "triangles": int(idx.shape[0])}

    # optional DISPLAY-ONLY meshes (mesh.display_cap_agl_m): the drawn height is min(floor, ground + cap). They are written beside the
    # normal meshes but are NOT in `files`, so files_sha256 and content_hash, the rasters and every score are unchanged.
    display_cap = mesh_cfg.get("display_cap_agl_m")
    if display_cap is not None:
        write_display_meshes(out, mid, enu_for_cap(frame, LAT, LON, floor, ground, float(display_cap)), agl, agl_ref, stride0, stride1,
                             copyright_text)

    # optional route, start, goal and relay: profile along the route
    route_info = None
    if "route" in cfg:
        route_info = _route_block(cfg, frame, dem, grid, (re_, rn_), ant_h, r_eff, out, mid, files, r_mean, tinfo)

    # stats
    if max_range:
        rng = np.hypot(ge - re_, gn - rn_) <= float(max_range)
    else:
        rng = np.ones_like(agl, dtype=bool)
    stats = {
        "exposed_at_ground_fraction": round(float(np.mean(agl[rng] <= CONTACT_EPS_M)), 4),
        "floor_agl_m": {"mean": round(float(agl[rng].mean()), 3), "p95": round(float(np.percentile(agl[rng], 95)), 3),
                        "max": round(float(agl[rng].max()), 3)},
        "floor_abs_m": {"min": round(float(floor.min()), 3), "max": round(float(floor.max()), 3)},
        "ground_abs_m": {"min": round(float(ground.min()), 3), "max": round(float(ground.max()), 3)},
        "cells_counted": int(rng.sum()),
    }
    ref = geo.curvature_drop(np.array([500.0, 1500.0, 6000.0, 10000.0]), r_eff)
    header = {
        "schema": SCHEMA,
        "label": ("ILLUSTRATIVE. Synthetic radar floor over SYNTHETIC fictional terrain; not a real place, not a real "
                  "radar, not validated sensor coverage.") if tinfo["kind"] == "synthetic" else
                 ("ILLUSTRATIVE. Terrain-masking floor for a generic fictional radar; not a real radar model and not "
                  "validated sensor coverage."),
        "illustrative": bool(cfg.get("illustrative", True)),
        "mission_id": mid,
        "aircraft_id": cfg.get("aircraft_id"),
        "terrain_source": tinfo,
        "datum": {"horizontal": "WGS84 longitude/latitude, degrees",
                  "vertical": "same as the input terrain; for FOBHGT1 / Cesium World Terrain this is WGS84 ELLIPSOIDAL "
                              "metres, not orthometric (sea-level) height"},
        "mesh_origin": {"lat": frame.lat, "lon": frame.lon, "height_m": frame.h,
                        "note": "ENU tangent frame of the GLB meshes; place the mesh with a globe anchor at this point"},
        "grid": {"format": "FOBHGT1", "columns": int(len(lons)), "rows": int(len(lats)),
                 "west": bounds[0], "south": bounds[1], "east": bounds[2], "north": bounds[3],
                 "requested_box_m": size_m, "requested_cell_m": cell_m,
                 "cell_m_east": round(cell_e, 4), "cell_m_north": round(cell_n, 4),
                 "registration": "node (samples sit at the grid nodes; row 0 = north, column 0 = west)"},
        "rasters": {
            "floor": {"file": f_floor.name, "meaning": "absolute elevation (m) of the radar shadow boundary, clamped to "
                      "the ground (floor >= ground). margin = aircraft absolute altitude - floor; margin < 0 means "
                      "hidden from the radar. Range is NOT applied: the floor is pure terrain masking."},
            "ground": {"file": f_ground.name, "meaning": "terrain elevation (m) sampled from the same source at the same "
                       "nodes; floor AGL = floor - ground"},
        },
        "meshes": {k: dict(v, file=files["mesh_" + k].name) for k, v in meshes.items()},
        "mesh_attributes": {"COLOR_0.R": "floor AGL / agl_ref_m, clamped 0..1", "COLOR_0.G": "1 where floor AGL <= %.1f m "
                            "(contact with ground)" % CONTACT_EPS_M, "agl_ref_m": agl_ref,
                            "axis_mapping": "glTF (x, y, z) = (east, up, -north), metres, origin = mesh_origin"},
        "radar": {"lat": rlat, "lon": rlon, "ground_elevation_m": round(r_ground, 3), "antenna_height_m": ant_h,
                  "antenna_absolute_m": round(antenna_abs, 3), "max_range_m": max_range,
                  "enu_from_mesh_origin_m": [round(float(re_), 3), round(float(rn_), 3)],
                  "note": "generic fictional radar; max_range_m is metadata for gameplay and is not applied to the floor"},
        "curvature": {
            "convention": "Tangent frame at the antenna. Terrain at horizontal distance d is lowered by d^2/(2 R_eff) "
                          "before the line-of-sight test; the floor is raised by the same amount on the way back to "
                          "elevation above the ellipsoid. Meshes are the true 3-D points in the mesh-origin ENU frame.",
            "earth_radius_m": r_earth, "refraction_k": k_ref,
            "effective_radius_m": None if not math.isfinite(r_eff) else r_eff,
            "drop_m_at_500_1500_6000_10000_m": [round(float(v), 3) for v in ref],
            "applied": r_earth is not None,
        },
        "method": {"algorithm": "per-cell line-of-sight march (horizon sweep) over a rectilinear ENU raster; one ray per "
                                "target node, no azimuth gaps", "work_cell_m": wcell,
                   "ray_step_m": step if step is not None else wcell * 0.5, "floor_clamped_to_ground": True},
        "stats": stats,
        "files": {k: v.name for k, v in sorted(files.items())},
        "files_sha256": {k: _sha(v) for k, v in sorted(files.items())},
        "generator": GENERATOR,
    }
    if attribution:
        header["attribution"] = {"text": attribution, "entries": tinfo.get("attribution"),
                                 "note": "Required wherever this terrain or the floor derived from it is shown (WS12)."}
    if route_info:
        header["route"] = route_info["route"]
        header["mission_points"] = route_info["points"]
        if "corridor" in route_info:
            header["corridor"] = route_info["corridor"]
        if "gates" in route_info:
            header["gates"] = route_info["gates"]
        if cfg.get("lock_proposal"):
            header["lock_proposal"] = cfg["lock_proposal"]
    header["content_hash"] = hashlib.sha256(json.dumps(header, sort_keys=True, separators=(",", ":")).encode()).hexdigest()
    (out / ("%s_floor.json" % mid)).write_text(json.dumps(header, indent=1, sort_keys=True) + "\n")
    if not quiet:
        print("[%s] %dx%d floor, exposed-at-ground %.1f%%, hash %s" % (
            mid, len(lons), len(lats), 100 * stats["exposed_at_ground_fraction"], header["content_hash"][:12]))
    return header


def _route_block(cfg, frame, dem, grid, radar_enu, ant_h, r_eff, out, mid, files, r_mean, tinfo=None):
    """Profile the configured route against the baked terrain and radar; write <id>_route_profile.csv.

    Config: route.polyline_lonlat [[lon, lat], ...], route.agl_m (assumed terrain-hug height above ground, ASSUMED, owned
    by gt-flight), route.cruise_speed_mps, route.lateral_clearance_m; optional start, goal, relay {lon, lat}.
    """
    rc = cfg["route"]
    ll = np.asarray(rc["polyline_lonlat"], float)
    g_ll = dem.sample(ll[:, 0], ll[:, 1])
    if np.any(np.isnan(g_ll)):
        raise ValueError("The route leaves the terrain raster")
    e, n, _ = frame.llh_to_enu(ll[:, 1], ll[:, 0], g_ll)
    step = float(rc.get("step_m", 10.0))
    agl = float(rc.get("agl_m", 40.0))
    lateral = float(rc.get("lateral_clearance_m", 40.0))
    p = route_tools.profile(grid, np.stack([e, n], axis=1), radar_enu, ant_h, agl, r_eff=r_eff, step=step, lateral_m=lateral)
    pts = p["points"]
    plat, plon, _ = frame.enu_to_llh(pts[:, 0], pts[:, 1], p["ground"] - frame.h)
    floor_agl = p["floor"] - p["ground"]
    csv = out / ("%s_route_profile.csv" % mid)
    lines = ["s_m,lon,lat,ground_m,floor_m,flight_alt_m,margin_m,floor_agl_m,exposed,wall_clearance_m"]
    for i in range(len(pts)):
        lines.append("%.1f,%.6f,%.6f,%.2f,%.2f,%.2f,%.2f,%.2f,%d,%.1f" % (
            p["s"][i], plon[i], plat[i], p["ground"][i], p["floor"][i], p["alt"][i], p["margin"][i], floor_agl[i],
            int(p["exposed"][i]), p["wall_clearance"][i]))
    csv.write_text("\n".join(lines) + "\n")
    files["route_profile"] = csv

    forced = floor_agl < 4.0
    from . import scoring
    forced_runs = [(float(a * step), float(b * step)) for a, b in scoring.runs(forced) if b >= 2]
    speed = float(rc.get("cruise_speed_mps", 25.0))
    route = {
        "assumptions": "ILLUSTRATIVE. Flight altitude is an assumed terrain-hug profile (%.0f m above the highest ground "
                       "within 100 m, smoothed), not the flight model; agl_m is owned by gt-flight." % agl,
        "agl_m": agl, "cruise_speed_mps": speed, "step_m": step, "lateral_clearance_m": lateral,
        "length_m": round(p["length_m"], 1), "par_time_s_at_cruise": round(p["length_m"] / speed, 1),
        "min_bend_radius_m": round(p["min_bend_radius_m"], 1), "max_flight_grade": round(p["max_grade"], 3),
        "min_wall_clearance_m": round(p["min_wall_clearance_m"], 1),
        "exposed_fraction_at_agl": round(p["exposed_fraction"], 4),
        "masked_runs": [[a, b] for a, b in p["masked_runs"]], "exposed_runs": [[a, b] for a, b in p["exposed_runs"]],
        "forced_exposure_stretches_floor_within_4m_of_ground": [[a, b] for a, b in forced_runs],
        "forced_exposure_fraction": round(float(forced.mean()), 4),
        "tight_fraction_floor_4_to_25m_above_ground": round(float(np.mean((floor_agl >= 4) & (floor_agl < 25))), 4),
        "ground_m": {"min": round(float(p["ground"].min()), 2), "max": round(float(p["ground"].max()), 2)},
        "fraction_over_water_like_cells_under_6m": round(float(np.mean(p["ground"] < 6.0)), 4),
        "profile_file": csv.name,
        "polyline_lonlat": [[round(float(a), 6), round(float(b), 6)] for a, b in zip(plon, plat)],
    }
    points = {}
    for key in ("start", "goal", "relay"):
        if key in cfg:
            lon, lat = float(cfg[key]["lon"]), float(cfg[key]["lat"])
            gr = float(dem.sample(lon, lat))
            pe, pn, pu = frame.llh_to_enu(lat, lon, gr)
            points[key] = {"lon": lon, "lat": lat, "ground_m": round(gr, 2),
                           "enu_from_mesh_origin_m": [round(float(pe), 2), round(float(pn), 2), round(float(pu), 2)],
                           "note": cfg[key].get("note", "")}
    result = {"route": route, "points": points}
    if "corridor" in cfg:
        result["corridor"] = _corridor_block(cfg, frame, grid, p["points"], out, mid, files, tinfo or {}, speed)
    if cfg.get("gates"):
        result["gates"] = _gates_block(cfg, frame, grid, p, radar_enu, ant_h, r_eff, out, mid, files)
    return result


def _gates_block(cfg, frame, grid, p, radar_xy, ant_h, r_eff, out, mid, files):
    """Write <id>_gates.json (schema groundtruth.gates/1) from the config's gate list (s_m, offset_m, height_agl_m per gate; see
    rfloor/gates.py and valley_mission.py, which designs them). The positions, tangents, radar margins and the reachability
    summary are computed here from the baked ground and floor, and the build REFUSES a gate list that is not hidden by the
    required margin, not spaced 150 to 300 m or not 5 to 7 gates (unless the spec's `rules` say otherwise)."""
    spec = cfg["gates"]
    limits = gates_mod.flight_limits(cfg.get("aircraft_id") or "PETREL", spec.get("cruise_speed_mps"))
    rt = gates_mod.RouteLine(p["s"], p["points"], p["ground"])
    ant = float(grid.sample(*radar_xy)) + ant_h

    def ground_fn(xy):
        xy = np.asarray(xy, float)
        return grid.sample(xy[..., 0], xy[..., 1])

    def floor_fn(xy):
        xy = np.asarray(xy, float)
        g = grid.sample(xy[..., 0], xy[..., 1])
        m, d = viewshed.horizon_slope(grid, radar_xy, ant, xy[..., 0], xy[..., 1], r_eff=r_eff)
        return viewshed.floor_abs_from_slope(m, d, g, ant, r_eff=r_eff)

    res = gates_mod.result_from_spec(rt, spec, ground_fn, floor_fn, limits)
    doc = gates_mod.build_document(mid, cfg.get("aircraft_id"), frame, rt, res, ground_fn, floor_fn, limits,
                                   radius_m=float(spec.get("radius_m", gates_mod.RADIUS_M)),
                                   hide_margin_m=float(spec.get("hide_margin_min_m", gates_mod.HIDE_MARGIN_M)),
                                   start_agl_m=float(spec.get("start_agl_m", 22.0)))
    rules = spec.get("rules") or {}  # a multirotor profile (make_gates.py PROFILES) states its own count and spacing; default = PETREL rules
    problems = gates_mod.validate_document(doc, limits, count_range=tuple(rules.get("count_range", (5, 7))),
                                           spacing_m=tuple(rules.get("spacing_m", (150.0, 300.0))), radius_m=float(spec.get("radius_m", gates_mod.RADIUS_M)))
    if problems:
        raise ValueError("gates of %s are not valid: %s" % (mid, "; ".join(problems)))
    path = out / ("%s_gates.json" % mid)
    path.write_text(json.dumps(doc, indent=1) + "\n")
    files["gates"] = path
    return gates_mod.header_block(doc, path.name)


CORRIDOR_SCHEMA = "groundtruth.corridor/1"


def _corridor_block(cfg, frame, grid, route_enu, out, mid, files, tinfo, cruise_mps):
    """Write <id>_corridor.json (schema groundtruth.corridor/1): the centreline, width and wall profiles for the corridor
    collision and wall-proximity cues. Everything is in the ENU frame of the mesh origin, metres, from the same ground
    raster as the floor (Cesium World Terrain only). Returns a small summary for the header."""
    cc = cfg["corridor"]
    station = float(cc.get("station_m", 10.0))
    scan = float(cc.get("scan_step_m", 5.0))
    reach = float(cc.get("reach_m", 800.0))
    win = float(cc.get("wall_window_m", 150.0))
    levels = [float(v) for v in cc["levels_agl_m"]]
    nominal = float(cfg["route"].get("agl_m", levels[len(levels) // 2]))
    span = 6.0 * station
    per_level = []
    base = None
    for lv in levels:
        m = trench.corridor_metrics(grid, route_enu, lv, reach_m=reach, scaled_wall_window_m=win, station_m=station,
                                    scan_step_m=scan, span_m=span)
        per_level.append((lv, m))
        base = base or m
    pts = base["pts"]
    n = len(pts)
    la, lo, _ = frame.enu_to_llh(pts[:, 0], pts[:, 1], base["ground"] - frame.h)
    t = trench.headings(pts)
    heading = np.degrees(np.arctan2(t[:, 0], t[:, 1])) % 360.0           # compass bearing, degrees from north
    rad = base["radius"]

    def r1(a, k=1):
        return [None if not np.isfinite(v) else round(float(v), k) for v in a]

    doc = {
        "schema": CORRIDOR_SCHEMA,
        "label": "ILLUSTRATIVE corridor data derived from Cesium World Terrain; a generic fictional mission, not a real site assessment.",
        "mission_id": mid, "aircraft_id": cfg.get("aircraft_id"),
        "frame": {"origin": {"lat": frame.lat, "lon": frame.lon, "height_m": frame.h},
                  "axes": "ENU metres about the origin: east, north, up. The same origin and axes as the floor meshes "
                          "(the mesh header's mesh_origin); `east_m`/`north_m` are horizontal tangent-plane metres."},
        "source": {"terrain": tinfo.get("source") or tinfo.get("kind"), "level": tinfo.get("level"),
                   "file": tinfo.get("file"), "sha256": tinfo.get("sha256"),
                   "note": "ground and corridor come only from the Cesium World Terrain raster; never Google geometry"},
        "attribution": dem_io.attribution_text(tinfo),
        "station_m": station, "scan_step_m": scan, "reach_m": reach, "wall_window_m": win, "nominal_agl_m": nominal,
        "cruise_speed_mps": cruise_mps,
        "levels_agl_m": levels,
        "definitions": {
            "half_left_m / half_right_m": "distance from the centreline to the first terrain at or above (ground under the centreline + agl_m, smoothed), "
                                          "perpendicular to the heading, left and right of travel; equal to reach_m when no such terrain lies within reach (open_* = 1)",
            "wall_left_m / wall_right_m": "highest terrain above the flight height within wall_window_m beyond that first point; 0 when open",
            "clearance": "clearance_left(s, offset, agl) = half_left(s, agl) - offset (offset = lateral distance to the LEFT of the centreline, negative to the right); "
                         "clearance_right = half_right + offset. Interpolate in s along the stations and in agl between levels.",
            "heading_deg": "compass bearing of travel, degrees from north, clockwise", "radius_m": "turn radius of the centreline at the station (null = straight)",
        },
        "assist": cc.get("assist", {}),
        "stations": {"s_m": r1(base["s"]), "east_m": r1(pts[:, 0], 2), "north_m": r1(pts[:, 1], 2),
                     "lon": [round(float(v), 7) for v in lo], "lat": [round(float(v), 7) for v in la],
                     "ground_m": r1(base["ground"], 2), "heading_deg": r1(heading, 1), "radius_m": r1(rad, 0)},
        "levels": [{"agl_m": lv, "half_left_m": r1(m["width_left"]), "half_right_m": r1(m["width_right"]),
                    "wall_left_m": r1(m["wallx_left"], 0), "wall_right_m": r1(m["wallx_right"], 0),
                    "open_left": [int(v) for v in m["open_left"]], "open_right": [int(v) for v in m["open_right"]]}
                   for lv, m in per_level],
    }
    path = out / ("%s_corridor.json" % mid)
    path.write_text(json.dumps(doc, indent=None, separators=(",", ":")) + "\n")
    files["corridor"] = path
    nm = dict(per_level)[min(levels, key=lambda v: abs(v - nominal))]
    summ = trench.summarize(nm, slice(None), None)
    half_min = float(np.minimum(nm["width_left"], nm["width_right"]).min())
    return {"file": path.name, "schema": CORRIDOR_SCHEMA, "stations": n, "station_m": station, "levels_agl_m": levels,
            "nominal_agl_m": nominal,
            "width_total_m_at_nominal": summ["width_total_m"], "half_width_min_m_at_nominal": round(half_min, 1),
            "wall_height_left_m": summ["wall_height_left_m"], "wall_height_right_m": summ["wall_height_right_m"],
            "enclosure_ratio": summ["enclosure_ratio"], "tightest_bend_radius_m": summ["tightest_bend_radius_m"],
            "open_side_share": summ["open_side_share"],
            "warning_distance_m_at_cruise": {"warn_2.4s": round(2.4 * cruise_mps, 1), "alert_1.2s": round(1.2 * cruise_mps, 1),
                                             "near_miss_0.5s": round(0.5 * cruise_mps, 1)}}


def verify(out_dir, mission_id):
    """Re-hash the files listed in a header and re-read the rasters; returns a list of problems (empty = ok)."""
    out = Path(out_dir)
    problems = []
    header = json.loads((out / ("%s_floor.json" % mission_id)).read_text())
    body = {k: v for k, v in header.items() if k != "content_hash"}
    if hashlib.sha256(json.dumps(body, sort_keys=True, separators=(",", ":")).encode()).hexdigest() != header["content_hash"]:
        problems.append("content_hash does not match the header body")
    names = header.get("files") or {}
    if not names:
        names = {"floor": header["rasters"]["floor"]["file"], "ground": header["rasters"]["ground"]["file"]}
        for k, v in header["meshes"].items():
            names["mesh_" + k] = v["file"]
    for key, name in names.items():
        if dem_io.sha256_file(out / name) != header["files_sha256"][key]:
            problems.append("sha256 mismatch for %s" % name)
    for key in ("floor", "ground"):
        d = fobhgt.read(out / names[key])
        g = header["grid"]
        if (d.cols, d.rows) != (g["columns"], g["rows"]):
            problems.append("%s raster size differs from the header" % key)
    return problems
