"""Optional gates on the best line of a valley run (schema `groundtruth.gates/1`).

A gate is a sphere of `radius_m` (18 m for PETREL, as the old racer's gate) at a point of the best line. Missing a gate never
ends a run; it only costs points. Everything here is ILLUSTRATIVE design data on a generic fictional mission.

Pass test (the old project's `SegmentPassesGate`, `FOBApp_DroneFlightModel.cpp`, read only): a path segment From -> To
passes a gate with centre C and radius R when the closest approach of the SEGMENT to C is within R:

    T = clamp(dot(C - From, To - From) / |To - From|^2, 0, 1);   pass  iff  |From + T (To - From) - C| <= R

in 3-D, metres, in the mesh ENU frame. A fast segment that straddles the gate between two ticks still counts.

Design (`design_gates`), deterministic:
  1. Stations along the route centreline every 10 m. A feature score per station: apex of a bend (weighted by the bank it
     needs), a crest, the exit and entry of an exposed stretch, a steep drop. Dynamic programming picks `count` stations
     (5 to 7) spaced `spacing_m` (150 to 300 m) apart, first at least 120 m from the start, last at least 90 m from the end.
  2. Per gate, candidate lateral offsets (positive = RIGHT of travel) and heights above ground. A candidate must be HIDDEN
     (radar margin at least `hide_margin_m` = 4 m: the aircraft is 4 m below the radar floor), clear the ground around the
     sphere, and be at least the assist's clean-hug height above ground.
  3. A second dynamic programme chooses offset and height per gate so the line through consecutive gates is REACHABLE: a
     cubic Hermite line through the gate centres with the gate tangents must keep its horizontal curvature inside the
     bank limit (design bank = limit minus 4 deg) and the turn-rate limit at the cruise speed, its climb inside 85 % of the
     climb limit, stay at least the assist minimum above the ground and stay under the radar floor (hidden). The tangent at
     a gate is the centreline heading plus the terrain pitch; it is also written as `forward_unit`. This is a sufficient
     condition (a constructive line exists), not a model of the flight dynamics.
Preferences (not requirements): the inside of a bend, alternating sides, heights that follow the radar ceiling, a mix of low
and high heights, less bank.
"""
import json
import math
from pathlib import Path

import numpy as np

SCHEMA = "groundtruth.gates/1"
RADIUS_M = 18.0
HIDE_MARGIN_M = 4.0
GRAVITY = 9.81
LIMITS_FILE = Path(__file__).resolve().parent.parent / "aircraft_constraints.json"

PASS_TEST = ("A path segment From->To passes a gate (centre C, radius_m R) when the closest approach of the segment to C is within R: "
             "T = clamp(dot(C-From, To-From) / |To-From|^2, 0, 1); pass iff |From + T (To-From) - C| <= R (3-D, mesh ENU metres). "
             "The old project's SegmentPassesGate (FOBApp_DroneFlightModel.cpp). A fast segment that straddles the gate counts. "
             "Gates are taken in order; missing one never ends the run.")


# ------------------------------------------------------------------------------------------------ limits and geometry
def flight_limits(aircraft="PETREL", cruise_mps=None, path=None):
    """Aircraft limits from aircraft_constraints.json `flight_limits` (copied from Source/GroundTruth/Flight/GTAircraft.cpp)."""
    data = json.loads(Path(path or LIMITS_FILE).read_text())
    fl = data["aircraft"][aircraft].get("flight_limits")
    if fl is None:
        raise KeyError("no flight_limits for %s in aircraft_constraints.json" % aircraft)
    v = float(cruise_mps or fl.get("valley_cruise_mps") or fl["cruise_speed_mps"])
    bank_max = float(fl["max_bank_deg"])
    bank_design = bank_max - float(fl.get("design_margin_bank_deg", 4.0))
    rate = math.radians(float(fl["max_turn_rate_dps"]))
    r_kin = max(v * v / (GRAVITY * math.tan(math.radians(bank_max))), v / rate)
    r_design = max(v * v / (GRAVITY * math.tan(math.radians(bank_design))), v / rate)
    climb_design = float(fl.get("design_margin_climb", 0.85)) * float(fl["max_climb_mps"])
    return {"aircraft": aircraft, "speed_mps": v, "max_bank_deg": bank_max, "design_bank_deg": bank_design,
            "max_turn_rate_dps": float(fl["max_turn_rate_dps"]), "max_climb_mps": float(fl["max_climb_mps"]),
            "min_radius_m": r_kin, "design_min_radius_m": r_design,
            "design_climb_mps": climb_design, "design_max_grade": math.tan(math.asin(min(climb_design / v, 0.99))),
            "assist_min_agl_m": float(fl["assist_min_agl_m"])}


def bank_deg(radius_m, speed_mps):
    return math.degrees(math.atan(speed_mps * speed_mps / (GRAVITY * radius_m))) if radius_m > 0 else 90.0


