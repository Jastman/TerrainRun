"""Build one cinematic shot from shots.json and render it (Blender 5.3, Cycles, OptiX).

  blender -b --factory-startup -P cine_render.py -- <shot_id> [--still <frame>] [--preview] [--samples N] [--res WxH] [--frames a-b] [--save-blend]

Frames go to Saved/GroundTruth/Cinematic/renders/<shot_id>/f_####.png (existing frames are skipped, so a stopped render resumes).
--still writes one frame to renders/_stills/<shot_id>_<frame>.png. --preview renders at 960x540 with few samples.

Shot kinds (see shots.json):
  terrain  a location's terrain, optionally an aircraft on a path, gates, the relay compound with a scan, a parked aircraft on a pad.
  globe    the mission-select globe: Sentinel-2 Earth, atmosphere, mission pins, a camera push toward one of them.
Camera modes: chase, front, flyby, side, orbit, keys (pan / establishing), hold.
"""
import json
import math
import os
import sys
import time

import bpy
import numpy as np
from mathutils import Quaternion, Vector

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import cine_kit as K  # noqa: E402

argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
SHOT_ID = argv[0]


def opt(name, default=None, cast=str):
    if name in argv:
        i = argv.index(name)
        if i + 1 < len(argv) and not argv[i + 1].startswith("--"):
            return cast(argv[i + 1])
        return True
    return default


SHOTS = json.load(open(os.path.join(K.HERE, "shots.json"), encoding="utf-8-sig"))
DEFAULTS = SHOTS.get("defaults", {})
shot = dict(DEFAULTS, **[s for s in SHOTS["shots"] if s["id"] == SHOT_ID][0])
PREVIEW = bool(opt("--preview", False))
STILL = opt("--still", None, int)
FPS = shot.get("fps", 30)
NF = int(round(shot["seconds"] * FPS))
W, H = (960, 540) if PREVIEW else tuple(int(v) for v in opt("--res", shot.get("res", "2560x1440")).split("x"))
SAMPLES = opt("--samples", 24 if PREVIEW else shot.get("samples", 128), int)
OUT = os.path.join(K.REPO, "Saved", "GroundTruth", "Cinematic", "renders", SHOT_ID + ("_preview" if PREVIEW else ""))
t_start = time.time()

sc = K.reset()
sc.frame_start, sc.frame_end = 1, NF
K.setup_render(sc, W, H, FPS, SAMPLES, motion_blur=shot.get("motion_blur", True), shutter=shot.get("shutter", 0.5), preview=PREVIEW,
               exposure=shot.get("exposure", 0.0), bloom=shot.get("bloom", 0.3), bloom_thr=shot.get("bloom_thr", 1.2))
sun = shot.get("sun", {"az": 140, "el": 20})
sun_dir = K.sun_vector(sun["az"], sun["el"])
haze = dict(shot.get("haze", {}))
haze.setdefault("sun_dir", tuple(sun_dir))


def ensure_clear(eye, clear):
    g = K.ground_at(eye[0], eye[1])
    if g is not None and eye[2] < g + clear:
        eye = Vector((eye[0], eye[1], g + clear))
    return eye


