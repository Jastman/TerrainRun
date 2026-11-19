# Ground Truth: the four-capability showcase thread

Added 2026-11-09 by the main session after Jake's request. Read with `PLAN.md` and the storyboard. Nothing here has been built, launched, copied or committed. `PLAN.md` stays owned by the orchestrator; this file is the input to its next revision.

## What Jake asked for

In addition to streaming the globe, the booth demo must incorporate these features naturally:

1. **Vector tiles**
2. **3D Gaussian splats with LODs**
3. **Blueprint-driven metadata styling**

At the end of the demo these capabilities must be called out, including in the follow-up email and QR landing page ("this is what you saw in the experience"). The first and last booth screens carry the Cesium and Bentley Systems logos; the official files were supplied (see `brand/README.md`).

## Where it lives

- Storyboard, version 4: https://claude.ai/artifact/67irC3e2Uc5GjDLsauZrvP (private to Jake)
- Offline copy: `storyboard/storyboard-v4.html` (open in a browser; needs the `logos/` folder beside it)
- Logos: `brand/`

## What changed in the storyboard

| Scene | Change |
|---|---|
| Timeline | Wall 5 s, Choose 7, Drop 8, Brief 12, Fly 47, **Scan 8**, Debrief 20, **Recap 15**. About 1:47 at the controls, then a recap that holds while the next visitor steps up. |
| 01 Wall | Real logos top left. Faint vector linework (river, road, exercise boundary) and a few color-coded structures on the terrain. |
| 02 Choose | Readiness chips now read Terrain, Imagery, Vector layers, Facilities, Recon scan. |
| 03 Drop | Vector layers snap onto the terrain in the last third. Second counter: vector features. |
| 04 Brief | Mission now ends with "scan the site", not "come back". Fourth legend line for vector layers. **X cycles the lens** (Exposure, Category, Off). A small **recon window** shows the relay-site splat, deliberately coarse at that size. |
| 05A / 05B Fly | River and road draped as vector tiles. Structures along the valley keep the lens colors. |
| **05C Relay scan (new)** | Flight clock stops at the relay. Eight-second arc around the site while the splat tileset refines (LOD 1, 3, 5). The mast is picked automatically; its card is read from tile metadata. Facility proxies outlined by category. |
| 06 Debrief | QR and logos moved out. Map shows vector layers and the structures, hidden or seen by the same radar floor. A continues to the recap. |
| **06B What you just saw (new)** | Closing frame. Four cards, one per capability, each with a picture from the visitor's own flight, a time and one sentence. QR. **Logos.** |
| **06C Follow-up (new)** | Email (white, color logos) and landing page (dark phone, reversed logos). Both list the same four things, generated from the session log. |
| 09 Your area | Layer stack now six layers: radar floor, recon scan (splats), facilities (metadata), exercise layers (vector tiles), terrain, imagery. |
| **09B Restyle live (new, staff)** | Blueprint graph beside the wall. Change a color or lens, press Refresh Style, the valley repaints. |

Everything in the mocks is generated for illustration. All numbers (14,880 tiles, 2,114 features, 6.2 M splats, 9 of 14 structures hidden) are placeholders to be replaced by the session log.

## The four capabilities: what to build

### 1. Streaming 3D Tiles

Unchanged in intent. Proven in the old Mac build. Windows still unvalidated.

### 2. Vector tiles

- **Visitor sees:** a river, a road and a relay-site boundary draped on the terrain; they appear as the Drop refines; they ride on the mini-map and the debrief map.
- **Engine:** `UCesiumVectorTilesRasterOverlay` (added in plugin 2.27) streaming a 3D Tiles vector tileset from Cesium ion; per-feature style from a Blueprint class implementing `ICesiumVectorTilesStylingCallbacks` (`OnStylingBegin`, `OnStylePoint`, `OnStylePolyline`, `OnStylePolygon`; added in 2.30). Styles are `FCesiumVectorLineStyle` (color, width in pixels or meters) and polygon/point equivalents.
- **Reuse:** `Source/DroneProtectFOB/Core/FOBExerciseVectorStyle.{h,cpp}` already implements that interface and is wired at `Core/FOBWorldSubsystem.cpp:723` with `ECesiumVectorStylingProviderType::Blueprint`.
- **Known blocker, first thing to test:** `Docs/PLATFORM_SHOWCASE.md` and `Docs/GAME_DESIGN.md` (about lines 218 to 226) record that the ion vector asset loads, but its native overlay composition "repeatedly asserts in Cesium for Unreal 2.31 raster UV attachment", so it is disabled by default and not a supported showcase. We do not know yet whether the assert comes from the custom training terrain (global `layer.json` parent) or from the overlay itself.
- **Fallback ladder, in order:** (a) same tileset over plain Cesium World Terrain; (b) `UCesiumGeoJsonDocumentRasterOverlay` with the same style logic; (c) `UCesiumPolygonRasterOverlay` for the zone only; (d) vector lines on the debrief map only, and drop the vector card from the recap.
- **Preview status:** Cesium describes its vector tiler as a Technology Preview. Its documented styling is line width and color; points are not draped yet. The vector card on screen and in the email says "technology preview". Check polygon fill before relying on it.
- **Data:** fictional only. An authored GeoJSON per preset (river, road, relay boundary), tiled in ion with "tile as 3D Tiles". Authored data avoids any external licence or attribution. If OSM data is used instead, it is ODbL and needs attribution on screen.

