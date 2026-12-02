// Build height fields (ground = low percentile, top = high percentile) of a splat scan from its single-tile GLB.
// usage: node scan_surface.mjs <tile.glb> <outdir> <label> [alphaMin=0.35]
import fs from 'node:fs';
import path from 'node:path';
import zlib from 'node:zlib';
import { writePng, Canvas } from './dem_lib.mjs';

const [glbPath, outDir, label] = process.argv.slice(2, 5);
const alphaMin = Number(process.argv[5] || 0.35) * 255;
let buf = fs.readFileSync(glbPath); if (buf[0] === 0x1f && buf[1] === 0x8b) buf = zlib.gunzipSync(buf);
const jl = buf.readUInt32LE(12); const gltf = JSON.parse(buf.slice(20, 20 + jl).toString('utf8'));
const bl = buf.readUInt32LE(20 + jl); const bin = buf.slice(28 + jl, 28 + jl + bl);
const bv = gltf.bufferViews[0]; const raw = zlib.gunzipSync(bin.slice(bv.byteOffset || 0, (bv.byteOffset || 0) + bv.byteLength));
const n = raw.readUInt32LE(8), frac = raw[13];
const pos = raw.subarray(16, 16 + n * 9), alpha = raw.subarray(16 + n * 9, 16 + n * 9 + n);
const M = gltf.nodes[0].matrix; // column-major; ENU offset = (tx, -tz, ty)
const off = [M[12], -M[14], M[13]];
const P = new Float32Array(n * 3);
for (let i = 0; i < n; i++) for (let a = 0; a < 3; a++) { const b = i * 9 + a * 3; let v = pos[b] | (pos[b + 1] << 8) | (pos[b + 2] << 16); if (v & 0x800000) v -= 1 << 24; P[i * 3 + a] = v / (1 << frac) + off[a]; }
console.log(label, 'splats', n, 'node offset ENU', off.map((x) => +x.toFixed(2)));
// grid in tile ENU (E,N,U); the tile origin is the anchor (U relative to the anchor's ellipsoid height, as stored)
const C = 2, Rm = 80, G = Math.round(2 * Rm / C);
const cells = Array.from({ length: G * G }, () => []);
for (let i = 0; i < n; i++) {
  if (alpha[i] < alphaMin) continue;
  const gx = Math.floor((P[i * 3] + Rm) / C), gy = Math.floor((P[i * 3 + 1] + Rm) / C);
  if (gx < 0 || gy < 0 || gx >= G || gy >= G) continue;
  cells[gy * G + gx].push(P[i * 3 + 2]);
}
const pct = (arr, p) => { if (!arr.length) return NaN; arr.sort((a, b) => a - b); return arr[Math.min(arr.length - 1, Math.floor(p * arr.length))]; };
const ground = new Float32Array(G * G), top = new Float32Array(G * G), cnt = new Uint32Array(G * G);
for (let k = 0; k < G * G; k++) { cnt[k] = cells[k].length; ground[k] = cells[k].length >= 3 ? pct(cells[k], 0.1) : NaN; top[k] = cells[k].length >= 3 ? pct(cells[k], 0.9) : NaN; }
// stats of ground height by radius band
const bands = [[0, 15], [15, 30], [30, 45], [45, 60], [60, 76]];
for (const [a, b] of bands) { const v = []; for (let gy = 0; gy < G; gy++) for (let gx = 0; gx < G; gx++) { const e = (gx + 0.5) * C - Rm, nn = (gy + 0.5) * C - Rm; const r = Math.hypot(e, nn); const gv = ground[gy * G + gx]; if (r >= a && r < b && !Number.isNaN(gv)) v.push(gv); } v.sort((x, y) => x - y); if (v.length) console.log(` ground z r[${a},${b}): n=${v.length} p5=${v[Math.floor(v.length * 0.05)].toFixed(1)} p50=${v[Math.floor(v.length * 0.5)].toFixed(1)} p95=${v[Math.floor(v.length * 0.95)].toFixed(1)}`); }
// best-fit plane of ground in r<60
let sx = 0, sy = 0, sz = 0, N = 0; const pts = [];
for (let gy = 0; gy < G; gy++) for (let gx = 0; gx < G; gx++) { const e = (gx + 0.5) * C - Rm, nn = (gy + 0.5) * C - Rm; const gv = ground[gy * G + gx]; if (Math.hypot(e, nn) < 60 && !Number.isNaN(gv)) { pts.push([e, nn, gv]); sx += e; sy += nn; sz += gv; N++; } }
const cx = sx / N, cy = sy / N, cz = sz / N; let sxx = 0, sxy = 0, syy = 0, sxz = 0, syz = 0;
for (const p of pts) { const dx = p[0] - cx, dy = p[1] - cy, dz = p[2] - cz; sxx += dx * dx; sxy += dx * dy; syy += dy * dy; sxz += dx * dz; syz += dy * dz; }
const det = sxx * syy - sxy * sxy, a = (sxz * syy - syz * sxy) / det, b = (syz * sxx - sxz * sxy) / det;
console.log(` ground plane r<60: dz/dE=${a.toFixed(3)} dz/dN=${b.toFixed(3)} slope=${(Math.atan(Math.hypot(a, b)) * 180 / Math.PI).toFixed(1)} deg, downhill bearing=${((Math.atan2(-a, -b) * 180 / Math.PI + 360) % 360).toFixed(0)} deg, z at centre(0,0)=${(cz - a * cx - b * cy).toFixed(2)}`);
fs.writeFileSync(path.join(outDir, `${label}_surface.json`), JSON.stringify({ C, Rm, G, ground: Array.from(ground).map((x) => (Number.isNaN(x) ? null : +x.toFixed(2))), top: Array.from(top).map((x) => (Number.isNaN(x) ? null : +x.toFixed(2))), count: Array.from(cnt) }));
// picture: ground height colour (left) and top height (right), with 10 m rings
let zmin = 1e9, zmax = -1e9; for (let k = 0; k < G * G; k++) { if (!Number.isNaN(ground[k])) { zmin = Math.min(zmin, ground[k]); zmax = Math.max(zmax, ground[k]); } if (!Number.isNaN(top[k])) zmax = Math.max(zmax, top[k]); }
const S = 4; const cv = new Canvas(2 * G * S, G * S);
const col = (z) => { const t = Math.max(0, Math.min(1, (z - zmin) / (zmax - zmin))); return [255 * Math.min(1, 2 * t), 255 * (1 - Math.abs(2 * t - 1)), 255 * Math.max(0, 1 - 2 * t)]; };
for (let gy = 0; gy < G; gy++) for (let gx = 0; gx < G; gx++) for (const [arr, ox] of [[ground, 0], [top, G * S]]) {
  const z = arr[(G - 1 - gy) * G + gx]; // north up
  for (let yy = 0; yy < S; yy++) for (let xx = 0; xx < S; xx++) { if (Number.isNaN(z)) cv.set(ox + gx * S + xx, gy * S + yy, 30, 30, 30); else { const c = col(z); cv.set(ox + gx * S + xx, gy * S + yy, c[0], c[1], c[2]); } }
}
for (const R of [27, 45, 60, 74]) for (const ox of [0, G * S]) cv.ring(ox + G * S / 2, G * S / 2, R / C * S, 255, 255, 255, 0.7);
writePng(path.join(outDir, `${label}_surface.png`), 2 * G * S, G * S, cv.buf);
console.log(' zrange', zmin.toFixed(1), zmax.toFixed(1), 'wrote picture');
