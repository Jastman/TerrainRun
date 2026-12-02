// Generate the corridor, route profile and floor header for the new Waimea route. Output goes to petrel_new/ (the repo is not touched here).
import fs from 'node:fs';
import path from 'node:path';
import crypto from 'node:crypto';
import { makeTerrain, level, headings } from './corridor_lib.mjs';

const ROOT = process.env.GT_PROJECT || decodeURIComponent(new URL('../../..', import.meta.url).pathname).replace(/^\/([A-Za-z]:)/, '$1').replace(/\/$/, '');
const SCRATCH = process.argv[2]; const OUTDIR = path.join(SCRATCH, 'petrel_new');
const MID = 'vr_petrel_kauai_waimea'; const FLOOR_DIR = `${ROOT}/Content/GroundTruthData/RadarFloor/real/${MID}`;
const R = JSON.parse(fs.readFileSync(path.join(OUTDIR, 'route.json'), 'utf8'));
const gatesNew = JSON.parse(fs.readFileSync(path.join(OUTDIR, 'gates.json'), 'utf8'));
const corrOld = JSON.parse(fs.readFileSync(`${FLOOR_DIR}/${MID}_corridor.json`, 'utf8'));
const profOldText = fs.readFileSync(`${FLOOR_DIR}/${MID}_route_profile.csv`, 'utf8').trim().split('\n');
const profOld = profOldText.slice(1).map((l) => l.split(',').map(Number));
const header = JSON.parse(fs.readFileSync(`${FLOOR_DIR}/${MID}_floor.json`, 'utf8'));
const m = JSON.parse(fs.readFileSync(`${ROOT}/Config/missions.json`, 'utf8')).missions.find((x) => x.mission_id === MID);
const terr = makeTerrain(ROOT, MID, m.origin);
const K = R.K, route = R.route, cum = R.cum; const n = route.length;
const round = (x, d) => Math.round(x * 10 ** d) / 10 ** d;
const keep = K; // stations 0..K-1 keep their original corridor/profile values; K.. are recomputed (K itself has new neighbours)

// station arc length: original multiples of ten up to K, then 10 m steps along the new tail, the last one the true length
const sOf = (i) => (i <= K ? i * 10 : round(K * 10 + (cum[i] - cum[K]), 1));
const s = route.map((_, i) => sOf(i));
const lonlat = route.map((p) => terr.frame.toLonLat(p[0], p[1]));
const gnd = route.map((p, i) => (i < keep ? corrOld.stations.ground_m[i] : round(terr.ground(p[0], p[1]), 2)));
const hd = headings(route).map((h, i) => (i < keep - 1 ? corrOld.stations.heading_deg[i] : round(h, 1)));
// radius: circumradius through (i-1, i, i+1) -> compare with the original file's definition on the kept stations
const radius = route.map((_, i) => { if (i === 0 || i === n - 1) return null; const a = route[i - 1], b = route[i], c = route[i + 1]; const ab = Math.hypot(b[0] - a[0], b[1] - a[1]), bc = Math.hypot(c[0] - b[0], c[1] - b[1]), ca = Math.hypot(a[0] - c[0], a[1] - c[1]); const a2 = Math.abs((b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])); return a2 < 1e-6 ? null : ab * bc * ca / (2 * a2); });
{ let ok = 0, tot = 0; for (let i = 1; i < 90; i++) { const o = corrOld.stations.radius_m[i]; const r = radius[i]; if (o == null || r == null) continue; tot++; if (Math.abs(r - o) / o < 0.5) ok++; } console.log(`radius formula check on kept stations: ${ok}/${tot} within 50 % of the file (the file's own smoothing differs for gentle curves)`); }
const radiusOut = route.map((_, i) => (i < keep - 1 ? corrOld.stations.radius_m[i] : (radius[i] == null || radius[i] > 100000 ? null : Math.round(radius[i]))));

