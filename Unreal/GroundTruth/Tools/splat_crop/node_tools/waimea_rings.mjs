// Ring-by-ring mismatch between the terrain and the scan's ground at a chosen site, compass heading and vertical offset (the crop-origin shift of the "frame trap" included): how the hole radius is chosen.
// usage: node waimea_rings.mjs <scratch dir with surf/> <siteE> <siteN> <heading deg> <vertical offset m>
import fs from 'node:fs';
import { readFobhgt, makeFrame } from './dem_lib.mjs';
const ROOT = process.env.GT_PROJECT || decodeURIComponent(new URL('../../..', import.meta.url).pathname).replace(/^\/([A-Za-z]:)/, '$1').replace(/\/$/, ''); const SCRATCH = process.argv[2];
const [SE, SN, HD, VOFF] = process.argv.slice(3).map(Number);
const MID = 'vr_petrel_kauai_waimea';
const dem = readFobhgt(`${ROOT}/Content/GroundTruthData/RadarFloor/real/${MID}/${MID}_ground.fobhgt`);
const m = JSON.parse(fs.readFileSync(`${ROOT}/Config/missions.json`, 'utf8')).missions.find((x) => x.mission_id === MID);
const frame = makeFrame(m.origin.lon, m.origin.lat);
const [wE, sN] = frame.toEnu(dem.west, dem.south), [eE, nN] = frame.toEnu(dem.east, dem.north); const dx = (eE - wE) / (dem.cols - 1), dy = (nN - sN) / (dem.rows - 1);
const bil = (E, N) => { const x = (E - wE) / dx, y = (nN - N) / dy; const x0 = Math.floor(x), y0 = Math.floor(y), x1 = Math.min(x0 + 1, dem.cols - 1), y1 = Math.min(y0 + 1, dem.rows - 1), tx = x - x0, ty = y - y0; const a = dem.data; return (a[y0 * dem.cols + x0] * (1 - tx) + a[y0 * dem.cols + x1] * tx) * (1 - ty) + (a[y1 * dem.cols + x0] * (1 - tx) + a[y1 * dem.cols + x1] * tx) * ty; };
const surf = JSON.parse(fs.readFileSync(`${SCRATCH}/surf/substation_lod3_surface.json`, 'utf8')); const { C, Rm, G } = surf; const ground = surf.ground.map((v) => (v === null ? NaN : v));
const top = surf.top.map((v) => (v === null ? NaN : v));
const scanAt = (arr, x, y) => { const gx = Math.floor((x + Rm) / C), gy = Math.floor((y + Rm) / C); if (gx < 0 || gy < 0 || gx >= G || gy >= G) return NaN; return arr[gy * G + gx]; };
const th = HD * Math.PI / 180; // compass clockwise turn of the scan; a terrain offset (dE,dN) maps to the scan frame by rotating counter-clockwise by HD
const toScan = (dE, dN) => [dE * Math.cos(th) - dN * Math.sin(th), dE * Math.sin(th) + dN * Math.cos(th)];
const h0 = bil(SE, SN); console.log('site ground', h0.toFixed(2), 'vertical offset', VOFF);
console.log('ring: n  meanDz(terrain - scanGround)  rmsDz   p10..p90 of dz   | scanTop - terrain mean');
for (let r = 6; r <= 66; r += 6) {
  const d = [], dt = []; for (let a = 0; a < 360; a += 4) { const t = a * Math.PI / 180; const dE = r * Math.cos(t), dN = r * Math.sin(t); const [x, y] = toScan(dE, dN); const z = scanAt(ground, x, y - 5) - 453.5, zt = scanAt(top, x, y - 5) - 453.5; const T = bil(SE + dE, SN + dN); if (!Number.isNaN(z)) { d.push(T - (h0 + VOFF + z)); } if (!Number.isNaN(zt)) { dt.push(h0 + VOFF + zt - T); } }
  d.sort((a, b) => a - b); const mean = d.reduce((a, b) => a + b, 0) / d.length; const rms = Math.sqrt(d.reduce((a, b) => a + (b - mean) ** 2, 0) / d.length);
  const meanTop = dt.reduce((a, b) => a + b, 0) / (dt.length || 1);
  console.log(` r=${String(r).padStart(2)} n=${d.length} mean=${mean.toFixed(1).padStart(5)} rms=${rms.toFixed(1)} p10..p90 = ${d[Math.floor(d.length * 0.1)].toFixed(1)}..${d[Math.floor(d.length * 0.9)].toFixed(1)} | top-terr ${meanTop.toFixed(1)}`);
}
