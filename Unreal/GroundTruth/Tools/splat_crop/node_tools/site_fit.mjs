// Fit the substation scan's ground to the DEM at ONE site: heading scan 1 deg steps, prints rms/p90/voff, then the ring table at the best.
import fs from 'node:fs';
import { readFobhgt, makeFrame } from './dem_lib.mjs';
const ROOT = process.env.GT_PROJECT || decodeURIComponent(new URL('../../..', import.meta.url).pathname).replace(/^\/([A-Za-z]:)/, '$1').replace(/\/$/, ''); const SCRATCH = process.env.SCR;
const [SE, SN, H0, H1] = process.argv.slice(2).map(Number);
const MID = 'vr_petrel_kauai_waimea';
const dem = readFobhgt(`${ROOT}/Content/GroundTruthData/RadarFloor/real/${MID}/${MID}_ground.fobhgt`);
const m = JSON.parse(fs.readFileSync(`${ROOT}/Config/missions.json`, 'utf8')).missions.find((x) => x.mission_id === MID);
const frame = makeFrame(m.origin.lon, m.origin.lat);
const [wE, sN] = frame.toEnu(dem.west, dem.south), [eE, nN] = frame.toEnu(dem.east, dem.north); const dx = (eE - wE) / (dem.cols - 1), dy = (nN - sN) / (dem.rows - 1);
const bil = (E, N) => { const x = (E - wE) / dx, y = (nN - N) / dy; const x0 = Math.floor(x), y0 = Math.floor(y), x1 = Math.min(x0 + 1, dem.cols - 1), y1 = Math.min(y0 + 1, dem.rows - 1), tx = x - x0, ty = y - y0; const a = dem.data; return (a[y0 * dem.cols + x0] * (1 - tx) + a[y0 * dem.cols + x1] * tx) * (1 - ty) + (a[y1 * dem.cols + x0] * (1 - tx) + a[y1 * dem.cols + x1] * tx) * ty; };
const surf = JSON.parse(fs.readFileSync(`${SCRATCH}/surf/substation_lod3_surface.json`, 'utf8')); const { C, Rm, G } = surf; const ground = surf.ground.map((v) => (v === null ? NaN : v));
const scanAt = (x, y) => { const gx = Math.floor((x + Rm) / C), gy = Math.floor((y - 5 + Rm) / C); if (gx < 0 || gy < 0 || gx >= G || gy >= G) return NaN; return ground[gy * G + gx]; };
const RINGS = []; for (let r = 3; r <= 60; r += 3) RINGS.push(r); const W = RINGS.map((r) => (r < 20 ? 0.3 : r <= 50 ? 1.0 : 0.6));
const h0 = bil(SE, SN); console.log('site ground', h0.toFixed(2));
let best = null;
for (let hd = H0; hd <= H1; hd += 1) {
  const th = hd * Math.PI / 180; let sw = 0, se = 0; const errs = [];
  for (let k = 0; k < RINGS.length; k++) for (let a = 0; a < 360; a += 5) { const t = a * Math.PI / 180; const dE = RINGS[k] * Math.cos(t), dN = RINGS[k] * Math.sin(t); const x = dE * Math.cos(th) - dN * Math.sin(th), y = dE * Math.sin(th) + dN * Math.cos(th); const s = scanAt(x, y); if (Number.isNaN(s)) continue; const e = bil(SE + dE, SN + dN) - (s - 453.5); errs.push([e, W[k]]); sw += W[k]; se += W[k] * e; }
  const v = se / sw; let ss = 0; for (const [e, w] of errs) ss += w * (e - v) ** 2; const rms = Math.sqrt(ss / sw);
  if (!best || rms < best.rms) best = { hd, rms, voff: v };
  if (hd % 5 === 0) console.log(` hd ${hd}: rms ${rms.toFixed(2)} voff ${v.toFixed(2)}`);
}
console.log('BEST', JSON.stringify(best));