// ---- levels ----
const lev = corrOld.levels.map((lv) => {
  const mine = level(route, gnd, terr, lv.agl_m, 'plain'); const o = {};
  for (const k of ['half_left_m', 'half_right_m', 'wall_left_m', 'wall_right_m', 'open_left', 'open_right']) o[k] = mine[k].map((v, i) => (i < keep ? lv[k][i] : v));
  return { agl_m: lv.agl_m, half_left_m: o.half_left_m, half_right_m: o.half_right_m, wall_left_m: o.wall_left_m, wall_right_m: o.wall_right_m, open_left: o.open_left, open_right: o.open_right };
});
const corr = JSON.parse(JSON.stringify(corrOld));
corr.stations = { s_m: s, east_m: route.map((p) => p[0]), north_m: route.map((p) => p[1]), lon: lonlat.map((q) => round(q[0], 7)), lat: lonlat.map((q) => round(q[1], 7)), ground_m: gnd, heading_deg: hd, radius_m: radiusOut };
corr.levels = lev;
const corrText = JSON.stringify(corr);
fs.writeFileSync(path.join(OUTDIR, 'corridor.json'), corrText);

// ---- altitude profile for the tail: through gate 5, gate 6 and 25 m above the bench at the end ----
const PLAN = JSON.parse(fs.readFileSync(path.join(OUTDIR, 'gate_plan.json'), 'utf8')); const KEEP = PLAN.keep, END_AGL = PLAN.endAgl ?? 25;
const alt91 = profOld[K][5]; const newGates = gatesNew.gates.slice(KEEP);
const sEnd = s[n - 1];
const ctrl = [[s[K], alt91], ...newGates.map((g) => [g.s_m, g.height_abs_m]), [sEnd, gnd[n - 1] + END_AGL]];
const lineAt = (x) => { for (let i = 0; i + 1 < ctrl.length; i++) if (x <= ctrl[i + 1][0]) { const t = (x - ctrl[i][0]) / (ctrl[i + 1][0] - ctrl[i][0]); return ctrl[i][1] + (ctrl[i + 1][1] - ctrl[i][1]) * t; } return ctrl[ctrl.length - 1][1]; };

// the assumed profile may not fall faster than 18 % from the original altitude at the branch (the original bake's own limit is 25 %): above the hugging line near the gates, which is fine for an assumption
const altAt = (x) => Math.max(lineAt(x), alt91 - 0.18 * (x - s[K]));
// ---- profile rows ----
const rows = [];
for (let i = 0; i < n; i++) {
  if (i < keep) { rows.push(profOld[i]); continue; }
  const E = route[i][0], N = route[i][1]; const g = terr.ground(E, N), f = terr.floor(E, N); const alt = i === K ? alt91 : altAt(s[i]);
  let hi = -1e9; for (let r = 0; r <= 40; r += 5) { const k = r === 0 ? 1 : Math.max(8, Math.round(2 * Math.PI * r / 5)); for (let a = 0; a < k; a++) { const t = 2 * Math.PI * a / k; const h = terr.ground(E + r * Math.cos(t), N + r * Math.sin(t)); if (!Number.isNaN(h)) hi = Math.max(hi, h); } }
  const margin = alt - f;
  rows.push([s[i], round(lonlat[i][0], 6), round(lonlat[i][1], 6), round(g, 2), round(f, 2), round(alt, 2), round(margin, 2), round(f - g, 2), margin > 0 ? 1 : 0, round(alt - hi, 1)]);
}
const fmtRow = (r) => `${r[0].toFixed(1)},${r[1].toFixed(6)},${r[2].toFixed(6)},${r[3].toFixed(2)},${r[4].toFixed(2)},${r[5].toFixed(2)},${r[6].toFixed(2)},${r[7].toFixed(2)},${r[8]},${r[9].toFixed(1)}`;
const csv = [profOldText[0], ...rows.map((r, i) => (i < keep ? profOldText[i + 1] : fmtRow(r)))].join('\n') + '\n';
fs.writeFileSync(path.join(OUTDIR, 'route_profile.csv'), csv);
// tail checks
let minAgl = 1e9, minMargin = 1e9, maxGrade = 0, minWall = 1e9, exposedTail = 0;
for (let i = K; i < n; i++) { const r = rows[i]; minAgl = Math.min(minAgl, r[5] - r[3]); minMargin = Math.min(minMargin, -r[6]); minWall = Math.min(minWall, r[9]); if (r[8]) exposedTail++; if (i > K) maxGrade = Math.max(maxGrade, Math.abs(r[5] - rows[i - 1][5]) / (s[i] - s[i - 1])); }
console.log(`tail check: min AGL ${minAgl.toFixed(1)} m (route min was 21.5), min hidden margin ${minMargin.toFixed(1)} m, max flight grade ${(maxGrade * 100).toFixed(1)} %, min wall clearance ${minWall.toFixed(1)} m, exposed tail rows ${exposedTail}`);
// whole-route stats for the header
const gAll = rows.map((r) => r[3]); const wcAll = rows.map((r) => r[9]);
let gradeAll = 0; for (let i = 1; i < rows.length; i++) gradeAll = Math.max(gradeAll, Math.abs(rows[i][5] - rows[i - 1][5]) / (s[i] - s[i - 1]));
let exposedRows = rows.filter((r) => r[8] === 1).length;
console.log(`route stats: length ${sEnd}, ground ${Math.min(...gAll)}..${Math.max(...gAll)}, max grade ${gradeAll.toFixed(3)}, min wall clearance ${Math.min(...wcAll)}, exposed rows ${exposedRows} of ${rows.length}`);

