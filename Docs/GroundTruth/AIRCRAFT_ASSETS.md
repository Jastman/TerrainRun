# Ground Truth: aircraft models (the authored FOB flight aircraft)

Status 2026-11-09. Owner: session `gt-assets`. Everything about every aircraft is fictional and illustrative: none models or is calibrated to a real aircraft, none carries a payload, and the prop speeds are display speeds, not rotor speeds.

Jake asked that the new game use the high-definition drone models made earlier for the FOB demo. They are now in `Unreal/GroundTruth`, imported, PBR-lit, at the authored size, and a scene component (`UGTAircraftVisualComponent`) that picks the model, materials and prop spin per aircraft from data exists and has been built and run. The pawn does not use it yet: the hook is in section 7 and waits for the owner of `Greybox/GTGreyboxPawn.*` (gt-input) to apply it.

## 1. Which model is which aircraft

| Aircraft | Model (old FOB name) | Kind of aircraft | Body triangles | Props | Size of the body mesh (X length by Y span by Z height) | Ground parts (hidden in flight) |
|---|---|---|---|---|---|---|
| PETREL | `SM_Drone_FlightWing` | fixed wing, pusher prop, V-tail, winglets | 79,166 | 1 x `SM_Prop_FlightPusher` (2 blades, 6,812 tris) | 1.47 x 2.39 x 0.36 m | `SM_Drone_FlightWing_Skids` (1,152 tris) |
| LANTERN | `SM_Drone_FriendlyISR` | six-rotor survey hexacopter with a gimbal, GNSS mast and landing legs | 79,616 | 6 x `SM_Prop_Hex_CW`/`_CCW` (2 blades, 4,820 tris each) | 1.22 x 1.40 x 0.83 m (rotors reach about 1.85 m across) | none (the legs are part of the body) |
| HALCYON | `SM_Drone_FlightJet` | single-turbofan jet, delta wing, twin canted fins, air-data boom | 147,656 | none | 9.12 x 6.48 x 2.08 m | `SM_Drone_FlightJet_Gear` (15,264 tris) |
| MOTH (the spare) | `SM_Drone_FlightQuad` | palm-sized quadcopter in a one-piece bumper | 101,180 | 4 x `SM_Prop_FlightMini_CW`/`_CCW` (3 blades, 7,026 tris each) | 0.30 x 0.30 x 0.06 m | none |

Whole aircraft (body plus props, ground parts left out): PETREL 85,978 triangles, LANTERN 108,536, HALCYON 147,656, MOTH 129,284. The triangle counts were read from the glb files themselves (accessor counts), not taken from the old metadata, and they match it. Each body has 18 to 21 material slots (panel colours, anodised metal, rubber, lens, glass, LED lights, carbon), so the geometry carries the detail (panel breaks, fasteners, antennas, grooves); the materials are plain PBR values and there are no decals or wear textures. The one textured material is the woven carbon (`MI_Carbon`, `MI_Drone_PropCarbon`), used on the LANTERN props.

PETREL's span is 2.39 m, so the "about 2 m span class" in the brief holds (the original script calls it a 7 kg, 2.4 m survey wing). HALCYON is the original's "about 9 m" jet. Every aircraft is shown at its authored size (`visual_scale` is 1.0 in the data for all four). A visitor-facing "scale up so it reads in the chase camera" is a separate decision and is not applied.

### LANTERN: hex or quad?

LANTERN is a real six-rotor hexacopter in the old project, not a quad. Its model is `SM_Drone_FriendlyISR` (the earlier prototype, built by `Blender/scripts/build_drones.py`, `build_isr`), with six `SM_Prop_Hex_*` props placed in `Content/FOBData/drone_prototypes.json`. The old game's LANTERN airframe spec (`FOBApp_DroneFlightModel.cpp`, `S.Prototype = "SM_Drone_FriendlyISR"`) uses exactly this. So no stand-in is needed and nothing here claims a quad is a hex. The catch, already noted in `AIRCRAFT_CHOICE.md`: it is the older prototype, not one of the later authored "flight" set, so it has no skids mesh and no per-aircraft Blender file like the flight set (it is built by `build_drones.py` into the master scene's prototype library; I did not open that `.blend`). In the pictures it looks as finished as the others (section 8).

