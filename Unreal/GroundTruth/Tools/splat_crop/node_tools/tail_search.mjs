// Hug-safe, hidden route tail from the ORIGINAL Waimea route (station K) to a site: hybrid A* on (x, y, heading) with 10 m steps and five curvature choices.
// Hard limits: ground rise per 10 m and per 20 m, radar floor above ground >= minFloor, smallest radius >= R. Soft costs: low floor margin, steep rise, curvature changes.
// usage: node tail_search.mjs <out.json> <siteE> <siteN> [maxRise20=0.16] [R=115] [minFloor=25] [Kfrom=60] [Kto=80] [tol=6]
import fs from 'node:fs';
import { makeTerrain } from './corridor_lib.mjs';

const ROOT = process.env.GT_PROJECT || decodeURIComponent(new URL('../../..', import.meta.url).pathname).replace(/^\/([A-Za-z]:)/, '$1').replace(/\/$/, '');
const SCR = process.env.SCR;
const [OUT, SE, SN] = [process.argv[2], Number(process.argv[3]), Number(process.argv[4])];
const MAXRISE = Number(process.argv[5] || 0.16), R = Number(process.argv[6] || 115), MINFLOOR = Number(process.argv[7] || 25);
const K0 = Number(process.argv[8] || 60), K1 = Number(process.argv[9] || 80), TOL = Number(process.argv[10] || 6);
const MID = 'vr_petrel_kauai_waimea';
const orig = JSON.parse(fs.readFileSync(`${ROOT}/Config/missions.json`, 'utf8')).missions.find((x) => x.mission_id === MID);
const terr = makeTerrain(ROOT, MID, orig.origin);
const route = orig.route_enu_m;
const STEP = 10;
const gnd = (E, N) => terr.ground(E, N), flo = (E, N) => terr.floor(E, N);
const KAPPAS = [-1 / R, -0.5 / R, 0, 0.5 / R, 1 / R];

class Heap { // binary min-heap on f
  constructor() { this.a = []; }
  push(n) { const a = this.a; a.push(n); let i = a.length - 1; while (i > 0) { const p = (i - 1) >> 1; if (a[p].f <= a[i].f) break; [a[p], a[i]] = [a[i], a[p]]; i = p; } }
  pop() { const a = this.a; const top = a[0]; const last = a.pop(); if (a.length) { a[0] = last; let i = 0; for (;;) { let l = 2 * i + 1, r = l + 1, m = i; if (l < a.length && a[l].f < a[m].f) m = l; if (r < a.length && a[r].f < a[m].f) m = r; if (m === i) break; [a[m], a[i]] = [a[i], a[m]]; i = m; } } return top; }
  get size() { return this.a.length; }
}

function plan(K) {
  const P0 = route[K], Pm = route[K - 1], Pp = route[K + 1];
  const th0 = Math.atan2(Pp[0] - Pm[0], Pp[1] - Pm[1]);
  const start = { x: P0[0], y: P0[1], th: th0, g: 0, f: 0, ki: 2, parent: null, gr: gnd(P0[0], P0[1]), gr2: gnd(P0[0], P0[1]) };
  const h = new Heap(); h.push(start);
  const best = new Map(); const key = (n) => `${Math.round(n.x / 6)},${Math.round(n.y / 6)},${Math.round((((n.th % (2 * Math.PI)) + 2 * Math.PI) % (2 * Math.PI)) / (6 * Math.PI / 180))},${n.ki}`;
  best.set(key(start), 0);
  let expanded = 0;
  while (h.size && expanded < 600000) {
    const n = h.pop(); expanded++;
    if (Math.hypot(SE - n.x, SN - n.y) <= TOL) { const path = []; for (let c = n; c; c = c.parent) path.push([c.x, c.y]); path.reverse(); return { path, expanded }; }
    for (let ki = 0; ki < KAPPAS.length; ki++) {
      const kap = KAPPAS[ki]; const dth = kap * STEP; const mth = n.th + dth / 2;
      const x = n.x + STEP * Math.sin(mth), y = n.y + STEP * Math.cos(mth); const th = n.th + dth;
      const gr = gnd(x, y); if (Number.isNaN(gr)) continue;
      if (gr - n.gr > MAXRISE * 1.25 * STEP) continue;                 // per 10 m (a little looser than the 20 m rule)
      if (n.parent && gr - n.gr2 > MAXRISE * 2 * STEP) continue;        // per 20 m
      const fl = flo(x, y); if (Number.isNaN(fl)) continue; const fa = fl - gr; if (fa < MINFLOOR) continue;
      const rise = Math.max(0, (gr - n.gr) / STEP);
      let g = n.g + STEP + Math.abs(ki - n.ki) * 1.5 + Math.max(0, 40 - fa) * 0.25 + Math.max(0, rise - 0.08) * 120;
      const nn = { x, y, th, g, f: 0, ki, parent: n, gr, gr2: n.gr }; const k = key(nn);
      if (best.has(k) && best.get(k) <= g) continue; best.set(k, g);
      nn.f = g + Math.hypot(SE - x, SN - y); h.push(nn);
    }
  }
  return null;
}

