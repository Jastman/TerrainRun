// Inspect Cesium ion splat tilesets: structure, bounding volumes, splat counts and SPZ statistics.
// The token comes from the environment (GT_SPLAT_ION_TOKEN) and is only sent as a Bearer header to api.cesium.com.
// It is never printed. Downloaded tiles go to the output directory given as argv[2] (a new, empty directory).
import fs from 'node:fs';
import path from 'node:path';
import zlib from 'node:zlib';

const token = process.env.GT_SPLAT_ION_TOKEN;
if (!token) { console.error('no GT_SPLAT_ION_TOKEN in the environment'); process.exit(2); }
const outDir = process.argv[2];
const ids = process.argv.slice(3).map(Number);
fs.mkdirSync(outDir, { recursive: true });

const gunzipIfNeeded = (buf) => (buf.length > 2 && buf[0] === 0x1f && buf[1] === 0x8b) ? zlib.gunzipSync(buf) : buf;

async function getJson(url, bearer) {
  const r = await fetch(url, { headers: { Authorization: `Bearer ${bearer}` } });
  if (!r.ok) throw new Error(`HTTP ${r.status} for ${url.split('?')[0]}`);
  return JSON.parse(gunzipIfNeeded(Buffer.from(await r.arrayBuffer())).toString('utf8'));
}
async function getBin(url, bearer) {
  const r = await fetch(url, { headers: { Authorization: `Bearer ${bearer}` } });
  if (!r.ok) throw new Error(`HTTP ${r.status} for ${url.split('?')[0]}`);
  return Buffer.from(await r.arrayBuffer());
}

function parseGlb(buf) {
  buf = gunzipIfNeeded(buf);
  const magic = buf.readUInt32LE(0), ver = buf.readUInt32LE(4);
  if (magic !== 0x46546c67 || ver !== 2) throw new Error('not glb2');
  const jl = buf.readUInt32LE(12);
  const gltf = JSON.parse(buf.slice(20, 20 + jl).toString('utf8'));
  const bl = buf.readUInt32LE(20 + jl);
  const bin = buf.slice(28 + jl, 28 + jl + bl);
  return { gltf, bin };
}

function decodeSpz(gltf, bin) {
  const bv = gltf.bufferViews[0];
  const raw = zlib.gunzipSync(bin.slice(bv.byteOffset || 0, (bv.byteOffset || 0) + bv.byteLength));
  const magic = raw.readUInt32LE(0), version = raw.readUInt32LE(4), n = raw.readUInt32LE(8);
  const shDeg = raw[12], fracBits = raw[13], flags = raw[14];
  if (magic !== 0x5053474e) throw new Error('bad spz magic');
  const shDim = [0, 3, 8, 15][shDeg];
  const rotW = version >= 3 ? 4 : 3;
  let o = 16;
  const pos = raw.subarray(o, o + n * 9); o += n * 9;
  const alpha = raw.subarray(o, o + n); o += n;
  const color = raw.subarray(o, o + n * 3); o += n * 3;
  const scale = raw.subarray(o, o + n * 3); o += n * 3;
  const rot = raw.subarray(o, o + n * rotW); o += n * rotW;
  o += n * shDim * 3;
  return { version, n, shDeg, fracBits, flags, pos, alpha, color, scale, rot, sizeOk: o === raw.length, parsed: o, have: raw.length };
}

function stats(spz) {
  const { n, pos, alpha, color, scale, fracBits } = spz;
  const mn = [1e9, 1e9, 1e9], mx = [-1e9, -1e9, -1e9];
  const P = new Float64Array(n * 3);
  for (let i = 0; i < n; i++) {
    for (let a = 0; a < 3; a++) {
      const b = i * 9 + a * 3;
      let v = pos[b] | (pos[b + 1] << 8) | (pos[b + 2] << 16);
      if (v & 0x800000) v -= 1 << 24;
      v /= (1 << fracBits);
      P[i * 3 + a] = v;
      if (v < mn[a]) mn[a] = v;
      if (v > mx[a]) mx[a] = v;
    }
  }
  // alpha histogram (0..255 -> 8 bins) and mean
  const ah = new Array(8).fill(0); let asum = 0;
  for (let i = 0; i < n; i++) { ah[alpha[i] >> 5]++; asum += alpha[i] / 255; }
  // colour mean (bytes) and luminance
  let cr = 0, cg = 0, cb = 0;
  for (let i = 0; i < n; i++) { cr += color[i * 3]; cg += color[i * 3 + 1]; cb += color[i * 3 + 2]; }
  // scale (log) -> metres: byte/16 - 10
  const sc = []; for (let i = 0; i < n; i++) { const s = Math.exp(Math.max(scale[i * 3], scale[i * 3 + 1], scale[i * 3 + 2]) / 16 - 10); sc.push(s); }
  sc.sort((a, b) => a - b);
  const q = (p) => sc[Math.min(n - 1, Math.floor(p * n))];
  // height percentiles along axis 2 and radius percentiles in axes 0-1
  const z = []; const r = [];
  for (let i = 0; i < n; i++) { z.push(P[i * 3 + 2]); r.push(Math.hypot(P[i * 3], P[i * 3 + 1])); }
  z.sort((a, b) => a - b); r.sort((a, b) => a - b);
  const pq = (arr, p) => arr[Math.min(n - 1, Math.floor(p * n))];
  return {
    n, min: mn.map((x) => +x.toFixed(2)), max: mx.map((x) => +x.toFixed(2)),
    alphaMean: +(asum / n).toFixed(3), alphaHist8: ah,
    rgbMeanByte: [cr / n, cg / n, cb / n].map((x) => +x.toFixed(1)),
    scaleMax_m: { p50: +q(0.5).toFixed(3), p90: +q(0.9).toFixed(3), p99: +q(0.99).toFixed(3), max: +sc[n - 1].toFixed(2) },
    z_pct: [0.01, 0.05, 0.5, 0.95, 0.99].map((p) => +pq(z, p).toFixed(1)),
    r_pct: [0.5, 0.9, 0.99].map((p) => +pq(r, p).toFixed(1)),
  };
}

