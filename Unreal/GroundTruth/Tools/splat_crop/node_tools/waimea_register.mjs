// Register the substation scan's ground surface to the Waimea terrain: for every candidate centre and compass heading, how well
// does the scan's ground match the DEM? Output the best placements with radar-hiding info and distance to the route.
import fs from 'node:fs';
import path from 'node:path';
import { readFobhgt, makeFrame } from './dem_lib.mjs';

const ROOT = process.env.GT_PROJECT || decodeURIComponent(new URL('../../..', import.meta.url).pathname).replace(/^\/([A-Za-z]:)/, '$1').replace(/\/$/, '');
const SCRATCH = process.argv[2];
const MID = 'vr_petrel_kauai_waimea';
const dem = readFobhgt(`${ROOT}/Content/GroundTruthData/RadarFloor/real/${MID}/${MID}_ground.fobhgt`);
const flo = readFobhgt(`${ROOT}/Content/GroundTruthData/RadarFloor/real/${MID}/${MID}_floor.fobhgt`);
const m = JSON.parse(fs.readFileSync(`${ROOT}/Config/missions.json`, 'utf8')).missions.find((x) => x.mission_id === MID);
const frame = makeFrame(m.origin.lon, m.origin.lat);
const [wE, sN] = frame.toEnu(dem.west, dem.south), [eE, nN] = frame.toEnu(dem.east, dem.north);
const dx = (eE - wE) / (dem.cols - 1), dy = (nN - sN) / (dem.rows - 1);
function bil(d, E, N) { const x = (E - wE) / dx, y = (nN - N) / dy; if (x < 0 || y < 0 || x > d.cols - 1 || y > d.rows - 1) return NaN; const x0 = Math.floor(x), y0 = Math.floor(y), x1 = Math.min(x0 + 1, d.cols - 1), y1 = Math.min(y0 + 1, d.rows - 1), tx = x - x0, ty = y - y0; const a = d.data; return (a[y0 * d.cols + x0] * (1 - tx) + a[y0 * d.cols + x1] * tx) * (1 - ty) + (a[y1 * d.cols + x0] * (1 - tx) + a[y1 * d.cols + x1] * tx) * ty; }
const terr = (E, N) => bil(dem, E, N), flr = (E, N) => bil(flo, E, N);

const surf = JSON.parse(fs.readFileSync(`${SCRATCH}/surf/substation_lod3_surface.json`, 'utf8'));
const { C, Rm, G } = surf; const ground = surf.ground.map((v) => (v === null ? NaN : v));
function scanZ(x, y) { // nearest valid cell (bilinear is unreliable with holes)
  const gx = Math.floor((x + Rm) / C), gy = Math.floor((y + Rm) / C); if (gx < 0 || gy < 0 || gx >= G || gy >= G) return NaN; return ground[gy * G + gx];
}
const RINGS = []; for (let r = 5; r <= 60; r += 5) RINGS.push(r);
const NA = 72, DA = 360 / NA;
const S = []; // S[k][j] scan ground at ring k, math angle j*DA (ccw from east), relative to the anchor height 453.5
for (const r of RINGS) { const row = []; for (let j = 0; j < NA; j++) { const th = j * DA * Math.PI / 180; const z = scanZ(r * Math.cos(th), r * Math.sin(th)); row.push(Number.isNaN(z) ? NaN : z - 453.5); } S.push(row); }
const W = RINGS.map((r) => (r < 20 ? 0.3 : r <= 50 ? 1.0 : 0.6));
const SHIFTS = []; for (let h = 0; h < 360; h += 15) SHIFTS.push(h);

const route = m.route_enu_m;
function routeDist(E, N) { let best = 1e9, bi = 0; for (let i = 0; i < route.length - 1; i++) { const [x0, y0] = route[i], [x1, y1] = route[i + 1]; const ddx = x1 - x0, ddy = y1 - y0; const L2 = ddx * ddx + ddy * ddy; let t = L2 ? ((E - x0) * ddx + (N - y0) * ddy) / L2 : 0; t = Math.max(0, Math.min(1, t)); const d = Math.hypot(E - (x0 + t * ddx), N - (y0 + t * ddy)); if (d < best) { best = d; bi = i + t; } } return { d: best, idx: bi }; }

const results = [];
const T = RINGS.map(() => new Float64Array(NA));
for (let E = wE + 70; E <= eE - 70; E += 10) for (let N = sN + 70; N <= nN - 70; N += 10) {
  let ok = true;
  for (let k = 0; k < RINGS.length && ok; k++) for (let j = 0; j < NA; j++) { const th = j * DA * Math.PI / 180; const z = terr(E + RINGS[k] * Math.cos(th), N + RINGS[k] * Math.sin(th)); if (Number.isNaN(z)) { ok = false; break; } T[k][j] = z; }
  if (!ok) continue;
  const h0 = terr(E, N);
  let best = null;
  for (const hd of SHIFTS) {
    // compass heading hd turns the scan clockwise by hd: terrain math angle = scan angle - hd  => scan index = terrain index + hd/DA
    const sh = Math.round(hd / DA);
    let sw = 0, se = 0, n = 0; const errs = [];
    for (let k = 0; k < RINGS.length; k++) for (let j = 0; j < NA; j++) { const s = S[k][(j + sh) % NA]; if (Number.isNaN(s)) continue; const e = T[k][j] - s; errs.push([e, W[k]]); sw += W[k]; se += W[k] * e; n++; }
    if (n < 400) continue;
    const v = se / sw; let ss = 0; for (const [e, w] of errs) ss += w * (e - v) * (e - v);
    const rms = Math.sqrt(ss / sw);
    if (!best || rms < best.rms) { const abs = errs.map(([e]) => Math.abs(e - v)).sort((a, b) => a - b); best = { hd, v, rms, p90: abs[Math.floor(abs.length * 0.9)], n }; }
  }
  if (!best) continue;
  const rd = routeDist(E, N); const fl = flr(E, N);
  results.push({ E, N, h: h0, hd: best.hd, v: +best.v.toFixed(2), rms: +best.rms.toFixed(2), p90: +best.p90.toFixed(2), routeDist: +rd.d.toFixed(0), routeIdx: +rd.idx.toFixed(0), floorAgl: +(fl - h0).toFixed(0) });
}
results.sort((a, b) => a.rms - b.rms);
fs.writeFileSync(path.join(SCRATCH, 'waimea_out', 'register_all.json'), JSON.stringify(results));
const cur = results.find((r) => Math.abs(r.E - -690) <= 5 && Math.abs(r.N - -460) <= 5);
console.log('candidates', results.length, '| near current relay (-690,-460):', JSON.stringify(cur));
console.log('best 20 anywhere:'); for (const r of results.slice(0, 20)) console.log(' ', JSON.stringify(r));
const near = results.filter((r) => r.routeDist < 300 && r.routeIdx >= 60);
console.log('best 25 within 300 m of the last 900 m of route:'); for (const r of near.slice(0, 25)) console.log(' ', JSON.stringify(r));
