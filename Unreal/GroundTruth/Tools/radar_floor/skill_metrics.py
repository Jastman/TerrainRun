#!/usr/bin/env python3
"""Skill-content metrics for a flight route: how much the pilot has to DO, not how narrow the corridor is.

  python3 -B skill_metrics.py missions            # the baked real missions (route profile + corridor file)
  python3 -B skill_metrics.py racer               # the old project's racer courses (read only), for comparison
  python3 -B skill_metrics.py all --json out.json

Definitions (Docs/GroundTruth/SKILL_CONTENT.md section 3). All per-route, stations every `step` metres, headings from the
route smoothed with a Gaussian of `sigma_m` (so a 5 m data wiggle is not a "turn"):

  abs turn            sum of |heading change| along the route (deg), and per km
  net turn            |final heading - initial heading| (deg; unwrapped)
  bend                a run of stations with |curvature| >= 1/800 m and one sign, turning >= 15 deg in all
  bank needed         bank (fixed wing) or tilt (multirotor) for a coordinated turn at speed V: atan(V^2 kappa / g)
  S-curve             two consecutive bends of opposite sign with at most `s_gap_s` seconds of straight between them
  climb / drop        sum of rises / falls of the smoothed ground (and of the flown line) along the route
  vertical changes    minimum number of times a pilot holding a constant height above ground must change it to stay inside
                      the window [assist minimum, radar floor - 2 m] (greedy interval stabbing; 0 = one height works for
                      the whole run), and the same from the assist's default height
  input share         share of the route where the line must CHANGE: a turn above 3 deg/s, a vertical change (its 3 s
                      transition), a hidden window narrower than 6 m, or a gate within +-1 s. Reported separately with the
                      precision share added (a wall inside the 1.2 s alert distance of the centreline: hold a line, not change it)
All numbers are ILLUSTRATIVE design analysis; aircraft are generic and fictional.
"""
import argparse
import csv
import json
import math
import struct
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.dont_write_bytecode = True

import numpy as np  # noqa: E402

G = 9.81
REPO = HERE.parents[3]
REAL = HERE.parents[1] / "Content/GroundTruthData/RadarFloor/real"

# Speeds and limits from Source/GroundTruth/Flight/GTAircraft.cpp (PETREL bank limit 0.85 rad, measured full-stick radius
# 56 m at 25 m/s; LANTERN lateral cap 0.7 g). LANTERN cruise 12 m/s is the mission's ASSUMED cruise of its 14 m/s maximum.
AIRCRAFT = {
    "PETREL": dict(speed=25.0, max_bank_deg=48.7, min_agl=20.0, default_agl=45.0, sigma=20.0, step=10.0),
    "LANTERN": dict(speed=12.0, max_bank_deg=35.0, min_agl=3.0, default_agl=9.0, sigma=8.0, step=5.0),
}


# ------------------------------------------------------------------------------------------------ geometry
def resample(pts, step):
    pts = np.asarray(pts, float)
    d = np.r_[0.0, np.cumsum(np.hypot(*np.diff(pts, axis=0).T))]
    s = np.arange(0.0, d[-1] + 1e-9, step)
    return np.stack([np.interp(s, d, pts[:, 0]), np.interp(s, d, pts[:, 1])], axis=1), s


def smooth(a, sigma_m, step):
    if sigma_m <= 0:
        return np.asarray(a, float)
    w = max(1, int(round(3 * sigma_m / step)))
    k = np.exp(-0.5 * (np.arange(-w, w + 1) * step / sigma_m) ** 2)
    k /= k.sum()
    return np.convolve(np.pad(np.asarray(a, float), w, mode="edge"), k, mode="valid")


def heading_profile(pts, step, sigma_m):
    """(s, unwrapped heading rad, curvature 1/m) of a resampled, smoothed polyline."""
    p, s = resample(pts, step)
    if len(p) < 3:
        return s, np.zeros(len(s)), np.zeros(len(s))
    q = np.stack([smooth(p[:, 0], sigma_m, step), smooth(p[:, 1], sigma_m, step)], axis=1)
    d = np.gradient(q, axis=0)
    th = np.unwrap(np.arctan2(d[:, 0], d[:, 1]))          # clockwise from north (x east, y north)
    kappa = np.gradient(th) / step
    return s, th, kappa


def bank_deg(radius_m, speed):
    return math.degrees(math.atan(speed * speed / (G * radius_m))) if radius_m > 0 else 90.0


def radius_for_bank(bank, speed):
    return speed * speed / (G * math.tan(math.radians(bank)))