def segment_passes_gate(p_from, p_to, centre, radius_m):
    """The old SegmentPassesGate: closest approach of the segment to the gate centre within the radius (3-D)."""
    a, b, c = (np.asarray(v, float) for v in (p_from, p_to, centre))
    seg = b - a
    l2 = float(seg @ seg)
    t = float(np.clip((c - a) @ seg / l2, 0.0, 1.0)) if l2 > 1e-12 else 0.0
    return bool(np.sum((a + seg * t - c) ** 2) <= radius_m * radius_m)


def path_passes_gates(points, gates):
    """Which gates a polyline (n,3 mesh ENU) passes, in order (each gate looks only at segments after the previous pass).
    Returns the list of gate indices passed. Missing a gate does not stop later ones."""
    pts = np.asarray(points, float)
    passed, start = [], 0
    for gi, g in enumerate(gates):
        c = np.asarray(g["position_enu_m"], float)
        for k in range(start, len(pts) - 1):
            if segment_passes_gate(pts[k], pts[k + 1], c, g["radius_m"]):
                passed.append(gi)
                start = k
                break
    return passed


def hermite(p0, p1, t0, t1, ts):
    """Cubic Hermite through p0, p1 (m,3) with unit tangents t0, t1 scaled by the chord length. ts (K,) in [0, 1].
    Returns position (m,K,3), velocity and acceleration with respect to t."""
    p0, p1, t0, t1 = (np.asarray(a, float) for a in (p0, p1, t0, t1))
    chord = np.linalg.norm(p1 - p0, axis=-1)[..., None]
    m0, m1 = t0 * chord, t1 * chord
    t = np.asarray(ts, float)[None, :, None]

    def comb(h00, h10, h01, h11):
        return h00 * p0[:, None, :] + h10 * m0[:, None, :] + h01 * p1[:, None, :] + h11 * m1[:, None, :]
    pos = comb(2 * t**3 - 3 * t**2 + 1, t**3 - 2 * t**2 + t, -2 * t**3 + 3 * t**2, t**3 - t**2)
    vel = comb(6 * t**2 - 6 * t, 3 * t**2 - 4 * t + 1, -6 * t**2 + 6 * t, 3 * t**2 - 2 * t)
    acc = comb(12 * t - 6, 6 * t - 4, -12 * t + 6, 6 * t - 2)
    return pos, vel, acc


def curve_stats(pos, vel, acc, speed):
    """Per-sample horizontal curvature (1/m), bank (deg), turn rate (deg/s), grade (dz/ds_h) and length of each curve."""
    vh2 = vel[..., 0] ** 2 + vel[..., 1] ** 2
    vh = np.sqrt(np.maximum(vh2, 1e-12))
    kappa = np.abs(vel[..., 0] * acc[..., 1] - vel[..., 1] * acc[..., 0]) / np.maximum(vh2 * vh, 1e-9)
    bank = np.degrees(np.arctan(speed * speed * kappa / GRAVITY))
    rate = np.degrees(speed * kappa)
    grade = vel[..., 2] / vh
    return kappa, bank, rate, grade


def _unit(v):
    v = np.asarray(v, float)
    return v / np.maximum(np.linalg.norm(v, axis=-1, keepdims=True), 1e-12)


# ------------------------------------------------------------------------------------------------ route helpers
class RouteLine:
    """A route centreline: stations (s, xy, ground) in the mesh ENU tangent plane plus lookups at any s."""

    def __init__(self, s, xy, ground, sigma_m=25.0):
        self.s = np.asarray(s, float)
        self.xy = np.asarray(xy, float)
        self.ground = np.asarray(ground, float)
        self.step = float(self.s[1] - self.s[0])
        self.length = float(self.s[-1])
        w = max(1, int(round(3 * sigma_m / self.step)))
        k = np.exp(-0.5 * (np.arange(-w, w + 1) * self.step / sigma_m) ** 2)
        k /= k.sum()
        sm = np.stack([np.convolve(np.pad(self.xy[:, i], w, mode="edge"), k, mode="valid") for i in (0, 1)], axis=1)
        d = np.gradient(sm, axis=0)
        self.theta = np.unwrap(np.arctan2(d[:, 0], d[:, 1]))        # compass bearing, clockwise from north
        self.kappa = np.gradient(self.theta) / self.step              # + = turning right
        wg = max(1, int(round(3 * 30.0 / self.step)))
        kg = np.exp(-0.5 * (np.arange(-wg, wg + 1) * self.step / 30.0) ** 2)
        kg /= kg.sum()
        gs = np.convolve(np.pad(self.ground, wg, mode="edge"), kg, mode="valid")
        self.ground_smooth = gs
        self.slope = np.gradient(gs) / self.step

    def at(self, s):
        s = np.asarray(s, float)
        return np.stack([np.interp(s, self.s, self.xy[:, 0]), np.interp(s, self.s, self.xy[:, 1])], axis=-1)

    def heading(self, s):
        return np.interp(np.asarray(s, float), self.s, self.theta)

    def right(self, s):
        th = self.heading(s)
        return np.stack([np.cos(th), -np.sin(th)], axis=-1)

    def pitch_slope(self, s):
        return np.interp(np.asarray(s, float), self.s, self.slope)