The quad `SM_Drone_FlightQuad` is MOTH, which stays the spare.

## 2. How the models were brought over

Method that worked: **re-import of the glb exports** through the editor's Python (`Scripts/aircraft_import.py`, Interchange, as the old project's own importer did), with the materials rebuilt from the old material parameters. **Copying `.uasset` files across projects was not tried**, for these reasons: the old material instances point at the old project's master materials (`/Game/FOB/Materials/Master/M_FOB_Solid`, which carries a world-position noise tint that would also make an aircraft's colour change as it flies), and all of it lives under `/Game/FOB`, so a copy either drags the old content tree in or breaks references; the glb files are the authored exports, are plain files with a hash, and re-import took about 15 seconds for all of them.

Steps, each of them a script in `Unreal/GroundTruth/Scripts`, none of which writes to `Unreal/DroneProtectFOB` (the old Unreal project was not read by the copy step; I read its source and data files for analysis only, and the generator reads its two assembly files `flight_drones.json` and `drone_prototypes.json`, in step 3):

1. `aircraft_prepare_source.py` copies the 11 glb files and the 3 carbon textures from the repository's top-level `Export/meshes` and `Blender/textures/gen` into `Unreal/GroundTruth/ArtSource/Aircraft/` (SHA-256 checked after the copy), and writes `aircraft_meshes.json` (material slot order, triangle count, bounds, sockets per mesh), `aircraft_materials.json` (the 36 material parameter sets used) and `Docs/GroundTruth/AIRCRAFT_ASSETS_MANIFEST.json`. `--check` verifies without writing.
2. `aircraft_import.py` (editor, Python) imports the textures, builds the masters `M_GT_AircraftSolid` (base colour, roughness, metallic, specular, emissive; no tricks), `M_GT_AircraftCarbon` (texture driven) and `M_GT_AircraftBackdrop` (unlit grey, for the showcase), creates the 36 material instances (`MI_*`, same names as the FOB slots; emissive strength times 9 as in the old importer), imports the 11 meshes with Nanite where the materials allow, removes collision (the flight core owns contacts), and assigns the material instances by slot. It writes a report to `Saved/GroundTruth/AircraftImport/report.json`.
3. `aircraft_gen_visuals.py` writes `Content/GroundTruthData/Aircraft/aircraft_visuals.json`: the rotor placements, orientation and spin signs are read from the old `flight_drones.json` (MOTH, PETREL, HALCYON) and `drone_prototypes.json` (LANTERN), the sizes from `aircraft_meshes.json`.

The import run: the editor started with `-unattended -ExecutePythonScript` imported all 11 meshes, 36 material instances and 3 textures, `RESULT OK`, and the imported bounds equal the Blender export bounds to 0.1 mm (for example PETREL 1.4721 x 2.3909 x 0.3619 m against 1.4721 x 2.3908 x 0.3619 m). The first run failed one step (a default texture on the carbon master had the wrong sampler type); the second run of the `masters,instances` stages fixed it. Interchange puts each mesh in its own folder, so the mesh paths are `/Game/GroundTruth/Aircraft/Meshes/<name>/StaticMeshes/<name>` (not flat); the data file uses those paths. Nothing was deleted.

Run it again, one at a time (it checks that no editor or build is running, disk space and the cache size):

```
Unreal/GroundTruth/Scripts/aircraft_run.sh import
Unreal/GroundTruth/Scripts/aircraft_run.sh showcase                 # all four aircraft, 26 pictures
Unreal/GroundTruth/Scripts/aircraft_run.sh showcase -GTAvisIds=PETREL -GTAvisSettle=1.0
```

## 3. Provenance and licence