// ---- header ----
const h = JSON.parse(JSON.stringify(header));
const gate = (i) => gatesNew.gates[i];
h.route.length_m = sEnd; h.route.par_time_s_at_cruise = round(sEnd / 28, 1);
h.route.polyline_lonlat = lonlat.map((q) => [round(q[0], 6), round(q[1], 6)]);
h.route.ground_m = { max: Math.max(...gAll), min: Math.min(...gAll) };
h.route.min_wall_clearance_m = Math.min(...wcAll); h.route.max_flight_grade = round(gradeAll, 3);
h.route.exposed_fraction_at_agl = round(exposedRows * 10 / (sEnd + 10), 4);
const runsOf = (flag) => { const out = []; let st = null, last = 0; for (let i = 0; i <= n; i++) { const on = i < n && rows[i][8] === flag; if (on) { if (st === null) st = s[i]; last = s[i]; } else if (st !== null) { out.push([st, round(last - st + 10, 0)]); st = null; } } return out; };
h.route.masked_runs = runsOf(0); h.route.exposed_runs = runsOf(1);
h.route.assumptions = header.route.assumptions.split(' (2026-11-29: the rows from s=')[0] + ' (2026-11-29: the rows from s=' + s[K] + ' m on are the hand-laid hugging line through the re-laid gates, about ' + END_AGL + ' m above ground at the end, not the 40 m assumption)';
const d2 = (E, N) => (E * E + N * N) / (2 * 6371000);
const siteE = route[n - 1][0], siteN = route[n - 1][1]; const siteG = round(terr.ground(siteE, siteN), 2); const siteLL = terr.frame.toLonLat(siteE, siteN);
const siteNote = PLAN.siteNote;
for (const key of ['goal', 'relay']) { h.mission_points[key] = { enu_from_mesh_origin_m: [siteE, siteN, round(siteG - 624.13 - d2(siteE, siteN), 2)], ground_m: siteG, lat: round(siteLL[1], 6), lon: round(siteLL[0], 6), note: key === 'goal' ? 'end of the route (the new relay site)' : siteNote }; }
h.gates.gates = gatesNew.gates; h.gates.count = gatesNew.count; h.gates.line = gatesNew.line;
h.corridor.stations = n;
const sha = (t) => crypto.createHash('sha256').update(t).digest('hex');
h.files_sha256.corridor = sha(corrText); h.files_sha256.gates = sha(fs.readFileSync(path.join(OUTDIR, 'gates.json'), 'utf8')); h.files_sha256.route_profile = sha(csv);
fs.writeFileSync(path.join(OUTDIR, 'floor_header.json'), JSON.stringify(h, null, 1) + '\n');
fs.writeFileSync(path.join(OUTDIR, 'summary.json'), JSON.stringify({ K, n, sEnd, siteE, siteN, siteG, facts: R.facts, gradeAll, minWall: Math.min(...wcAll), groundMin: Math.min(...gAll), groundMax: Math.max(...gAll), exposedRows, parNew: round(sEnd / 28, 1) }, null, 1));
console.log('wrote corridor.json, route_profile.csv, floor_header.json, summary.json; site', siteE, siteN, 'ground', siteG);