def node_tangents(rt, s_gates, grade_max):
    """Unit tangents for [start, gates..., end]: the centreline heading plus the terrain pitch (clipped to the climb grade);
    the start and end carry pitch 0 for the end and the terrain pitch for the start."""
    nodes_s = [0.0] + [float(s) for s in s_gates] + [rt.length]
    slope = np.array([rt.pitch_slope(s) for s in nodes_s])
    slope[-1] = 0.0
    pitch = np.arctan(np.clip(slope, -grade_max, grade_max))
    head = np.array([rt.heading(s) for s in nodes_s])
    return np.stack([np.sin(head) * np.cos(pitch), np.cos(head) * np.cos(pitch), np.sin(pitch)], axis=-1)


def _features(rt, floor_agl_c, limits, hide_floor_m):
    """Feature score per station (0.15 baseline) and a label of the strongest feature."""
    n = len(rt.s)
    f = np.full(n, 0.15)
    label = ["flow"] * n
    speed = limits["speed_mps"]
    bank = np.degrees(np.arctan(speed * speed * np.abs(rt.kappa) / GRAVITY))
    w = max(1, int(round(40.0 / rt.step)))
    for i in range(n):
        lo, hi = max(0, i - w), min(n, i + w + 1)
        if bank[i] >= 18.0 and bank[i] >= bank[lo:hi].max() - 1e-9:
            sc = min(bank[i] / 45.0, 1.0) * 1.2
            if sc > f[i]:
                f[i], label[i] = sc, "bend"
    g = rt.ground_smooth
    w2 = int(round(90.0 / rt.step))
    w3 = int(round(160.0 / rt.step))
    for i in range(n):
        lo, hi = max(0, i - w2), min(n, i + w2 + 1)
        if g[i] >= g[lo:hi].max() - 1e-9:
            lo3, hi3 = max(0, i - w3), min(n, i + w3 + 1)
            prom = g[i] - max(g[lo3:i + 1].min(), g[i:hi3].min())
            if prom >= 6.0 and 1.0 > f[i]:
                f[i], label[i] = 1.0, "crest"
    low = floor_agl_c < hide_floor_m
    for i in range(1, n):
        if low[i - 1] and not low[i]:                                 # exit of an exposed stretch
            for j in range(max(0, i - 2), min(n, i + 3)):
                if 0.9 > f[j]:
                    f[j], label[j] = 0.9, "exposed exit"
        if (not low[i - 1]) and low[i]:                               # entry
            for j in range(max(0, i - 2), min(n, i + 3)):
                if 0.6 > f[j]:
                    f[j], label[j] = 0.6, "exposed entry"
    drop = -rt.slope * 100.0
    for i in range(n):
        if drop[i] > 12.0 and 0.5 > f[i]:
            f[i], label[i] = 0.5, "drop"
    return f, label


def _pick_stations(rt, feat, count, spacing, first_min, last_gap, avoid=None, target=None, first_max=None, last_gap_max=None):
    """Dynamic programming over station indices: `count` stations, spacing within `spacing` (m), maximising the feature sum
    and a mild pull towards an even spacing. `avoid` is a set of station indices that carry a penalty (diversity)."""
    step = rt.step
    n = len(rt.s)
    lo_k, hi_k = int(round(spacing[0] / step)), int(round(spacing[1] / step))
    i_first = int(math.ceil(first_min / step))
    i_last = int(math.floor((rt.length - last_gap) / step))
    i_first_hi = int(math.floor(first_max / step)) if first_max else i_last
    i_last_lo = int(math.ceil((rt.length - last_gap_max) / step)) if last_gap_max else i_first
    if i_last - i_first < (count - 1) * lo_k:
        return None
    tgt = (target or (i_last - i_first) / (count - 1) * step)
    NEG = -1e18
    score = np.full((count, n), NEG)
    back = np.full((count, n), -1, int)
    for i in range(i_first, min(i_first_hi, i_last) + 1):
        score[0, i] = feat[i] - (0.5 if avoid and i in avoid else 0.0)
    for k in range(1, count):
        for i in range(i_first, i_last + 1):
            best, bj = NEG, -1
            for d in range(lo_k, hi_k + 1):
                j = i - d
                if j < i_first or score[k - 1, j] <= NEG / 2:
                    continue
                v = score[k - 1, j] - 0.0015 * abs(d * step - tgt)
                if v > best:
                    best, bj = v, j
            if bj >= 0:
                score[k, i] = best + feat[i] - (0.5 if avoid and i in avoid else 0.0)
                back[k, i] = bj
    score[count - 1, :max(i_last_lo, 0)] = NEG
    end = int(np.argmax(score[count - 1]))
    if score[count - 1, end] <= NEG / 2:
        return None
    seq = [end]
    for k in range(count - 1, 0, -1):
        seq.append(int(back[k, seq[-1]]))
    seq.reverse()
    return seq, float(score[count - 1, end])


