// New gate list for the Waimea route: the first KEEP gates unchanged, the rest placed on the new tail from petrel_new/gate_plan.json ({keep, gates:[{s_m, offset_m, height_agl_m, feature}], endAgl}). Prints hidden margins and climb/bank checks.
import fs from 'node:fs';
import path from 'node:path';
import { makeTerrain } from './corridor_lib.mjs';

const ROOT = process.env.GT_PROJECT || decodeURIComponent(new URL('../../..', import.meta.url).pathname).replace(/^\/([A-Za-z]:)/, '$1').replace(/\/$/, '');
const SCRATCH = process.argv[2]; const OUTDIR = path.join(SCRATCH, 'petrel_new');
const MID = 'vr_petrel_kauai_waimea';
const FLOOR_DIR = `${ROOT}/Content/GroundTruthData/RadarFloor/real/${MID}`;
const R = JSON.parse(fs.readFileSync(path.join(OUTDIR, 'route.json'), 'utf8'));
const gatesDoc = JSON.parse(fs.readFileSync(`${FLOOR_DIR}/${MID}_gates.json`, 'utf8'));
const m = JSON.parse(fs.readFileSync(`${ROOT}/Config/missions.json`, 'utf8')).missions.find((x) => x.mission_id === MID);
const terr = makeTerrain(ROOT, MID, m.origin);
const ORIGIN_H = 624.13, EARTH_R = 6371000;
const route = R.route, cum = R.cum;
const at = (s) => { // point and tangent at arc length s
  let i = 0; while (i < cum.length - 2 && cum[i + 1] < s) i++;
  const t = (s - cum[i]) / (cum[i + 1] - cum[i]); const p = [route[i][0] + (route[i + 1][0] - route[i][0]) * t, route[i][1] + (route[i + 1][1] - route[i][1]) * t];
  const a = route[Math.max(0, i - 1)], b = route[Math.min(route.length - 1, i + 2)]; let tx = b[0] - a[0], ty = b[1] - a[1]; const L = Math.hypot(tx, ty); return { p, tan: [tx / L, ty / L] };
};
// new gates 5 and 6: s along the new route, offset (+ = right of travel), height above ground
const PLAN = JSON.parse(fs.readFileSync(path.join(OUTDIR, 'gate_plan.json'), 'utf8')); const KEEP = PLAN.keep, END_AGL = PLAN.endAgl ?? 25;
const NEW = PLAN.gates.map((g, k) => ({ id: KEEP + 1 + k, ...g }));
const lonlat = (E, N) => terr.frame.toLonLat(E, N);
const round = (x, d) => Math.round(x * 10 ** d) / 10 ** d;
const built = [];
for (const g of NEW) {
  const { p, tan } = at(g.s_m); const left = [-tan[1], tan[0]]; const E = p[0] - left[0] * g.offset_m, N = p[1] - left[1] * g.offset_m; // + offset = right = -left
  const ground = terr.ground(E, N), floor = terr.floor(E, N); const absH = ground + g.height_agl_m;
  const d2 = E * E + N * N; const u = absH - ORIGIN_H - d2 / (2 * EARTH_R);
  built.push({ ...g, E, N, ground, floor, absH, u, tan, hidden: floor - absH });
}
for (const b of built) console.log(`gate ${b.id}: s=${b.s_m} offset=${b.offset_m} E=${b.E.toFixed(1)} N=${b.N.toFixed(1)} ground=${b.ground.toFixed(1)} altitude=${b.absH.toFixed(1)} (agl ${b.height_agl_m}) floor=${b.floor.toFixed(1)} hidden margin=${b.hidden.toFixed(1)} m  floor_agl=${(b.floor - b.ground).toFixed(1)}`);
// feasibility: gate 4 -> 5 -> 6 -> end
const g4 = gatesDoc.gates[KEEP - 1]; const pts = [{ E: g4.position_enu_m[0], N: g4.position_enu_m[1], alt: g4.height_abs_m, name: 'g' + KEEP }, ...built.map((b) => ({ E: b.E, N: b.N, alt: b.absH, name: 'g' + b.id })), { E: route[route.length - 1][0], N: route[route.length - 1][1], alt: terr.ground(route[route.length - 1][0], route[route.length - 1][1]) + END_AGL, name: 'end(' + END_AGL + ' agl)' }];
for (let i = 0; i + 1 < pts.length; i++) { const d = Math.hypot(pts[i + 1].E - pts[i].E, pts[i + 1].N - pts[i].N); const dz = pts[i + 1].alt - pts[i].alt; console.log(`  ${pts[i].name} -> ${pts[i + 1].name}: ${d.toFixed(0)} m horizontal, ${dz.toFixed(1)} m climb = ${(100 * dz / d).toFixed(1)}% (${(dz / d * 28).toFixed(1)} m/s at 28 m/s; design limit 5.1 m/s)`); }
// circumradius (rough bank) through consecutive gate centres
for (let i = 1; i + 1 < pts.length; i++) { const a = pts[i - 1], b = pts[i], c = pts[i + 1]; const ab = Math.hypot(b.E - a.E, b.N - a.N), bc = Math.hypot(c.E - b.E, c.N - b.N), ca = Math.hypot(a.E - c.E, a.N - c.N); const area2 = Math.abs((b.E - a.E) * (c.N - a.N) - (b.N - a.N) * (c.E - a.E)); const Rc = ab * bc * ca / (2 * area2); const bank = Math.atan(28 * 28 / (9.81 * Rc)) * 180 / Math.PI; console.log(`  through ${b.name}: circumradius ${Rc.toFixed(0)} m -> bank ${bank.toFixed(1)} deg at 28 m/s (design limit 44.7)`); }