# ======================================================================================================== globe
def build_globe():
    R = 6371.0  # km units
    K.setup_sky(sc, sun["az"], sun["el"], strength=0.0)
    w = sc.world.node_tree
    w.nodes.clear()
    b = K.NB(w)
    # stars: sparse voronoi points
    tc = b.n("ShaderNodeTexCoord")
    vor = b.n("ShaderNodeTexVoronoi", inputs={"Scale": 900.0})
    b.link((tc, "Generated"), (vor, "Vector"))
    st = b.maprange((vor, "Distance"), 0.0, 0.03, 1.0, 0.0)
    st = b.math("POWER", st, 6.0)
    bg = b.n("ShaderNodeBackground")
    b.link(b.math("MULTIPLY", st, 0.6), (bg, "Strength"))
    bg.inputs["Color"].default_value = (0.8, 0.85, 1.0, 1)
    out = b.n("ShaderNodeOutputWorld")
    b.link((bg, 0), (out, "Surface"))
    # sun lamp
    ld = bpy.data.lights.new("Sun", "SUN")
    ld.energy = 4.5
    ld.angle = math.radians(0.53)
    lo = bpy.data.objects.new("Sun", ld)
    sc.collection.objects.link(lo)
    lo.rotation_mode = "QUATERNION"
    lo.rotation_quaternion = (-sun_dir).to_track_quat("-Z", "Y")
    # earth
    bpy.ops.mesh.primitive_uv_sphere_add(segments=256, ring_count=128, radius=R)
    earth = bpy.context.active_object
    earth.name = "Earth"
    earth.data.shade_smooth()
    m, mb = K.new_material("M_Earth")
    ot = mb.n("ShaderNodeTexCoord")
    nrm = mb.n("ShaderNodeVectorMath", operation="NORMALIZE")
    mb.link((ot, "Object"), (nrm, 0))
    sep = mb.n("ShaderNodeSeparateXYZ")
    mb.link((nrm, 0), (sep, 0))
    lon = mb.math("ARCTAN2", (sep, 1), (sep, 0))
    lat = mb.math("ARCSINE", (sep, 2))
    u = mb.math("MULTIPLY_ADD", lon, 1.0 / (2 * math.pi), 0.5)
    v = mb.math("MULTIPLY_ADD", lat, 1.0 / math.pi, 0.5)
    cv = mb.n("ShaderNodeCombineXYZ")
    mb.link(u, (cv, 0))
    mb.link(v, (cv, 1))
    img = mb.n("ShaderNodeTexImage", interpolation="Cubic", extension="REPEAT")
    img.image = K.load_image(os.path.join(K.DATA, "globe.png"))
    mb.link((cv, 0), (img, "Vector"))
    hs = mb.n("ShaderNodeHueSaturation", inputs={"Saturation": 1.15, "Value": 1.05})
    mb.link((img, "Color"), (hs, "Color"))
    lum = mb.n("ShaderNodeRGBToBW")
    mb.link((img, "Color"), (lum, 0))
    sepc = mb.n("ShaderNodeSeparateColor")
    mb.link((img, "Color"), (sepc, 0))
    # ocean: dark and bluer than red -> glossy (sun glint)
    bl = mb.math("SUBTRACT", (sepc, 2), (sepc, 0))
    water = mb.math("MULTIPLY", mb.maprange((lum, 0), 0.09, 0.04), mb.maprange(bl, -0.005, 0.02), clamp=True)
    bs = mb.n("ShaderNodeBsdfPrincipled", inputs={"Specular IOR Level": 0.35})
    oc = mb.mix(1.0, (hs, 0), (0.6, 0.8, 1.0, 1), "MULTIPLY")
    col = mb.mix(water, (hs, 0), (oc, 2))
    mb.link((col, 2), (bs, "Base Color"))
    mb.link(mb.maprange(water, 0.0, 1.0, 0.85, 0.42), (bs, "Roughness"))
    eo = mb.n("ShaderNodeOutputMaterial")
    mb.link((bs, 0), (eo, "Surface"))
    earth.data.materials.append(m)
    # clouds: a thin procedural layer
    bpy.ops.mesh.primitive_uv_sphere_add(segments=256, ring_count=128, radius=R + 9.0)
    cl = bpy.context.active_object
    cl.name = "Clouds"
    cl.data.shade_smooth()
    cm, cb = K.new_material("M_Clouds")
    ct = cb.n("ShaderNodeTexCoord")
    n1 = cb.n("ShaderNodeTexNoise", inputs={"Scale": 3.2, "Detail": 14.0, "Roughness": 0.62, "Distortion": 0.4})
    cb.link((ct, "Object"), (n1, "Vector"))
    # keep tropics and poles a little clearer, scale noise by object coord / R
    mp = cb.n("ShaderNodeMapping", inputs={"Scale": (1 / R, 1 / R, 1 / R)})
    cb.link((ct, "Object"), (mp, 0))
    cb.link((mp, 0), (n1, "Vector"))
    cov = cb.maprange((n1, "Fac"), 0.55, 0.74)
    cd = cb.n("ShaderNodeBsdfDiffuse", inputs={"Color": (0.95, 0.95, 0.97, 1)})
    ctr = cb.n("ShaderNodeBsdfTransparent")
    cmx = cb.n("ShaderNodeMixShader")
    cb.link(cb.math("MULTIPLY", cov, shot.get("clouds", 0.75)), (cmx, 0))
    cb.link((ctr, 0), (cmx, 1))
    cb.link((cd, 0), (cmx, 2))
    co = cb.n("ShaderNodeOutputMaterial")
    cb.link((cmx, 0), (co, "Surface"))
    cl.data.materials.append(cm)
    # atmosphere rim
    bpy.ops.mesh.primitive_uv_sphere_add(segments=192, ring_count=96, radius=R * 1.018)
    at = bpy.context.active_object
    at.name = "Atmosphere"
    at.data.shade_smooth()
    am, ab = K.new_material("M_Atmos")
    lw = ab.n("ShaderNodeLayerWeight", inputs={"Blend": 0.1})
    rim = ab.math("POWER", (lw, "Facing"), 3.5)
    # only on the lit side: dot(normal, sun)
    gm = ab.n("ShaderNodeNewGeometry")
    dt = ab.n("ShaderNodeVectorMath", operation="DOT_PRODUCT")
    ab.link((gm, "Normal"), (dt, 0))
    dt.inputs[1].default_value = tuple(sun_dir)
    lit = ab.maprange((dt, "Value"), -0.25, 0.35, 0.03, 1.0)
    ae = ab.n("ShaderNodeEmission", inputs={"Color": (0.32, 0.55, 1.0, 1), "Strength": 2.2})
    atr = ab.n("ShaderNodeBsdfTransparent")
    amx = ab.n("ShaderNodeAddShader")
    ab.link(ab.math("MULTIPLY", rim, lit), (ae, "Strength"))
    ab.link((atr, 0), (amx, 0))
    ab.link((ae, 0), (amx, 1))
    ao = ab.n("ShaderNodeOutputMaterial")
    ab.link((amx, 0), (ao, "Surface"))
    at.data.materials.append(am)
    at.visible_shadow = False
    # mission pins
    ms = json.load(open(K.MISSIONS, encoding="utf-8"))["missions"]
    pins = {}
    for mm in ms:
        if mm.get("synthetic") or mm["mission_id"] in ("real_petrel_milford", "real_petrel_hells"):
            continue
        la, lo_ = math.radians(mm["origin"]["lat"]), math.radians(mm["origin"]["lon"])
        nvec = Vector((math.cos(la) * math.cos(lo_), math.cos(la) * math.sin(lo_), math.sin(la)))
        sel = mm["mission_id"] == shot.get("pin")
        col_ = (1.0, 0.55, 0.08) if not sel else (1.0, 0.8, 0.35)
        bpy.ops.mesh.primitive_cylinder_add(vertices=16, radius=6.0 if sel else 4.0, depth=320.0 if sel else 200.0)
        beam = bpy.context.active_object
        beam.rotation_mode = "QUATERNION"
        beam.rotation_quaternion = nvec.to_track_quat("Z", "Y")
        beam.location = nvec * (R + (160.0 if sel else 100.0))
        pm, pb = K.new_material("M_Pin_" + mm["mission_id"])
        pe = pb.n("ShaderNodeEmission", inputs={"Color": col_ + (1,), "Strength": 40.0 if sel else 18.0})
        pt = pb.n("ShaderNodeBsdfTransparent")
        tcp = pb.n("ShaderNodeTexCoord")
        sz = pb.n("ShaderNodeSeparateXYZ")
        pb.link((tcp, "Generated"), (sz, 0))
        fa = pb.maprange((sz, 2), 0.0, 1.0, 1.0, 0.0)
        px = pb.n("ShaderNodeMixShader")
        pb.link(fa, (px, 0))
        pb.link((pt, 0), (px, 1))
        pb.link((pe, 0), (px, 2))
        po = pb.n("ShaderNodeOutputMaterial")
        pb.link((px, 0), (po, "Surface"))
        beam.data.materials.append(pm)
        beam.visible_shadow = False
        # base ring, pulsing
        bpy.ops.mesh.primitive_torus_add(major_radius=1.0, minor_radius=0.06, major_segments=96, minor_segments=8)
        ring = bpy.context.active_object
        ring.rotation_mode = "QUATERNION"
        ring.rotation_quaternion = nvec.to_track_quat("Z", "Y")
        ring.location = nvec * (R + 1.0)
        ring.data.materials.append(pm)
        ring.visible_shadow = False
        period = 45
        for f0 in range(-period, NF + period, period):
            ring.scale = (8, 8, 8)
            ring.keyframe_insert("scale", frame=f0)
            ring.scale = (90 if sel else 60,) * 3
            ring.keyframe_insert("scale", frame=f0 + period - 1)
        K.linear(ring)
        pins[mm["mission_id"]] = nvec
    return R, pins


