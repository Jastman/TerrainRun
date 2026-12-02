# Ground Truth: choosing the three mission locations

Added 2026-11-09 by the main session. Answers Jake's request: "i need help choosing the locations. need real visually interesting terrain that has good visual quality, wow factor". This is a shortlist to verify, not a final pick. I have not looked at any candidate in a viewer, and I cannot judge Google's tile quality from here. Coordinates are approximate.

## What decides a good location

1. **Wow.** A place a visitor would stop for: tall walls, strong color, water, scale.
2. **Fits the aircraft.** Each aircraft flies its own mission (see `AIRCRAFT_CHOICE.md`):
   - LANTERN, about 0.7 km, hovers: a tight, twisting canyon with high walls.
   - PETREL, about 1.5 km, banks to turn: open bends a few hundred meters wide, such as a fjord or coast.
   - HALCYON, about 8 km, agile jet: a broad valley with bends wider than about 500 m.
3. **Masking geometry.** A ridge or rim within a few kilometers where the radar can sit, with terrain between it and the route. Without that there is no game.
4. **Terrain data we can trust.** The radar floor and the flight use Cesium World Terrain, so its resolution decides how accurate the floor is. From Cesium's page: USA 1 m to 30 m (50 cm on the West Coast), England 1 to 2 m, New Zealand 8 m, Australia 5 m in populated areas and coasts, Europe 30 m, Canada and Mexico 30 m, rest of world 30 to 90 m. At 30 m, steep terrain is smoothed and the floor will be less exact. Prefer US and New Zealand sites for core missions.
5. **A flat spot** near the route's end for the relay site, where the new splat scan is placed.
6. **Generic.** No real military or sensitive site. Real natural terrain is fine. Label missions by terrain type and coordinates and keep them fictional.
7. **Contrast between the three.** Different palette and shape, so the Choose screen reads at a glance.

## Google Photorealistic 3D Tiles: cleared, and what that means

Jake confirmed they are cleared for the booth. Google's published policy for them (developers.google.com/maps/documentation/tile/policies, read 2026-11-09) sets rules that change the design:

- **Visualization only.** No analysis, no extracting geodata, no building 3D or terrain models from the tiles. The radar floor, the flight, the altitude above ground and any collision must come from Cesium World Terrain (or our own data), never from Google's geometry. Google tiles are the picture. Our own overlays and objects (radar floor, vector layers, structures, the splat scan) are allowed.
- **No offline use, no pre-fetching or caching** beyond normal HTTP caching. So the "Go dark" staff scene cannot keep showing Google tiles with the cable pulled. Design it so the Google layer drops out and the offline-capable stack (self-hosted terrain and imagery) continues. That is honest, and a good story: the layer you rent goes away, your data stays.
- **Attribution and logo.** Show the Google Maps logo and the data attribution (the tiles' copyright strings). In Cesium for Unreal, enable Show Credits On Screen. Other logos, including Cesium's and Bentley's, must not overlap or obscure Google's logo or attribution. Where we overlay our own content, make clear which parts come from Google.
- **Trade-show video.** Promotional clips of the booth: at most 30 seconds, about the app's capabilities, marked "for promotional purposes only", not resold.
- **Unresolved:** the policy does not say whether we may change the tiles' look (color grading, fog, tone). Ask Google or Cesium before relying on heavy grading for the dusk look.
- **EEA billing address** changes the terms. Check the billing address of the account.

Practical consequences:

- Google tiles come with baked daytime lighting. They cannot be relit to the dusk key light. Expect to use fog, haze and light grading, subject to the point above, or use Cesium World Terrain with satellite imagery where a relightable dusk look matters.
- Google tiles include tree canopy and buildings. The drone's altitude above ground is measured on bare-earth Cesium World Terrain, so a drone at 40 m can sit inside a 40 m canopy. Prefer locations with little canopy (desert, rock, coast), or fly higher.
- Decide per location in the review below: Google tiles for the picture, or Cesium World Terrain plus imagery. The radar floor and flight do not change either way.

## Shortlist

| Aircraft | Look | First choice | Backups | Terrain data |
|---|---|---|---|---|
| LANTERN, tight canyon | Red and cream sandstone | Zion Canyon, Utah (about 37.25°N 112.95°W) | A Grand Canyon side canyon (about 36.1°N 112.1°W); Bryce Canyon amphitheater (about 37.6°N 112.2°W) | USA, good |
| PETREL, open bends | Blue fjord, waterfalls, cliffs | Milford Sound, Fiordland, New Zealand (about 44.67°S 167.93°E) | Big Sur coast, California (about 36.3°N 121.9°W); Nā Pali coast, Kauai (about 22.2°N 159.65°W) | NZ 8 m; Big Sur 50 cm on the West Coast |
| HALCYON, broad valley | Granite walls, alpine | Yosemite Valley, California (about 37.74°N 119.59°W) | A broad Grand Canyon reach; a Swiss Alps valley such as Lauterbrunnen (about 46.6°N 7.9°E) | USA good; Switzerland 30 m, so weaker |

Notes on the picks:

- **Zion** is narrow, with 600 m walls and a clear rim for a radar. Valley-floor trees are shorter than Yosemite's.
- **Milford Sound** has the most cinematic scale of the set and good data. If Google's coverage there looks weak, Big Sur is the fallback and has the best terrain accuracy.
- **Yosemite Valley** is about 11 km long, 1 to 2 km wide, with gentle bends. A broad valley fits the retuned jet. Its floor is forested, so the jet flies higher above ground than the mock, or hugs the walls.
- The Swiss Alps are beautiful but only 30 m data. Keep them as a stretch or a fourth look, not a core mission.
- The earlier placeholder of "Alpine valley, 46.1°N 7.3°E" was never verified. Replace it.

## The Cascades option: terrain the film is reported to have used

Jake asked that we consider the actual locations where Top Gun: Maverick filmed. What the sources support, checked 2026-11-09:

- **Washington's Cascade Mountains** are reported by several sources as the terrain for the film's low-level mountain flying. That part is credible.
- **Rimrock Lake** (Tieton River, west of Yakima) and **Kachess Lake** (near Snoqualmie Pass, about 50 miles north) are each named by blog-level guides, with disagreement about which scene was shot where. I could not open the KING5 article Jake pasted (it returned an error), and the other sources are blogs and aggregators, one resting on an unnamed social post.
- **Deception Pass** and **Mount Shuksan** appeared in the pasted summary, but none of the sources I found names either as a filming location for this film. Treat both as unconfirmed.

It does not matter for our purposes whether every attribution is right. We are choosing the terrain for how it looks and flies, not claiming a film connection.

Why the Cascades suit the mission:

- **Lakes between ridges are a natural trench.** Rimrock and Kachess are reservoirs in mountain valleys. A low run along the water, with forested walls rising on both sides and a ridge for the radar, is the trench-run picture. The water surface is also free of canopy, which solves the tree problem for low flying.
- **Data.** Washington is on the US West Coast, where Cesium World Terrain is listed at up to 50 cm. Confirm that for these valleys during the review.
- **Drama.** Mount Shuksan and the North Cascades are among the most photographed alpine terrain in the US; glaciers and jagged ridges look strong at dusk. They may serve better as a hero backdrop on the wall or the Choose screen than as a flown mission, because the valleys are densely forested.

Cautions specific to these places:

- **Forest canopy.** Conifers of 40 m or more stand above bare-earth altitude. Fly the lake and river corridors, or higher.
- **Reservoir levels change with the season.** The water surface in the terrain data, in Google's imagery and today may all differ by meters. Check it, because "skimming the water" depends on it.
- **Real military context.** Low-level routes in this region are real Navy training routes, and the Army's Yakima Training Center is east of Yakima. Keep the mission fictional and generic: no base names, no route names, nothing implying real operations.
- **The film is a trademark.** Keep the film's name, likenesses, quotes and music out of signage, the screens, the email and the landing page. Whether staff may mention it in conversation is a question for Bentley and Cesium marketing or legal.

Suggested use. This is a proposal for the review, not a decision:

| Aircraft | Cascades candidate | Notes |
|---|---|---|
| HALCYON, broad valley, about 8 km | Rimrock Lake and the upper Tieton River, or Kachess Lake | The closest match to the reported run. Measure the route length and smallest bend; the Tieton canyon below the lake may bend too tightly for the jet |
| LANTERN, tight canyon | The Tieton River canyon | A second use of the same area. It would weaken the palette contrast, so Zion stays as the alternative |
| PETREL, open bends | Milford Sound stays the pick (Jake likes it and has been there). Deception Pass, the narrow strait and its bridge, is the Washington alternative | Deception Pass is iconic and cinematic, with high-resolution West Coast data. Film link unconfirmed; the Navy base at Oak Harbor is about 10 km south, so keep it out of frame |

Keep Zion (red rock) for LANTERN and Milford Sound for PETREL so the three missions still look different from one another: Cascade lake and forest, fjord, red rock.

## One-hour review per candidate

1. **Quick look (Jake, 10 minutes).** Open each in Google Earth on the web with 3D on. Fly low along the proposed route. Reject anything with melted walls, blurry textures or obvious holes.
2. **Check in the engine.** Once the new project exists, load Cesium World Terrain with imagery and, separately, Google Photorealistic 3D Tiles (ion asset 2275207). Fly a camera along the route at the aircraft's altitude. Judge the picture and canopy by eye. Do not extract anything from Google's geometry.
3. **Route and radar from our own data.** On Cesium World Terrain only: draw the route, measure the smallest bend radius and the route length against the aircraft's mission length, pick a radar ridge, and check that masking produces a mission with one or two exposed stretches.
4. **Relay site.** Find a flat spot at the route's end for the scan.
5. **Decide the picture source** (Google tiles or Cesium World Terrain plus imagery) for each location.

Whoever runs the engine step needs the new project and Jake's approval for builds (given: a and b approved on 2026-11-09).

## What to decide

Jake's decision (f), partly made: **Milford Sound is PETREL's first choice.** Jake said "i like milford sound as an option, i was already thinking about it and have actually been there myself". Since he has been there, he is the best judge of whether the terrain and tiles feel true. His first check is to fly it in Google Earth on the web and say whether it looks right.

Still open: HALCYON, Yosemite Valley or the Cascades lakes (Rimrock or Kachess), and whether the review covers both. LANTERN stays Zion unless the review says otherwise. Final picks follow the review.

## Decision 2026-11-09: locations locked after the terrain survey

Jake approved: "Yes, lock them", in answer to "Lock Zion Narrows and Hells Canyon, HALCYON as stretch?".

- **LANTERN: Zion Narrows**, Utah, on the 2.5 m raster (about 37.31 N, 112.95 W). A true corridor of about 0.9 km. Nothing narrower than about 10 m can be claimed from the data.
- **PETREL: Hells Canyon**, Snake River on the Idaho and Oregon border. A true 2.4 km corridor, about 240 m wide, tightest bend about 509 m, rim radar ceiling median about 88 m, from about 116.6107 W, 45.2621 N to 116.6314 W, 45.2770 N. The existing raster box is centred on the Idaho rim; re-centre about 0.1 degrees west (near 45.30 N, 116.70 W) and use the finer level 15 data that exists in Idaho and Oregon.
- **HALCYON: stretch.** No terrain we hold gives the jet an 8 km corridor with bends over about 500 m. Waimea (tropical) and a re-centred Hells box are the working candidates. Revisit only when the two core aircraft are solid.
- **Milford Sound is dropped as a mission.** Its lid defect and its width rule it out as a trench. Its scenery may still serve the Wall and Drop screens as a backdrop (a later question).
- Source of the numbers: the radar agent's trench survey, `RADAR_FLOOR.md` section 15, recorded in `PLAN.md` v0.6.28 and v0.6.30. They are the agent's figures.
- Still to do: check Google Photorealistic 3D Tiles coverage and picture quality at both sites; choose the picture source for each; re-bake both missions on a corridor centreline with the radar on a rim or bench; build the corridor collision and wall-proximity cues.

## DECISION 2026-11-09: PETREL flies Na Pali (Kauai); Big Sur is the fallback

Jake chose Na Pali (Kauai) for the PETREL mission, by eye, from the wow-review frames (relayed by the review session; decision (f) is closed for PETREL; supersedes the Snake River choice in section "locked locations"). Big Sur was the runner-up and is the fallback only if Na Pali fails the route tests. The Snake River (`real_petrel_snake`) and Zion slot (`real_lantern_zion`) missions stay in the repo behind the variant flag and still fly. LANTERN's location is still open (candidates Waimea, also Kauai, or Bright Angel); decision later, nothing baked. HALCYON remains a low-priority stretch.
- Route targets (from `SKILL_CONTENT.md`): 6 to 9 bends needing different bank angles, a drop and at least one crest, 2 or 3 exposed stretches (20 to 35% at nominal height), 5 to 7 gates, about 1.5 km at 28 m/s (par about 53 s).
- Known issue to solve: the sea shows as grey noise at low height in the Na Pali wow frames (`v1_low_50m`), the same class of problem as Milford; fix by flight height or camera choice, never by altering Google tiles.
- First bake data (gt-radar2, 2026-11-09): `vr_petrel_napali` missed 3 of 12 criteria (bank spread, exposure 11.9% instead of 20 to 35%, radar robust to only 2 of 8 moves) and the radar is barely masking (seen 0 s up to 35 m, 6.4 s at 40 m), so a re-search or hand-placed radar is needed.

## DECISION 2026-11-13: three new locations, one per aircraft (Jake; supersedes Na Pali, Zion and the Hells Canyon picks)

Jake's picks, as he wrote them. Nothing is surveyed, downloaded, baked or built for any of the three yet.

| ID | Aircraft | Place | Centre | Features Jake listed |
|---|---|---|---|---|
| TR-01 GLASS CANYON | Quadcopter: LANTERN (hex), per Jake 2026-11-13 | Lower Manhattan, NY (dense urban). Denver (Aerometrex splat, ion 5035935) was considered and dropped the same day | 40.7075 N, 74.0113 W | Cesium OSM Buildings, photorealistic 3D Tiles, metadata picking on BLDG 1147, GeoJSON radar overlays, cartographic clipping |
| TR-02 FJORD SHADOW | Fixed wing, prop (PETREL) | Aurlandsfjord, Norway (alpine vertical relief) | 60.9050 N, 7.1930 E | World Terrain LOD, raster overlay draping, CesiumSunSky shadows, GlobeAnchor `HeightReference = Tileset` at 40 m AGL, terrain masking |
| TR-03 EIGER SADDLE (was RED MESA, Wadi Rum, until 2026-11-28) | Jet UAV (HALCYON) | Lauterbrunnen, Swiss Alps (Kleine Scheidegg to Stechelberg) | 46.585 N, 7.961 E (start) | Globe-to-ground fly-to, 24 km at 410 kt, HUD showing 302 visible tiles / LOD 14 / 121 MB/s, georeferenced sublevels, ECEF precision |

Open points to settle before any bake (raised by Claude, not yet answered):
1. **Which quad.** ANSWERED (Jake, 2026-11-13): LANTERN (six-rotor hex, 14 m/s max, hovers and strafes). MOTH stays the spare.
2. **TR-01 is a building-masked run, not a terrain-masked one.** Lower Manhattan is flat, so the radar ceiling comes from buildings. Rule 14 keeps the floor on Cesium World Terrain and bans Google tiles for flight, collision and radar floor, so building heights for the floor would have to come from OSM Buildings (or a baked height field). That is a different mission type from the valley run (section 0A of `PLAN.md`) and needs a design call. ANSWERED (Jake, 2026-11-13): build the radar ceiling from OSM building heights over Cesium World Terrain. Queued behind the Aurland and Wadi Rum bake (max 2 concurrent sessions, one writer on `Config/missions.json`).
3. **TR-03 length and speed.** 24 km at 410 kt (about 211 m/s) is about 114 s; HALCYON is sized for about 8 km in about 50 s, and 215 m/s is its maximum, so 410 kt leaves no headroom. Its turn radius is still the unretuned 1.5 km until the retune lands.
4. **TR-02 data resolution.** Cesium World Terrain over Norway is listed at about 30 m, the weakest radar-floor accuracy of any pick so far. Check fjord walls and the surface at 40 m AGL before relying on it.
5. **HUD numbers in TR-03** (302 tiles, LOD 14, 121 MB/s) are targets or copy until measured on the booth machine; nothing here has been observed.
6. **Terrain downloads** for all three wait for Jake's go (authoring token, rule 10).