def find_bends(s, kappa, speed, kappa_min=1.0 / 800.0, min_turn_deg=15.0):
    """Runs of one curvature sign above kappa_min that turn at least min_turn_deg."""
    step = s[1] - s[0] if len(s) > 1 else 1.0
    sign = np.where(np.abs(kappa) >= kappa_min, np.sign(kappa), 0)
    out = []
    i = 0
    n = len(s)
    while i < n:
        if sign[i] == 0:
            i += 1
            continue
        j = i
        while j + 1 < n and sign[j + 1] == sign[i]:
            j += 1
        turn = float(np.degrees(np.sum(kappa[i:j + 1]) * step))
        if abs(turn) >= min_turn_deg:
            kmax = float(np.max(np.abs(kappa[i:j + 1])))
            r = 1.0 / kmax
            out.append({"s0_m": float(s[i]), "s1_m": float(s[j]), "turn_deg": round(turn, 1), "min_radius_m": round(r, 1),
                        "bank_deg": round(bank_deg(r, speed), 1), "dir": "R" if sign[i] > 0 else "L"})
        i = j + 1
    return out


def s_curves(bends, speed, gap_s=4.0):
    n = 0
    for a, b in zip(bends[:-1], bends[1:]):
        if a["dir"] != b["dir"] and (b["s0_m"] - a["s1_m"]) <= gap_s * speed:
            n += 1
    return n


def climb_drop(z, step, sigma_m=30.0):
    zs = smooth(z, sigma_m, step)
    dz = np.diff(zs)
    return float(dz[dz > 0].sum()), float(-dz[dz < 0].sum()), float(zs.max() - zs.min())


def vertical_changes(lo, hi, start=None):
    """Greedy minimum number of changes of a held value so that it stays inside [lo[i], hi[i]] at every station.
    Stations where hi < lo are unavoidable (forced) and skipped. Returns (changes, change station indices, forced count).
    With `start` given, a change is also counted at the first station if start is outside the first window."""
    lo, hi = np.asarray(lo, float), np.asarray(hi, float)
    ok = hi >= lo
    changes, where = 0, []
    cur_lo, cur_hi = -np.inf, np.inf
    held = start
    first = True
    for i in range(len(lo)):
        if not ok[i]:
            continue
        nlo, nhi = max(cur_lo, lo[i]), min(cur_hi, hi[i])
        if held is not None:
            if lo[i] <= held <= hi[i]:
                continue
            changes += 1
            where.append(i)
            held = None
            cur_lo, cur_hi = lo[i], hi[i]
            first = False
            continue
        if nlo > nhi:
            changes += 1
            where.append(i)
            cur_lo, cur_hi = lo[i], hi[i]
        else:
            cur_lo, cur_hi = nlo, nhi
        first = False
    del first
    return changes, where, int((~ok).sum())


