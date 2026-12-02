"""Blender scene kit for the TERRAIN RUN cinematics (Blender 5.3, Cycles). Imported by cine_render.py inside Blender.

Real terrain: Cesium World Terrain (10 m core, 100 m surround) with Sentinel-2 colour, from cine_fetch.py. Picture only.
Real aircraft: the game's own models (ArtSource/Aircraft/glb) and materials (aircraft_materials.json; HALCYON keeps the hero paint).
Frame: one East-North-Up tangent frame per location (origin = location lat/lon at ellipsoid height 0), metres; Blender X = east,
Y = north, Z = up. Aircraft models: nose +X, left +Y, up +Z.
"""
import csv
import json
import math
import os
import sys

import bpy
import numpy as np
from mathutils import Matrix, Quaternion, Vector

HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.dirname(HERE)
GT = os.path.dirname(TOOLS)
REPO = os.path.dirname(os.path.dirname(GT))
sys.path.insert(0, os.path.join(TOOLS, "radar_floor"))
from rfloor import fobhgt, geo  # noqa: E402

DATA = os.path.join(REPO, "Saved", "GroundTruth", "Cinematic", "data")
ART = os.path.join(GT, "ArtSource", "Aircraft")
CONTENT = os.path.join(GT, "Content", "GroundTruthData")
MISSIONS = os.path.join(GT, "Config", "missions.json")
G = 9.81


def log(*a):
    print("CINE", *a, flush=True)


def smoothstep(a, b, x):
    t = np.clip((np.asarray(x, float) - a) / (b - a), 0.0, 1.0)
    return t * t * (3 - 2 * t)


# ------------------------------------------------------------------------------------------------------------ node helper
class NB:
    """Small node-tree builder: n(kind, inputs={}, **props), link((node, out), (node, in))."""

    def __init__(self, nt):
        self.nt = nt

    def n(self, kind, inputs=None, **props):
        nd = self.nt.nodes.new(kind)
        for k, v in props.items():
            setattr(nd, k, v)
        for k, v in (inputs or {}).items():
            nd.inputs[k].default_value = v
        return nd

    def link(self, a, b):
        an, ao = a if isinstance(a, tuple) else (a, 0)
        bn, bi = b
        self.nt.links.new(an.outputs[ao], bn.inputs[bi])

    def math(self, op, a, b=None, c=None, clamp=False):
        m = self.n("ShaderNodeMath", operation=op)
        m.use_clamp = bool(clamp)
        for i, v in enumerate((a, b, c)):
            if v is None:
                continue
            if isinstance(v, (int, float)):
                m.inputs[i].default_value = v
            else:
                self.link(v, (m, i))
        return m

    def maprange(self, src, a, b, c=0.0, d=1.0, clamp=True):
        r = self.n("ShaderNodeMapRange")
        r.clamp = clamp
        r.inputs[1].default_value, r.inputs[2].default_value, r.inputs[3].default_value, r.inputs[4].default_value = a, b, c, d
        self.link(src, (r, 0))
        return r

    def mix(self, fac, a, b, blend="MIX"):
        m = self.n("ShaderNodeMix", data_type="RGBA")
        m.blend_type = blend
        for idx, v in ((0, fac), (6, a), (7, b)):
            if isinstance(v, (int, float)):
                m.inputs[idx].default_value = v
            elif isinstance(v, (list, tuple)) and len(v) == 4 and all(isinstance(x, (int, float)) for x in v):
                m.inputs[idx].default_value = v
            else:
                self.link(v, (m, idx))
        return m


def new_material(name):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    m.node_tree.nodes.clear()
    return m, NB(m.node_tree)


# ------------------------------------------------------------------------------------------------------------ scene, render
def reset():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    return bpy.context.scene


def setup_render(sc, w, h, fps=30, samples=96, motion_blur=True, shutter=0.5, preview=False, exposure=0.0, look="AgX - Medium High Contrast",
                 bloom=0.35, bloom_thr=1.2, film_transparent=False):
    sc.render.engine = "CYCLES"
    cp = bpy.context.preferences.addons["cycles"].preferences
    cp.compute_device_type = "OPTIX"
    cp.get_devices()
    for d in cp.devices:
        d.use = d.type == "OPTIX"
    sc.cycles.device = "GPU"
    sc.cycles.samples = samples
    sc.cycles.use_adaptive_sampling = True
    sc.cycles.adaptive_threshold = 0.02 if not preview else 0.06
    sc.cycles.use_denoising = True
    for dn in ("OPTIX", "OPENIMAGEDENOISE"):
        try:
            sc.cycles.denoiser = dn
            break
        except Exception:
            pass
    try:
        sc.cycles.denoising_input_passes = "RGB_ALBEDO_NORMAL"
    except Exception:
        pass
    sc.cycles.max_bounces = 6
    sc.cycles.diffuse_bounces = 3
    sc.cycles.glossy_bounces = 3
    sc.cycles.transparent_max_bounces = 16
    sc.cycles.volume_bounces = 1
    sc.cycles.caustics_reflective = False
    sc.cycles.caustics_refractive = False
    sc.cycles.blur_glossy = 1.0
    sc.render.film_transparent = film_transparent
    sc.render.resolution_x, sc.render.resolution_y, sc.render.resolution_percentage = w, h, 100
    sc.render.fps = fps
    sc.render.use_motion_blur = motion_blur
    sc.render.motion_blur_shutter = shutter
    sc.render.use_persistent_data = True
    sc.view_settings.view_transform = "AgX"
    for lk in (look, "AgX - Medium High Contrast", "Medium High Contrast"):
        try:
            sc.view_settings.look = lk
            break
        except Exception:
            pass
    sc.view_settings.exposure = exposure
    sc.render.image_settings.file_format = "PNG"
    sc.render.image_settings.color_depth = "8"
    sc.render.image_settings.color_mode = "RGBA" if film_transparent else "RGB"
    sc.render.image_settings.compression = 30
    # light bloom only on the brightest highlights (sun glints, nav lights, exhaust)
    if bloom > 0:
        ng = bpy.data.node_groups.new("CineComp", "CompositorNodeTree")
        ng.interface.new_socket("Image", in_out="OUTPUT", socket_type="NodeSocketColor")
        rl = ng.nodes.new("CompositorNodeRLayers")
        gl = ng.nodes.new("CompositorNodeGlare")
        try:
            gl.inputs["Type"].default_value = "Fog Glow"
            gl.inputs["Threshold"].default_value = bloom_thr
            gl.inputs["Strength"].default_value = bloom
            gl.inputs["Smoothness"].default_value = 0.6
            gl.inputs["Size"].default_value = 0.6
        except Exception as exc:
            log("glare inputs:", exc)
        go = ng.nodes.new("NodeGroupOutput")
        ng.links.new(rl.outputs["Image"], gl.inputs["Image"])
        ng.links.new(gl.outputs["Image"], go.inputs[0])
        sc.compositing_node_group = ng


# Blender 5.3 sky: sun_rotation equals the compass azimuth (degrees clockwise from north); checked with test_sky_sun / test_sky_west.
SKY_ROT_SIGN = 1.0
SKY_ROT_OFFSET = 0.0
SKY = {}


def sun_vector(az_deg, el_deg):
    az, el = math.radians(az_deg), math.radians(el_deg)
    return Vector((math.sin(az) * math.cos(el), math.cos(az) * math.cos(el), math.sin(el)))


def sky_node(b, az, el, aerosol=1.4, air=1.0, ozone=1.0, altitude=0.0, disc=True):
    sky = b.n("ShaderNodeTexSky", sky_type="MULTIPLE_SCATTERING")
    sky.sun_elevation = math.radians(el)
    sky.sun_rotation = math.radians(SKY_ROT_SIGN * az + SKY_ROT_OFFSET)
    sky.air_density, sky.aerosol_density, sky.ozone_density = air, aerosol, ozone
    sky.sun_size = math.radians(0.545)
    sky.sun_intensity = 1.0
    sky.sun_disc = disc
    try:
        sky.altitude = altitude
    except Exception:
        pass
    return sky


def set_sky_params(az=140.0, el=20.0, strength=0.05, aerosol=1.4, air=1.0, ozone=1.0):
    SKY.clear()
    SKY.update(az=az, el=el, strength=strength, aerosol=aerosol, air=air, ozone=ozone)


def set_sky_altitude(sc, h):
    """Tell the sky model how high the camera is (its horizon dips below 0 elevation) and move the below-horizon fill to match."""
    h = max(0.0, float(h))
    dip = -math.sqrt(2.0 * h / 6371000.0)
    for nd in sc.world.node_tree.nodes:
        if nd.type == "TEX_SKY":
            try:
                nd.altitude = min(h, 59999.0)
            except Exception:
                pass
        if nd.name == "BelowHorizon":
            nd.inputs[1].default_value = dip + 0.002
            nd.inputs[2].default_value = dip - 0.002
    log("sky altitude", round(h), "horizon dip deg", round(math.degrees(dip), 2))


def setup_sky(sc, az=140.0, el=20.0, strength=0.05, aerosol=1.4, air=1.0, ozone=1.0, stars=False, altitude=0.0):
    set_sky_params(az, el, strength, aerosol, air, ozone)
    w = bpy.data.worlds.new("Sky")
    w.use_nodes = True
    sc.world = w
    nt = w.node_tree
    nt.nodes.clear()
    b = NB(nt)
    sky = sky_node(b, az, el, aerosol, air, ozone, altitude)
    # below the horizon the sky model is black: fill it with the horizon colour so nothing past the terrain reads as a black band
    tc = b.n("ShaderNodeTexCoord")
    sep = b.n("ShaderNodeSeparateXYZ")
    b.link((tc, "Generated"), (sep, 0))
    # the sky model has a dark band at exactly 0 elevation (and black below): look it up no lower than ~0.7 degrees, so the
    # strip between the true horizon and the dipped sea/terrain horizon is never dark
    hz_dir = b.n("ShaderNodeCombineXYZ")
    b.link((sep, 0), (hz_dir, 0))
    b.link((sep, 1), (hz_dir, 1))
    b.link(b.math("MAXIMUM", (sep, 2), 0.03), (hz_dir, 2))
    if len(sky.inputs):
        b.link((hz_dir, 0), (sky, 0))
    # below the horizon: the haze colour (in the sky's own units, since the background is scaled by strength)
    w_ = float(np.clip((14.0 - el) / 12.0, 0.0, 1.0))
    hc = (np.array([0.50, 0.62, 0.80]) * (1 - w_) + np.array([0.66, 0.62, 0.62]) * w_) * (0.95 - 0.25 * w_) / max(strength, 1e-4)
    below = b.maprange((sep, 2), 0.002, -0.002)
    below.name = "BelowHorizon"
    col = b.mix(below, (sky, 0), tuple(hc.tolist()) + (1.0,))
    bg = b.n("ShaderNodeBackground", inputs={"Strength": strength})
    out = b.n("ShaderNodeOutputWorld")
    b.link((col, 2), (bg, 0))
    b.link((bg, 0), (out, "Surface"))
    try:
        w.cycles_visibility.scatter = True
    except Exception:
        pass
    return sky


