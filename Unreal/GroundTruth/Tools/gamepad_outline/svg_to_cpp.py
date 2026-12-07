"""Converts the Xbox controller outline SVG (Jake's "Outline White SVG.svg", 4096 x 2160 viewBox) into the point data that UI/GTUILogic.cpp draws on the gamepad
controls card (2026-12-02). Writes C++ for the block between the markers "BEGIN generated gamepad outline" and "END generated gamepad outline" and prints the
callout anchors, so the data can be regenerated if the artwork changes.

    python -I svg_to_cpp.py "<path to Outline White SVG.svg>" [out.inc]

Only what reads at the card's size is kept: the body, the two shoulders, the d-pad cross, the share button, and the circles (sticks, d-pad ring, A B X Y, view, menu,
xbox). The A B X Y letters and the xbox logo are filled glyph paths a stroke outline would make blobby at 0.2 scale, so they are left out.
Scale: the body's width becomes 360 card units; the origin is the body's top left corner.
"""
import math
import re
import sys
import xml.etree.ElementTree as ET

NS = "{http://www.w3.org/2000/svg}"
NUM = re.compile(r"[MmLlHhVvCcSsZz]|-?(?:\d*\.\d+|\d+\.?)(?:[eE][-+]?\d+)?")


def cubic(p0, p1, p2, p3, steps):
    pts = []
    for i in range(1, steps + 1):
        t = i / steps
        u = 1 - t
        pts.append((u ** 3 * p0[0] + 3 * u * u * t * p1[0] + 3 * u * t * t * p2[0] + t ** 3 * p3[0],
                    u ** 3 * p0[1] + 3 * u * u * t * p1[1] + 3 * u * t * t * p2[1] + t ** 3 * p3[1]))
    return pts


def flatten(d, steps=14):
    """Flattened subpaths (list of point lists) of an SVG path made of M L H V C S Z (no arcs)."""
    toks = NUM.findall(d)
    i = 0
    cur = (0.0, 0.0)
    start = cur
    last_ctrl = None
    cmd = None
    subs = []
    pts = []

    def num():
        nonlocal i
        v = float(toks[i])
        i += 1
        return v

    while i < len(toks):
        if re.fullmatch(r"[A-Za-z]", toks[i]):
            cmd = toks[i]
            i += 1
            if cmd in "Zz":
                if pts:
                    subs.append((pts, True))
                pts = []
                cur = start
                last_ctrl = None
                continue
        rel = cmd.islower()
        c = cmd.upper()
        if c == "M":
            x, y = num(), num()
            cur = (cur[0] + x, cur[1] + y) if rel else (x, y)
            if pts:
                subs.append((pts, False))
            pts = [cur]
            start = cur
            cmd = "l" if rel else "L"   # further pairs are line-tos
            last_ctrl = None
        elif c == "L":
            x, y = num(), num()
            cur = (cur[0] + x, cur[1] + y) if rel else (x, y)
            pts.append(cur)
            last_ctrl = None
        elif c == "H":
            x = num()
            cur = (cur[0] + x if rel else x, cur[1])
            pts.append(cur)
            last_ctrl = None
        elif c == "V":
            y = num()
            cur = (cur[0], cur[1] + y if rel else y)
            pts.append(cur)
            last_ctrl = None
        elif c == "C":
            v = [num() for _ in range(6)]
            if rel:
                v = [v[0] + cur[0], v[1] + cur[1], v[2] + cur[0], v[3] + cur[1], v[4] + cur[0], v[5] + cur[1]]
            p1, p2, p3 = (v[0], v[1]), (v[2], v[3]), (v[4], v[5])
            pts.extend(cubic(cur, p1, p2, p3, steps))
            cur, last_ctrl = p3, p2
        elif c == "S":
            v = [num() for _ in range(4)]
            if rel:
                v = [v[0] + cur[0], v[1] + cur[1], v[2] + cur[0], v[3] + cur[1]]
            p1 = (2 * cur[0] - last_ctrl[0], 2 * cur[1] - last_ctrl[1]) if last_ctrl else cur
            p2, p3 = (v[0], v[1]), (v[2], v[3])
            pts.extend(cubic(cur, p1, p2, p3, steps))
            cur, last_ctrl = p3, p2
        else:
            raise ValueError("unsupported path command " + cmd)
    if pts:
        subs.append((pts, False))
    return subs


