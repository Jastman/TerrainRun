import fs from 'node:fs';
import { makeTerrain } from './corridor_lib.mjs';
const ROOT = process.env.GT_PROJECT || decodeURIComponent(new URL('../../..', import.meta.url).pathname).replace(/^\/([A-Za-z]:)/, '$1').replace(/\/$/, '');
const MID = 'vr_petrel_kauai_waimea';
const orig = JSON.parse(fs.readFileSync(`${ROOT}/Config/missions.json`, 'utf8')).missions.find((x) => x.mission_id === MID);
const terr = makeTerrain(ROOT, MID, orig.origin);
const [E0, E1, N0, N1, STEP, WHAT] = [Number(process.argv[2]), Number(process.argv[3]), Number(process.argv[4]), Number(process.argv[5]), Number(process.argv[6]), process.argv[7] || 'ground'];
let hdr = '      N\E'; for (let E = E0; E <= E1; E += STEP) hdr += String(E).padStart(5); console.log(hdr);
for (let N = N1; N >= N0; N -= STEP) { let row = String(N).padStart(9); for (let E = E0; E <= E1; E += STEP) { const g = terr.ground(E, N), f = terr.floor(E, N); const v = WHAT === 'ground' ? g : WHAT === 'agl' ? f - g : f; row += Number.isNaN(v) ? '    .' : String(Math.round(v)).padStart(5); } console.log(row); }