# ------------------------------------------------------------------------------------------------ design
def design_gates(rt, ground_fn, floor_fn, limits, count=None, radius_m=RADIUS_M, hide_margin_m=HIDE_MARGIN_M,
                 spacing_m=(150.0, 300.0), first_min_m=120.0, last_gap_m=90.0, first_max_m=330.0, last_gap_max_m=330.0, start_agl_m=22.0, hide_floor_m=40.0,
                 min_agl_m=None, max_agl_m=70.0, offsets_m=(-40.0, -30.0, -20.0, -10.0, 0.0, 10.0, 20.0, 30.0, 40.0),
                 height_step_m=2.0, curve_hidden_margin_m=1.0, ground_clear_m=8.0, counts=(6, 5, 7), slalom=None, fixed_stations_m=None):
    """Choose gates on the best line. `ground_fn(xy)` and `floor_fn(xy)` take (m,2) ENU metres and return absolute ground and
    absolute radar-floor elevations (same datum). Returns a result dict (gates in design coordinates, line summary) or
    raises ValueError when no 5 to 7 gate line satisfies every requirement."""
    min_agl = float(min_agl_m if min_agl_m is not None else limits["assist_min_agl_m"] + 2.0)
    V = limits["speed_mps"]
    r_min = limits["design_min_radius_m"]
    kappa_max = 1.0 / r_min
    rate_max_kappa = math.radians(limits["max_turn_rate_dps"]) / V
    kappa_cap = min(kappa_max, rate_max_kappa)
    if slalom and slalom.get("max_bank_deg"):
        # a slalom is flown by people: keep its best line well inside the bank limit (the line is a constructive proof, not the flown path)
        kappa_cap = min(kappa_cap, GRAVITY * math.tan(math.radians(float(slalom["max_bank_deg"]))) / (V * V))
    grade_max = limits["design_max_grade"]
    assist_min = limits["assist_min_agl_m"]

    xyc = rt.xy
    gc = ground_fn(xyc)
    flc = floor_fn(xyc) - gc
    feat, label = _features(rt, flc, limits, hide_floor_m)
    ts = np.linspace(0.0, 1.0, 17)
    ring = np.array([[0.0, 0.0]] + [[math.cos(a), math.sin(a)] for a in np.linspace(0, 2 * math.pi, 8, endpoint=False)])

    # ---- station sequences (several, different counts and diversity)
    seqs, used = [], set()
    for cnt in counts:
        avoid = set()
        for rep in range(3):
            r = _pick_stations(rt, feat, cnt, spacing_m, first_min_m, last_gap_m, avoid=avoid, first_max=first_max_m, last_gap_max=last_gap_max_m)
            if r is None:
                break
            seq, sc = r
            key = tuple(seq)
            if key not in used:
                used.add(key)
                seqs.append((sc / cnt + 0.05 * (cnt == 6), seq))
            avoid |= set(seq)
    if not seqs:
        raise ValueError("no station sequence of 5 to 7 gates fits the route length %.0f m" % rt.length)
    seqs.sort(key=lambda t: -t[0])
    if count:
        seqs = [t for t in seqs if len(t[1]) == count]

    if fixed_stations_m is not None:
        # Keep the stations of an existing design (a re-offset of the same gates, no new bake): only the offsets and heights are chosen again.
        seqs = [(0.0, [int(round(float(sm) / rt.step)) for sm in fixed_stations_m])]
    best = None
    for _, seq in (seqs if fixed_stations_m is not None else seqs[:9]):
        # Slalom (2026-11-10, Jake: "too straight"): the gates alternate left and right of the centreline, each offset up to `fraction` of the half
        # corridor width on its side at the gate's height. Both starting sides are tried; the best feasible line wins.
        for first_side in ((1.0, -1.0) if slalom else (None,)):
            sides = None if first_side is None else [first_side * (1.0 if g % 2 == 0 else -1.0) for g in range(len(seq))]
            out = _assign(rt, seq, label, feat, ground_fn, floor_fn, limits, radius_m, hide_margin_m, start_agl_m, min_agl,
                          max_agl_m, offsets_m, height_step_m, curve_hidden_margin_m, ground_clear_m, ts, ring, kappa_cap,
                          grade_max, assist_min, hide_floor_m, slalom=slalom, sides=sides)
            if out is not None and (best is None or out["total"] > best["total"]):
                best = out
    if best is None:
        raise ValueError("no gate line satisfies hidden, clear, reachable and variety requirements on this route")
    return best


def _states(rt, s_g, ground_fn, floor_fn, radius_m, hide_margin_m, min_agl, max_agl, offsets, height_step, ground_clear, ring,
            slalom=None, side=None):
    c = rt.at(s_g)
    rgt = rt.right(s_g)
    st = []
    for off in offsets:
        if slalom and side is not None and (off * side <= 0.0 or abs(off) < slalom.get("min_offset_m", 0.0)):
            continue
        xy = c + rgt * off
        g0 = float(ground_fn(xy[None])[0])
        fl = float(floor_fn(xy[None])[0]) - g0
        hmax = min(max_agl, fl - hide_margin_m)
        if hmax < min_agl:
            continue
        disc = xy[None, :] + ring * radius_m
        dg = float(ground_fn(disc).max()) - g0                          # highest ground under the sphere
        h = min_agl
        while h <= hmax + 1e-9:
            if slalom and side is not None and abs(off) > slalom["fraction"] * slalom["half_fn"](s_g, side, h) + 1e-9:
                h += height_step
                continue
            if h >= dg + ground_clear:
                st.append({"offset": off, "height": h, "xy": xy, "ground": g0, "floor_agl": fl, "dg": dg})
            h += height_step
    return st


