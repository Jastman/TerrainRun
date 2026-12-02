// Build the new Waimea route (old route up to the branch + the planned tail), with arc length, ground, floor and bend/crest/drop facts.
// Writes petrel_new/route.json. Also validates the fact computations against the ORIGINAL route (bends 8, crest 30.9, drop 134.2).
import fs from 'node:fs';
import path from 'node:path';
import { makeTerrain } from './corridor_lib.mjs';

const ROOT = process.env.GT_PROJECT || decodeURIComponent(new URL('../../..', import.meta.url).pathname).replace(/^\/([A-Za-z]:)/, '$1').replace(/\/$/, '');
const SCRATCH = process.argv[2]; const OUTDIR = path.join(SCRATCH, 'petrel_new'); fs.mkdirSync(OUTDIR, { recursive: true });
const MID = 'vr_petrel_kauai_waimea';
const missions = JSON.parse(fs.readFileSync(`${ROOT}/Config/missions.json`, 'utf8')).missions;
const m = missions.find((x) => x.mission_id === MID);
const terr = makeTerrain(ROOT, MID, m.origin);
const tail = JSON.parse(fs.readFileSync(path.join(SCRATCH, 'waimea_out', 'waimea_tail.json'), 'utf8'));
const r1 = (x) => Math.round(x * 10) / 10;

const oldRoute = m.route_enu_m.map((p) => [p[0], p[1]]);
const K = tail.K;
const route = oldRoute.slice(0, K + 1).concat(tail.path.slice(1).map((p) => [r1(p[0]), r1(p[1])]));
// last point is the site, exactly
const SITE = [r1(tail.site[0]), r1(tail.site[1])]; route[route.length - 1] = SITE;
const cum = [0]; for (let i = 1; i < route.length; i++) cum.push(cum[i - 1] + Math.hypot(route[i][0] - route[i - 1][0], route[i][1] - route[i - 1][1]));
const oldCum = [0]; for (let i = 1; i < oldRoute.length; i++) oldCum.push(oldCum[i - 1] + Math.hypot(oldRoute[i][0] - oldRoute[i - 1][0], oldRoute[i][1] - oldRoute[i - 1][1]));
console.log('old route length', oldCum[oldCum.length - 1].toFixed(1), 'json', m.route_length_m, '| new route points', route.length, 'length', cum[cum.length - 1].toFixed(1));
console.log('last 3 steps:', [3, 2, 1].map((k) => Math.hypot(route[route.length - k][0] - route[route.length - k - 1][0], route[route.length - k][1] - route[route.length - k - 1][1]).toFixed(1)).join(', '));

// ---- facts (as world_gen_missions._route_facts) from a ground profile sampled at the route points
function facts(route) {
  const g = route.map((p) => terr.ground(p[0], p[1]));
  let crest = 0; for (let j = 0; j < g.length; j++) { let a = 1e9, b = 1e9; for (let i = 0; i <= j; i++) a = Math.min(a, g[i]); for (let i = j; i < g.length; i++) b = Math.min(b, g[i]); crest = Math.max(crest, Math.min(g[j] - a, g[j] - b)); }
  let drop = 0, high = g[0]; for (const v of g) { high = Math.max(high, v); drop = Math.max(drop, high - v); }
  return { crest, drop, g };
}
// bends: runs where the turn radius is below the radius that needs more than 15 deg of bank at the 28 m/s design speed
function bends(route, V = 28, bankDeg = 15) {
  const Rlim = V * V / (9.81 * Math.tan(bankDeg * Math.PI / 180)); const n = route.length; const rad = [];
  // radius from points two steps apart to be robust to the 1 decimal rounding
  for (let i = 0; i < n; i++) { if (i < 2 || i > n - 3) { rad.push(1e9); continue; } const a = route[i - 2], b = route[i], c = route[i + 2]; const ab = Math.hypot(b[0] - a[0], b[1] - a[1]), bc = Math.hypot(c[0] - b[0], c[1] - b[1]), ca = Math.hypot(a[0] - c[0], a[1] - c[1]); const area2 = Math.abs((b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])); rad.push(area2 < 1e-9 ? 1e9 : ab * bc * ca / (2 * area2)); }
  let runs = 0, inRun = false, gap = 0; for (let i = 0; i < n; i++) { if (rad[i] < Rlim) { if (!inRun) { runs++; inRun = true; } gap = 0; } else { gap++; if (gap > 4) inRun = false; } }
  let minR = 1e9; for (const r of rad) minR = Math.min(minR, r);
  return { runs, Rlim, minR, rad };
}
const fOld = facts(oldRoute), fNew = facts(route); const bOld = bends(oldRoute), bNew = bends(route);
console.log(`validate on the ORIGINAL route: crest ${fOld.crest.toFixed(1)} (file 30.9) drop ${fOld.drop.toFixed(1)} (file 134.2) bends ${bOld.runs} (file 8) tightest radius ${bOld.minR.toFixed(0)} (file 111.9)`);
console.log(`NEW route: crest ${fNew.crest.toFixed(1)} drop ${fNew.drop.toFixed(1)} bends ${bNew.runs} tightest radius ${bNew.minR.toFixed(0)}`);
fs.writeFileSync(path.join(OUTDIR, 'route.json'), JSON.stringify({ K, route, cum, SITE, facts: { crest: fNew.crest, drop: fNew.drop, bends: bNew.runs, tightest: bNew.minR }, h: tail.h, tailGround: tail.gnd }));
