#!/usr/bin/env python3
"""ARCADE long routes for LANTERN: New York City (real_lantern_manhattan) and Zion (real_lantern_zion).
Terrain Run Arcade, feature 8 "longer missions", 2026-12-07.

  python -B arcade_lantern_routes.py design [--mission ID]   # route + gates -> missions_arcade/<ID>.json (prints the numbers)
  python -B arcade_lantern_routes.py bake   [--mission ID]   # = generate.py build --mission missions_arcade/<ID>.json --out <RadarFloor/arcade/<ID>>
  python -B arcade_lantern_routes.py check  [--mission ID]   # the numbers tests/test_arcade_lantern.py pins, from the config and the bake (exit 1 on a problem)
  python -B arcade_lantern_routes.py all    [--mission ID]   # design, bake, check
  (no --mission: both)

The booth missions (missions/<ID>.json, their bakes under RadarFloor/real/ and their entries in Config/missions.json) are NOT touched: the arcade set is a
second bake config in missions_arcade/ and a second bake under RadarFloor/arcade/<ID>/ with the same mission_id and the standard file names, which the
arcade mode of Scripts/world_gen_missions.py turns into the arcade mission overlay.

Both routes are 3.0 to 3.4 km (the booth routes are 1.0 and 0.6 km) and END with the booth mission's own polyline points, so the goal, the relay, the
finale and the splat target stay where they are. No pass of a route comes within 60 m of another pass, and none within 80 m of the goal before the end.

NEW YORK CITY (same box, frame, radar and rasters as the booth bake; about 120 m above the street, gates at 110 m like the booth):
  East 42nd Street at Madison Avenue (a block west of Grand Central Terminal), west along 42nd Street past the New York Public Library and Bryant Park,
  north up 6th Avenue, west along 46th Street across Times Square, north up 8th Avenue, east along 52nd Street, and into the booth route at 6th Avenue
  and 52nd Street: 6th Avenue, 50th Street, 7th Avenue, 49th Street to 30 Rockefeller Plaza. The centrelines are straight-line fits of the OpenStreetMap
  ways of those streets (nyc_mid_north_streets.json.gz); corners are arcs. The booth route's first 3 blocks (6th Avenue from 55th to 52nd Street) are
  not flown: every street that reaches 6th Avenue at 55th Street is in view of the Central Park radar (the floor there is under the gate height), and
  the build refuses a gate that is not hidden. Building heights are OpenStreetMap heights on Cesium World Terrain (never Google geometry).
  28 gates, spaced and set in height for the game's route pilot (NYC_PLAN['pilot_rule']); the booth's own gates (130 m apart) are not reused.

ZION (bigger box, so the frame moves; the booth radar is unchanged; Cesium World Terrain only):
  starts on the west wing of the mesa south of the booth route, crosses the open south plateau, rounds its south end, runs north over the neck west of
  the gully head, east along the bench under the plateau top (the plateau top itself is in view of the radar), north along the east rim strip, down the
  north slope to the booth start, then the whole booth route to the castle site. A Catmull-Rom spline through hand-picked waypoints with a slalom
  overlay; the prefix gates sit at the slalom's turning points and alternate left/right and low/high like the booth gates.

Heights come only from the rasters named in the configs. ILLUSTRATIVE: generic fictional aircraft and radar.
"""
import argparse
import gzip
import json
import math
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.dont_write_bytecode = True

import numpy as np  # noqa: E402

from rfloor import dem_io, fobhgt, gates as gates_mod, geo, mission, route_tools, viewshed  # noqa: E402

NYC = "real_lantern_manhattan"
ZION = "real_lantern_zion"
MISSIONS = (NYC, ZION)
DATA = HERE.parents[1] / "Content" / "GroundTruthData" / "RadarFloor"
REAL = DATA / "real"
ARCADE = DATA / "arcade"
BOOTH_CFG = HERE / "missions"
ARCADE_CFG = HERE / "missions_arcade"
STEP_M = 5.0
LENGTH_WINDOW_M = (3000.0, 3400.0)
GATE_COUNT_RANGE = (22, 28)
GOAL_KEEP_OUT_M = 80.0          # no part of the route this close to the goal before the final approach
PASS_SEPARATION_M = 60.0        # two passes of the route stay further apart than this
FINAL_APPROACH_M = 150.0        # the last stretch of the route: the booth's own final approach to the goal


# ------------------------------------------------------------------------------------------------ small geometry
def unit(v):
    v = np.asarray(v, float)
    return v / np.linalg.norm(v)


def arc_s(p):
    p = np.asarray(p, float)
    return np.concatenate([[0.0], np.cumsum(np.hypot(*np.diff(p, axis=0).T))])


def densify(p, ds):
    """The same polyline with points no further apart than ds (corners kept)."""
    p = np.asarray(p, float)
    out = [p[:1]]
    for a, b in zip(p[:-1], p[1:]):
        n = max(1, int(math.ceil(np.linalg.norm(b - a) / ds)))
        out.append(a[None] + (b - a)[None] * (np.arange(1, n + 1) / n)[:, None])
    return np.vstack(out)


def fillet(corners, radii, ds=0.5):
    """Polyline through the corner points with every interior corner replaced by a circular arc of its radius (tangent to both legs).
    Returns (dense points, [arc length at the middle of each corner arc])."""
    corners = [np.asarray(c, float) for c in corners]
    pts = [corners[0]]
    mids = []
    for i in range(1, len(corners) - 1):
        a, b, c = corners[i - 1], corners[i], corners[i + 1]
        u, v = unit(b - a), unit(c - b)
        turn = math.acos(float(np.clip(u @ v, -1.0, 1.0)))
        r = float(radii[i - 1])
        if turn < 1e-4 or r <= 0.0:
            pts.append(b)
            mids.append(None)
            continue
        t = r * math.tan(turn / 2.0)
        if t > 0.5 * min(np.linalg.norm(b - a), np.linalg.norm(c - b)) + 1e-6 and i not in (1, len(corners) - 2):
            raise ValueError("corner %d: radius %.0f m does not fit its legs" % (i, r))
        side = 1.0 if (u[0] * v[1] - u[1] * v[0]) > 0 else -1.0          # +1 = left turn (counter-clockwise)
        p0 = b - u * t
        centre = p0 + np.array([-u[1], u[0]]) * side * r
        a0 = math.atan2(p0[1] - centre[1], p0[0] - centre[0])
        n = max(2, int(math.ceil(r * turn / ds)))
        arc = [centre + r * np.array([math.cos(a0 + side * turn * k / n), math.sin(a0 + side * turn * k / n)]) for k in range(n + 1)]
        mids.append((len(pts), n))
        pts.extend(arc)
    pts.append(corners[-1])
    raw = np.array(pts)
    s_raw = arc_s(raw)
    mid_s = [None if m is None else float(0.5 * (s_raw[m[0]] + s_raw[m[0] + m[1]])) for m in mids]
    return densify(raw, ds), mid_s


def catmull_rom(points, ds=1.0, alpha=0.5):
    """Centripetal Catmull-Rom through the points (end tangents by reflection), sampled about every ds metres."""
    p = np.asarray(points, float)
    p = np.vstack([2 * p[0] - p[1], p, 2 * p[-1] - p[-2]])
    out = []
    for i in range(1, len(p) - 2):
        p0, p1, p2, p3 = p[i - 1], p[i], p[i + 1], p[i + 2]
        t0 = 0.0
        t1 = t0 + np.linalg.norm(p1 - p0) ** alpha
        t2 = t1 + np.linalg.norm(p2 - p1) ** alpha
        t3 = t2 + np.linalg.norm(p3 - p2) ** alpha
        n = max(2, int(math.ceil(np.linalg.norm(p2 - p1) / ds)))
        t = np.linspace(t1, t2, n, endpoint=False)[:, None]
        a1 = (t1 - t) / (t1 - t0) * p0 + (t - t0) / (t1 - t0) * p1
        a2 = (t2 - t) / (t2 - t1) * p1 + (t - t1) / (t2 - t1) * p2
        a3 = (t3 - t) / (t3 - t2) * p2 + (t - t2) / (t3 - t2) * p3
        b1 = (t2 - t) / (t2 - t0) * a1 + (t - t0) / (t2 - t0) * a2
        b2 = (t3 - t) / (t3 - t1) * a2 + (t - t1) / (t3 - t1) * a3
        out.append((t2 - t) / (t2 - t1) * b1 + (t - t1) / (t2 - t1) * b2)
    out.append(p[-2][None])
    return np.vstack(out)


def right_normals(p):
    """Unit normals to the right of travel along a dense polyline (east, north)."""
    d = np.gradient(np.asarray(p, float), axis=0)
    d /= np.maximum(np.linalg.norm(d, axis=1, keepdims=True), 1e-12)
    return np.stack([d[:, 1], -d[:, 0]], axis=1)


def turn_radius(p, span_m=20.0, step=STEP_M):
    """Smallest circumradius of route points span_m apart (the route's tightest bend)."""
    p = np.asarray(p, float)
    k = max(1, int(round(span_m / step)))
    a, b, c = p[:-2 * k], p[k:-k], p[2 * k:]
    la, lb, lc = np.linalg.norm(b - a, axis=1), np.linalg.norm(c - b, axis=1), np.linalg.norm(c - a, axis=1)
    area = np.abs((b[:, 0] - a[:, 0]) * (c[:, 1] - a[:, 1]) - (b[:, 1] - a[:, 1]) * (c[:, 0] - a[:, 0])) / 2.0
    with np.errstate(divide="ignore", invalid="ignore"):
        r = np.where(area > 1e-9, la * lb * lc / (4.0 * area), np.inf)
    return float(r.min())


def pass_separation(p, s, min_arc_m=250.0):
    """Closest distance between two points of the route that are at least min_arc_m apart along it (a second pass, not a neighbour)."""
    p = np.asarray(p, float)
    d = np.hypot(p[:, None, 0] - p[None, :, 0], p[:, None, 1] - p[None, :, 1])
    far = np.abs(s[:, None] - s[None, :]) >= min_arc_m
    return float(np.where(far, d, np.inf).min())


def goal_keep_out(p, s, goal_xy, final_m):
    """Closest distance to the goal over the route before its last final_m metres."""
    p = np.asarray(p, float)
    m = s <= s[-1] - final_m
    return float(np.hypot(p[m, 0] - goal_xy[0], p[m, 1] - goal_xy[1]).min())


# ------------------------------------------------------------------------------------------------ booth data and the bake context
def load_json(path):
    return json.loads(Path(path).read_text(encoding="utf-8"))


def booth_config(mid):
    return load_json(BOOTH_CFG / (mid + ".json"))