def _assign(rt, seq, label, feat, ground_fn, floor_fn, limits, radius_m, hide_margin_m, start_agl_m, min_agl, max_agl, offsets,
            height_step, curve_hidden_margin_m, ground_clear_m, ts, ring, kappa_cap, grade_max, assist_min, hide_floor_m,
            slalom=None, sides=None):
    V = limits["speed_mps"]
    s_g = [float(rt.s[i]) for i in seq]
    k = len(s_g)
    cand = [_states(rt, s, ground_fn, floor_fn, radius_m, hide_margin_m, min_agl, max_agl, offsets, height_step, ground_clear_m, ring,
                    slalom=slalom, side=None if sides is None else sides[gi]) for gi, s in enumerate(s_g)]
    if any(len(c) == 0 for c in cand):
        return None
    # start node (the route start at the clean-hug height) and gate tangents
    start = {"offset": 0.0, "height": start_agl_m, "xy": rt.at(0.0), "ground": float(ground_fn(rt.at(0.0)[None])[0])}
    tang = node_tangents(rt, s_g, grade_max)
    layers = [[start]] + cand

    def pts_of(layer):
        return np.array([[c["xy"][0], c["xy"][1], c["ground"] + c["height"]] for c in layer])

    # unary preferences
    prefs = []
    for gi in range(k):
        i = seq[gi]
        lab = label[i]
        bank_here = abs(rt.kappa[i]) * V * V / GRAVITY
        side = 1.0 if rt.kappa[i] > 0 else -1.0                        # + kappa = right turn: inside is right
        if lab == "bend":
            off_pref = side * (22.0 + 6.0 * min(math.degrees(math.atan(bank_here)) / 40.0, 1.0))
        elif lab == "exposed exit" or lab == "exposed entry":
            off_pref = (-1.0 if gi % 2 else 1.0) * 14.0
        else:
            off_pref = (1.0 if gi % 2 else -1.0) * 12.0
        if slalom and sides is not None:
            off_pref = sides[gi] * slalom["fraction"] * slalom["half_fn"](s_g[gi], sides[gi], 30.0)   # as far out as the corridor allows
        var = (0.0, 0.85, 0.35, 1.0, 0.15, 0.6, 0.95)[gi % 7]
        prefs.append((off_pref, var))
    unary = []
    for gi, layer in enumerate(cand):
        off_pref, var = prefs[gi]
        u = []
        for c in layer:
            hi = min(max_agl, c["floor_agl"] - hide_margin_m)
            h_target = min_agl + var * max(0.0, min(hi, 58.0) - min_agl)
            u.append(-abs(c["offset"] - off_pref) / (4.0 if slalom else 12.0) - abs(c["height"] - h_target) / 10.0 + 0.04 * min(c["floor_agl"] - c["height"], 40.0) / 10.0)
        unary.append(np.array(u))
    # pair evaluation (vectorised)
    def pair(a_layer, b_layer, ia, ib):
        A, B = pts_of(a_layer), pts_of(b_layer)
        na, nb = len(A), len(B)
        P0 = np.repeat(A, nb, axis=0)
        P1 = np.tile(B, (na, 1))
        T0 = np.repeat(tang[ia][None], na * nb, axis=0)
        T1 = np.repeat(tang[ib][None], na * nb, axis=0)
        pos, vel, acc = hermite(P0, P1, T0, T1, ts)
        kappa, bank, rate, grade = curve_stats(pos, vel, acc, V)
        xy = pos[..., :2].reshape(-1, 2)
        g = ground_fn(xy).reshape(na * nb, len(ts))
        fl = floor_fn(xy).reshape(na * nb, len(ts))
        agl = pos[..., 2] - g
        margin = pos[..., 2] - fl                                         # < 0 hidden
        ok = ((kappa.max(axis=1) <= kappa_cap + 1e-12) & (np.abs(grade).max(axis=1) <= grade_max)
              & (agl.min(axis=1) >= assist_min + 1.5) & (margin.max(axis=1) <= -curve_hidden_margin_m))
        cost = -(bank.max(axis=1) / 45.0) - 0.5 * (np.abs(grade).max(axis=1) / max(grade_max, 1e-6)) * 0.2
        return ok.reshape(na, nb), cost.reshape(na, nb)
    # Viterbi
    NEG = -1e18
    best = [np.array([0.0])]
    back = []
    for li in range(1, k + 1):
        ok, cost = pair(layers[li - 1], layers[li], li - 1, li)
        prev = best[-1][:, None] + np.where(ok, cost, NEG)
        bj = prev.argmax(axis=0)
        val = prev[bj, np.arange(prev.shape[1])] + unary[li - 1]
        val = np.where(prev[bj, np.arange(prev.shape[1])] <= NEG / 2, NEG, val)
        best.append(val)
        back.append(bj)
    if best[-1].max() <= NEG / 2:
        return None
    # end node: the line continues to the route end; require it to be feasible from the last gate for at least one end height
    last = int(np.argmax(best[-1]))
    # try states in descending value until the end leg is feasible
    order = np.argsort(-best[-1])
    end_xy = rt.at(rt.length)
    end_g = float(ground_fn(end_xy[None])[0])
    end_fl = float(floor_fn(end_xy[None])[0]) - end_g
    end_layer = [{"offset": 0.0, "height": h, "xy": end_xy, "ground": end_g} for h in np.arange(min_agl, min(max_agl, end_fl - 2.0) + 1e-9, 4.0)]
    if not end_layer:
        return None
    ok_e, cost_e = pair(layers[-1], end_layer, k, k + 1)
    chosen = None
    for cand_last in order:
        if best[-1][cand_last] <= NEG / 2:
            break
        if ok_e[cand_last].any():
            chosen = int(cand_last)
            end_choice = int(np.argmax(np.where(ok_e[cand_last], cost_e[cand_last], NEG)))
            break
    if chosen is None:
        return None
    idx = [chosen]
    for li in range(k, 1, -1):
        idx.append(int(back[li - 1][idx[-1]]))
    idx.reverse()
    picked = [cand[g][idx[g]] for g in range(k)]
    total = float(best[-1][chosen])
    # line summary through start, gates, end
    chain = [start] + picked + [end_layer[end_choice]]
    return {"seq": seq, "s_m": s_g, "labels": [label[i] for i in seq], "picked": picked, "start": start,
            "end": end_layer[end_choice], "total": total + float(np.sum(feat[seq])) * 0.3, "tangents": tang,
            "chain": chain}