def main():
    src = sys.argv[1]
    out = sys.argv[2] if len(sys.argv) > 2 else None
    root = ET.parse(src).getroot()
    paths = [e.get("d") for e in root.iter(NS + "path")]
    circles = [(float(e.get("cx")), float(e.get("cy")), float(e.get("r"))) for e in root.iter(NS + "circle")]

    body = flatten(next(d for d in paths if d.startswith("M2662,630.58")), 12)[0][0]
    shoulder_l = flatten(next(d for d in paths if d.startswith("M1443,623.26")), 14)[0][0]
    shoulder_r = flatten(next(d for d in paths if d.startswith("M2653.21,623.26")), 14)[0][0]
    cross = flatten(next(d for d in paths if d.startswith("M1940.49,1053.79")), 6)[0][0]
    # the share button: a pill, x 1999..2094, y 879.86..929.7 (the SVG path is two lines and two half circles)
    share = []
    cx0, cy0, r0 = 2023.9, 904.78, 24.92
    cx1 = 2069.1
    for k in range(0, 13):
        a = math.pi / 2 + math.pi * k / 12
        share.append((cx0 + r0 * math.cos(a), cy0 + r0 * math.sin(a)))
    for k in range(0, 13):
        a = -math.pi / 2 + math.pi * k / 12
        share.append((cx1 + r0 * math.cos(a), cy0 + r0 * math.sin(a)))

    xs = [p[0] for p in body + shoulder_l + shoulder_r]   # the shoulders poke above the body outline, so the box is their union
    ys = [p[1] for p in body + shoulder_l + shoulder_r]
    minx, maxx, miny, maxy = min(xs), max(xs), min(ys), max(ys)
    s = 360.0 / (maxx - minx)
    H = (maxy - miny) * s

    def L(p):
        return ((p[0] - minx) * s, (p[1] - miny) * s)

    def dedupe(pts, eps=0.25):
        """Drops points closer than eps card units to the previous one (the path has zero-length segments) and a last point that repeats the first."""
        out = []
        for p in pts:
            q = L(p)
            if not out or math.hypot(q[0] - out[-1][0], q[1] - out[-1][1]) >= eps:
                out.append(q)
        if len(out) > 2 and math.hypot(out[0][0] - out[-1][0], out[0][1] - out[-1][1]) < eps:
            out.pop()
        return out

    def fmt(pts):
        return ", ".join("{%.1ff, %.1ff}" % p for p in dedupe(pts))

    roles = {  # by (cx rounded, r rounded)
        (2376, 58): "X", (2606, 58): "B", (2491, 925 // 1 and 58, ): None,
    }
    named = []
    for (cx, cy, r) in circles:
        if abs(r - 57.76) < 0.1:
            role = {"X": abs(cx - 2375.95) < 1, "B": abs(cx - 2605.63) < 1, "A": abs(cy - 925.05) < 1, "Y": abs(cy - 695.37) < 1}
            role = next(k for k, v in role.items() if v)
        elif abs(r - 94.87) < 0.1:
            role = "LS_OUTER" if cx < 2048 else "RS_OUTER"
        elif abs(r - 63.82) < 0.1:
            role = "LS" if cx < 2048 else "RS"
        elif abs(r - 140.02) < 0.1:
            role = "DPAD"
        elif abs(r - 65.67) < 0.1:
            role = "XBOX"
        elif abs(r - 40.03) < 0.1:
            role = "VIEW" if cx < 2048 else "MENU"
        else:
            raise ValueError("unknown circle %r" % ((cx, cy, r),))
        lx, ly = L((cx, cy))
        named.append((role, lx, ly, r * s))

    # Callout anchors on the shoulders: the upper (outer) edge is the trigger, the lower edge the bumper. Mirror for the right (centre x = 4097 / 2 in SVG units).
    def edge_points(shoulder, x0):
        """Where the vertical line x = x0 enters and leaves the closed shoulder polygon: (upper point, lower point)."""
        ys_at = []
        for a, b in zip(shoulder, shoulder[1:] + shoulder[:1]):
            if (a[0] - x0) * (b[0] - x0) <= 0 and a[0] != b[0]:
                t = (x0 - a[0]) / (b[0] - a[0])
                ys_at.append(a[1] + t * (b[1] - a[1]))
        return (x0, min(ys_at)), (x0, max(ys_at))

    # The trigger dot sits on the upper edge toward the outer end, the bumper dot on the lower edge nearer the middle, so the two dots are apart.
    lt = edge_points(shoulder_l, 1540.0)[0]
    lb = edge_points(shoulder_l, 1700.0)[1]
    rt = edge_points(shoulder_r, 4097.0 - 1540.0)[0]
    rb = edge_points(shoulder_r, 4097.0 - 1700.0)[1]
    anchors = {"LT": lt, "LB": lb, "RT": rt, "RB": rb}
    for role in ("LS", "RS", "Y"):
        c = next(n for n in named if n[0] == role)
        anchors[role] = None
    lines = []
    lines.append("// BEGIN generated gamepad outline (Tools/gamepad_outline/svg_to_cpp.py from Jake's Xbox controller outline SVG; do not edit by hand)")
    lines.append("// The controller box is 360 x %.1f card units; origin = the body's top left." % H)
    lines.append("static const FGamepadPoint kBodyPts[] = {%s};" % fmt(body))
    lines.append("static const FGamepadPoint kShoulderLPts[] = {%s};" % fmt(shoulder_l))
    lines.append("static const FGamepadPoint kShoulderRPts[] = {%s};" % fmt(shoulder_r))
    lines.append("static const FGamepadPoint kDpadCrossPts[] = {%s};" % fmt(cross))
    lines.append("static const FGamepadPoint kSharePts[] = {%s};" % fmt(share))
    lines.append("static const struct { const char* Role; float X, Y, R; } kPadCircles[] = {")
    for (role, x, y, r) in named:
        lines.append('\t{"%s", %.1ff, %.1ff, %.1ff},' % (role, x, y, r))
    lines.append("};")
    lines.append("static const float kPadBoxHeight = %.1ff;" % H)
    anchor_txt = {k: (L(v) if v else None) for k, v in anchors.items()}
    for role in ("LS", "RS", "Y"):
        c = next(n for n in named if n[0] == role)
        anchor_txt[role] = (c[1], c[2])
    lines.append("// anchors: " + "; ".join("%s (%.1f, %.1f)" % (k, v[0], v[1]) for k, v in anchor_txt.items()))
    lines.append("// END generated gamepad outline")
    text = "\n".join(lines) + "\n"
    if out:
        open(out, "w", encoding="utf-8").write(text)
    print("body points", len(body), "box 360 x %.1f" % H, "scale %.4f" % s)
    for k, v in anchor_txt.items():
        print("anchor", k, "%.1f, %.1f" % v)
    for (role, x, y, r) in named:
        print("circle", role, "%.1f, %.1f r %.1f" % (x, y, r))
    print("lens L", "min y %.1f max y %.1f" % (min(L(p)[1] for p in shoulder_l), max(L(p)[1] for p in shoulder_l)))


main()