def booth_gates(mid):
    """The booth mission's gates as the game flies them: the baked sidecar under RadarFloor/real (for Zion its last gate is not the config list's: it was
    moved out of the 60 m goal circle, to 84 m before the end on the line). Falls back to the config list when the bake is absent."""
    side = REAL / mid / (mid + "_gates.json")
    if side.exists():
        return [{"s_m": float(g["s_m"]), "offset_m": float(g["offset_m"]), "height_agl_m": float(g["height_agl_m"])} for g in load_json(side)["gates"]]
    return [{"s_m": float(g["s_m"]), "offset_m": float(g["offset_m"]), "height_agl_m": float(g["height_agl_m"])} for g in booth_config(mid)["gates"]["list"]]


def booth_frame(mid):
    """The ENU frame of the booth bake (its header's mesh_origin)."""
    mo = load_json(REAL / mid / (mid + "_floor.json"))["mesh_origin"]
    return geo.EnuFrame(mo["lat"], mo["lon"], mo["height_m"])


class Bake:
    """What rfloor.mission.build sets up before it writes anything, for one config: the frame, the ENU work grid and the radar, plus the ground and
    floor callables its gate block uses. The design step validates against exactly what the bake will compute."""

    def __init__(self, cfg):
        box = cfg["box"]
        curv = cfg.get("curvature", {})
        r_earth = curv.get("earth_radius_m", geo.EARTH_RADIUS_M)
        self.r_eff = geo.effective_radius(r_earth, float(curv.get("refraction_k", 0.0)))
        r_mean = geo.EARTH_RADIUS_M if r_earth is None else float(r_earth)
        self.dem, self.tinfo, _terr, _tframe = dem_io.load(cfg["terrain"], cfg.get("_base_dir"))
        clat, clon = float(box["center_lat"]), float(box["center_lon"])
        h0 = cfg.get("origin_height_m")
        h0 = round(float(self.dem.sample(clon, clat)), 2) if h0 is None else float(h0)
        self.frame = geo.EnuFrame(clat, clon, h0)
        lons, lats, self.bounds, _cells = mission.export_grid(self.frame, float(box["size_m"]), float(box["cell_m"]))
        lon, lat = np.meshgrid(lons, lats)
        ground = self.dem.sample(lon, lat)
        if np.any(np.isnan(ground)):
            raise ValueError("The terrain raster does not cover the mission box")
        self.lons, self.lats, self.export_ground = lons, lats, ground          # the nodes and heights of the <id>_ground raster the bake will write
        self._node_floor, self._layout, self._game_ground, self._game_floor = {}, None, None, {}
        ge, gn, _ = self.frame.llh_to_enu(lat, lon, ground)
        rad = cfg["radar"]
        self.ant_h = float(rad["antenna_height_m"])
        antenna_abs = float(self.dem.sample(float(rad["lon"]), float(rad["lat"]))) + self.ant_h
        re_, rn_, _ = self.frame.llh_to_enu(float(rad["lat"]), float(rad["lon"]), antenna_abs)
        self.radar_xy = (float(re_), float(rn_))
        bb = (min(ge.min(), re_), min(gn.min(), rn_), max(ge.max(), re_), max(gn.max(), rn_))
        self.grid = mission._work_grid(self.dem, self.frame, bb, float(cfg.get("work_cell_m", box["cell_m"])), r_mean)
        self.ant = float(self.grid.sample(*self.radar_xy)) + self.ant_h
        self.half = float(box["size_m"]) / 2.0

    def ground(self, xy):
        xy = np.asarray(xy, float)
        return self.grid.sample(xy[..., 0], xy[..., 1])

    def floor(self, xy):
        xy = np.asarray(xy, float)
        g = self.grid.sample(xy[..., 0], xy[..., 1])
        m, d = viewshed.horizon_slope(self.grid, self.radar_xy, self.ant, xy[..., 0], xy[..., 1], r_eff=self.r_eff)
        return viewshed.floor_abs_from_slope(m, d, g, self.ant, r_eff=self.r_eff)

    # ---- what the GAME reads. The flight core does not sample the exported lon/lat rasters directly: it resamples them once to a square ENU raster
    # (Source/GroundTruth/Radar/GTHeightGridIO.cpp: GTComputeEnuLayout, GTResampleGeoGridToEnu) and reads that bilinearly (FGTHeightGrid::Sample).
    # A building edge is therefore smeared over about two cells. The core puts a gate at ITS ground under the gate plus height_agl_m (GTLoadGates) and
    # collides with that ground, so the gate design works on these values, not on the bake's own ground.
    def _geo_cell(self, lon, lat):
        """Column, row and weights of a lon/lat point in the exported raster (FGTGeoGrid::Sample)."""
        west, south, east, north = self.bounds
        x = (np.asarray(lon, float) - west) / (east - west) * (len(self.lons) - 1)
        y = (north - np.asarray(lat, float)) / (north - south) * (len(self.lats) - 1)
        x0 = np.clip(np.floor(x).astype(int), 0, len(self.lons) - 2)
        y0 = np.clip(np.floor(y).astype(int), 0, len(self.lats) - 2)
        return x0, y0, np.clip(x - x0, 0.0, 1.0), np.clip(y - y0, 0.0, 1.0)

    def _geo_ground(self, lon, lat):
        x0, y0, tx, ty = self._geo_cell(lon, lat)
        g = self.export_ground
        return (g[y0, x0] * (1 - tx) + g[y0, x0 + 1] * tx) * (1 - ty) + (g[y0 + 1, x0] * (1 - tx) + g[y0 + 1, x0 + 1] * tx) * ty

    def _geo_floor(self, lon, lat):
        """The exported floor raster at lon/lat points; its node values are computed on demand (the bake computes them all)."""
        x0, y0, tx, ty = self._geo_cell(lon, lat)
        need = {(int(j), int(i)) for dj in (0, 1) for di in (0, 1) for j, i in zip(np.ravel(y0 + dj), np.ravel(x0 + di))} - set(self._node_floor)
        if need:
            jj, ii = np.array(sorted(need)).T
            e, n, _ = self.frame.llh_to_enu(self.lats[jj], self.lons[ii], self.export_ground[jj, ii])
            for key, v in zip(zip(jj.tolist(), ii.tolist()), self.floor(np.stack([e, n], axis=1))):
                self._node_floor[key] = float(v)
        f = np.vectorize(lambda j, i: self._node_floor[(int(j), int(i))], otypes=[float])
        return (f(y0, x0) * (1 - tx) + f(y0, x0 + 1) * tx) * (1 - ty) + (f(y0 + 1, x0) * (1 - tx) + f(y0 + 1, x0 + 1) * tx) * ty

    def _game_layout(self):
        """Origin (east, north), cell size, columns and rows of the core's ENU raster."""
        if self._layout is None:
            west, south, east, north = self.bounds
            m_lon, m_lat = self.frame.metres_per_degree()
            cell = 0.5 * ((east - west) / (len(self.lons) - 1) * m_lon + (north - south) / (len(self.lats) - 1) * m_lat)
            c = {k: self.frame.llh_to_enu(la, lo, self.frame.h) for k, (la, lo) in (("sw", (south, west)), ("se", (south, east)), ("nw", (north, west)), ("ne", (north, east)))}
            e0, e1 = max(float(c["sw"][0]), float(c["nw"][0])) + 1.0, min(float(c["se"][0]), float(c["ne"][0])) - 1.0
            n0, n1 = max(float(c["sw"][1]), float(c["se"][1])) + 1.0, min(float(c["nw"][1]), float(c["ne"][1])) - 1.0
            self._layout = (e0, n0, cell, int(math.floor((e1 - e0) / cell + 1e-9)) + 1, int(math.floor((n1 - n0) / cell + 1e-9)) + 1)
        return self._layout

    def _game_node_lonlat(self, col, row):
        """Where an ENU node of the core's raster is on the exported raster (two passes: on the tangent plane, then at the terrain's height)."""
        e0, n0, cell, _cols, _rows = self._game_layout()
        east, north = e0 + np.asarray(col, float) * cell, n0 + np.asarray(row, float) * cell
        lat, lon, _ = self.frame.enu_to_llh(east, north, 0.0)
        up = self._geo_ground(lon, lat) - self.frame.h - (east * east + north * north) / (2.0 * geo.EARTH_RADIUS_M)
        lat, lon, _ = self.frame.enu_to_llh(east, north, up)
        return lon, lat

    def _game_cell(self, xy):
        e0, n0, cell, cols, rows = self._game_layout()
        xy = np.asarray(xy, float)
        u, v = (xy[..., 0] - e0) / cell, (xy[..., 1] - n0) / cell
        c0 = np.clip(u.astype(int), 0, cols - 2)
        r0 = np.clip(v.astype(int), 0, rows - 2)
        return c0, r0, u - c0, v - r0

    def game_ground(self, xy):
        """Ground as the flight core has it at ENU points (m, 2)."""
        if self._game_ground is None:
            _e0, _n0, _cell, cols, rows = self._game_layout()
            col, row = np.meshgrid(np.arange(cols), np.arange(rows))
            lon, lat = self._game_node_lonlat(col, row)
            self._game_ground = self._geo_ground(lon, lat).astype(np.float32).astype(float)
        c0, r0, tu, tv = self._game_cell(xy)
        g = self._game_ground
        return (g[r0, c0] * (1 - tu) + g[r0, c0 + 1] * tu) * (1 - tv) + (g[r0 + 1, c0] * (1 - tu) + g[r0 + 1, c0 + 1] * tu) * tv

    def game_floor(self, xy):
        """Radar floor as the flight core has it at ENU points (m, 2); only the nodes it needs are computed."""
        c0, r0, tu, tv = self._game_cell(xy)
        need = {(int(r), int(c)) for dr in (0, 1) for dc in (0, 1) for r, c in zip(np.ravel(r0 + dr), np.ravel(c0 + dc))} - set(self._game_floor)
        if need:
            rr, cc = np.array(sorted(need)).T
            lon, lat = self._game_node_lonlat(cc, rr)
            for key, v in zip(zip(rr.tolist(), cc.tolist()), self._geo_floor(lon, lat)):
                self._game_floor[key] = float(v)
        f = np.vectorize(lambda r, c: self._game_floor[(int(r), int(c))], otypes=[float])
        return (f(r0, c0) * (1 - tu) + f(r0, c0 + 1) * tu) * (1 - tv) + (f(r0 + 1, c0) * (1 - tu) + f(r0 + 1, c0 + 1) * tu) * tv

    def enu_of_lonlat(self, ll):
        """Route points as the bake's route block places them (ENU of the point on the ground)."""
        ll = np.asarray(ll, float)
        g = self.dem.sample(ll[:, 0], ll[:, 1])
        e, n, _ = self.frame.llh_to_enu(ll[:, 1], ll[:, 0], g)
        return np.stack([e, n], axis=1)

    def profile(self, cfg):
        rc = cfg["route"]
        return route_tools.profile(self.grid, self.enu_of_lonlat(rc["polyline_lonlat"]), self.radar_xy, self.ant_h, float(rc["agl_m"]), r_eff=self.r_eff,
                                   step=float(rc["step_m"]), lateral_m=float(rc["lateral_clearance_m"]))

    def gates_document(self, cfg, p):
        """The gates sidecar the bake will write for cfg['gates'], and the validator's problems (empty = the bake accepts it)."""
        spec = cfg["gates"]
        limits = gates_mod.flight_limits(cfg.get("aircraft_id") or "PETREL", spec.get("cruise_speed_mps"))
        rt = gates_mod.RouteLine(p["s"], p["points"], p["ground"])
        res = gates_mod.result_from_spec(rt, spec, self.ground, self.floor, limits)
        doc = gates_mod.build_document(cfg["mission_id"], cfg.get("aircraft_id"), self.frame, rt, res, self.ground, self.floor, limits,
                                       radius_m=float(spec["radius_m"]), hide_margin_m=float(spec["hide_margin_min_m"]), start_agl_m=float(spec["start_agl_m"]))
        rules = spec.get("rules") or {}
        problems = gates_mod.validate_document(doc, limits, count_range=tuple(rules["count_range"]), spacing_m=tuple(rules["spacing_m"]),
                                               radius_m=float(spec["radius_m"]))
        return doc, problems


