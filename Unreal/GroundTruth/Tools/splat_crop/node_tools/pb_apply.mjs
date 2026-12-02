// Apply the Waimea (PETREL) route data built by petrel_route.mjs / pb_gates.mjs / pb_rest.mjs to a project with exact-match edits.
// Every replacement must match exactly once or nothing is written for that file. Patterns are generic (any numbers), so the script works on the original
// data and on a previous run of itself. Only the Waimea entry of Config/missions.json is touched (peer sessions edit other entries of that shared file).
// usage: GT_PROJECT=<project root> node pb_apply.mjs <scratchpad> [--dry]
import fs from 'node:fs';
import path from 'node:path';

const ROOT = process.env.GT_PROJECT || decodeURIComponent(new URL('../../..', import.meta.url).pathname).replace(/^\/([A-Za-z]:)/, '$1').replace(/\/$/, '');
const SCRATCH = process.argv[2]; const DRY = process.argv.includes('--dry');
const NEWD = path.join(SCRATCH, 'petrel_new'); const BK = path.join(SCRATCH, 'backup2'); fs.mkdirSync(BK, { recursive: true });
const MID = 'vr_petrel_kauai_waimea'; const FLOOR_DIR = `${ROOT}/Content/GroundTruthData/RadarFloor/real/${MID}`;
const R = JSON.parse(fs.readFileSync(path.join(NEWD, 'route.json'), 'utf8')); const SUM = JSON.parse(fs.readFileSync(path.join(NEWD, 'summary.json'), 'utf8'));
const PLAN = JSON.parse(fs.readFileSync(path.join(NEWD, 'gate_plan.json'), 'utf8')); const GATES = JSON.parse(fs.readFileSync(path.join(NEWD, 'gates.json'), 'utf8'));
const HDR = JSON.parse(fs.readFileSync(path.join(NEWD, 'floor_header.json'), 'utf8'));
const route = R.route; const lenStr = SUM.sEnd.toFixed(1); const parStr = SUM.parNew.toFixed(1); const site = route[route.length - 1];
const f1 = (x) => (Math.round(x * 10) / 10).toFixed(1);
const STR = '"(?:[^"\\\\]|\\\\.)*"';   // a JSON string literal
const esc = (s) => JSON.stringify(s).slice(1, -1).replace(/\\u([0-9a-f]{4})/g, '\\u$1');
let problems = 0;
function once(text, re, repl, what) {
  const matches = [...text.matchAll(new RegExp(re.source, re.flags.includes('g') ? re.flags : re.flags + 'g'))];
  if (matches.length !== 1) { console.log(`  !! ${what}: expected exactly 1 match, found ${matches.length}`); problems++; return text; }
  return text.replace(re, typeof repl === 'function' ? repl : () => repl);
}
function backup(file) { const b = path.join(BK, path.basename(file) + '.' + Date.now()); fs.copyFileSync(file, b); return b; }

