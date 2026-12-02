import fs from 'node:fs';
import { makeTerrain } from './corridor_lib.mjs';
const ROOT = process.env.GT_PROJECT || decodeURIComponent(new URL('../../..', import.meta.url).pathname).replace(/^\/([A-Za-z]:)/, '$1').replace(/\/$/, '');
const MID = 'vr_petrel_kauai_waimea';
const orig = JSON.parse(fs.readFileSync(`${ROOT}/Config/missions.json`, 'utf8')).missions.find((x) => x.mission_id === MID);
const terr = makeTerrain(ROOT, MID, orig.origin); const route = orig.route_enu_m;
const all = JSON.parse(fs.readFileSync(`${process.env.SCR}/waimea_out/register_all.json`, 'utf8'));
const [maxRms, minFloor, maxDist, maxAbove, minIdx, maxIdx] = process.argv.slice(2).map(Number);
const out = [];
for (const c of all) {
  if (c.rms > maxRms || c.floorAgl < minFloor || c.routeDist > maxDist || c.routeIdx < minIdx || c.routeIdx > maxIdx) continue;
  const ri = Math.min(route.length - 1, c.routeIdx); const rg = terr.ground(route[ri][0], route[ri][1]); const above = c.h - rg; if (above > maxAbove) continue;
  out.push({ ...c, above: +above.toFixed(1) });
}
out.sort((a, b) => a.rms - b.rms);
const seen = new Set(); const list = []; for (const c of out) { const k = `${Math.round(c.E / 40)},${Math.round(c.N / 40)}`; if (seen.has(k)) continue; seen.add(k); list.push(c); }
console.log('matching', out.length, 'cells', list.length);
for (const c of list.slice(0, 30)) console.log(`E ${c.E.toFixed(0)} N ${c.N.toFixed(0)} h ${c.h.toFixed(0)} hd ${c.hd} rms ${c.rms} p90 ${c.p90} routeDist ${c.routeDist} idx ${c.routeIdx} floorAGL ${c.floorAgl} above-route ${c.above}`);
