// Hillshade map of a FOBHGT1 raster (the 12 km Waimea raster by default) with the mission box, the current route, the radar and marked sites.
// usage: node raster_map.mjs <out.png> [raster.fobhgt] [zoom E0 E1 N0 N1 in ENU metres about the mission origin] [pxPerM]
import fs from 'node:fs';
import { readFobhgt, makeFrame, writePng, Canvas } from './dem_lib.mjs';

const ROOT = process.env.GT_PROJECT || decodeURIComponent(new URL('../../..', import.meta.url).pathname).replace(/^\/([A-Za-z]:)/, '$1').replace(/\/$/, '');
const MID = 'vr_petrel_kauai_waimea';
const OUT = process.argv[2];
const RASTER = process.argv[3] && process.argv[3] !== '-' ? process.argv[3] : `${ROOT}/Content/GroundTruthData/RadarFloor/real/waimea_cwt_12000m_10m.fobhgt`;
const m = JSON.parse(fs.readFileSync(`${ROOT}/Config/missions.json`, 'utf8')).missions.find((x) => x.mission_id === MID);
const frame = makeFrame(m.origin.lon, m.origin.lat);
const dem = readFobhgt(RASTER);
const [wE, sN] = frame.toEnu(dem.west, dem.south), [eE, nN] = frame.toEnu(dem.east, dem.north);
const dx = (eE - wE) / (dem.cols - 1), dy = (nN - sN) / (dem.rows - 1);
const [E0, E1, N0, N1] = process.argv[4] ? process.argv.slice(4, 8).map(Number) : [wE, eE, sN, nN];
const PX = Number(process.argv[8] || 0.1);                       // pixels per metre
const W = Math.round((E1 - E0) * PX), H = Math.round((N1 - N0) * PX);
const bil = (E, N) => { const x = (E - wE) / dx, y = (nN - N) / dy; if (x < 0 || y < 0 || x > dem.cols - 1 || y > dem.rows - 1) return NaN; const x0 = Math.floor(x), y0 = Math.floor(y), x1 = Math.min(x0 + 1, dem.cols - 1), y1 = Math.min(y0 + 1, dem.rows - 1), tx = x - x0, ty = y - y0; const a = dem.data; return (a[y0 * dem.cols + x0] * (1 - tx) + a[y0 * dem.cols + x1] * tx) * (1 - ty) + (a[y1 * dem.cols + x0] * (1 - tx) + a[y1 * dem.cols + x1] * tx) * ty; };
const cv = new Canvas(W, H); const px = (E) => (E - E0) * PX, py = (N) => (N1 - N) * PX;
const g = new Float32Array(W * H);
for (let y = 0; y < H; y++) for (let x = 0; x < W; x++) g[y * W + x] = bil(E0 + x / PX, N1 - y / PX);
let zmin = 1e9, zmax = -1e9; for (const v of g) if (!Number.isNaN(v)) { zmin = Math.min(zmin, v); zmax = Math.max(zmax, v); }
const step = Math.max(1, Math.round(1 / (PX * Math.min(dx, dy)))) ;
for (let y = 0; y < H; y++) for (let x = 0; x < W; x++) {
  const h = g[y * W + x]; if (Number.isNaN(h)) { cv.set(x, y, 30, 30, 30); continue; }
  const k = Math.max(1, Math.round(dx * PX)); const hx = g[y * W + Math.min(W - 1, x + k)] - g[y * W + Math.max(0, x - k)], hy = g[Math.min(H - 1, y + k) * W + x] - g[Math.max(0, y - k) * W + x];
  const shade = Math.max(0.15, Math.min(1.2, 0.7 + (-hx * 0.6 - hy * 0.6) / (2 * k / PX) * 1.2));
  const t = Math.max(0, Math.min(1, (h - zmin) / (zmax - zmin)));
  const r = 70 + 150 * t, gg = 120 + 90 * (1 - Math.abs(t - 0.45) * 1.6), b = 80 + 60 * (1 - t);
  cv.set(x, y, Math.min(255, r * shade), Math.min(255, gg * shade), Math.min(255, b * shade));
  const hr = g[y * W + Math.min(W - 1, x + 1)], hd = g[Math.min(H - 1, y + 1) * W + x];
  if (Math.floor(h / 50) !== Math.floor(hr / 50) || Math.floor(h / 50) !== Math.floor(hd / 50)) cv.set(x, y, 20, 20, 20, 0.35);
}
const poly = (pts, r, gg, b) => { for (let i = 1; i < pts.length; i++) cv.line(px(pts[i - 1][0]), py(pts[i - 1][1]), px(pts[i][0]), py(pts[i][1]), r, gg, b); };
// mission box (1800 m about the origin), route, radar
const box = [[-900, -900], [900, -900], [900, 900], [-900, 900], [-900, -900]]; poly(box, 255, 255, 0);
poly(m.route_enu_m, 255, 255, 255);
if (m.radar?.enu_m) { cv.ring(px(m.radar.enu_m[0]), py(m.radar.enu_m[1]), 6, 255, 0, 0); cv.disc(px(m.radar.enu_m[0]), py(m.radar.enu_m[1]), 2, 255, 0, 0); }
const extra = process.env.MAP_EXTRA ? JSON.parse(fs.readFileSync(process.env.MAP_EXTRA, 'utf8')) : null;
if (extra?.paths) for (const p of extra.paths) poly(p.pts, ...(p.color || [0, 255, 255]));
if (extra?.sites) for (const s of extra.sites) { cv.ring(px(s[0]), py(s[1]), 7, 255, 0, 255); cv.disc(px(s[0]), py(s[1]), 2, 255, 0, 255); }
for (let E = Math.ceil(E0 / 1000) * 1000; E <= E1; E += 1000) for (let N = Math.ceil(N0 / 1000) * 1000; N <= N1; N += 1000) cv.disc(px(E), py(N), 2, 0, 0, 0);
writePng(OUT, W, H, cv.buf); console.log(`wrote ${OUT} ${W}x${H}; raster E ${wE.toFixed(0)}..${eE.toFixed(0)} N ${sN.toFixed(0)}..${nN.toFixed(0)}, heights ${zmin.toFixed(0)}..${zmax.toFixed(0)}`);