// ---------------- 1. Config/missions.json: only the Waimea entry ----------------
{
  const file = `${ROOT}/Config/missions.json`; const t = fs.readFileSync(file, 'utf8');
  const i = t.indexOf(`"mission_id": "${MID}"`); const start = t.lastIndexOf('{', i); const j = t.indexOf('"mission_id":', i + 10); const end = t.lastIndexOf('{', j);
  let seg = t.slice(start, end);
  seg = once(seg, new RegExp(`("goal": \\{\\s*"enu_m": )\\[[^\\]]*\\](,\\s*"ground_abs_m": )[-0-9.]+`), (m0, a, b) => `${a}[${f1(site[0])}, ${f1(site[1])}]${b}${SUM.siteG}`, 'goal');
  seg = once(seg, /("route_enu_m": \[\n)([\s\S]*?)(\n\s*\],\n\s*"route_length_m": )[-0-9.]+/, (m0, a, body, c) => {
    const indent = body.match(/^(\s*)\[/)[1]; const lines = route.map((p) => `${indent}[${f1(p[0])}, ${f1(p[1])}]`).join(',\n'); return `${a}${lines}${c}${lenStr}`;
  }, 'route_enu_m and route_length_m');
  seg = once(seg, new RegExp(`("relay": \\{\\s*"enu_m": )\\[[^\\]]*\\](,\\s*"ground_abs_m": )[-0-9.]+(,\\s*"site_note": )${STR}`), (m0, a, b, c) => `${a}[${f1(site[0])}, ${f1(site[1])}]${b}${SUM.siteG}${c}"${esc(PLAN.siteNote)}"`, 'relay');
  seg = once(seg, /("par_seconds": )[-0-9.]+/, (m0, a) => `${a}${parStr}`, 'par_seconds');
  seg = once(seg, new RegExp(`("par_note": )${STR}`), (m0, a) => `${a}"gt-radar's par from the route: ${Math.round(SUM.sEnd)} m at the 28 m/s cruise it assumed is ${parStr} s (the route end was moved 2026-11-29, see revision_note). PLACEHOLDER, tune after playtest 1 (the scripted runs in GREYBOX.md and WORLD.md section 15 say what the stock aircraft needs)."`, 'par_note');
  seg = once(seg, /("crest_m": )[-0-9.]+(,\s*"drop_m": )[-0-9.]+/, (m0, a, b) => `${a}${SUM.facts.crest.toFixed(1)}${b}${SUM.facts.drop.toFixed(1)}`, 'route_facts crest/drop');
  seg = once(seg, new RegExp(`("bends": )\\d+(,\\s*"bends_source": )${STR}`), (m0, a, b) => `${a}${SUM.facts.bends}${b}"recounted on the re-laid route 2026-11-29 (WINDOWS_FIXES.md S5): runs of the route whose radius needs more than 15 deg of bank at the 28 m/s design speed"`, 'route_facts bends');
  // revision note: keep the original text, replace any earlier 2026-11-29 sentence of this script, append the current one
  const sentence = ` 2026-11-29 (Windows PC, Jake: the substation splat had gaps against the terrain): the relay moved to a shelf on the south wall of the canyon (E${f1(site[0])} N${f1(site[1])}, ground ${SUM.siteG} m) where the scan's own ground matches the terrain (2.5 m RMS; the old route end was 8.8 m RMS); the route keeps its first ${R.K * 10} m and gates 1 to ${PLAN.keep}, stays on the rim shelf and ends at the relay (${Math.round(SUM.sEnd)} m, par ${parStr} s; it was 1500 m, par 53.6 s), gates ${PLAN.keep + 1} to ${GATES.count}, corridor, profile and facts re-laid with the scripts in Tools/splat_crop/node_tools (WINDOWS_FIXES.md S5).`;
  seg = once(seg, new RegExp(`("revision_note": )(${STR})`), (m0, a, lit) => { let body = lit.slice(1, -1); const k = body.indexOf(' 2026-11-29 (Windows PC, Jake: the substation splat'); if (k >= 0) body = body.slice(0, k); return `${a}"${body}${esc(sentence)}"`; }, 'revision_note');
  if (problems === 0) {
    const out = t.slice(0, start) + seg + t.slice(end);
    JSON.parse(out); // must still be valid
    console.log(`missions.json: Waimea segment ${t.slice(start, end).length} -> ${seg.length} chars; valid JSON`);
    if (!DRY) { backup(file); fs.writeFileSync(file, out); }
  }
}
// ---------------- 2. gates, corridor, profile, header in the floor folder ----------------
if (problems === 0) {
  for (const [src, dst] of [['gates.json', `${MID}_gates.json`], ['corridor.json', `${MID}_corridor.json`], ['route_profile.csv', `${MID}_route_profile.csv`], ['floor_header.json', `${MID}_floor.json`]]) {
    const from = path.join(NEWD, src), to = `${FLOOR_DIR}/${dst}`; if (src.endsWith('.json')) JSON.parse(fs.readFileSync(from, 'utf8'));
    console.log(`  copy ${src} -> ${dst} (${fs.statSync(from).size} bytes, was ${fs.statSync(to).size})`); if (!DRY) { backup(to); fs.copyFileSync(from, to); }
  }
}
// ---------------- 3. gt-radar mission file (provenance and generator input), when the project has it ----------------
const MF = `${ROOT}/Tools/radar_floor/missions/${MID}.json`;
if (problems === 0 && fs.existsSync(MF)) {
  let t = fs.readFileSync(MF, 'utf8'); const poly = HDR.route.polyline_lonlat; const goal = HDR.mission_points.goal;
  t = once(t, /("polyline_lonlat": \[\n)([\s\S]*?)(\n\s*\],\n\s*"step_m")/, (m0, a, body, c) => `${a}${poly.map((q) => `   [\n    ${q[0]},\n    ${q[1]}\n   ]`).join(',\n')}${c}`, 'mission file polyline');
  t = once(t, new RegExp(`("goal": \\{\\s*"lon": )[-0-9.]+(,\\s*"lat": )[-0-9.]+(,\\s*"note": )${STR}`), (m0, a, b, c) => `${a}${goal.lon}${b}${goal.lat}${c}"end of the route (the new relay site, 2026-11-29)"`, 'mission file goal');
  t = once(t, new RegExp(`("relay": \\{\\s*"lon": )[-0-9.]+(,\\s*"lat": )[-0-9.]+(,\\s*"note": )${STR}`), (m0, a, b, c) => `${a}${goal.lon}${b}${goal.lat}${c}"${esc(PLAN.siteNote)}"`, 'mission file relay');
  const entry = (g) => `   {\n    "s_m": ${g.s_m.toFixed(1)},\n    "offset_m": ${g.offset_m.toFixed(1)},\n    "height_agl_m": ${g.height_agl_m.toFixed(1)},\n    "feature": "${g.feature}"\n   }`;
  t = once(t, /("gates": \{\s*"count": )\d+/, (m0, a) => `${a}${GATES.count}`, 'mission file gate count');
  t = once(t, /("end_agl_m": )[-0-9.]+/, (m0, a) => `${a}${PLAN.endAgl.toFixed(1)}`, 'mission file end_agl_m');
  t = once(t, /("list": \[\n)([\s\S]*?)(\n  \]\n )/, (m0, a, body, c) => `${a}${GATES.gates.map(entry).join(',\n')}${c}`, 'mission file gate list');
  t = once(t, /("par_time_s": )[-0-9.]+/, (m0, a) => `${a}${parStr}`, 'mission file par');
  t = once(t, /("route_length_m": )[-0-9.]+/, (m0, a) => `${a}${lenStr}`, 'mission file design length');
  if (problems === 0) { console.log('mission file: all edits matched'); if (!DRY) { backup(MF); fs.writeFileSync(MF, t); } }
}
console.log(problems === 0 ? (DRY ? 'DRY RUN OK: nothing written' : 'APPLIED') : `STOPPED: ${problems} problem(s), nothing was written for the failing step`);
process.exit(problems === 0 ? 0 : 1);