### 3. 3D Gaussian splats with LOD

- **Visitor sees:** a small recon window in the Brief (soft, because it is small on screen), then an eight-second arc around the relay site at the end of the flight, with a live splat-count bar. The refinement is the proof.
- **Engine:** `ACesium3DTileset` loading a tileset that uses `KHR_gaussian_splatting` (plugin source has `CesiumGltfGaussianSplatComponent`, `CesiumGaussianSplatSubsystem`, `Shaders/Private/CesiumGaussianSplatCompute.usf`). Hierarchical LOD is driven by Screen Space Error. Cesium's guidance: Maximum Screen Space Error about 24 to 64 for interactive use, 8 to 16 for inspection.
- **Render path caveat (from Cesium's page):** splats render through Niagara on a custom path that does not integrate with many built-in Unreal features. Turn off motion blur, ambient occlusion and depth of field while splats are on screen; prefer one directional light; reduce dynamic shadows. This conflicts with the AAA chase-camera look, so scope splats to the scan pass and the brief window, and restore post effects afterwards.
- **Not yet shown in any build.** `Docs/PLATFORM_SHOWCASE.md` lists licensed splats as future work. Cesium's docs do not state supported graphics APIs. **Mac / Metal is unverified.** Plugin 2.28 fixed splats not rendering in Standalone Game sessions launched from the editor; test packaged or standalone, not only PIE.
- **Re-anchoring:** the scan must sit at the relay site on each preset. A captured tileset is located where it was captured, so move it with the actor transform or a globe anchor and verify that LOD selection and culling still behave.
- **Co-registered facility proxies:** the splat supplies the look; a small facilities tileset registered to it supplies the metadata (picking, styling). Splats carry no feature IDs. The storyboard draws the proxies as outlines. Registration error is a risk to test.
- **Fallback ladder:** (a) staff-only recon viewer scene; (b) pre-rendered recon clip in the brief window and the scan; (c) drop the splat card from the recap. Never claim splats in the recap if they did not render.
- **Data:** see the ion listing below. Use a neutral, rights-cleared capture framed as a "recon scan". No real named private site, nothing derived from video of a real named place, no identifiable person.

### 4. Blueprint-driven metadata styling

- **Visitor sees:** structures along the valley colored by whether the radar can see them (cyan hidden, red seen); X cycles to a Category lens; the relay mast is picked and its card is read from the tile; the debrief counts facilities hidden and seen. Staff can restyle live (09B).
- **Engine:** `UCesiumFeaturesMetadataComponent::BlueprintStyleClass`, a class implementing `ICesium3DTilesStylingProvider` with `EvaluateStyle(const FCesiumPropertyTable&, int64 FeatureId) -> FCesium3DTilesStyle { bShow, Color }` (added 2.30). `RefreshStyle()` re-applies it at runtime (added 2.31). Picking and property reads through `UCesiumMetadataPickingBlueprintLibrary` (for example `GetPropertyTableValuesFromHit`).
- **Status:** `Docs/PLATFORM_SHOWCASE.md` says these APIs are available but not wired into the station inspector. The old project has a 49-structure authored feature tileset and a click-to-inspect panel (BASEOPS) with nine properties that can be reused.
- **Data to author per preset:** one small facilities tileset, 14 to 20 structures, with 3D Tiles 1.1 structural metadata: name, category (power, comms, shelter, storage), height in meters, a few display fields, and a precomputed `exposure_m` (radar floor minus roof height) from the same radar-floor sampler that scores the flight. The Exposure lens then reads a property; only the lens variable changes at runtime.
- **Lens design:** one Select node per lens. Category is a Select on the `category` string. Exposure is a Branch on `exposure_m`. Changing the lens variable then calling `RefreshStyle()` repaints without touching the data.
- **Mock vs build:** the mocks draw exaggerated boxes. In the build, true-size structures need a halo or outline pass to read from a chase-camera distance.

## The capability log (what the recap may claim)

The recap, the QR landing page and the email are generated from a per-flight log. A card appears only if its row passes.

| Capability | Log during the flight | Listed only if |
|---|---|---|
| 3D Tiles | Tiles loaded, bytes streamed | Always |
| Vector tiles | Overlay ready, features drawn, layer count, first-seen time | Overlay ready and at least one feature on screen for 2 s |
| Splats | Tileset ready, peak splat count, deepest LOD, scan-pass window | Scan pass ran and peak count cleared a floor |
| Styling | Style evaluations, structures styled, lens changes, picks, first-seen time | Style class ran on at least one tile and read at least one property |

Proposed shape (not a spec to copy blindly):

```json
{
  "flight": "2026-11-10T14:03:11Z-0007",
  "t": { "flight_s": 47.1, "seen_s": 1.8 },
  "caps": {
    "tiles":   { "loaded": 14880, "bytes": 2040109465, "first_s": 0.0 },
    "vector":  { "ready": true, "layers": 6, "features": 2114, "first_s": 14.2 },
    "splats":  { "ready": true, "peak": 6200000, "deepest_lod": 5, "window_s": [79.0, 87.0] },
    "styling": { "evals": 412, "structures": 14, "lenses": ["exposure"], "picks": 1, "first_s": 24.0 }
  }
}
```

If a capability did not run, remove its card and reflow the grid; the email and page do the same. A fallback never claims the feature. Mark the vector card "technology preview".

## Evidence behind these statements

Checked on 2026-11-09:

- `Unreal/DroneProtectFOB/Plugins/CesiumForUnreal`: `VersionName` 2.31.0; `CHANGES.md` entries for vector overlay (2.27), per-element vector styling and Blueprint feature styling (2.30), `RefreshStyle` (2.31), `KHR_gaussian_splatting` loading, and the 2.28 Standalone-splat fix. Public headers present: `CesiumVectorTilesRasterOverlay.h`, `CesiumVectorStyle.h`, `Cesium3DTilesStyle.h`, `CesiumGeoJsonDocumentRasterOverlay.h`, `CesiumPolygonRasterOverlay.h`, `CesiumMetadataPickingBlueprintLibrary.h`.
- Cesium pages: [3D Gaussian splat tilesets with LODs (Cesium for Unreal)](https://cesium.com/learn/unreal/3d-gaussian-splat-tilesets-lods/), [3D Gaussian splats with hierarchical LOD](https://cesium.com/blog/2026/04/27/3d-gaussian-splats-lod/), [Vector tiles technology preview](https://cesium.com/blog/2026/09/02/vector-tiles-technology-preview-cesium-and-3d-tiles/). The splat page requires Unreal 5.5+ and Cesium for Unreal 2.24+ and does not state platform or graphics-API support.
- Old project docs: `Docs/PLATFORM_SHOWCASE.md`, `Docs/GAME_DESIGN.md`, `Docs/UE_ARCHITECTURE.md` (asset table, lines about 175 to 190).

## Cesium ion data candidates (read-only look at Jake's account, 2026-11-09)

The account listing I read was the first page of 100 assets, plus targeted searches for "splat" (21 results) and "vector" (2 results). The `6124835`–`6124841` assets named in `Docs/UE_ARCHITECTURE.md` did not appear in what I read; verify them directly before relying on either set.

| What | Asset | Notes |
|---|---|---|
| Vector tileset | 6115123 (3D Tiles) and 6115122 (vector collection) | "IITSEC Fictional Exercise Vector Layers", 30 fictional features, uploaded 2026-11-04. `Docs/PLATFORM_SHOWCASE.md` says the Nov 4 package used these earlier IDs; `UE_ARCHITECTURE.md` lists 6124840 as current. |
| Splat tilesets, own capture | 5011045 (San Francisco Palace of Fine Arts), 5058631 / 5058843 / 5058869 (Meta Ray-Ban captures), 5076254 (Object Scan, Jul 20) | Created by Jake. Subject and permission to show them still need confirming. Each pairs a splat, a mesh, and in some cases a point cloud tileset. |
| Splat tilesets, from video | 5098965 (Cologne Cathedral, YouTube attribution), 5099022 (Bradford DJI Avata 360, no attribution) | Rights unknown. **Do not use at the booth** until cleared. |
| Metadata-rich | 96188 Cesium OSM Buildings, 75343 New York City 3D Buildings (height, age, ownership) | Check whether CfU 2.31 exposes a property table on them. |

## Spikes, with pass and fail (all at or before Gate 1, Wed Nov 11)

Each needs the user's per-action approval to build or launch Unreal, and coordination with Copilot, as before.

| Spike | Passes when | Fails means |
|---|---|---|
| **V vector** | Exercise vectors draw over Cesium World Terrain and, separately, over the training terrain in the Mac Development build with no assert; a Blueprint style changes line colors by property | Walk the fallback ladder; if all fail, vector lines move to the debrief map only |
| **S splats** | An ion splat tileset renders in standalone on the Mac with terrain, radar floor and HUD running; LOD visibly refines from 128 m to 30 m; frame time stays playable with Maximum Screen Space Error 24 to 64; post effects restorable | Recon viewer or pre-rendered clip; drop the card if neither |
| **M metadata** | A style class colors a facilities tileset by `category`; setting a lens variable and calling `RefreshStyle()` repaints within a frame; picking returns the property values | Fall back to a material-side color by feature ID; unlikely to fail |

## What the orchestrator should do next

1. Read this file, `brand/README.md` and the storyboard. Revise `PLAN.md` (v0.3): add the three spikes to the Gate 1 go/no-go, add workstreams for the capability log, the recap and follow-up scenes, the facilities and vector data authoring, and the logo integration. Keep the cut line honest: the story must still work if a capability fails its spike.
2. Add the spikes and the new scenes to `SESSION_BRIEFS.md`. Splat and vector spikes are good first sessions; they are independent of each other and of the radar-floor work.
3. Ask Jake for what only they can give. Open or changed decisions:
   - (d) now reduced to each brand's usage rules; the files are in `brand/`.
   - (i) Which splat tileset is the relay site, and are Jake's own July captures cleared for the booth? Or capture a new neutral object with the Cesium Splat Capture iOS app, which Jake has used before.
   - (j) Vector data: authored fictional layers (recommended, no licence) or OSM-derived (ODbL attribution).
   - (e) Google Photorealistic 3D Tiles: unchanged. None of the four capabilities depends on them.
4. Nothing is to be copied, built, launched, committed or pushed without Jake's explicit per-action approval. That rule is unchanged.

## A talk-track note for later

Cesium's April 2026 post says splat tilesets are produced in Cesium ion, with iTwin Capture integrated, and cites a campus dataset captured with Bentley Systems. That is the natural Bentley line at the booth: capture (iTwin Capture) to splats (Cesium ion) to this world. Use it only after confirming the wording with Cesium and Bentley; do not show that campus as a mission target.

## Update 2026-11-09 (later): splats are a late stretch layer

Jake asked whether splats could wait: "maybe we leave the splat piece for last, or as a stretch? have something else as the target for each mission". After the main session's recommendation he replied "Yes, stretch". Storyboard version 8 shows it in scene 05C (core version and stretch version) and elsewhere.

What changes:

- **Core relay target:** an authored compound (shed, store, generator, mast with dish) built as relightable 3D models, with a facilities tileset behind it that carries the metadata for picking and styling. It is the target at every mission's relay site, the same one reused.
- **Splat scan:** layers on top if it ships, replacing the compound's look. The authored structures stay as invisible proxies carrying the metadata. **Go or no-go: Friday Nov 13** (vertical slice). If no-go, the splat card is dropped from the recap and email, and splats appear only in the staff scene if there is data. The capability log already handles this: no card unless it ran.
- **Core capabilities are now three:** streaming 3D Tiles, vector tiles, Blueprint metadata styling. Splats are the fourth if the scan lands.

What we learned about splat data (2026-11-09):

- **LOD comes only from Cesium ion's photo reconstruction.** Cesium's [May 2026 release notes](https://cesium.com/blog/2026/05/01/cesium-releases-in-may-2026) say ion generates levels of detail for splats "generated through the reconstruction pipeline". Asset 6136402 (an uploaded splat file) has no LOD: its tileset.json has an empty root and two leaf tiles with geometric error 0. So a scan made by Jake's video-to-frames tool and reconstructed in ion should have LOD levels; an uploaded PLY does not. Do not claim "5 LODs" or any LOD refinement unless the loaded tileset really has several levels.
- **Floaters versus LOD.** Cleaning floaters means exporting and re-uploading, which probably loses the levels. Shoot cleanly first; test whether a cleaned re-upload keeps any levels before relying on it. The [SuperSplat editor](https://developer.playcanvas.com/user-manual/gaussian-splatting/editing) cleans with brush, sphere and box selection and exports PLY or SPZ.
- **Licensing on SuperSplat** is set per scene by the uploader: [CC BY allows commercial use](https://blog.playcanvas.com/new-in-supersplat-downloadable-splats-licenses-and-social-links); the NC variants do not. Armenia asset 6136402 is CC BY 4.0 but derived from a video of unconfirmed ownership, has an empty attribution field on ion, and is a real named site.
- **Cesium Sandcastle sample pair (Jake, 2026-11-09):** the [splat versus mesh comparison](https://sandcastle.cesium.com/?id=3d-tiles-gaussian-splatting-comparison) uses ion asset 3667784 (the splat, left) and 3443919 (the mesh, right), a small power station with transformers, a stone tower and pylons. Both return not found with the GroundTruth token, so they sit in Cesium's sample account: Jake or the Cesium team must add them to the project account or grant access before we can inspect or use them. Open questions: whether the splat has LOD levels, where it sits, the terms for booth use, and attribution. A matched mesh and splat of the same site would give a core target and a stretch upgrade, and a ready "same site, two representations" story. It is real critical infrastructure and a real location, so it is a recon-site question for Jake, not a decision for us.
- **Redmond campus:** the CesiumJS tutorial loads ion asset 4547222; nothing confirms it is the Redmond tileset (110 million splats, hierarchical LOD, captured with Bentley). Also not readable with our token. Worth asking the Cesium team for as the LOD showcase in a staff scene. A real corporate campus is not a mission target.

## Splat sample from the Cesium team (parked 2026-11-09)

Splats are parked while the core slices are built. Jake supplied a Cesium-team power station and a token for it; recorded here for when splats resume.

- **Token:** saved at `/Users/jake.steinerman/.config/groundtruth/cesium_ion_token_splat_sample` (mode 600, outside the repo). It is separate from the GroundTruth token and reaches only these assets. Read it from the file. Never print it or write it into the repo, briefs or logs. Its payload shows an older token (issued 2025-09-17), so assume it may be revoked later.
- **Assets** (all "Boulieu", status COMPLETE, 3D Tiles, georeferenced, `movable` true, attribution and description empty on ion):

| Asset | Name | Size | Tiles |
|---|---|---|---|
| 4650529 | Boulieu LOD 0 | 10.5 MB | one tile, geometric error 0 |
| 4650532 | Boulieu LOD 1 | 29.0 MB | an empty root and four leaf tiles |
| 4650533 | Boulieu LOD 2 | 65.8 MB | an empty root and four leaf tiles |
| 4650535 | Boulieu LOD 3 | 213.1 MB | an empty root and four leaf tiles |

- **What "LOD" means here.** These are four separate tilesets of increasing density over the same site, not one hierarchical tileset that refines as the camera closes in. Each has at most a spatial split into four tiles. To show level of detail we would either swap between the four assets by distance (simple, ours, and labelled that way, not as Cesium's hierarchical LOD streaming), or compose them into one nested tileset (harder, because ion hosts them separately). Choose one level for the booth by frame time; LOD 3 at 213 MB is likely too heavy for the weakest Windows machine. The recap card must describe what actually ran.
- **Location:** all four share one footprint near Boulieu-lès-Annonay, Ardèche, France: root transform origin at about 45.2651°N 4.6688°E, tile bounds centred near 45.2652°N 4.6690°E at about 458 m above the ellipsoid, roughly 210 m by 250 m by 50 m. It is a small real substation, so real infrastructure at a real place. Keep the name off screen; a credit line may still be needed.
- **Moving it where we need it** (Jake: "override its geolocation to place it where it's needed in our experience"): do it in the engine, not in ion. Because the tileset is georeferenced, place it with a rigid transform that carries the source site's local East-North-Up frame onto the target relay site's frame, plus a heading rotation and a vertical offset equal to the target terrain height minus the source ground height (sample Cesium World Terrain at both places). Use a globe-anchored parent with the tileset as a child so it follows the globe. Verify the splat's ground meets the terrain, then cut a matching hole in Cesium World Terrain under the footprint as in the terrain-integration plan.
- **Still unknown:** the terms for booth use and the attribution wording (both empty on ion; ask the Cesium team), and whether the matched mesh (Sandcastle asset 3443919) can be added too. The Sandcastle IDs 3667784 and 3443919 still return not found with both tokens.