All 11 meshes and the 3 carbon textures are original work of this project: built procedurally in Blender by the project's own scripts for the FOB Overwatch demo, no third-party model, scan or purchased asset, no real-aircraft design copied, no weapons, markings or text. They carry the same licence status as the rest of the project's own source (nothing from an asset store, nothing with an attribution requirement). Evidence: the headers of `Blender/scripts/build_flight_jet.py` ("Original, fictional ... NON-COMBAT: no weapons, bays, pylons, hardpoints, stores, targeting sensors, insignia, markings or text"), `build_flight_wing.py`, `build_flight_quad.py` and `build_drones.py`. I did not independently check the generated texture content for third-party origin beyond reading that they come from `Blender/textures/gen`.

The table lists, for each imported file, the source path in the repository, size, SHA-256 and the Blender file it was authored in. The complete, machine-readable list (source and copy SHA-256 for all 14 files, per-mesh triangle counts and bounds) is `AIRCRAFT_ASSETS_MANIFEST.json`, and `COPY_MANIFEST.json` carries a pointer plus the same file list under the key `aircraft_assets` (note: `copy_from_fob.py --apply` rewrites `COPY_MANIFEST.json` from the plugin copy alone and would drop that key; the separate manifest is the one that is not overwritten).

| Model | Source file (repository root) | Bytes | SHA-256 | Authored in |
|---|---|---|---|---|
| `SM_Drone_FlightWing` | `Export/meshes/SM_Drone_FlightWing.glb` | 2,342,120 | `b0f214fd4393d94055438e09e452974d0f3b91345472931ef3c634ded4bfa7c3` | `Blender/FOB_Flight_wing.blend` |
| `SM_Drone_FlightWing_Skids` | `Export/meshes/SM_Drone_FlightWing_Skids.glb` | 37,136 | `215e35957b48ba7a5d0876bb4ea8bbea196d50e3878edac1f7aae348b55f4646` | `Blender/FOB_Flight_wing_skids.blend` |
| `SM_Prop_FlightPusher` | `Export/meshes/SM_Prop_FlightPusher.glb` | see manifest | `a23297f1be350bb83fc5d6626a36c7ac0448a1f0d82767e524a8e1ca92e81331` | `Blender/FOB_Flight_wing.blend` |
| `SM_Drone_FriendlyISR` | `Export/meshes/SM_Drone_FriendlyISR.glb` | 2,951,028 | `ef10e85bf1284a1ab84dc20a417827ed88bd574d033eb90f7a407d06f8d199eb` | built by `Blender/scripts/build_drones.py` (prototype library of the master scene; the `.blend` itself was not opened) |
| `SM_Prop_Hex_CW` | `Export/meshes/SM_Prop_Hex_CW.glb` | see manifest | `0598f7a7f95b9c5cef8da2b472a08e08122e78affca52cdd062fe59dea226d68` | built by `Blender/scripts/build_drones.py` (prototype library of the master scene; the `.blend` itself was not opened) |
| `SM_Prop_Hex_CCW` | `Export/meshes/SM_Prop_Hex_CCW.glb` | see manifest | `4da258362ee2634351b07f16ca71b87fc74cd72eee3bb00694c0d2bdf1b5fd14` | built by `Blender/scripts/build_drones.py` (prototype library of the master scene; the `.blend` itself was not opened) |
| `SM_Drone_FlightJet` | `Export/meshes/SM_Drone_FlightJet.glb` | 4,220,388 | `43e1370ce46d068b22a976d005bfbceee724f10d519810e470a2c39d47db4c88` | `Blender/FOB_Flight_jet.blend` |
| `SM_Drone_FlightJet_Gear` | `Export/meshes/SM_Drone_FlightJet_Gear.glb` | 462,852 | `62e73a84d360efb7d6fe8f63e0821d18fd58fd3dfd1e075018b85e029bc34feb` | `Blender/FOB_Flight_jet_gear.blend` |
| `SM_Drone_FlightQuad` | `Export/meshes/SM_Drone_FlightQuad.glb` | 3,252,444 | `0cb488c2eee15f1bd1fc048d1c2da6d78eea4c7bfe353333aa7825b6115a2894` | `Blender/FOB_Flight_quad.blend` |
| `SM_Prop_FlightMini_CW` | `Export/meshes/SM_Prop_FlightMini_CW.glb` | see manifest | `4279e7470fe59ad966ab2699ee2f5ac339db67322bca470ce8470b23d13d2cde` | `Blender/FOB_Flight_quad.blend` |
| `SM_Prop_FlightMini_CCW` | `Export/meshes/SM_Prop_FlightMini_CCW.glb` | see manifest | `3b6e4a7b49d0f93615f960d2f7fe0a54e1d0c64977baad027d9a13d3e3edc316` | `Blender/FOB_Flight_quad.blend` |
| `T_Carbon_D` / `_N` / `_ORM` | `Blender/textures/gen/T_Carbon_*.png` | see manifest | `824199167eb0961e03701ae23e33aed21de2a00b32c3d73004009dffd15ad233`, `f4ecbb1ffd0877f376219ab531ae8e7dbcb1fee257874e8a865335dbbc933171`, `10e843f3356b942c883da74cb05581f54b3007115edcee3735dcb62f386ebdf8` | generated by the project's texture scripts |