const bankAt = (i) => { if (i < 1 || i + 1 >= pts.length) return 0; const a = pts[i - 1], b = pts[i], c = pts[i + 1]; const ab = Math.hypot(b.E - a.E, b.N - a.N), bc = Math.hypot(c.E - b.E, c.N - b.N), ca = Math.hypot(a.E - c.E, a.N - c.N); const area2 = Math.abs((b.E - a.E) * (c.N - a.N) - (b.N - a.N) * (c.E - a.E)); const Rc = ab * bc * ca / (2 * Math.max(1e-9, area2)); return Math.round(Math.atan(28 * 28 / (9.81 * Rc)) * 180 / Math.PI * 10) / 10; };
// ---- write the new gates file (same schema) ----
const out = JSON.parse(JSON.stringify(gatesDoc));
const mk = (b, bankNext) => {
  const dir = Math.atan2(b.tan[0], b.tan[1]); const next = at(Math.min(cum[cum.length - 1], b.s_m + 10)).p, prev = at(Math.max(0, b.s_m - 10)).p;
  const pitch = Math.atan2(0, 1);
  const [lon, lat] = lonlat(b.E, b.N);
  return { id: b.id, s_m: b.s_m, offset_m: b.offset_m, height_agl_m: b.height_agl_m, radius_m: 18, position_enu_m: [round(b.E, 2), round(b.N, 2), round(b.u, 2)], forward_unit: [round(b.tan[0], 4), round(b.tan[1], 4), 0.0], lon: round(lon, 7), lat: round(lat, 7), ground_m: round(b.ground, 2), height_abs_m: round(b.absH, 2), floor_agl_m: round(b.floor - b.ground, 1), hidden_margin_m: round(b.hidden, 1), radar_margin_m: round(-b.hidden, 1), feature: b.feature, bank_to_next_deg: bankNext };
};
// forward_unit up-component from the planned climb between neighbouring gate centres
const gatesNew = [...out.gates.slice(0, KEEP)];
for (let k = 0; k < built.length; k++) {
  const b = built[k]; const nextPt = pts[k + 2]; const d = Math.hypot(nextPt.E - b.E, nextPt.N - b.N); const up = (nextPt.alt - b.absH) / Math.max(1, d);
  const g = mk(b, bankAt(k + 1)); const n = Math.hypot(1, up); g.forward_unit = [round(b.tan[0] / n, 4), round(b.tan[1] / n, 4), round(up / n, 4)]; gatesNew.push(g);
}
out.gates = gatesNew; out.count = gatesNew.length;
// the previous gate 4 now has gate 5 as its successor: its bank_to_next is approximate (kept)
out.line = { ...out.line, length_m: round(cum[cum.length - 1], 0), time_s_at_cruise: round(cum[cum.length - 1] / 28, 1), note: out.line.note.split(' (2026-11-29: gates ')[0] + ' (2026-11-29: gates ' + (KEEP + 1) + ' to ' + (KEEP + NEW.length) + ' re-laid for the new relay site; line statistics other than length and time are from the original bake)' };
fs.writeFileSync(path.join(OUTDIR, 'gates.json'), JSON.stringify(out, null, 1) + '\n');
console.log('wrote gates.json with', out.gates.length, 'gates');