def line_summary(chain, tang, ground_fn, floor_fn, limits, samples=24):
    """Hermite line through the chain nodes ([start, gates..., end]): bank, turn rate, climb, clearance, hidden margin."""
    V = limits["speed_mps"]
    P = np.array([[c["xy"][0], c["xy"][1], c["ground"] + c["height"]] for c in chain])
    ts = np.linspace(0.0, 1.0, samples)
    pos, vel, acc = hermite(P[:-1], P[1:], tang[:-1], tang[1:], ts)
    kappa, bank, rate, grade = curve_stats(pos, vel, acc, V)
    xy = pos[..., :2].reshape(-1, 2)
    g = ground_fn(xy).reshape(pos.shape[:2])
    fl = floor_fn(xy).reshape(pos.shape[:2])
    seg_len = np.sum(np.linalg.norm(np.diff(pos, axis=1), axis=-1), axis=1)
    return {"line_points_enu_design": pos.reshape(-1, 3), "segment_length_m": seg_len, "segment_bank_max_deg": bank.max(axis=1),
            "segment_turn_rate_max_dps": rate.max(axis=1),
            "bank_max_deg": float(bank.max()), "turn_rate_max_dps": float(rate.max()),
            "grade_max": float(np.abs(grade).max()), "climb_rate_max_mps": float(V * np.abs(grade).max() / math.sqrt(1 + float(np.abs(grade).max()) ** 2)),
            "agl_min_m": float((pos[..., 2] - g).min()), "margin_max_m": float((pos[..., 2] - fl).max()),
            "margin_min_m": float((pos[..., 2] - fl).min()),
            "length_m": float(seg_len.sum()), "time_s": float(seg_len.sum() / V),
            "exposed_samples": int(((pos[..., 2] - fl) >= 0).sum())}


# ------------------------------------------------------------------------------------------------ the document
def terrain_callables_from_rasters(frame, ground_dem, floor_dem):
    """ground_fn / floor_fn over ENU (m,2) in the mesh frame from two FOBHGT1 Dems (the baked `<id>_ground` and `<id>_floor`):
    the same rasters the game samples."""
    def conv(xy):
        xy = np.asarray(xy, float)
        lat, lon, _ = frame.enu_to_llh(xy[..., 0], xy[..., 1], 0.0)
        return lon, lat

    def ground_fn(xy):
        lon, lat = conv(xy)
        return ground_dem.sample(lon, lat)

    def floor_fn(xy):
        lon, lat = conv(xy)
        return floor_dem.sample(lon, lat)
    return ground_fn, floor_fn


