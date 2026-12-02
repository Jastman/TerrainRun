# Splat and fog fixes, packaged stills (2026-11-29, Windows PC)

The Halcyon frames come from the packaged game (`Saved/Packaged/GroundTruth-Win/Windows`, built 19:40 local); the Petrel frames were re-taken at 21:09 after the relay moved a second time (see below), with the same package and the final data files. All run the flow autopilot with `-GTFlowShots` at 1600x900, one run per mission. The autopilot flies at 20 m above ground at 1.5 x cruise; these are not hand flights.
The "before" frames were not kept (the build's final copy step wipes the packaged folder's stills). What they showed, from the same flow before the changes: Halcyon, a milky grey-blue wall from about 3 km out and a flat blue disc with wireframe boxes where the telescope should be, with a smeared grey-green wash over the last seconds; Petrel, black wedges and blue slivers between the substation scan and the terrain, with hard straight cuts.

| File | What it shows |
|---|---|
| `halcyon_1_fog_fixed_3km_out.png` | 50.7 s into Halcyon, 3.2 km from the relay: crisp alpine valley and blue sky (the same frame was a grey-blue haze). |
| `halcyon_2_acquire_terrain_sharp.png` | Target Acquisition: terrain and the village are sharp (no coarse-tile wash), the telescope tower and trees are visible at the target. |
| `halcyon_3_scan_dish_low_side_crescent.png` | Early Scan angle: the dish, feed cabin and struts are drawn. A thin dark crescent shows beyond the dish's low (south) side: the rim is about 10 m below the terrain edge there. Open, cosmetic. |
| `halcyon_4_scan_dish_blended.png` | Mid Scan: the whole dish blended into the terrain, ghost boxes on the feed cabin. |
| `petrel_1_fly_new_route.png` | Flying the re-laid PETREL route (13.5 s in): the second of five gate rings ahead, "relay site 446 m", minimap showing the shorter route and its new end. |
| `petrel_2_acquire_substation_on_shelf.png` | Target Acquisition: the substation scan on its shelf of the south canyon wall, no gaps. |
| `petrel_3_scan_no_gaps.png` | Scan start: structure ghosts over the pylon, buildings and yard; no black or blue gap between the scan and the terrain. |
| `petrel_4_scan_ghosts_on_structures.png` | Scan, mid orbit: the pylon's middle crossarm picked, the yard and the buildings sit in the hillside with no hard cut (the bright green patch at the lower right is the terrain's own imagery, see below). |

Petrel: the first re-placement of the morning (a bench on the north wall, 2.4 m RMS) was dropped the same evening because a terrain-hugging pilot could not follow the last 90 m of its route; these frames are the second one (a shelf on the south wall, 2.5 m RMS, 929 m route). `WINDOWS_FIXES.md` S5 has the story.

One thing to know when reading the Petrel Scan frames: the terrain beside the scan looks brighter and greener (a few patches turn teal) than in the Fly frames. That looks like the terrain's own Bing imagery at 30 to 40 m range under the scan window's rendering (most likely `UGTSplatPostScopeComponent`, which turns ambient occlusion off and keeps one directional light; not confirmed), not a gap. Checked three ways on the same flow: with the splat target switched off (`-GTNoSplatTarget`) the terrain at that spot is plain forest imagery; with the splat on and the terrain hole switched off the same neon patches appear all around the scan; with the hole on they sit outside the hole edge only. The old bench frames had the same bright patch (lower left).

Method and numbers: `WINDOWS_FIXES.md` round 6, `Docs/GroundTruth/SPLAT_TARGET.md` (2026-11-29 section), tools in `Unreal/GroundTruth/Tools/splat_crop/node_tools/`.