def globe_camera(R, pins):
    cam = K.make_camera(lens=shot.get("lens", 35.0), clip_end=200000.0)
    cam.data.clip_start = 1.0
    tgt = pins.get(shot.get("pin"), Vector((0, 0, 1)))
    c = shot["cam"]
    a0, a1 = math.radians(c.get("lon_offset0", 70.0)), math.radians(c.get("lon_offset1", 0.0))
    d0, d1 = c.get("dist0", 26000.0), c.get("dist1", 2200.0)
    tilt0, tilt1 = math.radians(c.get("tilt0", 15.0)), math.radians(c.get("tilt1", 35.0))
    up = Vector((0, 0, 1))
    east = up.cross(tgt).normalized()
    north = tgt.cross(east).normalized()
    for f in range(1, NF + 1):
        t = (f - 1) / max(NF - 1, 1)
        e = K.ease(t) if c.get("ease", True) else t
        a = a0 + (a1 - a0) * e
        dist = d0 * (d1 / d0) ** e     # exponential zoom keeps the push even
        tilt = tilt0 + (tilt1 - tilt0) * e
        # direction from the target's meridian rotated by a about the polar axis
        base = Quaternion(up, -a) @ tgt
        look = Quaternion(up, -a * 0.85) @ tgt * R
        side = up.cross(base).normalized()
        eye_dir = (Quaternion(side, -tilt) @ base).normalized()
        eye = eye_dir * (R + dist)
        K.key_camera(cam, f, eye, look.lerp(tgt * R, float(e)))
    return cam