function walk(tile, depth, acc) {
  const c = tile.content || {};
  const uri = c.uri || c.url || null;
  acc.push({ depth, uri, geometricError: tile.geometricError, refine: tile.refine, bv: tile.boundingVolume, hasTransform: !!tile.transform, kids: (tile.children || []).length });
  for (const ch of tile.children || []) walk(ch, depth + 1, acc);
}

for (const id of ids) {
  try {
    const ep = await getJson(`https://api.cesium.com/v1/assets/${id}/endpoint`, token);
    const tsUrl = ep.url; const bearer = ep.accessToken;
    const ts = await getJson(tsUrl, bearer);
    const ver = new URL(tsUrl).searchParams.get('v');
    const tiles = []; walk(ts.root, 0, tiles);
    const d = path.join(outDir, String(id)); fs.mkdirSync(d, { recursive: true });
    fs.writeFileSync(path.join(d, 'tileset.json'), JSON.stringify(ts, null, 1));
    console.log(`=== asset ${id}: type=${ep.type} tiles=${tiles.length} rootGeometricError=${ts.geometricError} tilesetRefine=${ts.root.refine} asset=${JSON.stringify(ts.asset)} extensionsUsed=${JSON.stringify(ts.extensionsUsed || [])} rootTransform=${ts.root.transform ? JSON.stringify(ts.root.transform) : 'none'}`);
    let k = 0;
    for (const t of tiles) {
      const bv = t.bv; let bvs = '';
      if (bv.box) { const b = bv.box; bvs = `box c=[${b.slice(0, 3).map((x) => +x.toFixed(1))}] half=[${[b.slice(3, 6), b.slice(6, 9), b.slice(9, 12)].map((v) => +Math.hypot(...v).toFixed(1))}]`; }
      else if (bv.region) bvs = `region ${JSON.stringify(bv.region.map((x) => +x.toFixed(5)))}`;
      else if (bv.sphere) bvs = `sphere ${JSON.stringify(bv.sphere)}`;
      let extra = '';
      if (t.uri) {
        const url = new URL(t.uri, tsUrl); if (ver) url.searchParams.set('v', ver);
        const buf = await getBin(url.toString(), bearer);
        const f = path.join(d, `tile_${k}.glb`); fs.writeFileSync(f, buf);
        try {
          const { gltf, bin } = parseGlb(buf);
          const spz = decodeSpz(gltf, bin);
          const s = stats(spz);
          const nodeM = gltf.nodes && gltf.nodes[0] && gltf.nodes[0].matrix ? gltf.nodes[0].matrix.map((x) => +(+x).toFixed(3)).join(',') : 'none';
          const ext = Object.keys((gltf.meshes?.[0]?.primitives?.[0]?.extensions) || {});
          extra = ` | uri=${t.uri} bytes=${buf.length} spz v${spz.version} n=${s.n} sh=${spz.shDeg} frac=${spz.fracBits} sizeOk=${spz.sizeOk} nodeMatrix=[${nodeM}] primExt=${ext.join('+')} min=${JSON.stringify(s.min)} max=${JSON.stringify(s.max)} zPct(1,5,50,95,99)=${JSON.stringify(s.z_pct)} rPct(50,90,99)=${JSON.stringify(s.r_pct)} alphaMean=${s.alphaMean} alphaHist8=${JSON.stringify(s.alphaHist8)} rgbMean=${JSON.stringify(s.rgbMeanByte)} scaleMax_m=${JSON.stringify(s.scaleMax_m)}`;
        } catch (e) { extra = ` | uri=${t.uri} bytes=${buf.length} DECODE FAIL ${e.message}`; }
      }
      console.log(`  tile ${k++} depth=${t.depth} ge=${t.geometricError} refine=${t.refine || '-'} kids=${t.kids} transform=${t.hasTransform} ${bvs}${extra}`);
    }
  } catch (e) {
    console.log(`=== asset ${id}: FAILED ${String(e.message).replace(/access_token=[^&\s]+/g, 'access_token=REDACTED')}`);
  }
}