// light smoothing of the interior of the tail (first 2 and last 2 points fixed), then metrics
function smooth(pts, iters = 12) {
  let p = pts.map((q) => q.slice());
  for (let it = 0; it < iters; it++) { const q = p.map((r) => r.slice()); for (let i = 2; i < p.length - 2; i++) { q[i][0] = 0.25 * p[i - 1][0] + 0.5 * p[i][0] + 0.25 * p[i + 1][0]; q[i][1] = 0.25 * p[i - 1][1] + 0.5 * p[i][1] + 0.25 * p[i + 1][1]; } p = q; }
  return p;
}
function metrics(full, kIndex) { // full = base route points 0..K then the tail; metrics over the tail stretch from kIndex-6
  const n = full.length; const cum = [0]; for (let i = 1; i < n; i++) cum.push(cum[i - 1] + Math.hypot(full[i][0] - full[i - 1][0], full[i][1] - full[i - 1][1]));
  let minR = 1e9; for (let i = Math.max(2, kIndex - 4); i < n - 2; i++) { const a = full[i - 2], b = full[i], c = full[i + 2]; const ab = Math.hypot(b[0] - a[0], b[1] - a[1]), bc = Math.hypot(c[0] - b[0], c[1] - b[1]), ca = Math.hypot(a[0] - c[0], a[1] - c[1]); const a2 = Math.abs((b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])); if (a2 > 1e-6) minR = Math.min(minR, ab * bc * ca / (2 * a2)); }
  const g = full.map((p) => gnd(p[0], p[1])), fa = full.map((p, i) => flo(p[0], p[1]) - g[i]);
  const win = (W) => { let w = -1e9; for (let i = kIndex; i < n; i++) { const j = Math.max(0, i - Math.round(W / 10)); w = Math.max(w, (g[i] - g[j]) / (cum[i] - cum[j])); } return w; };
  let minFa = 1e9; for (let i = kIndex; i < n; i++) minFa = Math.min(minFa, fa[i]);
  return { length: cum[n - 1], tail: cum[n - 1] - cum[kIndex], minR, rise20: win(20), rise40: win(40), rise80: win(80), minFloorAgl: minFa, groundEnd: g[n - 1], groundK: g[kIndex] };
}
const results = [];
for (let K = K0; K <= K1; K += 2) {
  const r = plan(K); if (!r) { console.log(`K=${K}: none`); continue; }
  const base = route.slice(0, K + 1).map((p) => [p[0], p[1]]);
  const tailPts = r.path.slice(1);
  const sm = smooth(r.path); // r.path[0] is route[K]
  const full = base.concat(sm.slice(1));
  const m = metrics(full, K);
  results.push({ K, s0: K * 10, expanded: r.expanded, ...m, tail: sm.map((p) => [p[0], p[1]]), raw: r.path });
  console.log(`K=${K} (s=${K * 10}) total ${m.length.toFixed(0)} m, tail ${m.tail.toFixed(0)} m, min radius ${m.minR.toFixed(0)}, rise 20/40/80 m = ${(m.rise20 * 100).toFixed(0)}/${(m.rise40 * 100).toFixed(0)}/${(m.rise80 * 100).toFixed(0)} %, min floor AGL ${m.minFloorAgl.toFixed(0)}, end ground ${m.groundEnd.toFixed(1)} (K ground ${m.groundK.toFixed(1)})`);
}
fs.writeFileSync(OUT, JSON.stringify({ site: [SE, SN], MAXRISE, R, MINFLOOR, results }));