# ======================================================================================================== terrain
def build_terrain():
    loc = K.Loc(shot["loc"])
    K.set_sky_params(sun["az"], sun["el"], shot.get("sky", 0.05), shot.get("aerosol", 1.4))
    step = 2 if PREVIEW else shot.get("step", 1)
    loc.build(step=step, wide_step=2 if PREVIEW else 1, img_sat=shot.get("sat", 1.12), img_gamma=shot.get("gamma", 1.0),
              rock=shot.get("rock", 0.6), water=shot.get("water", True), ocean=shot.get("ocean"), detail=shot.get("detail", 1.0), haze=haze,
              relief=shot.get("relief", 0.0), steep=tuple(shot.get("steep", (0.45, 0.72))))
    K.setup_sky(sc, sun["az"], sun["el"], strength=shot.get("sky", 0.05), aerosol=shot.get("aerosol", 1.4))
    return loc


def path_for(loc, spec):
    """Control points (ENU) for the aircraft path."""
    if "route" in spec:
        air, grd, s = loc.route(spec["route"])
        pts = air.copy()
        pts[:, 2] += spec.get("raise", 0.0)
        if "agl" in spec:
            pts[:, 2] = np.maximum(pts[:, 2], grd[:, 2] + spec["agl"]) if spec.get("agl_min_only") else grd[:, 2] + spec["agl"]
        return pts[::max(1, spec.get("decimate", 3))]
    if "circle" in spec:
        c = spec["circle"]
        ctr = loc.relay(c["around"]) if isinstance(c["around"], str) else Vector((c["around"][0], c["around"][1], 0))
        g = float(loc.ground_enu(ctr.x, ctr.y))
        a = np.radians(c.get("deg0", 0.0) + np.arange(0, 360 * c.get("turns", 1.5) + 1, 10) * (1 if c.get("ccw", True) else -1))
        pts = np.stack([ctr.x + c["radius"] * np.cos(a), ctr.y + c["radius"] * np.sin(a), np.full(len(a), g + c.get("agl", 80.0))], -1)
        return pts
    if "valley" in spec:
        v = spec["valley"]
        pts = loc.valley(v["from"], v["to"], v.get("band", 1200.0), v.get("agl", 150.0), smooth_m=v.get("smooth", 900.0))
        return loc.lift(pts, spec.get("clear", 40.0), smooth=9)
    if "points" in spec:
        pts = []
        for p in spec["points"]:
            e, n, agl = p
            g = loc.ground_enu(e, n)
            pts.append((e, n, float(g) + agl))
        pts = np.array(pts)
        if spec.get("clear", 25.0) > 0:
            pts = loc.lift(pts, spec.get("clear", 25.0))
        return pts
    raise SystemExit("path needs route or points")