def build_document(mission_id, aircraft_id, frame, rt, result, ground_fn, floor_fn, limits, radius_m=RADIUS_M, hide_margin_m=HIDE_MARGIN_M,
                   start_agl_m=22.0, extra=None):
    """The `groundtruth.gates/1` document (sidecar body and header block share it) from a design_gates result."""
    chain, tang = result["chain"], result["tangents"]
    summ = line_summary(chain, tang, ground_fn, floor_fn, limits)
    gates = []
    k = len(result["picked"])
    for gi, c in enumerate(result["picked"]):
        xy = c["xy"]
        s_g = result["s_m"][gi]
        g_abs = float(ground_fn(np.asarray(xy)[None])[0])
        h_abs = g_abs + c["height"]
        lat, lon, _ = frame.enu_to_llh(xy[0], xy[1], 0.0)
        e, n, u = frame.llh_to_enu(float(lat), float(lon), h_abs)
        floor_abs = float(floor_fn(np.asarray(xy)[None])[0])
        t = tang[gi + 1]
        gates.append({
            "id": gi + 1, "s_m": round(float(s_g), 1), "offset_m": round(float(c["offset"]), 1),
            "height_agl_m": round(float(c["height"]), 1), "radius_m": float(radius_m),
            "position_enu_m": [round(float(e), 2), round(float(n), 2), round(float(u), 2)],
            "forward_unit": [round(float(v), 4) for v in t],
            "lon": round(float(lon), 7), "lat": round(float(lat), 7), "ground_m": round(g_abs, 2), "height_abs_m": round(h_abs, 2),
            "floor_agl_m": round(floor_abs - g_abs, 1), "hidden_margin_m": round(floor_abs - h_abs, 1),
            "radar_margin_m": round(h_abs - floor_abs, 1), "feature": result["labels"][gi],
            "bank_to_next_deg": round(float(summ["segment_bank_max_deg"][gi + 1]), 1),
        })
    doc = {
        "schema": SCHEMA,
        "label": "ILLUSTRATIVE optional gates on the best line of a generic fictional mission over Cesium World Terrain; not a real site or radar.",
        "mission_id": mission_id, "aircraft_id": aircraft_id,
        "frame": {"origin": {"lat": frame.lat, "lon": frame.lon, "height_m": frame.h},
                  "axes": "ENU metres about the origin: east, north, up. Same origin and axes as the floor meshes and the corridor file "
                          "(the header's mesh_origin). position_enu_m is the true 3-D point (up includes earth curvature, as the mesh)."},
        "count": k, "radius_m": float(radius_m), "cruise_speed_mps": limits["speed_mps"],
        "definitions": {
            "s_m": "distance along the route centreline (the corridor file's stations, 10 m apart, from the route start)",
            "offset_m": "lateral distance from the centreline at s_m; POSITIVE = RIGHT of the direction of travel",
            "height_agl_m": "gate centre height above the ground at the gate position",
            "radius_m": "gate sphere radius; see pass_test",
            "position_enu_m": "gate centre [east, north, up] in the mesh frame", "forward_unit": "unit pass direction [e, n, u] of the best line at the gate",
            "hidden_margin_m": "radar floor minus gate centre altitude at the gate, metres; positive = hidden; every gate is at least %.1f m" % hide_margin_m,
            "radar_margin_m": "the game's margin: gate altitude minus radar floor (negative = hidden)",
            "bank_to_next_deg": "peak bank on the best line from this gate to the next (the last value: gate to the route end)",
        },
        "pass_test": PASS_TEST,
        "requirements": {"count": "5 to 7", "spacing_m": [150, 300], "hidden_margin_min_m": hide_margin_m,
                         "reachable": "a Hermite line through the gate centres with the gate tangents keeps bank under %.1f deg (limit %.1f deg minus the "
                                      "design margin), turn rate under %.0f deg/s and climb under %.1f m/s at %.0f m/s, stays at least %.0f m above ground "
                                      "and under the radar floor" % (limits["design_bank_deg"], limits["max_bank_deg"], limits["max_turn_rate_dps"],
                                                                      limits["design_climb_mps"], limits["speed_mps"], limits["assist_min_agl_m"])},
        "limits": {k_: (round(v, 3) if isinstance(v, float) else v) for k_, v in limits.items()},
        "line": {"start_agl_m": start_agl_m, "length_m": round(summ["length_m"], 0), "time_s_at_cruise": round(summ["time_s"], 1),
                 "bank_max_deg": round(summ["bank_max_deg"], 1), "turn_rate_max_dps": round(summ["turn_rate_max_dps"], 1),
                 "climb_rate_max_mps": round(summ["climb_rate_max_mps"], 2), "agl_min_m": round(summ["agl_min_m"], 1),
                 "radar_margin_max_m": round(summ["margin_max_m"], 1), "exposed_samples": summ["exposed_samples"],
                 "note": "the Hermite line is a constructive proof that the gates are reachable, not the flown path"},
        "gates": gates,
    }
    if extra:
        doc.update(extra)
    return doc


