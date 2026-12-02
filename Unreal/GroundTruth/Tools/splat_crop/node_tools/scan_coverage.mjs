// Radial coverage / height profile of a (multi-tile) splat scan around the crop origin.
// usage: node scan_coverage.mjs <label> <alphaMin> <tile.glb> [more tiles...]
import fs from 'node:fs';
import zlib from 'node:zlib';
const [label, alphaArg, ...files] = process.argv.slice(2); const alphaMin = Number(alphaArg) * 255;
const pts = []; // [E,N,U,alphaByte,scaleMaxM]
for (const f of files) {
  let buf = fs.readFileSync(f); if (buf[0] === 0x1f && buf[1] === 0x8b) buf = zlib.gunzipSync(buf);
  const jl = buf.readUInt32LE(12); const gltf = JSON.parse(buf.slice(20, 20 + jl).toString('utf8'));
  const bl = buf.readUInt32LE(20 + jl); const bin = buf.slice(28 + jl, 28 + jl + bl);
  const bv = gltf.bufferViews[0]; const raw = zlib.gunzipSync(bin.slice(bv.byteOffset || 0, (bv.byteOffset || 0) + bv.byteLength));
  const n = raw.readUInt32LE(8), frac = raw[13]; const pos = raw.subarray(16, 16 + n * 9), alpha = raw.subarray(16 + n * 9, 16 + n * 9 + n);
  const scale = raw.subarray(16 + n * 9 + n + n * 3, 16 + n * 9 + n + n * 3 + n * 3);
  const M = gltf.nodes[0].matrix; const off = [M[12], -M[14], M[13]];
  for (let i = 0; i < n; i++) { const p = [0, 0, 0]; for (let a = 0; a < 3; a++) { const b = i * 9 + a * 3; let v = pos[b] | (pos[b + 1] << 8) | (pos[b + 2] << 16); if (v & 0x800000) v -= 1 << 24; p[a] = v / (1 << frac) + off[a]; } pts.push([p[0], p[1], p[2], alpha[i], Math.exp(Math.max(scale[i * 3], scale[i * 3 + 1], scale[i * 3 + 2]) / 16 - 10)]); }
}
console.log(label, 'splats', pts.length);
// find the horizontal centre: the crop origin is E=N=0 in the asset frame (ground at U=0 when local)
const C = 2, Rm = 80, G = Rm * 2 / C; const cells = Array.from({ length: G * G }, () => []);
for (const p of pts) { if (p[3] < alphaMin) continue; const gx = Math.floor((p[0] + Rm) / C), gy = Math.floor((p[1] + Rm) / C); if (gx < 0 || gy < 0 || gx >= G || gy >= G) continue; cells[gy * G + gx].push(p[2]); }
const ring = (a, b) => { let tot = 0, cov = 0, zs = []; for (let gy = 0; gy < G; gy++) for (let gx = 0; gx < G; gx++) { const e = (gx + 0.5) * C - Rm, nn = (gy + 0.5) * C - Rm, r = Math.hypot(e, nn); if (r < a || r >= b) continue; tot++; const c = cells[gy * G + gx]; if (c.length >= 3) { cov++; c.sort((x, y) => x - y); zs.push(c[Math.floor(c.length * 0.1)]); } } zs.sort((x, y) => x - y); return { cov: tot ? cov / tot : 0, n: tot, zlo: zs[Math.floor(zs.length * 0.1)], zmed: zs[Math.floor(zs.length * 0.5)], zhi: zs[Math.floor(zs.length * 0.9)] }; };
console.log('radius band: coverage (cells with >=3 splats of alpha>=' + alphaArg + '), ground z (p10 per cell) p10/p50/p90 [relative to the asset origin]');
for (let r = 0; r < 70; r += 4) { const q = ring(r, r + 4); console.log(`  r ${String(r).padStart(2)}-${String(r + 4).padEnd(2)} m: cover ${(q.cov * 100).toFixed(0).padStart(3)}%  z ${q.zlo === undefined ? '-' : q.zlo.toFixed(1)} / ${q.zmed === undefined ? '-' : q.zmed.toFixed(1)} / ${q.zhi === undefined ? '-' : q.zhi.toFixed(1)}`); }

// azimuth sectors (compass: 0 = north, clockwise) for the apron r 28-44 m and the bowl r < 28 m
console.log('apron r 28-44 m by compass sector (cover %, ground z p10/p50/p90):');
for (let s = 0; s < 8; s++) {
  let tot = 0, cov = 0; const zs = [];
  for (let gy = 0; gy < G; gy++) for (let gx = 0; gx < G; gx++) { const e = (gx + 0.5) * C - Rm, nn = (gy + 0.5) * C - Rm, r = Math.hypot(e, nn); if (r < 28 || r >= 44) continue; const az = (Math.atan2(e, nn) * 180 / Math.PI + 360) % 360; if (Math.floor(((az + 22.5) % 360) / 45) !== s) continue; tot++; const c = cells[gy * G + gx]; if (c.length >= 3) { cov++; c.sort((x, y) => x - y); zs.push(c[Math.floor(c.length * 0.1)]); } }
  zs.sort((x, y) => x - y); console.log(`  sector ${s * 45}deg: cover ${(100 * cov / tot).toFixed(0)}%  z ${zs.length ? zs[Math.floor(zs.length * 0.1)].toFixed(1) + ' / ' + zs[Math.floor(zs.length * 0.5)].toFixed(1) + ' / ' + zs[Math.floor(zs.length * 0.9)].toFixed(1) : '-'}`);
}
