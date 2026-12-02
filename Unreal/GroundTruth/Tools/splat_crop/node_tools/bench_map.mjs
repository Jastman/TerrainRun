// Map of the Waimea box: hillshade + 10 m contours, radar floor AGL < 25 m shaded red, route(s) and candidate sites. usage: node bench_map.mjs <out.png> <E0> <E1> <N0> <N1> [pxPerM] [extra.json]
import fs from 'node:fs';
import { makeTerrain } from './corridor_lib.mjs';
import { writePng, Canvas } from './dem_lib.mjs';
const ROOT = process.env.GT_PROJECT || decodeURIComponent(new URL('../../..', import.meta.url).pathname).replace(/^\/([A-Za-z]:)/, '$1').replace(/\/$/, '');
const SCR = process.env.SCR; const [OUT, E0, E1, N0, N1, PX] = [process.argv[2], ...process.argv.slice(3, 7).map(Number), Number(process.argv[7] || 1.5)];
const MID = 'vr_petrel_kauai_waimea';
const orig = JSON.parse(fs.readFileSync(`${ROOT}/Config/missions.json`, 'utf8')).missions.find((x) => x.mission_id === MID);
const cur = JSON.parse(fs.readFileSync(`${ROOT}/Config/missions.json`, 'utf8')).missions.find((x) => x.mission_id === MID);
const terr = makeTerrain(ROOT, MID, orig.origin);
const W = Math.round((E1 - E0) * PX), H = Math.round((N1 - N0) * PX); const cv = new Canvas(W, H);
const px = (E) => (E - E0) * PX, py = (N) => (N1 - N) * PX;
const g = new Float32Array(W * H), fl = new Float32Array(W * H);
for (let y = 0; y < H; y++) for (let x = 0; x < W; x++) { const E = E0 + x / PX, N = N1 - y / PX; g[y * W + x] = terr.ground(E, N); fl[y * W + x] = terr.floor(E, N); }
for (let y = 0; y < H; y++) for (let x = 0; x < W; x++) {
  const i = y * W + x; const h = g[i]; if (Number.isNaN(h)) { cv.set(x, y, 40, 40, 40); continue; }
  const hx = g[y * W + Math.min(W - 1, x + 2)] - g[y * W + Math.max(0, x - 2)], hy = g[Math.min(H - 1, y + 2) * W + x] - g[Math.max(0, y - 2) * W + x];
  const shade = Math.max(0, Math.min(1, 0.6 + (-hx * 0.7 - hy * 0.7) / (4 / PX * 8)));  // light from the north west
  const t = Math.max(0, Math.min(1, (h - 480) / 220)); const r = 60 + 170 * t, gg = 110 + 110 * (1 - Math.abs(t - 0.5) * 1.2), b = 70 + 60 * (1 - t);
  cv.set(x, y, r * shade, gg * shade, b * shade);
  const f = fl[i] - h; if (!Number.isNaN(f) && f < 25) cv.set(x, y, 230, 30, 30, 0.35);
  else if (!Number.isNaN(f) && f < 35) cv.set(x, y, 240, 160, 20, 0.25);
  // contour every 10 m
  const hr = g[y * W + Math.min(W - 1, x + 1)], hd = g[Math.min(H - 1, y + 1) * W + x];
  if (Math.floor(h / 10) !== Math.floor(hr / 10) || Math.floor(h / 10) !== Math.floor(hd / 10)) cv.set(x, y, 20, 20, 20, Math.floor(h / 50) !== Math.floor(hr / 50) ? 0.55 : 0.18);
}
const poly = (pts, r, gg, b, w = 1) => { for (let i = 1; i < pts.length; i++) cv.line(px(pts[i - 1][0]), py(pts[i - 1][1]), px(pts[i][0]), py(pts[i][1]), r, gg, b); };
poly(orig.route_enu_m, 255, 255, 255);          // original route white
poly(cur.route_enu_m, 40, 120, 255);            // current (flawed) new route blue
for (let i = 0; i < orig.route_enu_m.length; i += 10) cv.disc(px(orig.route_enu_m[i][0]), py(orig.route_enu_m[i][1]), 2, 255, 255, 0);
const extra = process.argv[8] ? JSON.parse(fs.readFileSync(process.argv[8], 'utf8')) : null;
if (extra?.paths) for (const p of extra.paths) poly(p.pts, ...(p.color || [0, 255, 255]));
if (extra?.sites) for (const s of extra.sites) { cv.ring(px(s[0]), py(s[1]), 6, 255, 0, 255); cv.disc(px(s[0]), py(s[1]), 2, 255, 0, 255); }
// 100 m grid ticks
for (let E = Math.ceil(E0 / 100) * 100; E <= E1; E += 100) for (let N = Math.ceil(N0 / 100) * 100; N <= N1; N += 100) cv.disc(px(E), py(N), 1, 0, 0, 0);
writePng(OUT, W, H, cv.buf); console.log('wrote', OUT, W, 'x', H);