def validate_document(doc, limits=None, count_range=(5, 7), spacing_m=(150.0, 300.0), radius_m=RADIUS_M):
    """Re-check a gates document from its own numbers; returns a list of problems (empty = ok). The defaults are the PETREL rules;
    a short-slot multirotor profile (make_gates.py PROFILES) passes its own."""
    problems = []
    g = doc["gates"]
    if not count_range[0] <= len(g) <= count_range[1]:
        problems.append("gate count %d is not %d to %d" % (len(g), count_range[0], count_range[1]))
    for a, b in zip(g[:-1], g[1:]):
        d = b["s_m"] - a["s_m"]
        if not spacing_m[0] - 1e-6 <= d <= spacing_m[1] + 1e-6:
            problems.append("spacing %.1f m between gates %d and %d" % (d, a["id"], b["id"]))
    for x in g:
        if x["hidden_margin_m"] < HIDE_MARGIN_M - 1e-6:
            problems.append("gate %d hidden margin %.1f m" % (x["id"], x["hidden_margin_m"]))
        if abs(float(np.linalg.norm(x["forward_unit"])) - 1.0) > 2e-3:
            problems.append("gate %d forward_unit is not a unit vector" % x["id"])
        if x["radius_m"] != radius_m:
            problems.append("gate %d radius %.1f" % (x["id"], x["radius_m"]))
    if limits is not None:
        if doc["line"]["bank_max_deg"] > limits["max_bank_deg"] - 0.5 * (limits["max_bank_deg"] - limits["design_bank_deg"]):
            problems.append("best-line bank %.1f deg too close to the limit" % doc["line"]["bank_max_deg"])
        if doc["line"]["turn_rate_max_dps"] > limits["max_turn_rate_dps"] + 1e-6:
            problems.append("turn rate over the limit")
    return problems


# ------------------------------------------------------------------------------------------------ spec round trip
def spec_from_result(result, limits, radius_m=RADIUS_M, hide_margin_m=HIDE_MARGIN_M, start_agl_m=22.0):
    """The compact mission-config form of a design: what `generate.py build` needs to rebuild the document exactly."""
    return {"count": len(result["picked"]), "radius_m": float(radius_m), "hide_margin_min_m": float(hide_margin_m),
            "cruise_speed_mps": limits["speed_mps"], "start_agl_m": float(result["start"]["height"]),
            "end_agl_m": float(result["end"]["height"]),
            "list": [{"s_m": round(float(s), 1), "offset_m": round(float(c["offset"]), 1), "height_agl_m": round(float(c["height"]), 1),
                      "feature": lab} for s, c, lab in zip(result["s_m"], result["picked"], result["labels"])]}


def result_from_spec(rt, spec, ground_fn, floor_fn, limits):
    """Rebuild the design result (positions, tangents, chain) from a spec on a route; used by the build and the tests."""
    grade_max = limits["design_max_grade"]
    items = spec["list"]
    s_g = [float(g["s_m"]) for g in items]
    tang = node_tangents(rt, s_g, grade_max)
    picked = []
    for g in items:
        c = rt.at(g["s_m"])
        xy = c + rt.right(g["s_m"]) * float(g["offset_m"])
        g0 = float(ground_fn(xy[None])[0])
        picked.append({"offset": float(g["offset_m"]), "height": float(g["height_agl_m"]), "xy": xy, "ground": g0,
                       "floor_agl": float(floor_fn(xy[None])[0]) - g0})
    x0 = rt.at(0.0)
    start = {"offset": 0.0, "height": float(spec.get("start_agl_m", 22.0)), "xy": x0, "ground": float(ground_fn(x0[None])[0])}
    x1 = rt.at(rt.length)
    end = {"offset": 0.0, "height": float(spec.get("end_agl_m", 22.0)), "xy": x1, "ground": float(ground_fn(x1[None])[0])}
    return {"seq": None, "s_m": s_g, "labels": [g.get("feature", "flow") for g in items], "picked": picked, "start": start, "end": end,
            "total": 0.0, "tangents": tang, "chain": [start] + picked + [end]}


def header_block(doc, file_name):
    """The block copied into the mission header: the same gates plus the file reference."""
    keys = ("schema", "count", "radius_m", "cruise_speed_mps", "pass_test", "requirements", "line", "gates")
    blk = {k: doc[k] for k in keys}
    blk["file"] = file_name
    blk["note"] = "Identical to the sidecar file; frame and field definitions are in the sidecar."
    return blk


# ------------------------------------------------------------------------------------------------ slalom helpers
def corridor_half_fn(cor):
    """half_fn(s_m, side, agl_m) -> metres from the centreline to the wall on that side (+1 right, -1 left) from a corridor document
    (`groundtruth.corridor/1`: per-level half widths every station), interpolated in s and in height above ground (clamped to the levels)."""
    st_s = np.asarray(cor["stations"]["s_m"], float)
    lv = sorted(cor["levels"], key=lambda x: x["agl_m"])
    aglv = np.array([x["agl_m"] for x in lv], float)
    left = np.array([x["half_left_m"] for x in lv], float)
    right = np.array([x["half_right_m"] for x in lv], float)

    def half(s, side, agl):
        arr = right if side > 0 else left
        col = np.array([np.interp(s, st_s, row) for row in arr])
        return float(np.interp(agl, aglv, col))
    return half


def offsets_for_slalom(max_offset_m=60.0, step_m=5.0):
    n = int(round(max_offset_m / step_m))
    return tuple(step_m * k for k in range(-n, n + 1))
