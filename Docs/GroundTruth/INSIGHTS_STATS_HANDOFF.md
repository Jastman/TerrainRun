# Handoff: usage stats on the Terrain Run insights site (for a Mac Claude session)

The cabinet (and optionally the booth) uploads aggregate usage counts. Add them to terrainrun-insights.netlify.app as two tabs, ARCADE and BOOTH DEMO. The site source is in the
Mac monorepo (`Site/netlify/functions`); this repo cannot deploy it. Cabinet side is done (`Arcade/GTArcadeStats.h`, `GTArcadeStatsRuntime.cpp`). Counts only: no initials, scores, hostnames.

## Cabinet behaviour
- POST `https://terrainrun-insights.netlify.app/api/stats` (override: `-GTStatsUrl=<url>` or `Saved\GroundTruth\stats_url.txt`), every 30 min while something changed (first attempt about 2 min after start; the app runs 24/7), and a final attempt at any exit incl. the updater quit flag.
- Header `X-Stats-Key: <key>`, read from `Tokens\stats_key`, env `GT_STATS_KEY`, or `%USERPROFILE%\.config\groundtruth\stats_key`. No key or offline: silent skip, retry next interval.
- The last payload is kept at `Saved\GroundTruth\Arcade\stats_arcade.json.pending_upload` until a 2xx answer. `machineId` is a random id in `Saved\GroundTruth\Arcade\machine_id.txt`.
- `product` is "arcade" for TerrainRunARCADE.exe; any other exe says "booth" and uploads only with `-GTStatsUpload` (booth is otherwise unchanged).
- Set Netlify env `STATS_KEY` (upload-only, NOT `BOOTH_KEY`), give the same value to each machine's key file.

## Payload (JSON body)
```
{"product":"arcade","machineId":"<32 hex>","version":"<build>","sentAtUtc":"2026-12-08T10:00:00.000Z",
 "totals":{"flightSeconds":0,"km":0,"topMach":0,"tiles":0,"sessions":0,"flights":0,"gates":0,"crashes":0,"aceRuns":0,"unlocks":0},
 "perKey":{"location":{"Waimea Canyon":210},"aircraft":{"PETREL":240},"hour":{"14":105},"mode":{"single":600,"freefly":55}},
 "daily":[{"date":"2026-12-07","flightSeconds":0,"km":0,"tiles":0,"sessions":0}]}
```
Totals are cumulative since the machine began (the newest payload replaces the old one). `tiles` = Cesium tiles newly rendered during flights (a tile that returns counts again). `hour` = local hour of flight start.

## netlify/functions/stats.mjs (upload)
```js
import { getStore } from "@netlify/blobs";
export const config = { path: "/api/stats" };
export default async (req) => {
  if (req.method !== "POST") return new Response("POST only", { status: 405 });
  const key = Netlify.env.get("STATS_KEY");
  if (!key || req.headers.get("x-stats-key") !== key) return new Response("no", { status: 401 });
  const text = await req.text();
  if (text.length > 200000) return new Response("too big", { status: 413 });
  let p; try { p = JSON.parse(text); } catch { return new Response("bad json", { status: 400 }); }
  if (!["arcade", "booth"].includes(p.product) || !/^[a-f0-9]{16,64}$/.test(p.machineId || "") || typeof p.totals !== "object")
    return new Response("bad payload", { status: 400 });
  const store = getStore("stats");
  await store.setJSON(`stats/${p.product}/${p.machineId}`, { ...p, receivedAt: new Date().toISOString() });
  return new Response("ok");
};
```

## netlify/functions/stats-summary.mjs (read, SSO-protected like admin.mjs)
```js
import { getStore } from "@netlify/blobs";
export const config = { path: "/api/stats-summary" };
export default async (req, ctx) => {
  // Reuse admin.mjs's SSO check here (same helper/cookie); reject when it fails.
  const product = new URL(req.url).searchParams.get("product");
  if (!["arcade", "booth"].includes(product)) return new Response("product?", { status: 400 });
  const store = getStore("stats");
  const { blobs } = await store.list({ prefix: `stats/${product}/` });
  const sum = { machines: 0, totals: {}, perKey: { location: {}, aircraft: {}, hour: {}, mode: {} }, daily: {}, updated: "" };
  for (const b of blobs) {
    const p = await store.get(b.key, { type: "json" }); if (!p) continue;
    sum.machines++; sum.updated = p.receivedAt > sum.updated ? p.receivedAt : sum.updated;
    for (const [k, v] of Object.entries(p.totals)) sum.totals[k] = k === "topMach" ? Math.max(sum.totals[k] || 0, v) : (sum.totals[k] || 0) + v;
    for (const g of Object.keys(sum.perKey)) for (const [k, v] of Object.entries(p.perKey?.[g] || {})) sum.perKey[g][k] = (sum.perKey[g][k] || 0) + v;
    for (const d of p.daily || []) { const t = (sum.daily[d.date] ||= { flightSeconds: 0, km: 0, tiles: 0, sessions: 0 }); for (const f of Object.keys(t)) t[f] += d[f] || 0; }
  }
  return Response.json(sum);
};
```

## Page: two tabs with fun-fact cards (add to the site's HTML)
```html
<nav><button data-p="arcade">ARCADE</button><button data-p="booth">BOOTH DEMO</button></nav>
<section id="facts" style="display:grid;grid-template-columns:repeat(auto-fill,minmax(220px,1fr));gap:12px"></section>
<script>
const top = (o) => Object.entries(o || {}).sort((a, b) => b[1] - a[1]);
const n = (v, d = 0) => Number(v).toLocaleString("en-US", { maximumFractionDigits: d });
const hr = (h) => `${h % 12 || 12} ${h < 12 ? "AM" : "PM"}`;
async function show(product) {
  const s = await (await fetch(`/api/stats-summary?product=${product}`)).json(), t = s.totals, k = s.perKey;
  const cards = [
    [n(t.flightSeconds / 3600, 1), "HOURS FLOWN"], [n(t.km), "KM FLOWN"], [n(t.km / 40075, 2), "TIMES AROUND THE EARTH"], [n(t.tiles), "3D TILES SHOWN"],
    [top(k.location)[0]?.[0] ?? "-", "MOST POPULAR PLACE"], [top(k.aircraft)[0]?.[0] ?? "-", "MOST POPULAR AIRCRAFT"], [n(t.gates), "GATES PASSED"],
    [n(t.aceRuns), "ACE RUNS"], [top(k.hour)[0] ? hr(+top(k.hour)[0][0]) : "-", "BUSIEST HOUR"], [n(t.sessions), "SESSIONS"], [`MACH ${n(t.topMach, 1)}`, "FASTEST"]];
  facts.innerHTML = cards.map(([b, l]) => `<div style="padding:16px;border:1px solid #345;border-radius:10px"><div style="font-size:34px;font-weight:700">${b}</div><div style="opacity:.7">${l}</div></div>`).join("") +
    `<p style="grid-column:1/-1;opacity:.6">${s.machines} machine(s), updated ${s.updated}</p>`;
}
document.querySelectorAll("nav button").forEach((b) => (b.onclick = () => show(b.dataset.p)));
show("arcade");
</script>
```
Escape the place/aircraft names if the site's own templating does not (they come from the game's own tables, but treat them as untrusted).

## Test
`curl -X POST $SITE/api/stats -H "X-Stats-Key: $STATS_KEY" -d @stats_arcade.json.pending_upload` returns ok; the wrong key returns 401. Then load both tabs.