Source and copy hashes are identical for all 14 files (`aircraft_prepare_source.py --check` prints `RESULT OK`). All sources are in the repository (git LFS patterns apply to `.glb`, `.png`, `.uasset` and `.blend`; the copies under `ArtSource/` and the imported `.uasset` files will go through LFS when committed). Nothing was committed.

## 4. What is where

| Path (under `Unreal/GroundTruth/` unless noted) | What |
|---|---|
| `ArtSource/Aircraft/glb/*.glb`, `textures/*.png`, `aircraft_meshes.json`, `aircraft_materials.json` | source copies and metadata (about 14 MB) |
| `Content/GroundTruth/Aircraft/Meshes/<name>/StaticMeshes/<name>.uasset` | the 11 imported static meshes |
| `Content/GroundTruth/Aircraft/Materials/` | 3 masters and 36 material instances |
| `Content/GroundTruth/Aircraft/Textures/` | the 3 carbon textures |
| `Content/GroundTruthData/Aircraft/aircraft_visuals.json` | the data file (staged as non-UFS already: `GroundTruthData` is in `DirectoriesToAlwaysStageAsNonUFS`) |
| `Source/GroundTruth/Aircraft/GTAircraftVisualData.h` | plain C++, header only: data parsing and prop-speed rules |
| `Source/GroundTruth/Aircraft/GTAircraftVisual.{h,cpp}` | `UGTAircraftVisualComponent` |
| `Source/GroundTruth/Aircraft/GTAircraftShowcase.{h,cpp}` | the standalone capture (`-GTAircraftShowcase`) |
| `Source/GroundTruth/Aircraft/PlainTests/` | plain-C++ tests and their runner |
| `Scripts/aircraft_prepare_source.py`, `aircraft_import.py`, `aircraft_gen_visuals.py`, `aircraft_run.sh` | the pipeline |
| `Docs/GroundTruth/AIRCRAFT_ASSETS_MANIFEST.json` | hashes and provenance |

No change to `GroundTruth.Build.cs` was needed (`Json` was already a dependency, and the code uses only the plain-C++ JSON reader in `GTGreyboxMission.h`).

## 5. The data file

`Content/GroundTruthData/Aircraft/aircraft_visuals.json`, schema `groundtruth.aircraft_visuals/1`, one entry per aircraft name (`PETREL`, `LANTERN`, `HALCYON`, `MOTH`):

| Key | Meaning |
|---|---|
| `source_model`, `note`, `span_m`, `length_m` | the model name, a plain-language note, and the body mesh's size (the showcase and a test check the imported mesh against these) |
| `visual_scale` | uniform scale of the whole assembly, default 1 (a test requires a note when it is not 1) |
| `body` | `mesh` (object path), `location_cm`, `rotation_xyzw`, `scale`, and optional `materials` (material slot name to material path, to override a slot) |
| `rotors[]` | as `body`, plus `spin` (+1 or -1; Unreal convention, the same signs as the old `flight_drones.json`); the rotor turns about its own up axis after `rotation_xyzw`, as the old assembly did |
| `ground_parts[]` | skids or gear, shown only after `SetGearDown(true)` |
| `prop_spin` | `idle_rpm`, `max_rpm`, optional `exponent`, `blades`, `spool_seconds`, `max_step_fraction`; required when there are rotors |

