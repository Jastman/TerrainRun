// Corridor station generator following the definitions in the groundtruth.corridor/1 files, plus a validator against an existing file.
import fs from 'node:fs';
import { readFobhgt, makeFrame } from './dem_lib.mjs';

export function makeTerrain(root, mid, origin) {
  const dem = readFobhgt(`${root}/Content/GroundTruthData/RadarFloor/real/${mid}/${mid}_ground.fobhgt`);
  const flo = readFobhgt(`${root}/Content/GroundTruthData/RadarFloor/real/${mid}/${mid}_floor.fobhgt`);
  const frame = makeFrame(origin.lon, origin.lat);
  const [wE, sN] = frame.toEnu(dem.west, dem.south), [eE, nN] = frame.toEnu(dem.east, dem.north);
  const dx = (eE - wE) / (dem.cols - 1), dy = (nN - sN) / (dem.rows - 1);
  const bil = (d, E, N) => { const x = (E - wE) / dx, y = (nN - N) / dy; if (x < 0 || y < 0 || x > d.cols - 1 || y > d.rows - 1) return NaN; const x0 = Math.floor(x), y0 = Math.floor(y), x1 = Math.min(x0 + 1, d.cols - 1), y1 = Math.min(y0 + 1, d.rows - 1), tx = x - x0, ty = y - y0; const a = d.data; return (a[y0 * d.cols + x0] * (1 - tx) + a[y0 * d.cols + x1] * tx) * (1 - ty) + (a[y1 * d.cols + x0] * (1 - tx) + a[y1 * d.cols + x1] * tx) * ty; };
  return { ground: (E, N) => bil(dem, E, N), floor: (E, N) => bil(flo, E, N), frame };
}

// heading (deg, compass) of travel at station i from neighbours
export function headings(pts) { return pts.map((p, i) => { const a = pts[Math.max(0, i - 1)], b = pts[Math.min(pts.length - 1, i + 1)]; return (Math.atan2(b[0] - a[0], b[1] - a[1]) * 180 / Math.PI + 360) % 360; }); }

// flight height model variants (absolute metres) per station
export function flightHeights(pts, gnd, terr, agl, variant) {
  if (variant === 'plain') return gnd.map((g) => g + agl);
  // highest ground within W m of the centreline point (all directions), then smoothed along s
  const W = variant === 'max100' ? 100 : 60;
  const hi = pts.map((p) => { let mx = -1e9; for (let r = 0; r <= W; r += 10) { const k = r === 0 ? 1 : Math.max(8, Math.round(2 * Math.PI * r / 10)); for (let i = 0; i < k; i++) { const t = 2 * Math.PI * i / k; const h = terr.ground(p[0] + r * Math.cos(t), p[1] + r * Math.sin(t)); if (!Number.isNaN(h)) mx = Math.max(mx, h); } } return mx; });
  const sm = hi.map((_, i) => { let s = 0, c = 0; for (let j = Math.max(0, i - 3); j <= Math.min(hi.length - 1, i + 3); j++) { s += hi[j]; c++; } return s / c; });
  return sm.map((h) => h + agl);
}

export function level(pts, gnd, terr, agl, variant, reach = 800, step = 5, wall = 400) {
  const hd = headings(pts); const fh = flightHeights(pts, gnd, terr, agl, variant);
  const out = { agl_m: agl, half_left_m: [], half_right_m: [], wall_left_m: [], wall_right_m: [], open_left: [], open_right: [] };
  for (let i = 0; i < pts.length; i++) {
    const t = hd[i] * Math.PI / 180; const fwd = [Math.sin(t), Math.cos(t)]; const left = [-fwd[1], fwd[0]];
    for (const [side, nrm] of [['left', left], ['right', [-left[0], -left[1]]]]) {
      let first = null;
      for (let d = step; d <= reach; d += step) { const h = terr.ground(pts[i][0] + nrm[0] * d, pts[i][1] + nrm[1] * d); if (Number.isNaN(h)) break; if (h >= fh[i]) { first = d; break; } }
      let wl = 0;
      if (first !== null) { let mx = -1e9; for (let d = first; d <= first + wall; d += step) { const h = terr.ground(pts[i][0] + nrm[0] * d, pts[i][1] + nrm[1] * d); if (!Number.isNaN(h)) mx = Math.max(mx, h); } wl = Math.max(0, mx - fh[i]); }
      out[`half_${side}_m`].push(first === null ? reach : first); out[`wall_${side}_m`].push(first === null ? 0 : Math.round(wl)); out[`open_${side}`].push(first === null ? 1 : 0);
    }
  }
  return out;
}

export function validate(corrFile, terr, variants = ['plain', 'max60', 'max100']) {
  const c = JSON.parse(fs.readFileSync(corrFile, 'utf8'));
  const pts = c.stations.east_m.map((e, i) => [e, c.stations.north_m[i]]); const gnd = c.stations.ground_m;
  for (const v of variants) {
    for (const lv of c.levels) {
      const mine = level(pts, gnd, terr, lv.agl_m, v);
      const stat = (a, b) => { let n = 0, s = 0, mx = 0, exact = 0; for (let i = 0; i < a.length; i++) { const d = Math.abs(a[i] - b[i]); s += d; mx = Math.max(mx, d); n++; if (d < 0.5) exact++; } return `mean|d|=${(s / n).toFixed(1)} max=${mx.toFixed(0)} exact=${(100 * exact / n).toFixed(0)}%`; };
      console.log(`variant ${v} agl ${lv.agl_m}: half_left ${stat(mine.half_left_m, lv.half_left_m)} | half_right ${stat(mine.half_right_m, lv.half_right_m)} | wall_left ${stat(mine.wall_left_m, lv.wall_left_m)} | wall_right ${stat(mine.wall_right_m, lv.wall_right_m)}`);
    }
  }
}