# ------------------------------------------------------------------------------------------------ one route
def route_metrics(pts, ground, speed, sigma_m, step, floor_agl=None, min_agl=None, default_agl=None,
                  gates_s=None, half_width=None, flown_alt=None, turn_rate_input_dps=3.0, tight_window_m=6.0):
    """Skill metrics of one route. pts (n,2) ENU metres; ground (n,) at the same points (any spacing; resampled)."""
    pts = np.asarray(pts, float)
    d = np.r_[0.0, np.cumsum(np.hypot(*np.diff(pts, axis=0).T))]
    s, th, kappa = heading_profile(pts, step, sigma_m)
    L = float(s[-1])
    gz = np.interp(s, d, np.asarray(ground, float))
    dth = np.abs(np.diff(th))
    abs_turn = float(np.degrees(dth.sum()))
    net = float(abs(np.degrees(th[-1] - th[0])))
    bends = find_bends(s, kappa, speed)
    r_min = float(1.0 / max(np.max(np.abs(kappa[2:-2])) if len(kappa) > 4 else 1e-9, 1e-9))
    c, dr, relief = climb_drop(gz, step)
    out = {"length_m": round(L, 0), "par_s_at_speed": round(L / speed, 1), "speed_mps": speed,
           "abs_turn_deg": round(abs_turn, 0), "abs_turn_deg_per_km": round(abs_turn / L * 1000, 0),
           "net_turn_deg": round(net, 0), "tightest_radius_m": round(r_min, 0),
           "max_bank_needed_deg": round(bank_deg(r_min, speed), 1),
           "bends": len(bends), "bends_over_15deg_bank": sum(b["bank_deg"] > 15 for b in bends),
           "bends_over_30deg_bank": sum(b["bank_deg"] > 30 for b in bends),
           "distinct_bank_bins": len({min(int(b["bank_deg"] // 15), 3) for b in bends}),
           "s_curves": s_curves(bends, speed),
           "ground_climb_m": round(c, 0), "ground_drop_m": round(dr, 0), "ground_relief_m": round(relief, 0),
           "bend_list": bends}
    if flown_alt is not None:
        fa = np.interp(s, d, np.asarray(flown_alt, float))
        fc, fd, _ = climb_drop(fa, step, 15.0)
        out["flown_climb_m"], out["flown_drop_m"] = round(fc, 0), round(fd, 0)
    need = np.abs(kappa) * speed >= math.radians(turn_rate_input_dps)
    lateral_share = float(need.mean())
    vert = np.zeros(len(s), bool)
    if floor_agl is not None:
        fa = np.interp(s, d, np.asarray(floor_agl, float))
        lo = np.full(len(s), float(min_agl))
        hi = fa - 2.0
        ch, where, forced = vertical_changes(lo, hi)
        ch_def, _, _ = vertical_changes(lo, hi, start=default_agl)
        out["vertical_changes_min"] = ch
        out["vertical_changes_from_default"] = ch_def
        out["forced_exposed_m"] = forced * step
        out["hidden_window_min_m"] = round(float((hi - lo).min()), 1)
        tr = int(round(3.0 * speed / step))                   # ~3 s transition before each change
        for w in where:
            vert[max(0, w - tr):w + 1] = True
        vert |= (hi - lo) < tight_window_m
    gate = np.zeros(len(s), bool)
    if gates_s is not None:
        for gs in gates_s:
            gate |= np.abs(s - gs) <= speed * 1.0
        out["gates"] = len(gates_s)
    narrow = np.zeros(len(s), bool)
    if half_width is not None:
        hw = np.interp(s, d, np.asarray(half_width, float))
        narrow = hw < 1.2 * speed                              # a wall inside the 1.2 s alert distance of the centreline
        med = float(np.median(hw))
        mins = [i for i in range(1, len(hw) - 1) if hw[i] <= hw[i - 1] and hw[i] < hw[i + 1] and hw[i] < 0.6 * med]
        out["constrictions"] = len(mins)
        out["narrow_share"] = round(float(narrow.mean()), 3)
    inp = need | vert | gate
    out["lateral_input_share"] = round(lateral_share, 3)
    out["input_share"] = round(float(inp.mean()), 3)                 # line must CHANGE (turn, height, gate)
    out["input_or_precision_share"] = round(float((inp | narrow).mean()), 3)   # plus: hold a line between close walls
    dec = out["bends_over_15deg_bank"] + out.get("vertical_changes_min", 0) + out.get("constrictions", 0) + out.get("gates", 0)
    out["decisions"] = dec
    out["decisions_per_10s"] = round(dec / (L / speed) * 10.0, 2)
    return out


# ------------------------------------------------------------------------------------------------ the baked missions
def mission_metrics(mid, aircraft):
    ac = AIRCRAFT[aircraft]
    d = REAL / mid
    with open(d / f"{mid}_route_profile.csv") as f:
        rows = list(csv.DictReader(f))
    cor = json.loads((d / f"{mid}_corridor.json").read_text())
    st = cor["stations"]
    pts = np.stack([st["east_m"], st["north_m"]], axis=1)
    sc = np.array(st["s_m"])
    s_prof = np.array([float(r["s_m"]) for r in rows])
    ground = np.array([float(r["ground_m"]) for r in rows])
    floor_agl = np.array([float(r["floor_agl_m"]) for r in rows])
    gc = np.interp(sc, s_prof, ground)
    fc = np.interp(sc, s_prof, floor_agl)
    lvl = cor["levels"][0 if aircraft == "PETREL" else 1]      # the clean-line level (PETREL 20 m, LANTERN 9 m)
    hw = np.minimum(np.array(lvl["half_left_m"], float), np.array(lvl["half_right_m"], float))
    m = route_metrics(pts, gc, ac["speed"], ac["sigma"], ac["step"], floor_agl=fc, min_agl=ac["min_agl"] + 2.0,
                      default_agl=ac["default_agl"], half_width=hw, flown_alt=gc + ac["min_agl"] + 2.0)
    m["half_width_level_agl_m"] = lvl["agl_m"]
    m["half_width_min_median_m"] = [round(float(hw.min()), 0), round(float(np.median(hw)), 0)]
    return m


# ------------------------------------------------------------------------------------------------ old racer (read only)
RACER_JSON = REPO / "Unreal/DroneProtectFOB/Content/FOBData/racer_courses.json"
RACER_HEIGHTS = REPO / "Unreal/DroneProtectFOB/Content/FOBData/tiles/offline_fob/heights.bin"
LAT0, LON0 = 35.24676, -116.60039                               # Tools/ue/racer_courses.py
# Racer airframes, FOBApp_DroneFlightModel.cpp RacerAirframe: PETREL racer cruise 32 m/s, bank 1.15 rad, gate radius 18 m;
# LANTERN racer 18 m/s max, par speed 0.65 x max = 11.7 m/s, gate radius 9 m.
RACER_AC = {"wing": dict(speed=32.0, sigma=20.0, step=10.0, gate_r=18.0, label="PETREL racer 32 m/s"),
            "quad": dict(speed=11.7, sigma=8.0, step=5.0, gate_r=9.0, label="LANTERN racer, par 11.7 m/s")}


class _Heights:
    def __init__(self, path):
        b = Path(path).read_bytes()
        if b[:7] != b"FOBHGT1":
            raise ValueError("not FOBHGT1")
        self.cols, self.rows = struct.unpack_from("<II", b, 8)
        self.w, self.s, self.e, self.n = struct.unpack_from("<dddd", b, 16)
        self.h = np.frombuffer(b, dtype="<f4", offset=48).reshape(self.rows, self.cols).astype(float)
        self.mlon = 111320.0 * math.cos(math.radians(LAT0))

    def at(self, e, n):
        lon = LON0 + np.asarray(e, float) / self.mlon
        lat = LAT0 + np.asarray(n, float) / 111320.0
        x = (lon - self.w) / (self.e - self.w) * (self.cols - 1)
        y = (self.n - lat) / (self.n - self.s) * (self.rows - 1)
        x0 = np.clip(np.floor(x).astype(int), 0, self.cols - 2)
        y0 = np.clip(np.floor(y).astype(int), 0, self.rows - 2)
        fx, fy, h = x - x0, y - y0, self.h
        return (h[y0, x0] * (1 - fx) + h[y0, x0 + 1] * fx) * (1 - fy) + (h[y0 + 1, x0] * (1 - fx) + h[y0 + 1, x0 + 1] * fx) * fy


def catmull_rom(pts, per_seg=20):
    """Centripetal-free uniform Catmull-Rom through the points (ends duplicated). Returns the dense polyline and the
    dense index of each control point."""
    p = np.asarray(pts, float)
    q = np.vstack([p[0], p, p[-1]])
    out, idx = [], []
    for i in range(1, len(q) - 2):
        idx.append(len(out))
        for t in np.linspace(0, 1, per_seg, endpoint=False):
            t2, t3 = t * t, t * t * t
            out.append(0.5 * ((2 * q[i]) + (-q[i - 1] + q[i + 1]) * t + (2 * q[i - 1] - 5 * q[i] + 4 * q[i + 1] - q[i + 2]) * t2
                              + (-q[i - 1] + 3 * q[i] - 3 * q[i + 1] + q[i + 2]) * t3))
    idx.append(len(out))
    out.append(q[-2])
    return np.array(out), idx


def racer_metrics():
    data = json.loads(RACER_JSON.read_text())
    hg = _Heights(RACER_HEIGHTS)
    res = {}
    for c in data["courses"]:
        for kind, version in (("wing", c), ("quad", c.get("multirotor"))):
            if not version:
                continue
            ac = RACER_AC[kind]
            ctrl = np.array([version["start"]] + version["gates"], float)
            dense, idx = catmull_rom(ctrl[:, :2])
            dd = np.r_[0.0, np.cumsum(np.hypot(*np.diff(dense, axis=0).T))]
            ground = hg.at(dense[:, 0], dense[:, 1])
            agl = np.interp(np.arange(len(dense)), idx, ctrl[:, 2])
            gates_s = [float(dd[i]) for i in idx[1:]]
            m = route_metrics(dense, ground, ac["speed"], ac["sigma"], ac["step"], gates_s=gates_s, flown_alt=ground + agl)
            m["rings"] = len(version.get("rings", []))
            m["aircraft"] = ac["label"]
            m["gate_radius_m"] = ac["gate_r"]
            m["clock_allowance"] = c.get("clockAllowance")
            res[f"{c['id']}/{kind}"] = m
    return res


def _strip(d):
    return {k: v for k, v in d.items() if k != "bend_list"}


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("what", choices=["missions", "racer", "all"])
    ap.add_argument("--json")
    ap.add_argument("--bends", action="store_true", help="include the per-bend list")
    a = ap.parse_args(argv)
    out = {}
    if a.what in ("missions", "all"):
        out["real_petrel_snake"] = mission_metrics("real_petrel_snake", "PETREL")
        out["real_lantern_zion"] = mission_metrics("real_lantern_zion", "LANTERN")
    if a.what in ("racer", "all"):
        out.update(racer_metrics())
    if not a.bends:
        out = {k: _strip(v) for k, v in out.items()}
    text = json.dumps(out, indent=1)
    if a.json:
        Path(a.json).write_text(text + "\n")
    print(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