# ------------------------------------------------------------------------------------------------------------ location / terrain
class Loc:
    def __init__(self, name):
        self.name = name
        self.dir = os.path.join(DATA, name)
        self.meta = json.load(open(os.path.join(self.dir, "location.json"), encoding="utf-8"))
        self.frame = geo.EnuFrame(self.meta["lat"], self.meta["lon"], 0.0)
        self.core = fobhgt.read(os.path.join(self.dir, "core.fobhgt"))
        wp = os.path.join(self.dir, "wide.fobhgt")
        self.wide = fobhgt.read(wp) if os.path.exists(wp) else None
        self.core_img = json.load(open(os.path.join(self.dir, "core.json")))
        wj = os.path.join(self.dir, "wide.json")
        self.wide_img = json.load(open(wj)) if os.path.exists(wj) else None
        self.objects = []

    @staticmethod
    def dem_h(dem, lat, lon):
        fx = (np.asarray(lon, float) - dem.west) / dem.dlon
        fy = (dem.north - np.asarray(lat, float)) / dem.dlat
        ok = (fx >= 0) & (fy >= 0) & (fx <= dem.cols - 1) & (fy <= dem.rows - 1)
        x0 = np.clip(np.floor(fx).astype(int), 0, dem.cols - 2)
        y0 = np.clip(np.floor(fy).astype(int), 0, dem.rows - 2)
        tx, ty = np.clip(fx - x0, 0, 1), np.clip(fy - y0, 0, 1)
        d = dem.data
        v = (d[y0, x0] * (1 - tx) + d[y0, x0 + 1] * tx) * (1 - ty) + (d[y0 + 1, x0] * (1 - tx) + d[y0 + 1, x0 + 1] * tx) * ty
        return np.where(ok, v, np.nan)

    def enu(self, lat, lon, h):
        e, n, u = self.frame.llh_to_enu(lat, lon, h)
        return np.stack([e, n, u], -1)

    def height_llh(self, lat, lon):
        h = self.dem_h(self.core, lat, lon)
        if self.wide is not None:
            hw = self.dem_h(self.wide, lat, lon)
            h = np.where(np.isfinite(h), h, hw)
        return h

    def ground_enu(self, e, n):
        """Terrain up-coordinate at ENU (e, n), from the DEMs (no mesh needed)."""
        e, n = np.asarray(e, float), np.asarray(n, float)
        lat, lon, _ = self.frame.enu_to_llh(e, n, np.zeros_like(e))
        h = self.height_llh(lat, lon)
        for _ in range(2):   # the ground point is not straight below (e, n, 0) far from the origin: two fixed-point passes
            p = self.enu(lat, lon, h)
            lat, lon, _ = self.frame.enu_to_llh(e, n, p[..., 2])
            h = self.height_llh(lat, lon)
        return self.enu(lat, lon, h)[..., 2]

    def peak(self, e=0.0, n=0.0, radius=4000.0):
        """Highest core sample within radius of (e, n): returns (e, n, up)."""
        P, _, _ = self.grid(self.core, 4)
        d = np.hypot(P[..., 0] - e, P[..., 1] - n)
        Z = np.where(d <= radius, P[..., 2], -1e9)
        i = np.unravel_index(np.argmax(Z), Z.shape)
        return P[i]

    def valley(self, a, b, band=1200.0, agl=150.0, station=120.0, smooth_m=900.0):
        """Trace the valley floor between two rough points: at stations along a->b, take the lowest ground across a band, then
        smooth the line. Returns ENU points at agl above that floor (floor smoothed with a running minimum, so no dips)."""
        a, b = np.asarray(a, float), np.asarray(b, float)
        L = np.linalg.norm(b - a)
        t = (b - a) / L
        nrm = np.array([-t[1], t[0]])
        st = np.arange(0, L + 1e-6, station)
        off = np.linspace(-band, band, 121)
        S, O = np.meshgrid(st, off, indexing="ij")
        E = a[0] + S * t[0] + O * nrm[0]
        N = a[1] + S * t[1] + O * nrm[1]
        Gd = self.ground_enu(E.ravel(), N.ravel()).reshape(E.shape)
        # prefer the floor near the previous station's floor (stay in one valley)
        j = [int(np.argmin(Gd[0]))]
        for i in range(1, len(st)):
            pen = np.abs(off - off[j[-1]]) * 0.25
            j.append(int(np.argmin(Gd[i] + pen)))
        o = off[j]
        k = max(1, int(smooth_m / station))
        o = np.convolve(np.pad(o, (k, k), mode="edge"), np.ones(2 * k + 1) / (2 * k + 1), mode="valid")
        e = a[0] + st * t[0] + o * nrm[0]
        n = a[1] + st * t[1] + o * nrm[1]
        g = self.ground_enu(e, n)
        return np.stack([e, n, g + agl], -1)

    def lift(self, pts, agl_min, spacing=60.0, smooth=5):
        """Densify a polyline and keep it at least agl_min above the terrain under it (and under a short look-ahead)."""
        pts = np.asarray(pts, float)
        seg = np.linalg.norm(np.diff(pts[:, :2], axis=0), axis=1)
        s = np.concatenate([[0], np.cumsum(seg)])
        ss = np.arange(0, s[-1] + 1e-6, spacing)
        P = np.stack([np.interp(ss, s, pts[:, k]) for k in range(3)], -1)
        g = self.ground_enu(P[:, 0], P[:, 1])
        # the terrain a little to each side counts too (banked turns, wingspan, camera offsets)
        for off in (-25.0, 25.0):
            t = np.gradient(P[:, :2], axis=0)
            t /= np.maximum(np.linalg.norm(t, axis=1, keepdims=True), 1e-9)
            nrm = np.stack([-t[:, 1], t[:, 0]], -1)
            g = np.maximum(g, self.ground_enu(P[:, 0] + nrm[:, 0] * off, P[:, 1] + nrm[:, 1] * off) - 8.0)
        z = np.maximum(P[:, 2], g + agl_min)
        if smooth > 1:
            k = np.ones(smooth) / smooth
            zp = np.pad(z, (smooth // 2, smooth - 1 - smooth // 2), mode="edge")
            z = np.maximum(np.convolve(zp, k, mode="valid"), g + agl_min * 0.8)
        P[:, 2] = z
        return P

    def grid(self, dem, step):
        lon = dem.lon_axis()[::step]
        lat = dem.lat_axis()[::step]
        H = dem.data[::step, ::step].astype(np.float64)
        LON, LAT = np.meshgrid(lon, lat)
        P = self.enu(LAT, LON, H)
        return P, LAT, LON

    def build(self, step=1, wide_step=1, img_sat=1.12, img_gamma=1.0, rock=0.6, water=True, ocean=None, detail=1.0, haze=None, relief=0.0, steep=(0.45, 0.72)):
        """Core and surround meshes with their materials. Returns the core object."""
        half = self.core_img["max_e"]
        P, LAT, LON = self.grid(self.core, step)
        rows, cols = P.shape[:2]
        if self.wide is not None:
            # blend the outer 900 m of the core into the surround heights so the two meshes meet without a step
            Hw = self.dem_h(self.wide, LAT, LON)
            Uw = self.enu(LAT, LON, np.where(np.isfinite(Hw), Hw, self.core.data[::step, ::step]))[..., 2]
            ii, jj = np.meshgrid(np.arange(cols), np.arange(rows))
            dpx = np.minimum.reduce([ii, cols - 1 - ii, jj, rows - 1 - jj]).astype(float) * 10.0 * step
            t = smoothstep(0.0, 900.0, dpx)
            P[..., 2] = Uw + (P[..., 2] - Uw) * t
        if relief > 0:
            P[..., 2] += synth_relief(P, relief, seed=7)
        if ocean is None:
            ocean = self.coastal()
        if ocean:
            # one water surface only: the DEM's flat sea goes under the ocean mesh (beaches and rocks stay above it)
            Hc = self.core.data[::step, ::step]
            P[..., 2] = np.where(Hc < self.sea_level() + 1.2, P[..., 2] - 4.0, P[..., 2])
        uv_core = np.stack([(P[..., 0] + half) / (2 * half), (P[..., 1] + half) / (2 * half)], -1)
        uvs = {"UVCore": uv_core}
        if self.wide_img:
            wh = self.wide_img["max_e"]
            uvs["UVWide"] = np.stack([(P[..., 0] + wh) / (2 * wh), (P[..., 1] + wh) / (2 * wh)], -1)
        core = grid_object("TerrainCore", P, uvs)
        core.data.materials.append(terrain_material(self, "M_TerrainCore", core=True, sat=img_sat, gamma=img_gamma, rock=rock, water=water, detail=detail, haze=haze, steep=steep))
        self.objects.append(core)
        if self.wide is not None:
            Pw, _, _ = self.grid(self.wide, wide_step)
            inside = (np.abs(Pw[..., 0]) < half - 450) & (np.abs(Pw[..., 1]) < half - 450)
            Pw[..., 2] = np.where(inside, Pw[..., 2] - 120.0, Pw[..., 2])
            if ocean is None:
                ocean = self.coastal()
            if ocean:
                # the surround's own sea surface would show its square edge on the horizon: sink it under the ocean mesh
                sea = self.sea_level()
                Hw = self.wide.data[::wide_step, ::wide_step]
                Pw[..., 2] = np.where(Hw < sea + 6.0, Pw[..., 2] - 25.0, Pw[..., 2])   # the geoid varies by metres over 50 km
            wh = self.wide_img["max_e"] if self.wide_img else 50000.0
            wide = grid_object("TerrainWide", Pw, {"UVWide": np.stack([(Pw[..., 0] + wh) / (2 * wh), (Pw[..., 1] + wh) / (2 * wh)], -1)})
            wide.data.materials.append(terrain_material(self, "M_TerrainWide", core=False, sat=img_sat, gamma=img_gamma, rock=rock * 0.5, water=water, detail=0.0, haze=haze))
            wide.visible_shadow = True
            self.objects.append(wide)
        if ocean is None:
            ocean = self.coastal()
        if ocean:
            self.build_ocean(haze)
        log("terrain", self.name, "core", rows, "x", cols, "verts", rows * cols)
        return core

    def coastal(self):
        if self.wide is None:
            return False
        d = self.wide.data
        lo = np.percentile(d, 1)
        return bool(np.mean(d < lo + 2.0) > 0.04 and lo < 80.0)

    def sea_level(self):
        """Sea surface height in the DEM (ellipsoidal): the most common value among the lowest samples."""
        d = self.wide.data.ravel()
        lo = d[d < np.percentile(d, 1) + 6.0]
        hist, edges = np.histogram(lo, bins=60)
        k = int(np.argmax(hist))
        return float((edges[k] + edges[k + 1]) / 2)

    def build_ocean(self, haze):
        sea_h = self.sea_level() + 0.4
        n = 401
        s = np.sign(np.linspace(-1, 1, n)) * np.linspace(-1, 1, n) ** 2 * 450000.0   # dense near the land, out past the horizon
        E, N = np.meshgrid(s, s[::-1])
        r2 = E * E + N * N
        U = sea_h - r2 / (2 * 6371000.0)
        P = np.stack([E, N, U], -1)
        ob = grid_object("Ocean", P, {})
        ob.data.materials.append(ocean_material(haze))
        self.objects.append(ob)
        self.sea_h = sea_h
        log("ocean at", round(sea_h, 1))

    def route(self, mission_id):
        """The mission's baked route line (route_profile.csv): ENU points at the flight altitude."""
        kind = "real"
        p = os.path.join(CONTENT, "RadarFloor", kind, mission_id, mission_id + "_route_profile.csv")
        rows = list(csv.DictReader(open(p, encoding="utf-8")))
        lat = np.array([float(r["lat"]) for r in rows])
        lon = np.array([float(r["lon"]) for r in rows])
        alt = np.array([float(r["flight_alt_m"]) for r in rows])
        grd = np.array([float(r["ground_m"]) for r in rows])
        return self.enu(lat, lon, alt), self.enu(lat, lon, grd), np.array([float(r["s_m"]) for r in rows])

    def gates(self, mission_id):
        p = os.path.join(CONTENT, "RadarFloor", "real", mission_id, mission_id + "_gates.json")
        g = json.load(open(p, encoding="utf-8"))
        out = []
        for gate in g["gates"]:
            c = self.enu(gate["lat"], gate["lon"], gate["height_abs_m"])
            f = gate["forward_unit"]
            out.append(dict(id=gate["id"], centre=Vector(c.tolist()), forward=Vector((f[0], f[1], 0)).normalized(), radius=gate["radius_m"]))
        return out

    def relay(self, mission_id):
        ms = json.load(open(MISSIONS, encoding="utf-8"))["missions"]
        m = [x for x in ms if x["mission_id"] == mission_id][0]
        o = m["origin"]
        mf = geo.EnuFrame(o["lat"], o["lon"], o.get("height_m", 0.0))
        r = m["relay"]
        lat, lon, _ = mf.enu_to_llh(r["enu_m"][0], r["enu_m"][1], 0.0)
        return Vector(self.enu(lat, lon, r["ground_abs_m"]).tolist())


def _vnoise(x, y, seed):
    xi = np.floor(x).astype(np.int64)
    yi = np.floor(y).astype(np.int64)
    xf, yf = x - xi, y - yi
    u = xf ** 3 * (xf * (xf * 6 - 15) + 10)
    v = yf ** 3 * (yf * (yf * 6 - 15) + 10)

    def h(ix, iy):
        n = (ix * 374761393 + iy * 668265263 + seed * 1442695041) & 0xFFFFFFFF
        n = ((n ^ (n >> 13)) * 1274126177) & 0xFFFFFFFF
        return (n ^ (n >> 16)) / 4294967295.0
    return (h(xi, yi) * (1 - u) + h(xi + 1, yi) * u) * (1 - v) + (h(xi, yi + 1) * (1 - u) + h(xi + 1, yi + 1) * u) * v


def synth_relief(P, amp, seed=7):
    """Picture-only detail for coarse DEMs: ridged fractal relief (sharp spurs and gullies) scaled by slope, so cliffs and steep
    faces gain structure while valley floors, lakes and flat ground stay exactly as surveyed."""
    E, N, U = P[..., 0], P[..., 1], P[..., 2]
    gy, gx = np.gradient(U)
    cell = max(float(np.abs(E[0, 1] - E[0, 0])), 1.0)
    slope = np.hypot(gx, gy) / cell
    w = np.clip((slope - 0.25) / 0.6, 0.0, 1.0) ** 1.2
    out = np.zeros_like(U)
    a, wl = 1.0, 260.0
    for o in range(5):
        n = _vnoise(E / wl, N / wl, seed + 31 * o)
        out += (1.0 - np.abs(2.0 * n - 1.0)) ** 2 * a
        a *= 0.55
        wl *= 0.48
    out -= out.mean()
    return amp * w * out


def grid_object(name, P, uvs):
    rows, cols = P.shape[:2]
    verts = P.reshape(-1, 3).astype(np.float32)
    idx = np.arange(rows * cols, dtype=np.int32).reshape(rows, cols)
    quads = np.stack([idx[:-1, :-1], idx[1:, :-1], idx[1:, 1:], idx[:-1, 1:]], -1).reshape(-1, 4)
    me = bpy.data.meshes.new(name)
    me.vertices.add(len(verts))
    me.vertices.foreach_set("co", verts.ravel())
    nl = quads.size
    me.loops.add(nl)
    me.loops.foreach_set("vertex_index", quads.ravel())
    me.polygons.add(len(quads))
    me.polygons.foreach_set("loop_start", np.arange(0, nl, 4, dtype=np.int32))
    me.update(calc_edges=True)
    for k, uv in uvs.items():
        lay = me.uv_layers.new(name=k)
        lay.data.foreach_set("uv", uv.reshape(-1, 2)[quads.ravel()].astype(np.float32).ravel())
    me.shade_smooth()
    ob = bpy.data.objects.new(name, me)
    bpy.context.scene.collection.objects.link(ob)
    return ob


DEFAULT_HAZE = dict(k=1.0 / 26000.0, H=2600.0, z0=0.0, color=(0.52, 0.64, 0.82), sun=(1.0, 0.78, 0.55), sun_pow=7.0, sun_amt=0.55, em=0.9, sun_dir=(0, 1, 0.3))


def haze_mix(b, surface, haze, out):
    """Aerial perspective as a mix toward a glowing haze colour by view distance, thinning with height; warmer toward the sun."""
    hz = dict(DEFAULT_HAZE, **(haze or {}))
    geom = b.n("ShaderNodeNewGeometry")
    cam = b.n("ShaderNodeCameraData")
    sep = b.n("ShaderNodeSeparateXYZ")
    b.link((geom, "Position"), (sep, 0))
    zr = b.math("SUBTRACT", (sep, "Z"), hz["z0"])
    zr = b.math("MAXIMUM", zr, 0.0)
    dens = b.math("EXPONENT", b.math("MULTIPLY", zr, -1.0 / hz["H"]))
    od = b.math("MULTIPLY", b.math("MULTIPLY", (cam, "View Distance"), hz["k"]), dens)
    fog = b.math("SUBTRACT", 1.0, b.math("EXPONENT", b.math("MULTIPLY", od, -1.0)), clamp=True)
    # warm toward the sun: dot(view direction, sun)
    dot = b.n("ShaderNodeVectorMath", operation="DOT_PRODUCT")
    neg = b.n("ShaderNodeVectorMath", operation="SCALE", inputs={"Scale": -1.0})
    b.link((geom, "Incoming"), (neg, 0))
    b.link((neg, 0), (dot, 0))
    dot.inputs[1].default_value = tuple(hz["sun_dir"])
    if SKY and not (haze or {}).get("color") and not hz.get("from_sky", False):
        # haze colour from the sun height: cool and blue by day, warmer and paler toward a low sun (the sky node cannot be
        # sampled along another direction in Blender 5.3, so it is not looked up here)
        el = SKY["el"]
        w = float(np.clip((14.0 - el) / 12.0, 0.0, 1.0))
        hz["color"] = tuple(np.array([0.50, 0.62, 0.80]) * (1 - w) + np.array([0.66, 0.62, 0.62]) * w)
        hz["sun"] = tuple(np.array([0.95, 0.85, 0.72]) * (1 - w) + np.array([1.0, 0.68, 0.40]) * w)
        hz["sun_amt"] = 0.45 + 0.4 * w
        hz["em"] = hz.get("em_scale", 1.0) * (0.95 - 0.25 * w)
    if SKY and hz.get("from_sky", False):
        # haze takes the sky's own colour along the view direction, just above the horizon: it always matches the backdrop
        vd = b.n("ShaderNodeSeparateXYZ")
        b.link((neg, 0), (vd, 0))
        hv = b.n("ShaderNodeCombineXYZ")
        b.link((vd, 0), (hv, 0))
        b.link((vd, 1), (hv, 1))
        b.link(b.math("MAXIMUM", b.math("MULTIPLY", (vd, 2), 0.35), 0.02), (hv, 2))
        sk = sky_node(b, SKY["az"], SKY["el"], SKY["aerosol"], SKY["air"], SKY["ozone"], disc=False)
        b.link((hv, 0), (sk, "Vector"))
        em = b.n("ShaderNodeEmission", inputs={"Strength": SKY["strength"] * hz.get("sky_gain", 1.0)})
        b.link((sk, 0), (em, 0))
    else:
        sg = b.math("POWER", b.math("MAXIMUM", (dot, "Value"), 0.0), hz["sun_pow"])
        sgc = b.math("MULTIPLY", sg, hz["sun_amt"])
        col = b.mix(sgc, tuple(hz["color"]) + (1,), tuple(hz["sun"]) + (1,))
        em = b.n("ShaderNodeEmission", inputs={"Strength": hz["em"]})
        b.link((col, 2), (em, 0))
    mx = b.n("ShaderNodeMixShader")
    b.link(fog, (mx, 0))
    b.link(surface, (mx, 1))
    b.link((em, 0), (mx, 2))
    b.link((mx, 0), (out, "Surface"))


def load_image(path, colorspace="sRGB"):
    img = bpy.data.images.load(path, check_existing=True)
    img.colorspace_settings.name = colorspace
    return img


def terrain_material(loc, name, core=True, sat=1.12, gamma=1.0, rock=0.6, water=True, detail=1.0, haze=None, steep=(0.45, 0.72)):
    m, b = new_material(name)
    out = b.n("ShaderNodeOutputMaterial")
    geom = b.n("ShaderNodeNewGeometry")
    sepn = b.n("ShaderNodeSeparateXYZ")
    b.link((geom, "Normal"), (sepn, 0))
    sepp = b.n("ShaderNodeSeparateXYZ")
    b.link((geom, "Position"), (sepp, 0))

    def tex(path, uvname):
        uvn = b.n("ShaderNodeUVMap", uv_map=uvname)
        t = b.n("ShaderNodeTexImage", interpolation="Cubic", extension="EXTEND")
        t.image = load_image(path)
        b.link((uvn, 0), (t, "Vector"))
        return t, uvn

    have_wide = os.path.exists(os.path.join(loc.dir, "wide.png"))
    if core:
        tc, uvc = tex(os.path.join(loc.dir, "core.png"), "UVCore")
        col = (tc, "Color")
        if have_wide:
            tw, _ = tex(os.path.join(loc.dir, "wide.png"), "UVWide")
            # fade to the surround image over the last 2.5 % of the core image (and outside it)
            su = b.n("ShaderNodeSeparateXYZ")
            b.link((uvc, 0), (su, 0))
            mu = b.math("MINIMUM", b.math("MINIMUM", (su, 0), b.math("SUBTRACT", 1.0, (su, 0))),
                        b.math("MINIMUM", (su, 1), b.math("SUBTRACT", 1.0, (su, 1))))
            f = b.maprange(mu, 0.0, 0.025)
            col = (b.mix(f, (tw, "Color"), (tc, "Color")), 2)
    else:
        tw, _ = tex(os.path.join(loc.dir, "wide.png"), "UVWide")
        col = (tw, "Color")
    hs = b.n("ShaderNodeHueSaturation", inputs={"Saturation": sat, "Value": 1.0})
    b.link(col, (hs, "Color"))
    gm = b.n("ShaderNodeGamma", inputs={"Gamma": gamma})
    b.link((hs, 0), (gm, 0))
    base = (gm, 0)
    lum = b.n("ShaderNodeRGBToBW")
    b.link(col, (lum, 0))

    # procedural detail on top of the 4 m imagery: small-scale mottling and rock strata on steep faces
    tcd = b.n("ShaderNodeTexCoord")
    n1 = b.n("ShaderNodeTexNoise", inputs={"Scale": 0.09, "Detail": 8.0, "Roughness": 0.6})
    n2 = b.n("ShaderNodeTexNoise", inputs={"Scale": 0.7, "Detail": 6.0, "Roughness": 0.55})
    n3 = b.n("ShaderNodeTexNoise", inputs={"Scale": 0.012, "Detail": 4.0, "Roughness": 0.5})
    for nn in (n1, n2, n3):
        b.link((tcd, "Object"), (nn, "Vector"))
    steep_lo, steep_hi = steep
    steep = b.maprange((sepn, "Z"), steep_lo, steep_hi, 1.0, 0.0)
    if detail > 0:
        mott = b.math("MULTIPLY_ADD", (n1, "Fac"), 0.36 * detail, 1.0 - 0.18 * detail)
        mott2 = b.math("MULTIPLY", mott, b.math("MULTIPLY_ADD", (n2, "Fac"), 0.2 * detail, 1.0 - 0.1 * detail))
        mc = b.n("ShaderNodeCombineColor")
        for i in range(3):
            b.link(mott2, (mc, i))
        base = (b.mix(1.0, base, (mc, 0), "MULTIPLY"), 2)
    rmask = None
    if rock > 0:
        # cliffs: the satellite colour smears on steep faces, so lay 3-D procedural rock over them (no UVs, so no stretching):
        # fracture cells, vertical weathering streaks and fine grain, tinted from the image's average colour
        vor = b.n("ShaderNodeTexVoronoi", feature="DISTANCE_TO_EDGE", inputs={"Scale": 0.035})
        b.link((tcd, "Object"), (vor, "Vector"))
        vor2 = b.n("ShaderNodeTexVoronoi", feature="DISTANCE_TO_EDGE", inputs={"Scale": 0.16})
        b.link((tcd, "Object"), (vor2, "Vector"))
        stretch = b.n("ShaderNodeMapping", inputs={"Scale": (1.0, 1.0, 0.12)})
        b.link((tcd, "Object"), (stretch, 0))
        streak = b.n("ShaderNodeTexNoise", inputs={"Scale": 0.09, "Detail": 10.0, "Roughness": 0.65})
        b.link((stretch, 0), (streak, "Vector"))
        crack = b.math("MULTIPLY", b.maprange((vor, "Distance"), 0.0, 0.03, 0.82, 1.0), b.maprange((vor2, "Distance"), 0.0, 0.02, 0.9, 1.0))
        tone = b.math("MULTIPLY", crack, b.maprange((streak, "Fac"), 0.3, 0.7, 0.66, 1.2))
        tone = b.math("MULTIPLY", tone, b.maprange((n2, "Fac"), 0.3, 0.7, 0.85, 1.12))
        dz = b.n("ShaderNodeHueSaturation", inputs={"Saturation": 0.45, "Value": 1.0})
        b.link(base, (dz, "Color"))
        rock_tint = b.mix(0.45, (dz, 0), (0.36, 0.34, 0.31, 1.0))
        sc_ = b.n("ShaderNodeCombineColor")
        for i in range(3):
            b.link(tone, (sc_, i))
        rk = b.mix(1.0, (rock_tint, 2), (sc_, 0), "MULTIPLY")
        rmask = b.math("MULTIPLY", steep, rock, clamp=True)
        base = (b.mix(rmask, base, (rk, 2)), 2)
    bump1 = b.n("ShaderNodeBump", inputs={"Strength": 0.35 * max(detail, 0.3), "Distance": 2.0})
    b.link((n2, "Fac"), (bump1, "Height"))
    bump2 = b.n("ShaderNodeBump", inputs={"Strength": 0.5, "Distance": 6.0})
    b.link((n1, "Fac"), (bump2, "Height"))
    b.link((bump1, "Normal"), (bump2, "Normal"))
    if rmask is not None:
        # rock relief: the fracture pattern as real shading on cliffs
        rh = b.math("ADD", b.math("MULTIPLY", (vor, "Distance"), 0.8), b.math("MULTIPLY", (vor2, "Distance"), 0.5))
        rh = b.math("ADD", rh, b.math("MULTIPLY", (streak, "Fac"), 1.2))
        bump3 = b.n("ShaderNodeBump", inputs={"Distance": 3.0})
        b.link(b.math("MULTIPLY", rmask, 0.9), (bump3, "Strength"))
        b.link(rh, (bump3, "Height"))
        b.link((bump2, "Normal"), (bump3, "Normal"))
        bump2 = bump3
    bsdf = b.n("ShaderNodeBsdfPrincipled", inputs={"Roughness": 0.92, "Specular IOR Level": 0.35})
    b.link(base, (bsdf, "Base Color"))
    b.link((bump2, "Normal"), (bsdf, "Normal"))
    # snow and ice are smoother
    snow = b.maprange((lum, 0), 0.45, 0.75)
    b.link(b.math("SUBTRACT", 0.92, b.math("MULTIPLY", snow, 0.42)), (bsdf, "Roughness"))
    surface = (bsdf, 0)
    if water:
        # dark, flat pixels are water: glossy with small waves
        flat = b.maprange((sepn, "Z"), 0.993, 0.999)
        dark = b.maprange((lum, 0), 0.075, 0.035)
        spc = b.n("ShaderNodeSeparateColor")
        b.link(col, (spc, 0))
        blue = b.maprange(b.math("SUBTRACT", (spc, 2), b.math("MAXIMUM", (spc, 0), (spc, 1))), -0.004, 0.012)   # water is bluer than forest
        wm = b.math("MULTIPLY", b.math("MULTIPLY", flat, dark), blue, clamp=True)
        wn = b.n("ShaderNodeTexNoise", inputs={"Scale": 0.35, "Detail": 6.0})
        b.link((tcd, "Object"), (wn, "Vector"))
        wb = b.n("ShaderNodeBump", inputs={"Strength": 0.12, "Distance": 0.5})
        b.link((wn, "Fac"), (wb, "Height"))
        wcol = b.mix(1.0, base, (0.55, 0.75, 0.8, 1.0), "MULTIPLY")
        wbsdf = b.n("ShaderNodeBsdfPrincipled", inputs={"Roughness": 0.07, "Specular IOR Level": 0.5})
        b.link((wcol, 2), (wbsdf, "Base Color"))
        b.link((wb, "Normal"), (wbsdf, "Normal"))
        wmx = b.n("ShaderNodeMixShader")
        b.link(wm, (wmx, 0))
        b.link((bsdf, 0), (wmx, 1))
        b.link((wbsdf, 0), (wmx, 2))
        surface = (wmx, 0)
    haze_mix(b, surface, haze, out)
    return m


def ocean_material(haze):
    m, b = new_material("M_Ocean")
    out = b.n("ShaderNodeOutputMaterial")
    tc = b.n("ShaderNodeTexCoord")
    wn = b.n("ShaderNodeTexNoise", inputs={"Scale": 0.08, "Detail": 9.0, "Roughness": 0.55})
    b.link((tc, "Object"), (wn, "Vector"))
    wb = b.n("ShaderNodeBump", inputs={"Strength": 0.25, "Distance": 0.6})
    b.link((wn, "Fac"), (wb, "Height"))
    bs = b.n("ShaderNodeBsdfPrincipled", inputs={"Base Color": (0.006, 0.018, 0.026, 1), "Roughness": 0.09, "Specular IOR Level": 0.5})
    b.link((wb, "Normal"), (bs, "Normal"))
    haze_mix(b, (bs, 0), haze, out)
    return m


# ------------------------------------------------------------------------------------------------------------ aircraft
_HERO = {   # HALCYON hero paint (ArtSource/Hero/make_hero.py); the GLB ships plain greys
    "MI_Drone_PaintGrey": dict(base=(0.155, 0.172, 0.195), rough=0.34, metal=0.15, coat=0.7, dirt=0.55),
    "MI_Drone_PaintGreyWorn": dict(base=(0.30, 0.31, 0.32), rough=0.55, metal=0.35, coat=0.15, dirt=0.6),
    "MI_Drone_HiVisOrange": dict(base=(0.95, 0.20, 0.012), rough=0.38, coat=0.55, dirt=0.5),
    "MI_Drone_ShellBlack": dict(base=(0.014, 0.015, 0.017), rough=0.45, coat=0.4, dirt=0.4),
    "MI_Drone_AnoGunmetal": dict(base=(0.11, 0.12, 0.135), rough=0.28, metal=1.0, dirt=0.4),
    "MI_Glass_Dark": dict(base=(0.004, 0.006, 0.010), rough=0.04, coat=1.0),
}
_MATS = json.load(open(os.path.join(ART, "aircraft_materials.json")))["materials"]


def paint(mat, spec, emit_scale=1.0):
    t = mat.node_tree
    t.nodes.clear()
    b = NB(t)
    out = b.n("ShaderNodeOutputMaterial")
    bs = b.n("ShaderNodeBsdfPrincipled")
    tc = b.n("ShaderNodeTexCoord")
    nz = b.n("ShaderNodeTexNoise", inputs={"Scale": 5.0, "Detail": 5.0})
    b.link((tc, "Object"), (nz, "Vector"))
    base = spec.get("base", (0.5, 0.5, 0.5))
    tint = b.math("MULTIPLY_ADD", (nz, "Fac"), 0.1, 0.95)
    cc = b.n("ShaderNodeCombineColor")
    for i in range(3):
        b.link(tint, (cc, i))
    col = b.mix(1.0, tuple(base) + (1,), (cc, 0), "MULTIPLY")
    dirt = spec.get("dirt", 0.35)
    if dirt > 0:
        ao = b.n("ShaderNodeAmbientOcclusion", inputs={"Distance": 0.1})
        ao.samples = 6
        mr = b.maprange((ao, "AO"), 0.0, 1.0, 1.0 - dirt, 1.0)
        g = b.n("ShaderNodeCombineColor")
        for i in range(3):
            b.link(mr, (g, i))
        col = b.mix(1.0, (col, 2), (g, 0), "MULTIPLY")
    b.link((col, 2), (bs, "Base Color"))
    bs.inputs["Metallic"].default_value = spec.get("metal", 0.0)
    rough = b.math("MULTIPLY_ADD", (nz, "Fac"), 0.12, spec.get("rough", 0.5) - 0.06)
    b.link(rough, (bs, "Roughness"))
    bs.inputs["Coat Weight"].default_value = spec.get("coat", 0.0)
    bs.inputs["Coat Roughness"].default_value = 0.08
    bump = b.n("ShaderNodeBump", inputs={"Strength": 0.05, "Distance": 0.005})
    nf = b.n("ShaderNodeTexNoise", inputs={"Scale": 160.0, "Detail": 4.0})
    b.link((tc, "Object"), (nf, "Vector"))
    b.link((nf, "Fac"), (bump, "Height"))
    b.link((bump, "Normal"), (bs, "Normal"))
    if spec.get("emis"):
        e = spec["emis"]
        bs.inputs["Emission Color"].default_value = (e[0], e[1], e[2], 1)
        bs.inputs["Emission Strength"].default_value = spec.get("emis_str", 20.0) * emit_scale
    b.link((bs, 0), (out, "Surface"))


def paint_object(ob, hero=False, emit_scale=1.0):
    for slot in ob.material_slots:
        m = slot.material
        if m is None:
            continue
        key = m.name.split(".")[0]
        spec = dict(_MATS.get(key, {}))
        if not spec:
            continue
        if key in ("MI_Carbon", "MI_Drone_PropCarbon"):
            spec.update(base=(0.035, 0.036, 0.04), rough=0.32, coat=1.0)
        if hero and key in _HERO:
            spec.update(_HERO[key])
        mm = m.copy()
        mm.name = key + ("_hero" if hero else "") + "_" + ob.name
        slot.material = mm
        paint(mm, spec, emit_scale)


def import_glb(fname):
    before = set(bpy.data.objects)
    bpy.ops.import_scene.gltf(filepath=os.path.join(ART, "glb", fname))
    new = [o for o in bpy.data.objects if o not in before]
    meshes = [o for o in new if o.type == "MESH"]
    return meshes[0] if meshes else new[0]


_VIS = json.load(open(os.path.join(CONTENT, "Aircraft", "aircraft_visuals.json")))["aircraft"]
MODELS = {"HALCYON": "SM_Drone_FlightJet.glb", "PETREL": "SM_Drone_FlightWing.glb", "LANTERN": "SM_Drone_FriendlyISR.glb"}
GEAR = {"HALCYON": "SM_Drone_FlightJet_Gear.glb", "PETREL": "SM_Drone_FlightWing_Skids.glb"}
KIND = {"HALCYON": "jet", "PETREL": "wing", "LANTERN": "multi"}
CRUISE = {"HALCYON": 211.0, "PETREL": 48.0, "LANTERN": 22.0}


class Aircraft:
    def __init__(self, name, gear=False, plume=1.0, prop_deg_per_frame=53.0, lights=1.0):
        self.name = name
        self.kind = KIND[name]
        self.root = bpy.data.objects.new("AC_" + name, None)
        bpy.context.scene.collection.objects.link(self.root)
        self.root.rotation_mode = "QUATERNION"
        body = import_glb(MODELS[name])
        body.parent = self.root
        paint_object(body, hero=(name == "HALCYON"), emit_scale=lights)
        self.body = body
        self.parts = [body]
        self.props = []
        if gear and name in GEAR:
            g = import_glb(GEAR[name])
            g.parent = self.root
            paint_object(g)
            self.parts.append(g)
        for r in _VIS[name].get("rotors", []) or []:
            fname = r["mesh"].split(".")[-1] + ".glb"
            p = import_glb(fname)
            paint_object(p)
            x, y, z = (v / 100.0 for v in r["location_cm"])
            qx, qy, qz, qw = r.get("rotation_xyzw") or (0, 0, 0, 1)
            pivot = bpy.data.objects.new("PropPivot", None)
            bpy.context.scene.collection.objects.link(pivot)
            pivot.parent = self.root
            pivot.location = (x, -y, z)                   # Unreal is left-handed (Y right); Blender Y is left
            pivot.rotation_mode = "QUATERNION"
            pivot.rotation_quaternion = Quaternion((qw, -qx, qy, -qz))
            p.parent = pivot
            p.rotation_mode = "XYZ"
            self.props.append((p, float(r.get("spin", 1))))
            self.parts.append(p)
        self.prop_rate = math.radians(prop_deg_per_frame)
        # bounds in the aircraft frame
        pts = []
        for o in self.parts:
            mw = self.root.matrix_world.inverted() @ o.matrix_world
            pts += [mw @ Vector(c) for c in o.bound_box]
        self.zmin = min(p.z for p in pts)
        self.length = max(p.x for p in pts) - min(p.x for p in pts)
        self.nose_x = max(p.x for p in pts)
        if self.kind == "jet" and plume > 0:
            self.add_plume(plume)
        for o in self.parts:
            try:
                o.cycles.motion_steps = 3
            except Exception:
                pass

    def add_plume(self, scale):
        jm = self.body.data
        ex = [i for i, m in enumerate(jm.materials) if m and m.name.startswith("MI_Drone_Exhaust")]
        if not ex:
            return
        pts = np.array([jm.vertices[v].co[:] for p in jm.polygons if p.material_index == ex[0] for v in p.vertices])
        nx, nr, nzz = float(pts[:, 0].min()), float(np.abs(pts[:, 1]).max()), float(pts[:, 2].mean())
        ts = np.linspace(0, 1, 40)
        L = 9.0 * scale
        rad = nr * 1.3 * (0.92 + 0.25 * np.sin(np.pi * np.clip(ts * 1.2, 0, 1)) ** 0.7) * (1.0 - ts ** 2.4) + 0.002
        ob = revolve([nx - t * L for t in ts], list(rad), 56, "Plume", cz=nzz, parent=self.root)
        ob.data.materials.append(plume_material(scale))
        ob.visible_shadow = False
        ob.visible_glossy = False
        lamp = bpy.data.lights.new("ExhaustGlow", "POINT")
        lamp.energy = 900.0 * scale
        lamp.color = (1.0, 0.5, 0.2)
        lamp.shadow_soft_size = 0.6
        lo = bpy.data.objects.new("ExhaustGlow", lamp)
        bpy.context.scene.collection.objects.link(lo)
        lo.parent = self.root
        lo.location = (nx - 1.6, 0.0, nzz)

    def animate_props(self, f0, f1):
        for p, spin in self.props:
            for f in (f0, f1):
                p.rotation_euler = (0, 0, spin * self.prop_rate * f)
                p.keyframe_insert("rotation_euler", index=2, frame=f)
            linear(p)

    def pose_at(self, frame, pos, quat):
        self.root.location = pos
        self.root.rotation_quaternion = quat
        self.root.keyframe_insert("location", frame=frame)
        self.root.keyframe_insert("rotation_quaternion", frame=frame)


def linear(ob):
    ad = ob.animation_data
    if not ad or not ad.action:
        return
    for fc in action_fcurves(ad.action):
        for k in fc.keyframe_points:
            k.interpolation = "LINEAR"


def action_fcurves(action):
    try:
        return list(action.fcurves)
    except AttributeError:   # Blender 5 layered actions
        out = []
        for layer in action.layers:
            for strip in layer.strips:
                for cb in strip.channelbags:
                    out += list(cb.fcurves)
        return out


def revolve(px, pr, segs, name, cz=0.0, parent=None):
    verts, faces = [], []
    for i in range(len(px)):
        for j in range(segs):
            a = 2 * math.pi * j / segs
            verts.append((px[i], pr[i] * math.cos(a), cz + pr[i] * math.sin(a)))
    for i in range(len(px) - 1):
        for j in range(segs):
            j2 = (j + 1) % segs
            faces.append((i * segs + j, i * segs + j2, (i + 1) * segs + j2, (i + 1) * segs + j))
    me = bpy.data.meshes.new(name)
    me.from_pydata(verts, [], faces)
    me.update()
    me.shade_smooth()
    ob = bpy.data.objects.new(name, me)
    bpy.context.scene.collection.objects.link(ob)
    ob.parent = parent
    return ob


def plume_material(scale):
    m, b = new_material("M_Plume")
    tc = b.n("ShaderNodeTexCoord")
    sep = b.n("ShaderNodeSeparateXYZ")
    b.link((tc, "Generated"), (sep, 0))
    tt = b.math("SUBTRACT", 1.0, (sep, 0))
    lw = b.n("ShaderNodeLayerWeight", inputs={"Blend": 0.35})
    face = b.math("POWER", (lw, "Facing"), 1.3)
    ramp = b.n("ShaderNodeValToRGB")
    b.link(tt, (ramp, 0))
    cr = ramp.color_ramp
    cr.elements[0].position, cr.elements[0].color = 0.0, (6.0, 4.0, 2.6, 1)
    e = cr.elements.new(0.3)
    e.color = (3.2, 1.3, 0.35, 1)
    cr.elements[2].position, cr.elements[2].color = 1.0, (0.4, 0.1, 0.02, 1)
    fade = b.maprange(tt, 0.3, 1.0, 1.0, 0.0)
    al = b.math("MULTIPLY", face, b.math("POWER", fade, 1.6))
    al = b.math("MULTIPLY", al, min(0.7, 0.45 * scale))
    em = b.n("ShaderNodeEmission", inputs={"Strength": 1.0})
    b.link((ramp, 0), (em, 0))
    tr = b.n("ShaderNodeBsdfTransparent")
    mx = b.n("ShaderNodeMixShader")
    b.link(al, (mx, 0))
    b.link((tr, 0), (mx, 1))
    b.link((em, 0), (mx, 2))
    out = b.n("ShaderNodeOutputMaterial")
    b.link((mx, 0), (out, "Surface"))
    return m


# ------------------------------------------------------------------------------------------------------------ paths and flight
class Path:
    """Smooth curve through control points (centripetal Catmull-Rom), resampled every metre."""

    def __init__(self, pts, step=1.0):
        P = np.asarray(pts, float)
        P = np.vstack([P[0] * 2 - P[1], P, P[-1] * 2 - P[-2]])
        dense = [P[1]]
        for i in range(1, len(P) - 2):
            p0, p1, p2, p3 = P[i - 1], P[i], P[i + 1], P[i + 2]
            seg = max(2, int(np.linalg.norm(p2 - p1) / 2.0))
            t0 = 0.0
            t1 = t0 + max(np.linalg.norm(p1 - p0), 1e-3) ** 0.5
            t2 = t1 + max(np.linalg.norm(p2 - p1), 1e-3) ** 0.5
            t3 = t2 + max(np.linalg.norm(p3 - p2), 1e-3) ** 0.5
            for t in np.linspace(t1, t2, seg + 1)[1:]:
                a1 = (t1 - t) / (t1 - t0) * p0 + (t - t0) / (t1 - t0) * p1
                a2 = (t2 - t) / (t2 - t1) * p1 + (t - t1) / (t2 - t1) * p2
                a3 = (t3 - t) / (t3 - t2) * p2 + (t - t2) / (t3 - t2) * p3
                b1 = (t2 - t) / (t2 - t0) * a1 + (t - t0) / (t2 - t0) * a2
                b2 = (t3 - t) / (t3 - t1) * a2 + (t - t1) / (t3 - t1) * a3
                dense.append((t2 - t) / (t2 - t1) * b1 + (t - t1) / (t2 - t1) * b2)
        D = np.array(dense)
        seglen = np.linalg.norm(np.diff(D, axis=0), axis=1)
        s = np.concatenate([[0], np.cumsum(seglen)])
        self.length = float(s[-1])
        ss = np.arange(0, self.length, step)
        self.s = ss
        self.P = np.stack([np.interp(ss, s, D[:, k]) for k in range(3)], -1)

    def at(self, s):
        """Position at arc length s; past either end the curve continues straight along its end direction."""
        s = np.asarray(s, float)
        sc = np.clip(s, 0, self.length - 1e-6)
        p = np.stack([np.interp(sc, self.s, self.P[:, k]) for k in range(3)], -1)
        d0 = self.P[min(20, len(self.P) - 1)] - self.P[0]
        d1 = self.P[-1] - self.P[max(0, len(self.P) - 21)]
        d0 /= max(np.linalg.norm(d0), 1e-9)
        d1 /= max(np.linalg.norm(d1), 1e-9)
        lo = np.minimum(s, 0)[..., None]
        hi = np.maximum(s - (self.length - 1e-6), 0)[..., None]
        return p + lo * d0 + hi * d1

    def tangent(self, s, d=6.0):
        a, b = self.at(np.asarray(s) - d), self.at(np.asarray(s) + d)
        t = b - a
        return t / np.maximum(np.linalg.norm(t, axis=-1, keepdims=True), 1e-9)


def lowpass(x, alpha):
    y = np.array(x, float)
    for i in range(1, len(y)):
        y[i] = y[i - 1] + alpha * (y[i] - y[i - 1])
    return y


def flight(path, kind, s0, speed, nframes, fps=30, preroll=60, bank_gain=1.0, max_bank=65.0, accel=None, bank_smooth=0.12):
    """Positions and orientations for every frame. Banks into turns from the path curvature (coordinated turn);
    multirotors pitch nose-down with speed. Returns (pos [n,3], quat list, speed per frame)."""
    n = nframes + preroll
    t = (np.arange(n) - preroll) / fps
    if accel:
        v = np.clip(speed + accel * t, 2.0, None)
        s = s0 + np.concatenate([[0], np.cumsum(v[:-1] / fps)]) - np.sum(v[:preroll] / fps)
    else:
        v = np.full(n, speed)
        s = s0 + speed * t
    pos = path.at(s)
    tan = path.tangent(s, d=max(6.0, speed / fps * 2))
    hd = np.arctan2(tan[:, 1], tan[:, 0])
    # bank from the turn rate over a longer baseline (small kinks in a baked route must not flick the wings)
    tan_l = path.tangent(s, d=max(30.0, speed * 0.6))
    hd_l = np.unwrap(np.arctan2(tan_l[:, 1], tan_l[:, 0]))
    dh = np.gradient(hd_l) * fps                     # heading rate, rad/s
    bank = np.degrees(np.arctan(v * dh / G)) * bank_gain
    if kind == "wing":
        max_bank = min(max_bank, 50.0)
    bank = np.clip(lowpass(lowpass(bank, bank_smooth), bank_smooth), -max_bank, max_bank)
    pitch = np.degrees(np.arcsin(np.clip(tan[:, 2], -1, 1)))
    if kind == "multi":
        pitch = -np.degrees(np.arctan(0.012 * v * v / G * 3.0)) + 0 * pitch
        bank = np.clip(bank, -35, 35)
    elif kind == "wing":
        pitch = pitch + 2.0
    else:
        pitch = pitch + 1.5
    pitch = lowpass(pitch, 0.2)
    log("flight bank range", round(float(bank[preroll:].min()), 1), round(float(bank[preroll:].max()), 1),
        "pitch range", round(float(pitch[preroll:].min()), 1), round(float(pitch[preroll:].max()), 1))
    quats = []
    for i in range(n):
        q = Quaternion((0, 0, 1), hd[i]) @ Quaternion((0, 1, 0), -math.radians(pitch[i])) @ Quaternion((1, 0, 0), math.radians(bank[i]))
        quats.append(q)
    return pos[preroll:], quats[preroll:], v[preroll:]


# ------------------------------------------------------------------------------------------------------------ camera
def make_camera(lens=35.0, fstop=None, focus=None, sensor=36.0, clip_end=400000.0):
    cd = bpy.data.cameras.new("Cam")
    cd.lens = lens
    cd.sensor_width = sensor
    cd.clip_start = 0.3
    cd.clip_end = clip_end
    if fstop:
        cd.dof.use_dof = True
        cd.dof.aperture_fstop = fstop
        if focus is not None:
            cd.dof.focus_object = focus
    cam = bpy.data.objects.new("Cam", cd)
    bpy.context.scene.collection.objects.link(cam)
    bpy.context.scene.camera = cam
    cam.rotation_mode = "QUATERNION"
    return cam


def look_quat(eye, target, roll_deg=0.0, up=(0, 0, 1)):
    d = Vector(target) - Vector(eye)
    q = d.to_track_quat("-Z", "Y")
    if roll_deg:
        q = q @ Quaternion((0, 0, 1), math.radians(roll_deg))
    return q


def key_camera(cam, frame, eye, target, roll=0.0, lens=None):
    cam.location = eye
    cam.rotation_quaternion = look_quat(eye, target, roll)
    cam.keyframe_insert("location", frame=frame)
    cam.keyframe_insert("rotation_quaternion", frame=frame)
    if lens is not None:
        cam.data.lens = lens
        cam.data.keyframe_insert("lens", frame=frame)


def ease(t):
    t = np.clip(t, 0, 1)
    return t * t * (3 - 2 * t)


def spline_keys(keys, t):
    """Catmull-Rom through [(time, vec3)] at time t (seconds)."""
    ts = [k[0] for k in keys]
    P = [np.asarray(k[1], float) for k in keys]
    if t <= ts[0]:
        return P[0]
    if t >= ts[-1]:
        return P[-1]
    i = max(j for j in range(len(ts) - 1) if ts[j] <= t)
    u = (t - ts[i]) / (ts[i + 1] - ts[i])
    p0 = P[i - 1] if i > 0 else P[i] * 2 - P[i + 1]
    p1, p2 = P[i], P[i + 1]
    p3 = P[i + 2] if i + 2 < len(P) else P[i + 1] * 2 - P[i]
    return 0.5 * ((2 * p1) + (-p0 + p2) * u + (2 * p0 - 5 * p1 + 4 * p2 - p3) * u * u + (-p0 + 3 * p1 - 3 * p2 + p3) * u ** 3)


# ------------------------------------------------------------------------------------------------------------ gates
def gate_ring(centre, forward, radius, idx, colour=(1.0, 0.42, 0.03), strength=1.8):
    """Upright ring across the flight direction (square-ish tube plus a soft halo), like the game's gate rings."""
    bpy.ops.mesh.primitive_torus_add(major_radius=radius, minor_radius=max(0.6, radius * 0.022), major_segments=160, minor_segments=12)
    ring = bpy.context.active_object
    ring.name = f"Gate{idx}"
    fwd = Vector(forward).normalized()
    ring.rotation_mode = "QUATERNION"
    ring.rotation_quaternion = fwd.to_track_quat("Z", "Y")
    ring.location = centre
    m, b = new_material(f"M_Gate{idx}")
    em = b.n("ShaderNodeEmission", inputs={"Color": colour + (1,), "Strength": strength})
    out = b.n("ShaderNodeOutputMaterial")
    b.link((em, 0), (out, "Surface"))
    ring.data.materials.append(m)
    ring.visible_shadow = False
    # halo: a wider, faint, transparent ring
    bpy.ops.mesh.primitive_torus_add(major_radius=radius, minor_radius=max(2.0, radius * 0.08), major_segments=160, minor_segments=16)
    halo = bpy.context.active_object
    halo.name = f"GateHalo{idx}"
    halo.rotation_mode = "QUATERNION"
    halo.rotation_quaternion = ring.rotation_quaternion
    halo.location = centre
    hm, hb = new_material(f"M_GateHalo{idx}")
    lw = hb.n("ShaderNodeLayerWeight", inputs={"Blend": 0.5})
    fa = hb.math("POWER", (lw, "Facing"), 3.0)
    inv = hb.math("SUBTRACT", 1.0, fa)
    hem = hb.n("ShaderNodeEmission", inputs={"Color": colour + (1,), "Strength": strength * 0.25})
    tr = hb.n("ShaderNodeBsdfTransparent")
    mx = hb.n("ShaderNodeMixShader")
    hb.link(hb.math("MULTIPLY", inv, 0.3), (mx, 0))
    hb.link((tr, 0), (mx, 1))
    hb.link((hem, 0), (mx, 2))
    ho = hb.n("ShaderNodeOutputMaterial")
    hb.link((mx, 0), (ho, "Surface"))
    halo.data.materials.append(hm)
    halo.visible_shadow = False
    return ring, halo, em, hem


def gate_burst(ring, halo, em, hem, pass_frame, colour_pass=(0.35, 0.95, 1.0)):
    """Flash cyan-white and swell as the aircraft passes, then settle dim (passed)."""
    seq = [(pass_frame - 3, None, 1.0), (pass_frame, 3.0, 1.0), (pass_frame + 4, 2.2, 1.12), (pass_frame + 18, 0.35, 1.25)]
    base_col = tuple(em.inputs["Color"].default_value)
    for f, k, sc in seq:
        if k is None:
            em.inputs["Color"].default_value = base_col
            em.inputs["Color"].keyframe_insert("default_value", frame=f)
            hem.inputs["Color"].default_value = base_col
            hem.inputs["Color"].keyframe_insert("default_value", frame=f)
            for o in (ring, halo):
                o.scale = (1, 1, 1)
                o.keyframe_insert("scale", frame=f)
            continue
        em.inputs["Color"].default_value = colour_pass + (1,)
        em.inputs["Color"].keyframe_insert("default_value", frame=f)
        hem.inputs["Color"].default_value = colour_pass + (1,)
        hem.inputs["Color"].keyframe_insert("default_value", frame=f)
        em.inputs["Strength"].default_value = 1.8 * k
        em.inputs["Strength"].keyframe_insert("default_value", frame=f)
        hem.inputs["Strength"].default_value = 0.45 * k
        hem.inputs["Strength"].keyframe_insert("default_value", frame=f)
        for o in (ring, halo):
            o.scale = (sc, sc, 1)
            o.keyframe_insert("scale", frame=f)


# ------------------------------------------------------------------------------------------------------------ relay compound and scan
def _box(name, loc, size, mat, rot_z=0.0):
    bpy.ops.mesh.primitive_cube_add(size=1.0, location=loc)
    o = bpy.context.active_object
    o.name = name
    o.scale = size
    o.rotation_euler = (0, 0, rot_z)
    o.data.materials.append(mat)
    return o


def _cyl(name, loc, r, h, mat, verts=32):
    bpy.ops.mesh.primitive_cylinder_add(vertices=verts, radius=r, depth=h, location=(loc[0], loc[1], loc[2] + h / 2))
    o = bpy.context.active_object
    o.name = name
    o.data.materials.append(mat)
    return o


def simple_mat(name, base, rough=0.6, metal=0.0, emis=None, es=0.0):
    m, b = new_material(name)
    bs = b.n("ShaderNodeBsdfPrincipled", inputs={"Base Color": tuple(base) + (1,), "Roughness": rough, "Metallic": metal})
    tc = b.n("ShaderNodeTexCoord")
    nz = b.n("ShaderNodeTexNoise", inputs={"Scale": 2.5, "Detail": 6.0})
    b.link((tc, "Object"), (nz, "Vector"))
    col = b.mix(1.0, tuple(base) + (1,), (b.maprange((nz, "Fac"), 0.3, 0.7, 0.82, 1.08), 0), "MULTIPLY")
    b.link((col, 2), (bs, "Base Color"))
    if emis:
        bs.inputs["Emission Color"].default_value = tuple(emis) + (1,)
        bs.inputs["Emission Strength"].default_value = es
    out = b.n("ShaderNodeOutputMaterial")
    b.link((bs, 0), (out, "Surface"))
    return m


def relay_compound(centre, heading_deg=0.0):
    """Generic fictional relay site (as the game's placeholder: shelter, store, generator, mast with a dish), detailed for film.
    Returns (structures in tag order with their bounding boxes, mast object, root)."""
    root = bpy.data.objects.new("Relay", None)
    bpy.context.scene.collection.objects.link(root)
    root.location = centre
    root.rotation_euler = (0, 0, -math.radians(heading_deg))
    conc = simple_mat("M_Concrete", (0.36, 0.35, 0.33), 0.85)
    shell = simple_mat("M_Shelter", (0.42, 0.44, 0.40), 0.55, 0.3)
    dark = simple_mat("M_DarkMetal", (0.08, 0.085, 0.09), 0.4, 1.0)
    steel = simple_mat("M_Galv", (0.55, 0.56, 0.57), 0.35, 1.0)
    white = simple_mat("M_DishWhite", (0.78, 0.78, 0.76), 0.35)
    red = simple_mat("M_BeaconRed", (0.3, 0.0, 0.0), 0.4, emis=(1.0, 0.05, 0.02), es=25.0)
    objs = []
    pad = _box("Pad", (0, 0, -1.6), (34, 26, 3.8), conc)
    objs.append(pad)
    structures = []
    sh = _box("Shelter", (-8, 4, 1.6), (9, 5, 3.2), shell)
    _box("ShelterRoof", (-8, 4, 3.3), (9.4, 5.4, 0.2), dark)
    _box("ShelterDoor", (-8, 1.45, 1.1), (1.0, 0.1, 2.1), dark)
    for k in range(3):
        _box(f"Vent{k}", (-10.5 + k * 2.5, 6.55, 2.4), (1.2, 0.15, 0.6), steel)
    structures.append(("shelter", (-8, 4, 1.7), (9.6, 5.6, 3.6)))
    st = _box("Store", (-7, -6, 1.3), (6, 4, 2.6), shell)
    _box("StoreRoof", (-7, -6, 2.7), (6.3, 4.3, 0.18), dark)
    structures.append(("store", (-7, -6, 1.4), (6.6, 4.6, 2.9)))
    gen = _box("Generator", (2, -7, 1.0), (4.2, 2.2, 2.0), simple_mat("M_GenGreen", (0.12, 0.2, 0.12), 0.5, 0.2))
    _cyl("Exhaust", (3.6, -7, 2.0), 0.12, 1.2, dark, 12)
    _cyl("Tank", (6.5, -7.2, 0.0), 1.1, 2.0, steel)
    structures.append(("generator", (3.5, -7, 1.2), (8.2, 3.4, 2.6)))
    # lattice mast: four legs and cross bracing, dish and antennas on top
    H = 26.0
    legs = [(-1.2, -1.2), (1.2, -1.2), (1.2, 1.2), (-1.2, 1.2)]
    mx0, my0 = 8.0, 5.0
    for i, (lx, ly) in enumerate(legs):
        _cyl(f"Leg{i}", (mx0 + lx, my0 + ly, 0.0), 0.11, H, steel, 10)
    for lvl in range(0, int(H), 3):
        z = lvl + 1.5
        for i in range(4):
            a, c = legs[i], legs[(i + 1) % 4]
            p0 = Vector((mx0 + a[0], my0 + a[1], z - 1.5))
            p1 = Vector((mx0 + c[0], my0 + c[1], z + 1.5))
            d = p1 - p0
            bpy.ops.mesh.primitive_cylinder_add(vertices=6, radius=0.045, depth=d.length, location=(p0 + p1) / 2)
            br = bpy.context.active_object
            br.rotation_mode = "QUATERNION"
            br.rotation_quaternion = d.to_track_quat("Z", "Y")
            br.data.materials.append(steel)
            br.name = f"Brace{lvl}_{i}"
    _box("MastPlatform", (mx0, my0, H - 0.2), (3.4, 3.4, 0.15), steel)
    # dish
    bpy.ops.mesh.primitive_uv_sphere_add(segments=48, ring_count=24, radius=2.2, location=(0, 0, 0))
    dish = bpy.context.active_object
    dish.name = "Dish"
    bm_scale = (1.0, 1.0, 0.35)
    dish.scale = bm_scale
    import bmesh
    bpy.ops.object.mode_set(mode="EDIT")
    bm = bmesh.from_edit_mesh(dish.data)
    for v in [v for v in bm.verts if v.co.z > 0.05]:
        bm.verts.remove(v)
    bmesh.update_edit_mesh(dish.data)
    bpy.ops.object.mode_set(mode="OBJECT")
    sol = dish.modifiers.new("Solid", "SOLIDIFY")
    sol.thickness = 0.06
    dish.data.materials.append(white)
    dish.location = (mx0 + 1.9, my0, H + 1.6)
    dish.rotation_euler = (0, math.radians(-70), math.radians(15))
    _cyl("Feed", (mx0 + 2.6, my0, H + 1.3), 0.05, 1.0, dark, 8)
    for k, (ax, ay) in enumerate(((-1.0, -1.0), (1.0, 1.2), (-1.1, 1.0))):
        _cyl(f"Whip{k}", (mx0 + ax, my0 + ay, H), 0.03, 4.5 + k, dark, 6)
    _cyl("Beacon", (mx0, my0, H + 5.6), 0.14, 0.3, red, 12)
    structures.append(("mast", (mx0, my0, H / 2 + 2.5), (4.6, 4.6, H + 6.5)))
    # fence
    fpts = [(-17, -13), (17, -13), (17, 13), (-17, 13)]
    for i in range(4):
        a, c = Vector(fpts[i] + (0,)), Vector(fpts[(i + 1) % 4] + (0,))
        n = int((c - a).length / 3.0)
        for k in range(n + 1):
            p = a + (c - a) * (k / max(n, 1))
            _cyl(f"Post{i}_{k}", (p.x, p.y, 0.0), 0.04, 2.2, steel, 6)
        mid = (a + c) / 2
        for zr in (0.9, 2.1):
            _box(f"Mesh{i}_{zr}", (mid.x, mid.y, zr), ((c - a).length if i % 2 == 0 else 0.05, 0.05 if i % 2 == 0 else (c - a).length, 0.05), steel)
    for o in bpy.data.objects:
        if o.parent is None and o is not root and o.type == "MESH" and (o.name.startswith(("Pad", "Shelter", "Store", "Generator", "Exhaust", "Tank", "Leg", "Brace", "Mast", "Dish", "Feed", "Whip", "Beacon", "Post", "Mesh", "Vent"))):
            o.parent = root
    return structures, root


def tag_box(name, centre, size, root, colour=(0.3, 0.95, 1.0), strength=5.0):
    """Holographic corner-bracket box around a structure (scan tag)."""
    bpy.ops.mesh.primitive_cube_add(size=1.0, location=centre)
    o = bpy.context.active_object
    o.name = name
    o.scale = size
    o.parent = root
    wf = o.modifiers.new("Wire", "WIREFRAME")
    wf.thickness = 0.12
    wf.use_relative_offset = False
    m, b = new_material("M_" + name)
    em = b.n("ShaderNodeEmission", inputs={"Color": colour + (1,), "Strength": strength})
    out = b.n("ShaderNodeOutputMaterial")
    b.link((em, 0), (out, "Surface"))
    o.data.materials.append(m)
    o.visible_shadow = False
    # faint fill
    bpy.ops.mesh.primitive_cube_add(size=1.0, location=centre)
    f = bpy.context.active_object
    f.name = name + "_fill"
    f.scale = size
    f.parent = root
    fm, fb = new_material("M_" + name + "_fill")
    fe = fb.n("ShaderNodeEmission", inputs={"Color": colour + (1,), "Strength": 0.5})
    ft = fb.n("ShaderNodeBsdfTransparent")
    fx = fb.n("ShaderNodeMixShader", inputs={"Fac": 0.12})
    fb.link((ft, 0), (fx, 1))
    fb.link((fe, 0), (fx, 2))
    fo = fb.n("ShaderNodeOutputMaterial")
    fb.link((fx, 0), (fo, "Surface"))
    f.data.materials.append(fm)
    f.visible_shadow = False
    return o, f


def pop_in(objs, frame, dur=8):
    for o in objs:
        s = Vector(o.scale)
        o.scale = s * 0.001
        o.keyframe_insert("scale", frame=frame - 1)
        o.scale = s * 1.18
        o.keyframe_insert("scale", frame=frame + dur * 0.6)
        o.scale = s
        o.keyframe_insert("scale", frame=frame + dur)


def scan_fan(source_obj, colour=(0.3, 0.95, 1.0)):
    """A thin translucent fan of light from under the aircraft (the scan sweep)."""
    verts = [(0, 0, 0)]
    n = 24
    for i in range(n + 1):
        a = math.radians(-7 + 14 * i / n)
        verts.append((math.cos(a), math.sin(a), 0))
    faces = [(0, i + 1, i + 2) for i in range(n)]
    me = bpy.data.meshes.new("ScanFan")
    me.from_pydata(verts, [], faces)
    ob = bpy.data.objects.new("ScanFan", me)
    bpy.context.scene.collection.objects.link(ob)
    m, b = new_material("M_ScanFan")
    tc = b.n("ShaderNodeTexCoord")
    sep = b.n("ShaderNodeSeparateXYZ")
    b.link((tc, "Object"), (sep, 0))
    dist = b.n("ShaderNodeVectorMath", operation="LENGTH")
    b.link((tc, "Object"), (dist, 0))
    fall = b.maprange((dist, "Value"), 0.0, 1.0, 0.1, 0.01)
    em = b.n("ShaderNodeEmission", inputs={"Color": colour + (1,), "Strength": 6.0})
    tr = b.n("ShaderNodeBsdfTransparent")
    mx = b.n("ShaderNodeMixShader")
    b.link(fall, (mx, 0))
    b.link((tr, 0), (mx, 1))
    b.link((em, 0), (mx, 2))
    out = b.n("ShaderNodeOutputMaterial")
    b.link((mx, 0), (out, "Surface"))
    me.materials.append(m)
    ob.visible_shadow = False
    ob.rotation_mode = "QUATERNION"
    return ob


def ground_pulse(centre, frame, radius=40.0, colour=(0.3, 0.95, 1.0), dur=24, name="Pulse"):
    bpy.ops.mesh.primitive_torus_add(major_radius=1.0, minor_radius=0.02, major_segments=128, minor_segments=8, location=centre)
    o = bpy.context.active_object
    o.name = name
    m, b = new_material("M_" + name)
    em = b.n("ShaderNodeEmission", inputs={"Color": colour + (1,), "Strength": 0.0})
    out = b.n("ShaderNodeOutputMaterial")
    b.link((em, 0), (out, "Surface"))
    o.data.materials.append(m)
    o.visible_shadow = False
    o.scale = (0.001, 0.001, 0.001)
    o.keyframe_insert("scale", frame=frame - 1)
    o.keyframe_insert("scale", frame=frame + dur + 1)
    o.scale = (1, 1, 1)
    o.keyframe_insert("scale", frame=frame)
    em.inputs["Strength"].default_value = 0.0
    em.inputs["Strength"].keyframe_insert("default_value", frame=frame - 1)
    em.inputs["Strength"].default_value = 30.0
    em.inputs["Strength"].keyframe_insert("default_value", frame=frame)
    o.scale = (radius, radius, radius * 0.6)
    o.keyframe_insert("scale", frame=frame + dur)
    em.inputs["Strength"].default_value = 0.0
    em.inputs["Strength"].keyframe_insert("default_value", frame=frame + dur)
    return o


# ------------------------------------------------------------------------------------------------------------ pad (parked shots)
def landing_pad(centre, radius=11.0):
    m, b = new_material("M_Pad")
    tc = b.n("ShaderNodeTexCoord")
    sep = b.n("ShaderNodeSeparateXYZ")
    b.link((tc, "Object"), (sep, 0))
    r = b.n("ShaderNodeVectorMath", operation="LENGTH")
    b.link((tc, "Object"), (r, 0))
    ring1 = b.math("MULTIPLY", b.maprange((r, "Value"), 0.78, 0.8), b.maprange((r, "Value"), 0.86, 0.84))
    ring2 = b.math("MULTIPLY", b.maprange((r, "Value"), 0.93, 0.94), b.maprange((r, "Value"), 0.97, 0.96))
    paint_m = b.math("MAXIMUM", ring1, ring2)
    nz = b.n("ShaderNodeTexNoise", inputs={"Scale": 0.8, "Detail": 10.0})
    b.link((tc, "Object"), (nz, "Vector"))
    conc = b.mix(1.0, (0.32, 0.31, 0.29, 1), (b.maprange((nz, "Fac"), 0.3, 0.7, 0.7, 1.15), 0), "MULTIPLY")
    col = b.mix(paint_m, (conc, 2), (0.85, 0.6, 0.08, 1))
    bs = b.n("ShaderNodeBsdfPrincipled", inputs={"Roughness": 0.8})
    b.link((col, 2), (bs, "Base Color"))
    bump = b.n("ShaderNodeBump", inputs={"Strength": 0.25, "Distance": 0.02})
    nf = b.n("ShaderNodeTexNoise", inputs={"Scale": 9.0, "Detail": 8.0})
    b.link((tc, "Object"), (nf, "Vector"))
    b.link((nf, "Fac"), (bump, "Height"))
    b.link((bump, "Normal"), (bs, "Normal"))
    out = b.n("ShaderNodeOutputMaterial")
    b.link((bs, 0), (out, "Surface"))
    bpy.ops.mesh.primitive_cylinder_add(vertices=96, radius=radius, depth=6.0, location=(centre[0], centre[1], centre[2] - 2.9))
    pad = bpy.context.active_object
    pad.name = "Pad"
    pad.data.materials.append(m)
    # the paint rings are in object space: scale the texture to the radius
    tcn = [n for n in m.node_tree.nodes if n.type == "TEX_COORD"][0]
    mp = b.n("ShaderNodeMapping", inputs={"Scale": (1 / radius, 1 / radius, 1 / radius)})
    m.node_tree.links.new(tcn.outputs["Object"], mp.inputs[0])
    m.node_tree.links.new(mp.outputs[0], r.inputs[0])
    return pad


# ------------------------------------------------------------------------------------------------------------ ray casts
def ground_at(x, y, top=12000.0):
    dg = bpy.context.evaluated_depsgraph_get()
    hit, loc, *_ = bpy.context.scene.ray_cast(dg, Vector((x, y, top)), Vector((0, 0, -1)))
    return loc.z if hit else None