def lonlat_of(frame, xy):
    lat, lon, _ = frame.enu_to_llh(np.asarray(xy, float)[:, 0], np.asarray(xy, float)[:, 1], 0.0)
    return [[round(float(a), 6), round(float(b), 6)] for a, b in zip(lon, lat)]


def enu_in(frame, ll):
    ll = np.asarray(ll, float)
    e, n, _ = frame.llh_to_enu(ll[:, 1], ll[:, 0], 0.0)
    return np.stack([e, n], axis=1)


def join_prefix(prefix_xy, frame, booth_ll, keep_from):
    """Config polyline = the prefix resampled every STEP_M (its last point dropped when it crowds the join) + the booth's own points from index keep_from."""
    pre, _ = route_tools.resample(prefix_xy, STEP_M)
    first = enu_in(frame, booth_ll[keep_from:keep_from + 1])[0]
    while len(pre) > 2 and np.linalg.norm(pre[-1] - first) < 0.5 * STEP_M:
        pre = pre[:-1]
    return lonlat_of(frame, pre) + [[float(a), float(b)] for a, b in booth_ll[keep_from:]], len(pre)


# ------------------------------------------------------------------------------------------------ New York City
# The Midtown street grid in the booth frame (east, north metres about 40.758 N, 73.988 W). Used only to pick the OpenStreetMap nodes of one stretch of
# a named street; the centrelines themselves are least-squares lines through those nodes.
MIDTOWN = {"sixth_at_55th": (832.5, 560.0), "avenue_south": (-0.4895, -0.8726), "street_east": (0.8726, -0.4895), "block_m": 79.7}
NYC_PLAN = {
    # start: on the 42nd Street line this far east of the 6th Avenue line. Madison Avenue's line crosses 42nd Street 473 m east of 6th Avenue (Vanderbilt
    # Avenue 557 m, Park Avenue and Grand Central Terminal 630 m). A start further east makes the route longer than 28 gates can cover at the spacing the
    # route pilot needs (see pilot_law).
    "start_east_of_sixth_m": 472.5,
    "corner_radius_m": 25.0,
    # (label, OSM way names, which grid coordinate windows the nodes, lo, hi): street number for an avenue, metres east of 6th Avenue for a street
    "lines": [
        ("42nd Street", ["East 42nd Street", "West 42nd Street"], "east", -40.0, 830.0),
        ("6th Avenue", ["6th Avenue"], "street", 41.4, 46.6),
        ("46th Street", ["West 46th Street"], "east", -600.0, 50.0),
        ("8th Avenue", ["8th Avenue"], "street", 45.4, 52.6),
        ("52nd Street", ["West 52nd Street"], "east", -600.0, 50.0),
    ],
    "legs": [
        {"name": "42nd Street west", "from": "Madison Avenue (a block west of Grand Central Terminal)", "to": "6th Avenue (Bryant Park)"},
        {"name": "6th Avenue north", "from": "42nd Street", "to": "46th Street"},
        {"name": "46th Street west", "from": "6th Avenue", "to": "8th Avenue, across Times Square"},
        {"name": "8th Avenue north", "from": "46th Street", "to": "52nd Street"},
        {"name": "52nd Street east", "from": "8th Avenue", "to": "6th Avenue"},
        {"name": "booth route", "from": "6th Avenue at 52nd Street", "to": "30 Rockefeller Plaza (6th Avenue at 49th Street)"},
    ],
    # gates: 28. On the new legs 21 of them, spread by a dynamic program (spread_stations): the first 60 to 90 m after the start, the last
    # gate_before_corner_m ahead of the join corner, neighbours 65 to 120 m apart and as even as the corners allow (about 110 m). No gate closer than
    # gate_before_corner_m ahead of the middle of a corner, or closer than gate_after_corner_m[i] behind the middle of corner i (in route order:
    # 42nd/6th, 6th/46th, 46th/8th, 8th/52nd, 52nd/6th = the join, then the booth's 6th/50th, 50th/7th, 7th/49th; a tower stands inside every new
    # corner but the first).
    # On the booth leg 7, by their distance before the route end (the last one is the booth's last gate, taken from the booth config): one on 6th
    # Avenue, one 35 m behind the 6th/50th corner, two on 50th Street (the second 45 m ahead of the 7th Avenue corner), one on the short 7th Avenue
    # leg between its two corners (as the booth has), two on 49th Street. They were placed with the route pilot flying in the flight core: the booth
    # corners are tight (14.5 m), the pilot cuts them, its 4 s line-up for the next gate is cut short there, and a gate straight after such a corner
    # is only reached from a gate close in front of the corner.
    "gate_count": 28,
    "gate_first_s_m": [60.0, 90.0],
    "gate_spacing_m": [65.0, 120.0],
    "join_corner": 4,
    "gate_tail_before_end_m": [702.2, 584.7, 487.2, 389.7, 314.7, 189.2],
    "gate_before_corner_m": 45.0,
    "gate_after_corner_m": [40.0, 60.0, 60.0, 60.0, 60.0, 32.5, 30.0, 32.5],
    # the first gate behind corner i: no further out than this (m, to the outside of the turn), or this far to the INSIDE when negative (the pilot
    # comes out of a tight corner about 2 m inside the line)
    "gate_after_corner_offset_m": [0.0, 4.0, 4.0, 4.0, 4.0, -2.0, -2.0, -2.0],
    "gate_height_agl_m": [96.0, 110.0],
    "gate_offsets_m": [8.0, 6.0, 4.0, 2.0, 0.0],
    # gate number: metres its altitude is set below the gate before it (pilot in the loop, see pilot_rule): the second gate (the pilot leaves the
    # first one level and arrives low), the gate behind the tight 6th/50th corner (its line-up is cut short) and the last gate (126 m gaps on 49th Street)
    "gate_step_down_m": {"2": 2.0, "23": 5.0, "28": 3.0},
    # What the game's route pilot does here (FGTRoutePilot with its default 20 m height hold; watched in the flight core at 14 m/s on this route):
    # between gates it sinks toward the street at 4 m/s, and it climbs back at 4 m/s only once the next gate is 4 s (57 m) ahead. From a gate it left
    # level it reaches a gate of the SAME altitude 110 m further on about 2.5 m low, one 125 m on about 6 m low; a gate that is higher than the last
    # one by x metres it reaches x metres lower still (the gates are 8 m in radius). So: gaps of 116 m or less wherever the corners allow, and no gate
    # ABOVE the one before it (pilot_rule.max_step_up_m): the first gates are 110 m above the street, and as the street falls away westward the gates
    # keep their altitude (never under gate_height_agl_m[0] above the street).
    # The flight core puts a gate at ITS ground raster's height at the gate's position plus height_agl_m, and next to a building that raster is not
    # the street (the wall is smeared over a cell or two), so a gate only goes where the game's ground is within clean_ground_m of the bare street,
    # there and 2 m either side. The pilot also keeps 6 m under the lowest radar floor it sees over the next 5 s: no gate higher than that floor
    # (as the game reads it, over the street 8 m either side of the line, from ceiling_window_m[0] before the gate to [1] after it) less ceiling_margin_m.
    "pilot_rule": {"max_step_up_m": 0.0, "clean_ground_m": 0.3, "ceiling_margin_m": 7.0, "ceiling_window_m": [60.0, 75.0]},
}


def _grid_coords(xy):
    d = np.asarray(xy, float) - np.asarray(MIDTOWN["sixth_at_55th"])
    return 55.0 - (d @ np.asarray(MIDTOWN["avenue_south"])) / MIDTOWN["block_m"], d @ np.asarray(MIDTOWN["street_east"])


def nyc_street_lines(frame):
    """Least-squares centreline (point, unit direction) of each planned street from its OpenStreetMap ways."""
    ways = json.loads(gzip.open(REAL / "nyc_mid_north_streets.json.gz", "rt", encoding="utf-8").read())["ways"]
    lines = {}
    for label, names, coord, lo, hi in NYC_PLAN["lines"]:
        pts = np.concatenate([enu_in(frame, w["geom"]) for w in ways if (w.get("name") or "") in names])
        street_no, east = _grid_coords(pts)
        c = street_no if coord == "street" else east
        pts = pts[(c > lo) & (c < hi)]
        centre = pts.mean(axis=0)
        direction = np.linalg.svd(pts - centre)[2][0]
        lateral = (pts - centre) @ np.array([-direction[1], direction[0]])
        lines[label] = {"point": centre, "dir": direction, "nodes": int(len(pts)), "max_node_offset_m": round(float(np.abs(lateral).max()), 2)}
    return lines


def cross(l1, l2):
    """Intersection of two lines given as {point, dir}."""
    a = np.array([[l1["dir"][0], -l2["dir"][0]], [l1["dir"][1], -l2["dir"][1]]])
    t = np.linalg.solve(a, l2["point"] - l1["point"])
    return l1["point"] + l1["dir"] * t[0]