def gates_for(loc, mission, path, ac_pos, frames):
    out = []
    for g in loc.gates(mission):
        ring, halo, em, hem = K.gate_ring(g["centre"], g["forward"], g["radius"] * shot.get("gate_scale", 1.0), g["id"])
        if ac_pos is not None:
            d = np.linalg.norm(ac_pos - np.array(g["centre"][:]), axis=1)
            i = int(np.argmin(d))
            if d[i] < g["radius"] * 1.5 and 0 < i < len(ac_pos) - 1:
                K.gate_burst(ring, halo, em, hem, frames[i])
        out.append(g)
    return out


def terrain_shot():
    loc = build_terrain()
    ac = None
    pos = quats = None
    frames = list(range(1, NF + 1))
    spec = shot.get("aircraft")
    if spec:
        ac = K.Aircraft(spec["name"], gear=spec.get("gear", False), plume=spec.get("plume", 0.6), lights=spec.get("lights", 1.0))
        if "path" in spec:
            P = K.Path(path_for(loc, spec["path"]))
            speed = spec["path"].get("speed", K.CRUISE[spec["name"]])
            s0 = spec["path"].get("s0", 0.0)
            if s0 < 0:
                s0 = P.length + s0
            pos, quats, _ = K.flight(P, ac.kind, s0, speed, NF, FPS, bank_gain=spec["path"].get("bank_gain", 1.0))
            for i, f in enumerate(frames):
                ac.pose_at(f, Vector(pos[i].tolist()), quats[i])
            K.linear(ac.root)
            log_path = (P.length, s0, speed)
            K.log("path length", round(P.length), "s0", s0, "speed", speed, "start", pos[0].round(1).tolist(), "end", pos[-1].round(1).tolist())
        elif "parked" in spec:
            pk = spec["parked"]
            e, n = pk["at"]
            ring = np.linspace(0, 2 * np.pi, 24, endpoint=False)
            rr = pk.get("pad_radius", 11.0)
            g = float(np.max(loc.ground_enu(np.r_[e, e + rr * np.cos(ring)], np.r_[n, n + rr * np.sin(ring)])))   # pad top level with the highest ground under it
            pad = K.landing_pad((e, n, g + 0.1), pk.get("pad_radius", 11.0))
            ac.root.location = (e, n, g + 0.1 - ac.zmin)
            ac.root.rotation_quaternion = Quaternion((0, 0, 1), math.radians(90 - pk.get("heading", 0.0)))
            pos = np.array([[e, n, g + 0.1 - ac.zmin]] * NF)
            quats = [ac.root.rotation_quaternion.copy()] * NF
        if ac.props:
            ac.animate_props(1, NF)
    if shot.get("gates") and pos is not None:
        gates_for(loc, shot["gates"], None, pos, frames)
    scan = shot.get("scan")
    structs = None
    if scan:
        centre = loc.relay(scan["mission"])
        g = K.ground_at(centre.x, centre.y)
        if g is not None:
            centre.z = g
        structs, relay_root = K.relay_compound(centre, scan.get("heading", 0.0))
        tag_frames = scan.get("tag_frames", [int(NF * 0.25), int(NF * 0.42), int(NF * 0.58), int(NF * 0.78)])
        for k, (nm, c, sz) in enumerate(structs):
            col = (0.3, 0.95, 1.0) if nm != "mast" else (1.0, 0.75, 0.25)
            wire, fill = K.tag_box("Tag_" + nm, c, tuple(s * 1.08 for s in sz), relay_root, col)
            K.pop_in([wire, fill], tag_frames[min(k, len(tag_frames) - 1)])
            wc = relay_root.matrix_world @ Vector(c)
            K.ground_pulse((wc.x, wc.y, centre.z + 0.3), tag_frames[min(k, len(tag_frames) - 1)], radius=18 if nm != "mast" else 45, colour=col, name="Pulse_" + nm)
        if ac is not None and pos is not None and scan.get("fan", True):
            fan = K.scan_fan(ac.root)
            for i, f in enumerate(frames):
                src = Vector(pos[i].tolist()) + Vector((0, 0, -1.0))
                tg = centre + Vector((math.sin(f * 0.21) * 8.0, math.cos(f * 0.17) * 6.0, 6.0))
                d = tg - src
                fan.location = src
                fan.rotation_quaternion = d.to_track_quat("X", "Z")
                fan.scale = (d.length, min(d.length * 0.6, 40.0), 1)
                fan.keyframe_insert("location", frame=f)
                fan.keyframe_insert("rotation_quaternion", frame=f)
                fan.keyframe_insert("scale", frame=f)
        shot.setdefault("_scan_centre", centre)
    camera(loc, ac, pos, quats, frames)