Locations are Unreal centimetres in the aircraft frame (X forward, Y right, Z up) with the origin at the body mesh's origin (the aircraft's centre of mass in the Blender files). Parsing is strict: any bad entry (not a `/Game` or `/Engine` object path, `..` in a path, spin not +-1, a quaternion that is not unit length, max rpm below idle, a scale of zero, duplicate names, wrong schema) fails the whole file with a message that names the aircraft and the field, and the component then falls back (section 6).

## 6. The component

`UGTAircraftVisualComponent : USceneComponent` (`Aircraft/GTAircraftVisual.h`).

- `SetAircraft(EGTAircraftId)` or `SetAircraftByName`: removes the previous model, loads the body, every rotor and the ground parts, attaches them (no collision, no overlap, no navigation), applies material overrides. **All or nothing**: the body and every rotor mesh must load, or nothing is attached. Before the component is registered the choice is remembered and applied at `BeginPlay`.
- `SetSpeedFraction(0..1)`: the props' target speed goes from `idle_rpm` to `max_rpm` (pass speed over maximum speed). The displayed speed spools toward the target (`spool_seconds`), and each frame the prop turns at most `max_step_fraction` (default 0.4) of the angle between two blades, so it never looks like it turns backwards at any frame rate. `SetPropsRunning(false)` stops the props.
- `SetGearDown(bool)`, `SetModelVisible(bool)`, `IsAuthoredModelActive()`, `GetStatusText()`, `GetBodySizeMeters()`, `GetRotorCount()`, `GetPropAngleDegrees(i)`, `GetCurrentRpm()`.
- **No assets, no data, a bad entry, or a missing mesh**: nothing is attached, `IsAuthoredModelActive()` is false, the status says why, one warning is logged per distinct reason, and nothing crashes. The owner keeps its stand-in (the pawn's engine-shape aircraft) when it is false. Run with two meshes deliberately broken (a nonexistent PETREL body and a nonexistent LANTERN rotor mesh), the showcase logged both as `authored=NO`, attached no half aircraft (LANTERN reported 0 rotors), kept HALCYON and MOTH, and ran to the end (`RESULT OK`, 12 pictures); the data file was restored afterwards (same hash).
- The tick is switched off for aircraft without props (HALCYON).

Display prop speeds shipped: PETREL 240 to 660 rpm (2 blades), LANTERN 150 to 560 rpm (2 blades, spool 0.4 s), MOTH 180 to 450 rpm (3 blades). They are chosen so that at 60 frames per second the top speed is not clipped by the per-frame limit (a test checks this); below 60 frames per second the limit lowers the top end. They are illustrative screen speeds. In the pictures the props at full speed show as a blur from the engine's own motion blur, as expected.

## 7. The hook for the pawn (to be applied by the owner of `Greybox/GTGreyboxPawn.*`; I did NOT edit the pawn)

```
// GTGreyboxPawn.h     (forward declaration)           class UGTAircraftVisualComponent;
// GTGreyboxPawn.h     (member, next to Parts)         UPROPERTY(VisibleAnywhere, Category = "Greybox") TObjectPtr<UGTAircraftVisualComponent> AircraftVisual;
// GTGreyboxPawn.cpp   (include)                       #include "Aircraft/GTAircraftVisual.h"
// GTGreyboxPawn.cpp   (constructor, after Root is made)
AircraftVisual = CreateDefaultSubobject<UGTAircraftVisualComponent>(TEXT("AircraftVisual"));
AircraftVisual->SetupAttachment(Root);
// GTGreyboxPawn.cpp   (LoadMission, right after ApplyStandIn(Mission->Spec.Aircraft);)
AircraftVisual->SetAircraft(Mission->Spec.Aircraft);
if (AircraftVisual->IsAuthoredModelActive()) { for (UStaticMeshComponent* Part : Parts) { Part->SetVisibility(false); } }
// GTGreyboxPawn.cpp   (UpdateVisuals, after Velocity is computed)
const double MaxSpeed = GTGetAircraftSpec(Mission->Spec.Aircraft).MaxSpeedMps;
AircraftVisual->SetSpeedFraction(bFlying && MaxSpeed > 0.0 ? static_cast<float>(Velocity.Size() / MaxSpeed) : 0.f);
// GTGreyboxPawn.cpp   (SetAircraftVisible)
AircraftVisual->SetModelVisible(bVisible);
```

That is the include, the member, the subobject, the aircraft choice, the stand-in hide and the per-tick speed fraction, plus one line so the cinematic hide still works. Optional: `AircraftVisual->SetGearDown(true)` on the pad in the Ready phase (skids and landing gear are part of the data). I checked the names against the current pawn source by reading it; the hook itself was not compiled in the pawn.

## 8. The pictures

Run: `Scripts/aircraft_run.sh showcase` (the game started with the engine's `Entry` map and `-GTAircraftShowcase`; 1920x1080; the director builds a grey backdrop, a floor, a sun and a sky light, and uses the same component the pawn will use). Output: `Saved/GroundTruth/AircraftShowcase/20261110-003059/` (26 pictures and `results.json`; UTC stamp, local evening of 2026-11-09). `Saved/` is not committed; re-run to regenerate.

What I looked at (I opened these pictures): `08_petrel_3q`, `10_petrel_top`, `12_petrel_prop_stopped`, `13_petrel_prop_fast`, `01_lantern_3q`, `07_lantern_3q_fast`, `15_halcyon_3q`, `19_moth_3q`, `26_lantern_lineup`. The other 17 exist and I did not open them.

What I saw:
- **PETREL**: a white composite fuselage with a black nose cap, long shoulder wing with orange winglets, V-tail, small blade antennas on the fuselage and nav lights (red on the left, green on the right in the top view, so the left-right orientation is right and nothing is mirrored), a pusher prop at the tail. Panel breaks, a round port on the centre section and access hatches are visible in the top view. Properly shaded, with soft sun shadows and a dark underside.
- **LANTERN**: a true six-rotor hex: dark domed body with a vent, orange arms and motor housings with ribbed black booms, a gimbal under the body, a mast with a white dome and two antennas, landing legs, nav LEDs. Six props.
- **HALCYON**: grey jet with orange wing tips, nose band and tail tips, a chined nose with an air-data boom, a dorsal intake, twin canted fins, panel lines; no weapons or markings.
- **MOTH**: orange quad inside a continuous round bumper, four 3-blade props, camera, red nav LED.
- **Props**: with the props stopped (`12_petrel_prop_stopped`) the pusher blade is sharp with an orange tip; at full speed (`13_petrel_prop_fast`) the same view shows the blade as a motion blur around the spinner. `07_lantern_3q_fast` shows all six hex props as blur discs. The logs show the angle changing and the rpm spooling to the target (PETREL 659.8 of 660 rpm, MOTH 450.0 of 450 after 2 s).
- **Size**: `26_lantern_lineup` puts all four side by side: MOTH is a speck beside the 9 m jet, and PETREL's 2.4 m span is about a third of the jet's 6.5 m span. Sizes logged by the running game: PETREL 1.472 x 2.391 x 0.362 m, LANTERN 1.223 x 1.398 x 0.829 m, HALCYON 9.117 x 6.484 x 2.083 m, MOTH 0.299 x 0.299 x 0.064 m: equal to the declared sizes.

What I did NOT verify visually: whether the carbon weave texture on the LANTERN props is visible at the chase distance; the ground parts (skids and gear) in the pictures (they are hidden by default and no picture shows them); a rotor's spin direction against the real prop's design direction (the signs are the old data's, which the old game used; not checked by eye); the look in the real mission maps (terrain lighting, Cesium sky) or in the chase camera; the pictures at any scale other than 1.0.

## 9. Tests

Plain C++, no Unreal: `Source/GroundTruth/Aircraft/PlainTests/run_aircraft_tests.sh` (10 tests, `-Wall -Wextra -Wshadow -Wundef -Werror`, the shared harness). Run on 2026-11-09: 10 run, 10 passed.

- data parsing: a minimal document, 22 malformed inputs rejected (the error names the aircraft), optional parts and material overrides, a failed parse leaves the earlier table untouched;
- the shipped file: all four aircraft present and matching `EGTAircraftId`; LANTERN has six rotors, MOTH four, PETREL one, HALCYON none; the spin signs of the multirotors sum to zero; the declared sizes equal the Blender export bounds in `ArtSource`, are in believable ranges (PETREL 2 to 3 m span, LANTERN 1 to 2 m, HALCYON 5 to 12 m, MOTH 0.2 to 0.5 m), a glb exists for every model, and a scale other than 1 needs a note;
- prop speed: target rpm from the fraction (clamped, NaN and infinity treated as no signal, monotonic, exponent, a bad spec never goes below idle), spool (no overshoot, frame-rate independent, bad time steps ignored), the per-frame step limit (never reaches half the blade spacing at any blade count or time step), and the shipped speeds not clipped at 60 frames per second.

Mutation check: removing the per-frame limit, accepting any spin value, and making the spool overshoot each made the suite fail (and the original passes again, file identical).

Not covered by tests: the Unreal parts (component, showcase) were compiled by UnrealBuildTool (the editor module built by a build run by another session at 19:23 contains them, and the 2026-11-09 run loaded them) and exercised by the showcase run above, not by automated tests.

## 10. Not verified, and open points

- The pawn hook (section 7) is untested inside the pawn. Until it is applied, the game still shows the stand-in shapes.
- Frame cost: Nanite meshes of 86k to 148k triangles plus props should be cheap, but I did not measure frame time in a mission map, or on the Windows machines. The Mac pictures ran at about 60 frames per second in the empty showcase scene (about 120 frames per 2 s; not a measurement).
- Windows: untested (the scripts are Mac-path specific; the data and component are not).
- Packaging: `GroundTruthData` is already staged as non-UFS, so the JSON ships; the meshes and materials are ordinary cooked content. Not cooked or packaged here.
- The imported `Meshes/<name>/StaticMeshes/` folder nesting is how Interchange lays out the glb import; flattening would need renames and redirectors (a deletion step), so it was left as is.
- Material look: clear coat (set to 1 on the lens, gloss black and carbon in the old export) is not reproduced; the old FOB master did not use it either. Emissive LED strength uses the old importer's factor of 9, tuned for the FOB's indoor exposure; in the showcase it reads as small bright lights (the LED on the MOTH bumper blooms slightly).
- `Scripts/aircraft_run.sh` itself was only dry-run (`GT_AIRCRAFT_DRY=1`) and syntax-checked; the import and the showcase were run by calling the same editor commands directly.
- HALCYON's flight model retune and PETREL's and LANTERN's handling are other workstreams; this file is about what they look like.
- `copy_from_fob.py --apply` re-run would drop the `aircraft_assets` key from `COPY_MANIFEST.json` (the separate manifest file is unaffected).

## 2026-11-29 addendum: showcase on Windows and the mission-select portraits
- In the packaged game the showcase's studio backdrop SPHERE (`M_GT_AircraftBackdrop`) does not render: with the floor hidden the camera sees the map's own sky and sun. The "grey backdrop" of earlier pictures was the 400 m floor plane filling the frame (so those pictures carry the real sun's shadows on it). New flags: `-GTAvisView=<3q|side|top|front|...>` (one picture per aircraft), `-GTAvisZoom=<n>`, `-GTAvisNoFloor`, `-GTAvisExposure=<stops>` (manual exposure; higher is brighter; about +3 matches auto exposure on the sky), `-GTAvisBackdrop=RRGGBB` / `-GTAvisBackdropLum=<n>` (a flat unlit plane square to the camera, hard to match to the exposure). Every Cesium tileset is hidden in the showcase.
- Portraits for the Choose screen (`Content\GroundTruthData\UI\Aircraft\<NAME>.png`, transparent cut-outs) are made by `Unreal\GroundTruth\Tools\aircraft_portraits\Make-AircraftPortraits.ps1`: a colour picture and a brighter matte picture per aircraft on the sky, keyed by `Key-AircraftPortrait.ps1 -Matte` (alpha from the matte, colours from the colour picture). Re-run it after changing a model.