def nyc_route(booth):
    """The arcade polyline (lon/lat) for New York City and what describes it."""
    frame = booth_frame(NYC)
    booth_ll = booth["route"]["polyline_lonlat"]
    booth_xy = enu_in(frame, booth_ll)
    booth_s = arc_s(booth_xy)
    lines = nyc_street_lines(frame)
    # the booth route's own line down 6th Avenue around 52nd Street (its points from 150 m to 330 m)
    m = (booth_s > 150.0) & (booth_s < 330.0)
    centre = booth_xy[m].mean(axis=0)
    booth_line = {"point": centre, "dir": np.linalg.svd(booth_xy[m] - centre)[2][0]}
    x1 = cross(lines["42nd Street"], lines["6th Avenue"])
    x2 = cross(lines["6th Avenue"], lines["46th Street"])
    x3 = cross(lines["46th Street"], lines["8th Avenue"])
    x4 = cross(lines["8th Avenue"], lines["52nd Street"])
    x5 = cross(lines["52nd Street"], booth_line)
    east = unit(lines["42nd Street"]["dir"] * (1.0 if lines["42nd Street"]["dir"][0] > 0 else -1.0))
    start = x1 + east * float(NYC_PLAN["start_east_of_sixth_m"])
    # run-out along the booth line so the last arc is complete; the booth's own points take over after it
    south = unit(booth_line["dir"] * (1.0 if booth_line["dir"][1] < 0 else -1.0))
    r = float(NYC_PLAN["corner_radius_m"])
    runout = x5 + south * (r + 20.0)
    dense, mids = fillet([start, x1, x2, x3, x4, x5, runout], [r] * 5)
    # the join: the last arc ends on the booth line at arc_end; the booth's own points take over from the first one at least half a step beyond it
    arc_end = x5 + south * (r * math.tan(0.5 * math.acos(float(np.clip(unit(x5 - x4) @ south, -1.0, 1.0)))))
    keep_from = int(np.argmax(((booth_xy - arc_end) @ south > 0.5 * STEP_M) & (booth_s > 150.0)))
    cut = int(np.argmin(np.hypot(*(dense - arc_end).T)))
    prefix = np.vstack([dense[:cut + 1], booth_xy[keep_from][None]])
    ll, n_pre = join_prefix(prefix, frame, booth_ll, keep_from)
    info = {"frame": frame, "lines": lines, "corners": [x1, x2, x3, x4, x5], "corner_mid_s": mids, "start": start, "keep_from": keep_from,
            "booth_s_at_join": float(booth_s[keep_from]), "prefix_points": n_pre, "booth_points": len(booth_ll) - keep_from, "booth_length": float(booth_s[-1])}
    return ll, info