def camera(loc, ac, pos, quats, frames):
    c = shot["cam"]
    mode = c["mode"]
    cam = K.make_camera(lens=c.get("lens", 35.0), fstop=c.get("fstop"), focus=ac.root if (ac and c.get("fstop")) else None)
    clear = c.get("clear", 4.0)
    eyes, tgts, rolls = [], [], []
    if mode in ("chase", "front", "side"):
        # offsets in the aircraft's heading frame (not rolled); lag smooths the follow
        hd = []
        for q in quats:
            f = q @ Vector((1, 0, 0))
            hd.append(math.atan2(f.y, f.x))
        hd = K.lowpass(np.unwrap(hd), c.get("yaw_follow", 0.15))
        for i in range(len(frames)):
            p = Vector(pos[i].tolist())
            t = i / max(len(frames) - 1, 1)
            Q = Quaternion((0, 0, 1), hd[i])
            if mode == "chase":
                off = Vector((-c.get("back", 25.0), c.get("side", 6.0), c.get("up", 4.0)))
                off2 = Vector((-c.get("back1", c.get("back", 25.0)), c.get("side1", c.get("side", 6.0)), c.get("up1", c.get("up", 4.0))))
            elif mode == "front":
                off = Vector((c.get("ahead", 30.0), c.get("side", 0.0), c.get("up", 2.0)))
                off2 = Vector((c.get("ahead1", c.get("ahead", 30.0)), c.get("side1", c.get("side", 0.0)), c.get("up1", c.get("up", 2.0))))
            else:
                off = Vector((c.get("along", 0.0), c.get("side", 80.0), c.get("up", 10.0)))
                off2 = Vector((c.get("along1", c.get("along", 0.0)), c.get("side1", c.get("side", 80.0)), c.get("up1", c.get("up", 10.0))))
            o = off.lerp(off2, float(K.ease(t)))
            eyes.append(p + Q @ o)
            tgts.append(p + Q @ Vector((c.get("look_ahead", 4.0), 0, c.get("look_up", 0.5))))
            rolls.append(c.get("dutch", 0.0))
    elif mode == "flyby":
        # fixed (or slowly drifting) camera beside the path; aircraft passes close, camera pans with a little lag
        i_mid = int(len(frames) * c.get("pass_at", 0.5))
        p_mid = Vector(pos[i_mid].tolist())
        f = quats[i_mid] @ Vector((1, 0, 0))
        f.z = 0
        f.normalize()
        right = Vector((f.y, -f.x, 0))
        base = p_mid + right * c.get("side", 25.0) + Vector((0, 0, c.get("up", 3.0))) + f * c.get("along", 0.0)
        drift = Vector(c.get("drift", (0, 0, 0)))
        tg = None
        for i in range(len(frames)):
            t = i / max(len(frames) - 1, 1)
            eye = base + drift * (t - 0.5)
            want = Vector(pos[i].tolist())
            tg = want if tg is None else tg.lerp(want, c.get("pan_follow", 0.55))
            eyes.append(eye)
            tgts.append(tg)
            rolls.append(c.get("dutch", 0.0))
    elif mode == "orbit":
        ctr = Vector(c.get("centre", (0, 0, 0)))
        if c.get("on") == "aircraft" and pos is not None:
            ctr = Vector(pos[0].tolist())
        if c.get("on") == "scan":
            ctr = shot["_scan_centre"].copy()
        ctr += Vector((0, 0, c.get("look_up", 1.0)))
        a0 = math.radians(c.get("start_deg", 0.0))
        rate = math.radians(c.get("deg", 90.0)) / max(len(frames) - 1, 1)
        for i in range(len(frames)):
            t = i / max(len(frames) - 1, 1)
            a = a0 + rate * i
            r = c.get("radius", 20.0) + (c.get("radius1", c.get("radius", 20.0)) - c.get("radius", 20.0)) * K.ease(t)
            hgt = c.get("height", 3.0) + (c.get("height1", c.get("height", 3.0)) - c.get("height", 3.0)) * K.ease(t)
            eye = ctr + Vector((math.cos(a) * r, math.sin(a) * r, hgt))
            eyes.append(eye)
            tgts.append(ctr)
            rolls.append(c.get("dutch", 0.0))
    elif mode == "peak":
        # slow arc around the highest summit near (e, n): radius, height relative to the summit, sweep in degrees
        pk = Vector(loc.peak(c.get("e", 0.0), c.get("n", 0.0), c.get("search", 4000.0)).tolist())
        K.log("peak", [round(v) for v in pk])
        a0 = math.radians(c.get("start_deg", 0.0))
        sweep = math.radians(c.get("deg", 20.0))
        for i in range(len(frames)):
            t = i / max(len(frames) - 1, 1)
            a = a0 + sweep * float(K.ease(t) * 0.3 + t * 0.7)
            r = c.get("radius", 5000.0) + (c.get("radius1", c.get("radius", 5000.0)) - c.get("radius", 5000.0)) * t
            dz = c.get("dz", -300.0) + (c.get("dz1", c.get("dz", -300.0)) - c.get("dz", -300.0)) * t
            eyes.append(pk + Vector((math.cos(a) * r, math.sin(a) * r, dz)))
            tgts.append(pk + Vector((0, 0, c.get("look_dz", -250.0))))
            rolls.append(c.get("dutch", 0.0))
    elif mode == "keys":
        # establishing / pan: keys [t, [e, n, agl or abs], [look e, n, agl]]; heights relative to the ground below when "agl"
        keys_e, keys_t = [], []
        for k in c["keys"]:
            t, eye, look = k[0], k[1], k[2]
            ge = float(loc.ground_enu(eye[0], eye[1])) if c.get("agl", True) else 0.0
            gl = float(loc.ground_enu(look[0], look[1])) if c.get("look_agl", True) else 0.0
            keys_e.append((t, (eye[0], eye[1], ge + eye[2])))
            keys_t.append((t, (look[0], look[1], gl + look[2])))
        for i in range(len(frames)):
            t = i / FPS
            eyes.append(Vector(K.spline_keys(keys_e, t).tolist()))
            tgts.append(Vector(K.spline_keys(keys_t, t).tolist()))
            rolls.append(c.get("dutch", 0.0))
        if c.get("aircraft_look") and pos is not None:
            tgts = [Vector(pos[i].tolist()).lerp(tgts[i], c.get("aircraft_look_mix", 0.0)) for i in range(len(frames))]
    for i, f in enumerate(frames):
        eye = ensure_clear(eyes[i], clear)
        K.key_camera(cam, f, eye, tgts[i], rolls[i])
    if c.get("focus_dist"):
        cam.data.dof.use_dof = True
        cam.data.dof.focus_distance = c["focus_dist"]
        cam.data.dof.aperture_fstop = c.get("fstop", 8.0)
    K.linear(cam)
    K.set_sky_altitude(sc, float(np.mean([e.z for e in eyes])))
    if ac is not None and pos is not None:
        d = [(Vector(pos[i].tolist()) - eyes[i]).length for i in range(len(frames))]
        K.log("camera-aircraft distance min/max", round(min(d), 1), round(max(d), 1))