def corner_stations(p, min_turn_deg=45.0, window_m=30.0):
    """The route's sharp corners from the baked route points: [(station of the middle, +1 for a right turn or -1 for a left turn)]."""
    pts, s = p["points"], p["s"]
    d = np.gradient(pts, axis=0)
    th = np.unwrap(np.arctan2(d[:, 0], d[:, 1]))          # compass bearing: growing = turning right
    k = int(round(window_m / STEP_M))
    turn = th[2 * k:] - th[:-2 * k]
    idx = np.arange(k, len(s) - k)
    out = []
    hot = np.abs(turn) > math.radians(min_turn_deg)
    i = 0
    while i < len(idx):
        if hot[i]:
            j = i
            while j + 1 < len(idx) and hot[j + 1]:
                j += 1
            m = i + int(np.argmax(np.abs(turn[i:j + 1])))
            # the middle of the run of equally sharp samples (a 90 degree corner reads flat-topped over the window)
            top = [q for q in range(i, j + 1) if abs(turn[q]) >= abs(turn[m]) - math.radians(2.0)]
            mid = top[len(top) // 2]
            out.append((float(s[idx[mid]]), 1.0 if turn[mid] > 0 else -1.0))
            i = j + 1
        else:
            i += 1
    return out


class NycWalls:
    """Building heights above the street from the bake's surface (OpenStreetMap heights on Cesium World Terrain) and the bare terrain raster."""

    def __init__(self, bake):
        self.bake = bake
        self.bare = fobhgt.read(REAL / "nyc_mid_north_cwt_4000m_5m.fobhgt")

    def street(self, xy):
        xy = np.asarray(xy, float)
        lat, lon, _ = self.bake.frame.enu_to_llh(xy[..., 0], xy[..., 1], 0.0)
        return self.bare.sample(lon, lat)

    def height(self, xy):
        """Surface above the bare street level (0 over a street)."""
        return self.bake.ground(xy) - self.street(xy)

    def clearance(self, xy, level_m, reach_m=40.0, step_m=1.0, rays=32):
        """Distance from each point to the nearest surface at or above level_m over the street (reach_m when none is that close)."""
        xy = np.asarray(xy, float)
        best = np.full(len(xy), reach_m)
        ang = np.linspace(0.0, 2.0 * math.pi, rays, endpoint=False)
        for r in np.arange(reach_m, 0.0, -step_m):
            for a in ang:
                q = xy + r * np.array([math.cos(a), math.sin(a)])
                best = np.where(self.height(q) >= level_m, r, best)
        return np.where(self.height(xy) >= level_m, 0.0, best)


def spread_stations(length, keep_out, n, last_s, first, spacing, target, step=2.5, power=6.0):
    """Stations of n gates along a route: the first inside `first`, the last exactly at last_s, neighbours `spacing` apart, none inside a keep-out
    (lo, hi), and as even as the keep-outs allow. A dynamic program over a `step` grid; the cost of a gap grows fast with its distance from `target`
    and faster still on the long side. None when it cannot be done."""
    grid = np.arange(0.0, length + 1e-9, step)
    ok = np.ones(len(grid), bool)
    for lo, hi in keep_out:
        ok &= ~((grid > lo) & (grid < hi))

    def cost(d):
        return (abs(d - target) / 10.0) ** power + (max(0.0, d - target) / 5.0) ** 2

    kmin, kmax = int(math.ceil(spacing[0] / step)), int(math.floor(spacing[1] / step))
    step_cost = np.array([cost(k * step) for k in range(kmin, kmax + 1)])
    inf = float("inf")
    best = np.full((n - 1, len(grid)), inf)
    back = np.zeros((n - 1, len(grid)), int)
    best[0] = np.where(ok & (grid >= first[0]) & (grid <= first[1]), 0.0, inf)
    for k in range(1, n - 1):
        for i in np.nonzero(ok)[0]:
            if i < kmin:
                continue
            js = np.arange(max(i - kmax, 0), i - kmin + 1)
            v = best[k - 1, js] + step_cost[(i - js) - kmin]
            m = int(np.argmin(v))
            best[k, i], back[k, i] = v[m], js[m]
    d = last_s - grid
    v = np.array([best[n - 2, j] + cost(float(d[j])) if spacing[0] <= d[j] <= spacing[1] else inf for j in range(len(grid))])
    j = int(np.argmin(v))
    if not np.isfinite(v[j]):
        return None
    out = [float(last_s)]
    for k in range(n - 2, -1, -1):
        out.append(float(grid[j]))
        j = int(back[k, j])
    return out[::-1]


def nyc_gates(bake, p, corners, last_s):
    """Gate list for New York City: stations from spread_stations (or the plan's explicit gate_stations_m), sides on the outside of every corner and
    alternating in between, only where the game's ground is the street, heights by NYC_PLAN['pilot_rule'].
    Returns (list, [per gate: altitude, street, what set the height], problems)."""
    plan = NYC_PLAN
    rule = plan["pilot_rule"]
    walls = NycWalls(bake)
    rt = gates_mod.RouteLine(p["s"], p["points"], p["ground"])
    length = float(p["s"][-1])
    after = plan["gate_after_corner_m"]
    if len(corners) != len(after):
        raise ValueError("the route has %d corners, the plan lists %d" % (len(corners), len(after)))
    keep_out = [(c - float(plan["gate_before_corner_m"]), c + float(a)) for (c, _turn), a in zip(corners, after)]
    stations = plan.get("gate_stations_m")
    if not stations:
        tail = [round(length - float(v), 1) for v in plan["gate_tail_before_end_m"]] + [float(last_s)]
        end = math.floor((corners[int(plan["join_corner"])][0] - float(plan["gate_before_corner_m"])) / 2.5) * 2.5
        n_new = int(plan["gate_count"]) - len(tail)
        new = spread_stations(end, keep_out, n_new, end, plan["gate_first_s_m"], plan["gate_spacing_m"], (end - 75.0) / (n_new - 1))
        if new is None:
            raise ValueError("no gate spacing fits the corners of the new legs: %d gates, %s m apart" % (n_new, plan["gate_spacing_m"]))
        stations = new + tail
    # the pilot's ceiling: lowest floor (as the game reads it) over the street, the line and up to 8 m either side
    nrm = right_normals(p["points"])
    line_floor = np.minimum.reduce([bake.game_floor(p["points"] + nrm * o) for o in (-8.0, -4.0, 0.0, 4.0, 8.0)])
    h_min, h_max = (float(v) for v in plan["gate_height_agl_m"])
    out, notes, problems = [], [], []
    sign = -1.0
    z_prev = float("inf")
    for s in stations:
        centre = rt.at(s)
        right = rt.right(s)
        # the gate next to a corner goes on the OUTSIDE of the turn (the line through the gates then swings wide of the corner block), and the one
        # just behind a corner only a little way out: the pilot comes out of the turn on the inside of the line. The others alternate.
        mags = [m_ for m_ in plan["gate_offsets_m"] if m_ > 0.0]
        near = sorted((abs(c - s), k) for k, (c, _turn) in enumerate(corners) if abs(c - s) <= 75.0)
        if near:
            c, turn = corners[near[0][1]]
            sign = -turn
            candidates = [(sign, m_) for m_ in mags]
            if s > c:
                limit = float(plan["gate_after_corner_offset_m"][near[0][1]])           # > 0: no further out than this; <= 0: this far to the INSIDE
                candidates = [(sign, m_) for m_ in mags if m_ <= limit] if limit > 0.0 else ([(turn, -limit)] if limit < 0.0 else [])
        else:
            candidates = ([(sign, m_) for m_ in mags if m_ >= 4.0] + [(-sign, m_) for m_ in mags if m_ >= 4.0]
                          + [(sg_, m_) for m_ in mags if m_ < 4.0 for sg_ in (sign, -sign)])
        pick = 0.0
        for sg, mag in candidates:
            xy = centre + right * sg * mag
            # the game's own ground under the gate is the street (there and 2 m either side) ...
            around = np.stack([xy, xy + right * 2.0, xy - right * 2.0])
            if float(np.abs(bake.game_ground(around) - walls.street(around)).max()) > rule["clean_ground_m"] or float(walls.height(xy[None])[0]) > 1.0:
                continue
            # ... and the ring is clear of anything that reaches its lower half
            if float(walls.clearance(xy[None], h_min - 12.0, reach_m=12.0)[0]) < 9.5:
                continue
            pick = sg * mag
            break
        sign = -sign if pick == 0.0 else -math.copysign(1.0, pick)
        xy = centre + right * pick
        g0 = float(bake.game_ground(xy[None])[0])
        window = (p["s"] >= s - rule["ceiling_window_m"][0]) & (p["s"] <= s + rule["ceiling_window_m"][1])
        caps = {"110 m above the street": g0 + h_max, "radar floor at the gate": float(bake.game_floor(xy[None])[0]) - 8.0,
                "pilot ceiling": float(line_floor[window].min()) - rule["ceiling_margin_m"], "the gate before": z_prev + rule["max_step_up_m"]}
        why = min(caps, key=caps.get)
        z = caps[why]
        drop = float((plan.get("gate_step_down_m") or {}).get(str(len(out) + 1), 0.0))
        if drop:
            z, why = z - drop, "%s, less %.1f m (gate_step_down_m)" % (why, drop)
        h = round(z - g0, 1)
        if h < h_min:
            problems.append("gate at %.1f m would be %.1f m above the street (under %.0f m)" % (s, h, h_min))
        if abs(float(bake.ground(xy[None])[0]) - g0) > 0.5:
            problems.append("gate at %.1f m: the bake's ground and the game's differ by %.1f m" % (s, float(bake.ground(xy[None])[0]) - g0))
        z_prev = z
        notes.append({"s_m": round(float(s), 1), "street_m": round(g0, 2), "altitude_m": round(g0 + h, 2), "set_by": why})
        out.append({"s_m": round(float(s), 1), "offset_m": round(pick, 1), "height_agl_m": round(h, 1), "feature": "street"})
    return out, notes, problems


# ------------------------------------------------------------------------------------------------ the route pilot's height
# What the game's route pilot does with its height (Source/GroundTruth/Flight/GTRoutePilot.cpp, the Guard/Off branch LANTERN flies) and how LANTERN answers
# (Flight/GTAircraft.cpp, GTFlightModel.cpp, GTPilot.cpp), in one dimension along the route line. Checked against the pilot flying in the flight core over
# the Zion route: within 2 m at the approach gates; it does not know the pilot's sideways position, so it is a design aid, not the proof (the C++ harness is).
PILOT = {
    "hold_agl_m": 20.0,            # the autopilot's preferred height above the highest ground over the next height_look_s of track
    "speed_mps": 14.5,             # what LANTERN settles at with the stick forward (MaxSpeedMps 14)
    "speed_up_mps2": 8.0,
    "gate_lead_s": 4.0,            # FGTRoutePilotConfig::GateLeadSeconds: from here on the pilot wants the gate centre's altitude
    "height_look_s": 2.0,          # FGTRoutePilotConfig::HeightLookaheadSeconds
    "stick_per_m": 0.6,            # climb stick per metre of height error (full stick at 1.7 m)
    "climb_mps": 4.0,              # LANTERN MaxClimbMps, both ways
    "climb_accel_mps2": 4.5,       # LANTERN MaxClimbAccel
    "descent_accel_mps2": 3.0,     # LANTERN MaxDescentAccel
    "velocity_response_per_s": 2.0,
    "start_agl_m": 9.0,            # the mission's start height (Config/missions.json start.agl_m)
}


def route_pilot_heights(s_line, ground_line, gates, rule=None):
    """Altitude at which the emulated route pilot crosses each gate's station. gates: [(station m, gate centre altitude m)] in route order."""
    r = dict(PILOT, **(rule or {}))
    v_max, dt = float(r["speed_mps"]), 1.0 / 30.0
    look = int(round(v_max * float(r["height_look_s"])))
    fine = np.arange(0.0, float(s_line[-1]) + look + 2.0, 1.0)
    g_fine = np.interp(fine, s_line, ground_line)
    high = np.array([g_fine[i:i + look + 1].max() for i in range(len(fine))])
    s, v, vz, k = 0.0, 0.0, 0.0, 0
    z = float(g_fine[0]) + float(r["start_agl_m"])
    out = []
    while k < len(gates) and s < float(s_line[-1]):
        v = min(v_max, v + float(r["speed_up_mps2"]) * dt)
        i = min(int(s), len(fine) - 1)
        want = gates[k][1] if gates[k][0] - s <= max(v, 4.0) * float(r["gate_lead_s"]) else float(high[i]) + float(r["hold_agl_m"])
        rate = min(1.0, max(-1.0, (want - z) * float(r["stick_per_m"]))) * float(r["climb_mps"])
        rate = max(rate, -(0.6 + 0.5 * max(0.0, z - float(g_fine[i]))))            # the multirotor's landing flare
        vz += min(float(r["climb_accel_mps2"]), max(-float(r["descent_accel_mps2"]), (rate - vz) * float(r["velocity_response_per_s"]))) * dt
        z += vz * dt
        s += v * dt
        while k < len(gates) and gates[k][0] <= s:
            out.append(z)
            k += 1
    out.extend([z] * (len(gates) - len(out)))
    return out


# ------------------------------------------------------------------------------------------------ Zion
ZION_PLAN = {
    # the arcade box: centre in the BOOTH frame (east, north metres about the booth box centre) and size. It holds the booth box, reaches the south end
    # of the mesa and stops 15 m short of the east edge of the terrain raster (zion_narrows_cwt_4000m_5m ends 520 m east of the booth centre).
    "box_centre_booth_enu_m": (-795.0, -780.0),
    "box_size_m": 2600.0,
    "box_cell_m": 2.5,
    # spine waypoints in the booth frame [east, north, slalom amplitude from here on (m)], picked against the raster (hillshade, spot heights, the trial
    # floor): the last one is the booth route's first point; the booth's own second waypoint closes the spline so the join has no kink.
    "waypoints_booth_enu_m": [
        [-410.0, -1705.0, 0.0],      # start: west wing of the south mesa, facing east over open ground
        [-300.0, -1705.0, 14.0],
        [-200.0, -1700.0, 10.0],     # the rise onto the south plateau where it is gentlest (41 m in 250 m along this line; 0.4 further south)
        [-125.0, -1720.0, 10.0],
        [-95.0, -1790.0, 12.0],      # south along the west side of the plateau
        [-60.0, -1855.0, 12.0],
        [20.0, -1895.0, 12.0],       # south end of the plateau (cliffs 100 to 150 m east, west and south)
        [100.0, -1830.0, 14.0],
        [95.0, -1710.0, 16.0],       # back north along the east side, 190 m from the way south
        [50.0, -1595.0, 16.0],
        [-45.0, -1485.0, 12.0],      # onto the neck: the gully rim is 50 to 90 m east of the line
        [-105.0, -1385.0, 12.0],
        [-125.0, -1260.0, 10.0],
        [-118.0, -1165.0, 8.0],      # top of the neck (2046 m)
        [-70.0, -1085.0, 8.0],       # round the gully head on the high side: 20 m down in 150 m (the direct line east drops 32 m in 100 m)
        [10.0, -1055.0, 8.0],
        [90.0, -1082.0, 8.0],
        [160.0, -1105.0, 8.0],       # the bench under the plateau top: the top (north) is in view of the radar, the gully head is south
        [290.0, -1112.0, 8.0],
        [395.0, -1085.0, 6.0],
        [450.0, -990.0, 6.0],        # east rim strip: the raster ends 65 m east, the floor drops west of 425 m
        [455.0, -850.0, 6.0],
        [458.0, -700.0, 4.0],
        [462.0, -600.0, 0.0],        # down the north slope where it is gentlest (68 m in 235 m; the pilot can lose 4 m/s)
        [460.0, -520.0, 0.0],
        [447.0, -465.0, 0.0],
    ],
    # the slalom: its wavelength is set so that prefix_gates turning points fit, the first gate_first_spine_s_m after the start and the last
    # gate_last_before_join_m short of the booth start (the booth's first gate is 70 m after it)
    "slalom_ramp_m": 60.0,
    "gate_first_spine_s_m": 70.0,
    "gate_last_before_join_m": 50.0,
    "prefix_gates": 21,
    "gate_heights_agl_m": [10.0, 20.0, 9.0, 21.0],
    "gate_offsets_m": [10.0, 10.0, 8.0, 12.0],
    # an approach gate keeps its height from the list unless the emulated route pilot (PILOT, route_pilot_heights) would cross its station more than this
    # above or below the centre; then the centre moves until the pilot is this far off (after a step down in the ground the pilot, which sinks 4 m/s at
    # most, is still high: the low gate there would be out of its reach)
    "gate_pilot_tolerance_m": 1.5,
    # the booth's first gate, 70 m into the booth route, is 10 m right of the line in the booth; here it is 6 m right. The arcade box reaches the higher
    # ground east of the rim, so the corridor wall beside this gate is 3 to 5 m taller than in the booth bake and blocks at the gate's height: the route
    # pilot went by 4.3 m from it with the gate at 10 m
    "booth_first_gate_offset_m": 6.0,
}


def zion_spine(booth):
    """Dense prefix polyline in the booth frame (the spline, with the slalom overlay) and the spine stations of the slalom's turning points."""
    plan = ZION_PLAN
    frame = booth_frame(ZION)
    booth_xy = enu_in(frame, booth["route"]["polyline_lonlat"])
    way = np.asarray(plan["waypoints_booth_enu_m"], float)
    b0 = booth_xy[0]
    k = int(np.argmin(np.abs(arc_s(booth_xy) - 80.0)))
    ctrl = np.vstack([way[:, :2], b0[None], booth_xy[k][None]])
    spline = catmull_rom(ctrl, ds=1.0)
    s_all = arc_s(spline)
    end = int(np.argmin(np.hypot(*(spline - b0).T)))
    spine, s = spline[:end + 1], s_all[:end + 1]
    # slalom amplitude along the spine: the waypoint's value from each waypoint on, ramped, zero at both ends
    way_s = np.array([s[int(np.argmin(np.hypot(*(spine - w[:2]).T)))] for w in way])
    amp = np.interp(s, np.concatenate([way_s, [s[-1]]]), np.concatenate([way[:, 2], [0.0]]))
    amp = np.minimum(amp, np.clip(s / plan["slalom_ramp_m"], 0.0, 1.0) * amp.max())
    n_g = int(plan["prefix_gates"])
    lam = 2.0 * (float(s[-1]) - float(plan["gate_last_before_join_m"]) - float(plan["gate_first_spine_s_m"])) / (n_g - 1)
    s0 = float(plan["gate_first_spine_s_m"]) - lam / 4.0          # the first gate sits on the first turning point (to the right)
    off = amp * np.sin(2.0 * math.pi * (s - s0) / lam)
    line = spine + right_normals(spine) * off[:, None]
    spine_gate_s = s0 + lam / 4.0 + 0.5 * lam * np.arange(n_g)
    # how far the spine itself turns about each gate (degrees over 80 m, positive = to the right): a gate on the outside of that turn is the far one
    def heading(at):
        a, b = np.interp([at - 5.0, at + 5.0], s, spine[:, 0]), np.interp([at - 5.0, at + 5.0], s, spine[:, 1])
        return math.atan2(a[1] - a[0], b[1] - b[0])
    turn = np.array([math.degrees((heading(min(g + 40.0, float(s[-1]) - 5.0)) - heading(max(g - 40.0, 5.0)) + math.pi) % (2.0 * math.pi) - math.pi) for g in spine_gate_s])
    return frame, booth_xy, line, s, spine_gate_s, off, lam, turn


def zion_route(booth):
    frame, booth_xy, line, s, spine_gate_s, off, lam, turn = zion_spine(booth)
    ll, n_pre = join_prefix(np.vstack([line, booth_xy[:1]]), frame, booth["route"]["polyline_lonlat"], 0)
    line_s = arc_s(line)
    gate_route_s = np.interp(spine_gate_s, s, line_s)
    gate_side = np.sign(np.interp(spine_gate_s, s, off))
    info = {"frame": frame, "prefix_points": n_pre, "booth_points": len(booth_xy), "prefix_length": float(line_s[-1]) + float(np.linalg.norm(line[-1] - booth_xy[0])),
            "gate_route_s": gate_route_s, "gate_side": gate_side, "gate_spine_turn_deg": turn, "spine_length": float(s[-1]), "slalom_wavelength_m": float(lam)}
    return ll, info


def zion_gates(bake, p, info, booth):
    """Approach gates on the slalom's turning points (outside of the turn, alternating low and high), then the booth's seven gates."""
    plan = ZION_PLAN
    rt = gates_mod.RouteLine(p["s"], p["points"], p["ground"])
    length = float(p["s"][-1])
    booth_len = float(arc_s(bake.enu_of_lonlat(booth["route"]["polyline_lonlat"]))[-1])
    shift = length - booth_len
    ground_line = np.array([bake.game_ground(q) for q in p["points"]])
    tol = float(plan["gate_pilot_tolerance_m"])
    out, flown, notes = [], [], []
    last_prefix = shift - 35.0
    for i, (s, side) in enumerate(zip(info["gate_route_s"], info["gate_side"])):
        if s > last_prefix:
            break
        s = round(float(s) / 2.5) * 2.5
        h = float(plan["gate_heights_agl_m"][i % len(plan["gate_heights_agl_m"])])
        mag = float(plan["gate_offsets_m"][i % len(plan["gate_offsets_m"])])
        side = float(side) if side != 0 else (1.0 if i % 2 == 0 else -1.0)
        centre, right = rt.at(s), rt.right(s)
        g_c = float(bake.ground(centre[None])[0])
        # a gate on the uphill side of a slope would sit in the hillside: bring it in until the ground under it is within 3 m of the line's
        while mag > 0.0 and float(bake.ground((centre + right * side * mag)[None])[0]) - g_c > 3.0:
            mag -= 2.0
        mag = max(mag, 0.0)
        xy = centre + right * side * mag
        g0 = float(bake.game_ground(xy))
        # where the route pilot would be at this station if it went for the listed height
        off = route_pilot_heights(p["s"], ground_line, flown + [(s, g0 + h)])[-1] - (g0 + h)
        listed = h
        if abs(off) > tol:
            h = math.floor((h + off - math.copysign(tol, off)) * 2.0 + 0.5) / 2.0
        h = max(h, 8.0)
        while float(bake.floor(xy[None])[0]) - g0 - h < 8.0 and h > 8.0:
            h -= 1.0
        flown.append((s, g0 + h))
        if h != listed:
            notes.append({"gate": i + 1, "s_m": float(s), "listed_height_agl_m": listed, "height_agl_m": round(h, 1), "pilot_off_at_listed_height_m": round(off, 1)})
        out.append({"s_m": float(s), "offset_m": round(side * mag, 1), "height_agl_m": round(h, 1), "feature": "slalom"})
    for k, g in enumerate(booth_gates(ZION)):
        off_m = math.copysign(min(abs(g["offset_m"]), float(plan["booth_first_gate_offset_m"])), g["offset_m"]) if k == 0 else g["offset_m"]
        out.append({"s_m": round(g["s_m"] + shift, 1), "offset_m": off_m, "height_agl_m": g["height_agl_m"], "feature": "booth gate"})
    # the emulated pilot over the whole list, for the record
    cross = []
    for g in out:
        xy = rt.at(g["s_m"]) + rt.right(g["s_m"]) * g["offset_m"]
        cross.append((g["s_m"], float(bake.game_ground(xy)) + g["height_agl_m"]))
    arrive = route_pilot_heights(p["s"], ground_line, cross)
    emulated = [round(a - c[1], 1) for a, c in zip(arrive, cross)]
    return out, length, {"moved": notes, "pilot_off_m": emulated}


# ------------------------------------------------------------------------------------------------ configs
def commands(mid):
    return ["python -B arcade_lantern_routes.py design --mission %s" % mid,
            "python -B generate.py build --mission missions_arcade/%s.json --out ../../Content/GroundTruthData/RadarFloor/arcade/%s   (= arcade_lantern_routes.py bake --mission %s)" % (mid, mid, mid),
            "python -B arcade_lantern_routes.py check --mission %s" % mid]


def base_config(booth, ll):
    """The booth config with the arcade route; everything the design does not change is the booth's."""
    cfg = {k: v for k, v in booth.items() if k not in ("_design", "gates", "route", "par_time_s", "description", "start", "lock_proposal")}
    cfg["route"] = dict(booth["route"], polyline_lonlat=ll)
    cfg["start"] = {"lon": ll[0][0], "lat": ll[0][1]}
    return cfg


def finish_config(cfg, booth, bake, p, gate_list, spacing_rule):
    spec = {"count": len(gate_list), "radius_m": float(booth["gates"]["radius_m"]), "hide_margin_min_m": float(booth["gates"]["hide_margin_min_m"]),
            "cruise_speed_mps": float(booth["gates"]["cruise_speed_mps"]), "start_agl_m": float(booth["gates"]["start_agl_m"]),
            "end_agl_m": float(booth["gates"]["end_agl_m"]), "list": gate_list,
            "rules": {"count_range": list(GATE_COUNT_RANGE), "spacing_m": list(spacing_rule)}}
    cfg["gates"] = spec
    cfg["par_time_s"] = round(float(p["s"][-1]) / float(cfg["route"]["cruise_speed_mps"]), 1)
    doc, problems = bake.gates_document(cfg, p)
    return doc, problems


def route_numbers(bake, cfg, p, final_m):
    pts, s = p["points"], p["s"]
    goal_xy = enu_in(bake.frame, [[cfg["goal"]["lon"], cfg["goal"]["lat"]]])[0]
    return {"length_m": round(float(s[-1]), 1), "points": int(len(pts)), "end_to_goal_m": round(float(np.linalg.norm(pts[-1] - goal_xy)), 2),
            "closest_to_goal_before_final_leg_m": round(goal_keep_out(pts, s, goal_xy, final_m), 1),
            "closest_other_pass_m": round(pass_separation(pts, s), 1), "tightest_bend_m": round(turn_radius(pts), 1)}


def write_config(cfg):
    ARCADE_CFG.mkdir(parents=True, exist_ok=True)
    path = ARCADE_CFG / (cfg["mission_id"] + ".json")
    order = ["mission_id", "aircraft_id", "illustrative", "description", "terrain", "box", "origin_height_m", "radar", "curvature", "mesh", "route", "start", "goal",
             "relay", "corridor", "par_time_s", "lock_proposal", "gates", "_design", "arcade"]
    body = {k: cfg[k] for k in order if k in cfg}
    body.update({k: v for k, v in cfg.items() if k not in body and k != "_base_dir"})
    with open(path, "w", newline="\n", encoding="utf-8") as handle:
        handle.write(json.dumps(body, indent=1) + "\n")
    return path


def design_nyc(quiet=False):
    booth = booth_config(NYC)
    ll, info = nyc_route(booth)
    cfg = base_config(booth, ll)
    cfg["_base_dir"] = str(ARCADE_CFG)
    cfg["description"] = ("ARCADE long route. LANTERN at about 120 m (35 storeys) through Midtown Manhattan: from Madison Avenue, a block west of Grand Central "
                          "Terminal, west along 42nd Street past the New York Public Library and Bryant Park, up 6th Avenue, west along 46th Street across Times Square, "
                          "up 8th Avenue, east along 52nd Street, then the booth route: 6th Avenue, 50th Street, 7th Avenue and 49th Street to 30 Rockefeller Plaza "
                          "(the scan target); radar in Central Park (Cesium World Terrain + OpenStreetMap building heights, 5 m). TR-01 GLASS CANYON. ILLUSTRATIVE.")
    cfg["start"]["note"] = "East 42nd Street at Madison Avenue, a block west of Grand Central Terminal, 120 m up, looking west along 42nd Street"
    bake = Bake(cfg)
    p = bake.profile(cfg)
    walls = NycWalls(bake)
    corners = corner_stations(p)
    length = float(p["s"][-1])
    booth_last_gap = float(arc_s(bake.enu_of_lonlat(booth["route"]["polyline_lonlat"]))[-1]) - booth_gates(NYC)[-1]["s_m"]
    gate_list, pilot_notes, gate_problems = nyc_gates(bake, p, corners, round(length - booth_last_gap, 1))
    spacing_rule = (60.0, 130.0)
    doc, problems = finish_config(cfg, booth, bake, p, gate_list, spacing_rule)
    problems = list(problems) + gate_problems
    nums = route_numbers(bake, cfg, p, final_m=FINAL_APPROACH_M)
    street = walls.street(p["points"])
    clear120 = walls.clearance(p["points"], 120.0)
    clear95 = walls.clearance(p["points"], 95.0)
    floor_agl = p["floor"] - p["ground"]
    cfg["_design"] = {
        "mode": "arcade_lantern_manhattan_street_tour",
        "what": "5 new legs on real streets upstream of the booth route, joined to it at 6th Avenue and 52nd Street; the last %d points are the booth polyline's own" % info["booth_points"],
        "why": ["the booth route (1.0 km) is over in under two minutes; the arcade wants 4 to 5.5 minutes at LANTERN's 10 to 14 m/s",
                "42nd, 46th and 52nd Streets and 6th and 8th Avenues are all behind tall blocks from the Central Park radar (floor over the line %d m above the street or more), "
                "so every gate is hidden by the 4 m the build demands and a pilot who knows the ceiling never has to duck" % int(floor_agl.min()),
                "the booth's first 3 blocks (6th Avenue from 55th to 52nd Street) are left out: 55th and 57th Streets and every avenue north of 54th Street are in view of the radar",
                "no pass comes within %.0f m of another, and none within %.0f m of the goal before the final approach" % (nums["closest_other_pass_m"], nums["closest_to_goal_before_final_leg_m"])],
        "route_length_m": nums["length_m"], "prefix_points": info["prefix_points"], "booth_points": info["booth_points"],
        "booth_route_kept_m": round(info["booth_length"] - info["booth_s_at_join"], 1), "booth_route_kept_from_station_m": round(info["booth_s_at_join"], 1),
        "legs": NYC_PLAN["legs"],
        "street_lines": {k: {"point_enu_m": [round(float(v["point"][0]), 2), round(float(v["point"][1]), 2)], "dir": [round(float(v["dir"][0]), 5), round(float(v["dir"][1]), 5)],
                             "osm_nodes": v["nodes"], "max_node_offset_m": v["max_node_offset_m"]} for k, v in info["lines"].items()},
        "corners_enu_m": [[round(float(c[0]), 1), round(float(c[1]), 1)] for c in info["corners"]],
        "corner_stations_m": [[round(c, 1), "right" if turn > 0 else "left"] for c, turn in corners],
        "params": {k: v for k, v in NYC_PLAN.items() if k not in ("lines", "legs")},
        "gates_note": "the booth's own gates are not reused on the final leg: they are 130 m apart, and the route pilot with its default 20 m height hold arrives "
                      "6 to 10 m under a gate that far from the last one (8 m radius). The last gate is where the booth's last gate is.",
        "gate_altitudes": pilot_notes,
        "checks": dict(nums, min_clearance_to_buildings_at_120m_m=round(float(clear120.min()), 1), min_clearance_to_buildings_at_95m_m=round(float(clear95.min()), 1),
                       min_floor_above_street_m=round(float(floor_agl.min()), 1), max_surface_under_line_above_street_m=round(float((p["ground"] - street).max()), 1),
                       gate_line=doc["line"], gate_min_hidden_margin_m=min(g["hidden_margin_m"] for g in doc["gates"]),
                       gate_spacing_m=[round(min(b["s_m"] - a["s_m"] for a, b in zip(doc["gates"][:-1], doc["gates"][1:])), 1),
                                       round(max(b["s_m"] - a["s_m"] for a, b in zip(doc["gates"][:-1], doc["gates"][1:])), 1)]),
        "commands": commands(NYC),
    }
    cfg["arcade"] = {"note": "Terrain Run Arcade long mission (ARCADE.md feature 8). Same mission_id, box, frame, radar, goal and relay as the booth mission; the booth files are "
                             "untouched. Written by Tools/radar_floor/arcade_lantern_routes.py.",
                     "legs": NYC_PLAN["legs"],
                     "seconds_at_10_mps": round(nums["length_m"] / 10.0, 1), "seconds_at_14_mps": round(nums["length_m"] / 14.0, 1),
                     "autopilot_note": "the route pilot's default 20 m height hold sinks between gates here (the street is 110 m below) and climbs back for each gate; "
                                       "the gate spacing and heights are chosen so that it still passes them (_design.params.pilot_rule). A height hold of 105 m "
                                       "(-GTAutopilotHug=105, what the booth's own Manhattan flight test uses) flies the line level."}
    if not quiet:
        report("NEW YORK CITY", cfg, doc, problems, nums, extra="clearance to buildings at 120 m: %.1f m, at 95 m: %.1f m; floor above the street min %.0f m; corners at %s"
               % (clear120.min(), clear95.min(), floor_agl.min(), ["%.0f%s" % (c, "R" if turn > 0 else "L") for c, turn in corners]))
        print("  gate altitudes: " + " ".join("%.0f:%.1f" % (n_["s_m"], n_["altitude_m"]) for n_ in pilot_notes))
    return cfg, problems


def design_zion(quiet=False):
    booth = booth_config(ZION)
    ll, info = zion_route(booth)
    cfg = base_config(booth, ll)
    cfg["_base_dir"] = str(ARCADE_CFG)
    frame_b = info["frame"]
    clat, clon, _ = frame_b.enu_to_llh(*ZION_PLAN["box_centre_booth_enu_m"], 0.0)
    cfg["box"] = {"size_m": float(ZION_PLAN["box_size_m"]), "cell_m": float(ZION_PLAN["box_cell_m"]), "center_lat": round(float(clat), 6), "center_lon": round(float(clon), 6)}
    cfg["mesh"] = dict(booth["mesh"], cell_m=10.0)
    cfg["description"] = ("ARCADE long route. LANTERN over the mesa country above a Zion slot canyon near the Narrows (Cesium World Terrain 5 m, level 15): from the west wing "
                          "of the south mesa across the open plateau, round its south end, north over the neck, east along the bench under the plateau top and north along "
                          "the east rim, then the booth route: the weaving run along the rim to the castle site. A generic fictional radar on a bench in the canyon below. "
                          "ILLUSTRATIVE.")
    cfg["start"]["note"] = "west wing of the south mesa, facing east over open ground (arcade long route)"
    if booth.get("lock_proposal"):
        cfg["lock_proposal"] = booth["lock_proposal"]
    bake = Bake(cfg)
    p = bake.profile(cfg)
    gate_list, length, pilot = zion_gates(bake, p, info, booth)
    spacing_rule = (45.0, 140.0)
    doc, problems = finish_config(cfg, booth, bake, p, gate_list, spacing_rule)
    booth_len = float(arc_s(bake.enu_of_lonlat(booth["route"]["polyline_lonlat"]))[-1])
    nums = route_numbers(bake, cfg, p, final_m=FINAL_APPROACH_M)
    floor_agl = p["floor"] - p["ground"]
    grade = np.gradient(p["ground"], p["s"])
    w = int(round(30.0 / STEP_M))
    grade30 = (p["ground"][w:] - p["ground"][:-w]) / (p["s"][w:] - p["s"][:-w])
    east_edge = float(enu_in(bake.frame, [[bake.dem.east, cfg["box"]["center_lat"]]])[0][0])
    cfg["_design"] = {
        "mode": "arcade_lantern_zion_mesa_tour",
        "what": "a %.0f m approach over the mesa tops south of the booth route, ending on the booth route's first point; the last %d points are the booth polyline's own (the whole "
                "booth route)" % (length - booth_len, info["booth_points"]),
        "why": ["the booth route (634 m) is over in a minute; the arcade wants 4 to 5.5 minutes at LANTERN's 10 to 14 m/s",
                "the only ground a multirotor can cross without a cliff is the mesa top: the south plateau, the neck beside the gully head, the bench under the plateau top and the "
                "east rim strip, in that order; the terrain raster ends 520 m east of the booth centre, so the route cannot go further east",
                "the plateau top north of the bench is in view of the canyon radar (floor on the ground), so the line stays on the bench and the rim strip where the floor is "
                "%.0f m above the ground or more: every gate is hidden and a pilot who knows the ceiling is never squeezed" % float(floor_agl.min()),
                "no pass comes within %.0f m of another, and none within %.0f m of the goal before the final approach" % (nums["closest_other_pass_m"], nums["closest_to_goal_before_final_leg_m"])],
        "route_length_m": nums["length_m"], "approach_length_m": round(length - booth_len, 1), "prefix_points": info["prefix_points"], "booth_points": info["booth_points"],
        "params": ZION_PLAN,
        "slalom_wavelength_m": round(info["slalom_wavelength_m"], 1),
        "gates_note": "21 approach gates on the slalom's turning points, then the booth's 7 gates where the booth bake has them (its gates sidecar: the last one is "
                      "84 m before the end on the line, outside the 60 m goal circle; the booth config's list still has it at 49 m). The booth's first gate is "
                      "%.0f m right of the line instead of 10 (params.booth_first_gate_offset_m)." % ZION_PLAN["booth_first_gate_offset_m"],
        "pilot": {"rule": PILOT, "gates_moved_for_the_pilot": pilot["moved"], "emulated_pilot_off_centre_height_m": pilot["pilot_off_m"],
                  "note": "the route pilot's height emulated along the line (route_pilot_heights); the booth gates keep their heights whatever it says"},
        "frame_note": "the box is %.0f m about the point %.0f m east, %.0f m north of the booth box centre (the booth box is 900 m), so the frame moves; the booth box lies "
                      "inside it and its east edge is %.0f m short of the raster's east edge" % (ZION_PLAN["box_size_m"], ZION_PLAN["box_centre_booth_enu_m"][0],
                                                                                              ZION_PLAN["box_centre_booth_enu_m"][1], east_edge - bake.half),
        "mesh_note": "mesh cell 10 m (the booth's 5 m over a 2.6 km box would be 271,000 vertices); rasters stay 2.5 m like the booth",
        "checks": dict(nums, ground_m=[round(float(p["ground"].min()), 1), round(float(p["ground"].max()), 1)],
                       max_ground_grade_over_30m={"up": round(float(grade30.max()), 3), "down": round(float(grade30.min()), 3)},
                       share_of_route_with_grade_over_0p15=round(float(np.mean(np.abs(grade) > 0.15)), 3),
                       min_floor_above_ground_m=round(float(floor_agl.min()), 1), gate_line=doc["line"],
                       gate_min_hidden_margin_m=min(g["hidden_margin_m"] for g in doc["gates"]),
                       gate_spacing_m=[round(min(b["s_m"] - a["s_m"] for a, b in zip(doc["gates"][:-1], doc["gates"][1:])), 1),
                                       round(max(b["s_m"] - a["s_m"] for a, b in zip(doc["gates"][:-1], doc["gates"][1:])), 1)]),
        "commands": commands(ZION),
    }
    cfg["arcade"] = {"note": "Terrain Run Arcade long mission (ARCADE.md feature 8). Same mission_id, radar, goal and relay as the booth mission, bigger box (the frame moves); "
                             "the booth files are untouched. Written by Tools/radar_floor/arcade_lantern_routes.py.",
                     "legs": [{"name": "south mesa", "to": "south end of the plateau"}, {"name": "neck", "to": "the bench under the plateau top"},
                              {"name": "east rim", "to": "the booth start"}, {"name": "booth route", "to": "the castle site"}],
                     "seconds_at_10_mps": round(nums["length_m"] / 10.0, 1), "seconds_at_14_mps": round(nums["length_m"] / 14.0, 1)}
    if not quiet:
        report("ZION", cfg, doc, problems, nums, extra="ground %.0f to %.0f m, grade over 30 m up %.2f down %.2f, floor above ground min %.0f m, box east edge %.0f m short of the raster"
               % (p["ground"].min(), p["ground"].max(), grade30.max(), grade30.min(), floor_agl.min(), east_edge - bake.half))
        print("  emulated pilot off the gate centre height: " + " ".join("%d:%+.1f" % (i + 1, v) for i, v in enumerate(pilot["pilot_off_m"])))
        print("  gates moved for the pilot: " + ("; ".join("%d: %.0f -> %.1f m (%+.1f)" % (n_["gate"], n_["listed_height_agl_m"], n_["height_agl_m"], n_["pilot_off_at_listed_height_m"])
                                                          for n_ in pilot["moved"]) or "none"))
    return cfg, problems


def report(title, cfg, doc, problems, nums, extra=""):
    print("%s  %s" % (title, cfg["mission_id"]))
    print("  route %.1f m, %d points, par %.1f s; end to goal %.2f m; closest to the goal before the final leg %.1f m; closest other pass %.1f m; tightest bend %.1f m"
          % (nums["length_m"], nums["points"], cfg["par_time_s"], nums["end_to_goal_m"], nums["closest_to_goal_before_final_leg_m"], nums["closest_other_pass_m"], nums["tightest_bend_m"]))
    if extra:
        print("  " + extra)
    ln = doc["line"]
    print("  gates %d, line bank %.1f deg, turn %.1f deg/s, climb %.2f m/s, min AGL %.1f m, exposed samples %d" % (doc["count"], ln["bank_max_deg"], ln["turn_rate_max_dps"],
                                                                                                          ln["climb_rate_max_mps"], ln["agl_min_m"], ln["exposed_samples"]))
    prev = 0.0
    for g in doc["gates"]:
        print("   %2d  s %7.1f (+%5.1f)  off %+5.1f  h %5.1f  ground %8.2f  floor+%6.1f  hidden %6.1f  bank>next %4.1f  %s"
              % (g["id"], g["s_m"], g["s_m"] - prev, g["offset_m"], g["height_agl_m"], g["ground_m"], g["floor_agl_m"], g["hidden_margin_m"], g["bank_to_next_deg"], g["feature"]))
        prev = g["s_m"]
    print("  last gap %.1f m" % (nums["length_m"] - prev))
    print("  PROBLEMS: %s" % problems if problems else "  the build's gate validator accepts the list")


DESIGN = {NYC: design_nyc, ZION: design_zion}


# ------------------------------------------------------------------------------------------------ commands
def cmd_design(args):
    bad = 0
    for mid in args.missions:
        cfg, problems = DESIGN[mid]()
        path = write_config(cfg)
        print("  wrote %s" % path)
        bad += 1 if problems else 0
    return 1 if bad else 0


def cmd_bake(args):
    for mid in args.missions:
        cfg = mission.load_config(ARCADE_CFG / (mid + ".json"))
        out = ARCADE / mid
        t0 = time.time()
        header = mission.build(cfg, out, quiet=False)
        print("wrote %s in %.1fs" % (out, time.time() - t0))
        problems = mission.verify(out, mid)
        if problems:
            print("VERIFY FAILED:", problems)
            return 1
        print("verify ok, content_hash", header["content_hash"])
    return 0


def check(mid):
    """Numbers and problems from the config and the baked files (what tests/test_arcade_lantern.py pins)."""
    problems = []
    cfg = load_json(ARCADE_CFG / (mid + ".json"))
    booth = booth_config(mid)
    out = ARCADE / mid
    header = load_json(out / (mid + "_floor.json"))
    problems += mission.verify(out, mid)
    frame = geo.EnuFrame(header["mesh_origin"]["lat"], header["mesh_origin"]["lon"], header["mesh_origin"]["height_m"])
    ground = fobhgt.read(out / header["files"]["ground"])
    floor = fobhgt.read(out / header["files"]["floor"])
    gates = load_json(out / header["files"]["gates"])
    corridor = load_json(out / header["files"]["corridor"])
    ll = np.asarray(cfg["route"]["polyline_lonlat"], float)
    booth_ll = np.asarray(booth["route"]["polyline_lonlat"], float)
    xy = enu_in(frame, ll)
    s = arc_s(xy)
    goal = enu_in(frame, [[booth["goal"]["lon"], booth["goal"]["lat"]]])[0]
    # the tail is the booth polyline, point for point
    n_tail = 0
    while n_tail < len(booth_ll) and n_tail < len(ll) and np.allclose(ll[-1 - n_tail], booth_ll[-1 - n_tail], rtol=0.0, atol=1e-9):
        n_tail += 1
    tail_m = float(s[-1] - s[len(ll) - n_tail]) if n_tail else 0.0
    st = np.stack([corridor["stations"]["east_m"], corridor["stations"]["north_m"]], axis=1)
    st_s = np.asarray(corridor["stations"]["s_m"], float)
    nums = {"length_m": header["route"]["length_m"], "gates": gates["count"], "end_to_goal_m": round(float(np.linalg.norm(xy[-1] - goal)), 2),
            "booth_tail_points": n_tail, "booth_tail_m": round(tail_m, 1), "closest_to_goal_before_final_leg_m": round(goal_keep_out(st, st_s, goal, FINAL_APPROACH_M), 1),
            "closest_other_pass_m": round(pass_separation(st, st_s), 1), "content_hash": header["content_hash"]}
    if not LENGTH_WINDOW_M[0] <= nums["length_m"] <= LENGTH_WINDOW_M[1]:
        problems.append("route length %.1f m is outside %.0f to %.0f m" % (nums["length_m"], *LENGTH_WINDOW_M))
    if nums["end_to_goal_m"] > 2.0:
        problems.append("the route ends %.2f m from the booth goal" % nums["end_to_goal_m"])
    if tail_m < 150.0:
        problems.append("only the last %.0f m are the booth route" % tail_m)
    if nums["closest_to_goal_before_final_leg_m"] < GOAL_KEEP_OUT_M:
        problems.append("the route passes %.1f m from the goal before the final leg" % nums["closest_to_goal_before_final_leg_m"])
    if nums["closest_other_pass_m"] <= PASS_SEPARATION_M:
        problems.append("two passes of the route are %.1f m apart" % nums["closest_other_pass_m"])
    if not GATE_COUNT_RANGE[0] <= gates["count"] <= GATE_COUNT_RANGE[1]:
        problems.append("%d gates" % gates["count"])
    if header["gates"]["gates"] != gates["gates"] or gates["count"] != len(cfg["gates"]["list"]):
        problems.append("the gates sidecar, the header and the config do not agree")
    if abs(st_s[-1] - nums["length_m"]) > float(corridor["station_m"]) or len(st) != len(header["route"]["polyline_lonlat"]):      # stations are numbered by the step
        problems.append("the corridor stations are not the baked route")
    if (cfg["goal"], cfg["relay"], cfg["radar"]) != (booth["goal"], booth["relay"], booth["radar"]):
        problems.append("goal, relay or radar differ from the booth config")
    ground_fn, floor_fn = gates_mod.terrain_callables_from_rasters(frame, ground, floor)
    half = gates_mod.corridor_half_fn(corridor)
    g_list = gates["gates"]
    radius = float(gates["radius_m"])
    first_gap = g_list[0]["s_m"]
    last_gap = nums["length_m"] - g_list[-1]["s_m"]
    booth_last_gap = load_json(REAL / mid / (mid + "_floor.json"))["route"]["length_m"] - booth["gates"]["list"][-1]["s_m"]
    nums.update(first_gate_s_m=first_gap, last_gap_m=round(last_gap, 1), booth_last_gap_m=round(booth_last_gap, 1), gate_radius_m=radius)
    if first_gap < 40.0:
        problems.append("the first gate is %.0f m after the start" % first_gap)
    if abs(last_gap - booth_last_gap) > 1.0:
        problems.append("the last gap is %.1f m, the booth's is %.1f m" % (last_gap, booth_last_gap))
    if radius != float(booth["gates"]["radius_m"]):
        problems.append("gate radius %.1f m is not the booth's" % radius)
    prev = -1.0
    worst_inside = 1e9
    for g in g_list:
        if g["s_m"] <= prev:
            problems.append("gate %d is not after gate %d along the route" % (g["id"], g["id"] - 1))
        prev = g["s_m"]
        pos = np.asarray(g["position_enu_m"], float)
        gr = float(ground_fn(pos[None, :2])[0])
        if pos[2] - gr < 5.0:
            problems.append("gate %d is %.1f m above the baked ground" % (g["id"], pos[2] - gr))
        if float(floor_fn(pos[None, :2])[0]) - pos[2] < 3.0:
            problems.append("gate %d is %.1f m under the baked floor" % (g["id"], float(floor_fn(pos[None, :2])[0]) - pos[2]))
        side = 1.0 if g["offset_m"] >= 0 else -1.0
        room = half(g["s_m"], side, g["height_agl_m"]) - abs(g["offset_m"])
        worst_inside = min(worst_inside, room)
        if room < 0.0:
            problems.append("gate %d centre is %.1f m outside the corridor" % (g["id"], -room))
    nums["gate_centre_inside_corridor_min_m"] = round(worst_inside, 1)
    # the flight line above the baked ground: the route profile's assumed height and the gate line
    nums["profile_min_wall_clearance_m"] = header["route"]["min_wall_clearance_m"]
    nums["gate_line_agl_min_m"] = gates["line"]["agl_min_m"]
    nums["gate_line_bank_max_deg"] = gates["line"]["bank_max_deg"]
    nums["gate_line_climb_max_mps"] = gates["line"]["climb_rate_max_mps"]
    return nums, problems


def cmd_check(args):
    bad = 0
    for mid in args.missions:
        nums, problems = check(mid)
        print(mid)
        for k, v in nums.items():
            print("  %-40s %s" % (k, v))
        print("  PROBLEMS: %s" % problems if problems else "  ok")
        bad += 1 if problems else 0
    return 1 if bad else 0


def cmd_all(args):
    return cmd_design(args) or cmd_bake(args) or cmd_check(args)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=["design", "bake", "check", "all"])
    ap.add_argument("--mission", choices=MISSIONS)
    args = ap.parse_args(argv)
    args.missions = [args.mission] if args.mission else list(MISSIONS)
    return {"design": cmd_design, "bake": cmd_bake, "check": cmd_check, "all": cmd_all}[args.cmd](args)


if __name__ == "__main__":
    sys.exit(main())