# ======================================================================================================== run
if shot["kind"] == "globe":
    R, pins = build_globe()
    globe_camera(R, pins)
else:
    terrain_shot()
K.log("built in", round(time.time() - t_start, 1), "s")
for _n in (opt("--hide", "") or "").split(","):
    if _n and _n in bpy.data.objects:
        bpy.data.objects[_n].hide_render = True

if opt("--save-blend", False):
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(K.REPO, "Saved", "GroundTruth", "Cinematic", SHOT_ID + ".blend"))

if STILL:
    d = os.path.join(K.REPO, "Saved", "GroundTruth", "Cinematic", "renders", "_stills")
    os.makedirs(d, exist_ok=True)
    sc.frame_set(STILL)
    sc.render.filepath = os.path.join(d, f"{SHOT_ID}_{STILL:04d}{'_p' if PREVIEW else ''}.png")
    t0 = time.time()
    bpy.ops.render.render(write_still=True)
    K.log("still", sc.render.filepath, "in", round(time.time() - t0, 1), "s")
else:
    os.makedirs(OUT, exist_ok=True)
    rng = opt("--frames", None)
    a, b = (int(x) for x in rng.split("-")) if rng else (1, NF)
    for f in range(a, b + 1):
        fp = os.path.join(OUT, f"f_{f:04d}.png")
        if os.path.exists(fp):
            continue
        sc.frame_set(f)
        sc.render.filepath = fp
        t0 = time.time()
        bpy.ops.render.render(write_still=True)
        K.log(f"frame {f}/{NF} {time.time() - t0:.1f}s")
    K.log("done", SHOT_ID, "total", round(time.time() - t_start, 1), "s")
