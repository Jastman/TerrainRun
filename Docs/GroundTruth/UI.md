# Ground Truth: the booth UI (WS6, gt-ui)

Status 2026-11-09. Owner: session gt-ui. This is the whole screen set of the booth loop, written in C++ against the Slate renderer and driven by the flow director's snapshot. Everything about the aircraft and the radar is fictional and illustrative; the footer says so on every screen and must stay.

**Verification level, read this first.** The plain-C++ rules (formatting, the hidden-positive margin convention, capability-card filtering, layout and easing helpers, the logo reduction, the gallery sample data, the animation state) have tests that were run (section 7). The Unreal-facing C++ was NOT built by UBT and was NOT run in the editor: it was syntax-checked with clang against the real UE 5.8 headers using the compile flags UBT wrote for this module (including `-Werror` and `-Wshadow`, with hand-made stand-ins for the UHT `.generated.h` files), and every file also compiles together with the rest of the module as one unity translation unit. That catches wrong names, signatures and types. It does not catch UHT, link or runtime problems, and it says nothing about what the pixels look like in Unreal. What I did look at is a layout preview (section 4) that runs the real screen code against a recording stand-in for the painter and draws it with Pillow: it shows layout, overlap and text fit, not Unreal's rendering (no real blur, kerning or hinting, engine placeholder fonts).

## 1. What exists

All paths are under `Unreal/GroundTruth/`.

| Area | Files | Kind |
|---|---|---|
| Design tokens (Night, Amber, Cyan, Red, glass, sizes, timings) | `Source/GroundTruth/UI/GTUITokens.h` | plain C++, tested |
| Rules: formatting, margin and gauge, prompts, capability cards, layout and map helpers, easing | `UI/GTUILogic.{h,cpp}` (also declares `FGTUIExtras`) | plain C++, tested |
| Animation state (entrances, smoothed gauge, red edge, selection glide) | `UI/GTUIAnim.h` | plain C++, tested |
| Logo reduction (area average) | `UI/GTUIImage.h` | plain C++, tested |
| Gallery sample data (21 frames) | `UI/GTUIGallerySamples.{h,cpp}` | plain C++, tested |
| Font slot table | `UI/GTUIFonts.{h,cpp}`, `Content/GroundTruthData/UI/Fonts/font_slots.json` | Unreal, syntax-checked only |
| Logos (loaded at run time with the ImageWrapper module) | `UI/GTUILogos.{h,cpp}`, `Content/GroundTruthData/UI/Brand/*.png` (six brand files, byte-identical copies of `Docs/GroundTruth/brand/`) | Unreal, syntax-checked only |
| Immediate-mode painter over a Slate element list | `UI/GTUIPainter.{h,cpp}` | Unreal, syntax-checked only |
| The eight screens | `UI/GTUIScreens.{h,cpp}` (shared pieces, Wall, Choose, Drop, Brief), `UI/GTUIScreensFlight.cpp` (Fly, Scan, Debrief, Recap), `UI/GTUIScreenKit.h` (private) | Unreal, syntax-checked only |
| The widget, the host, the subsystem, the gallery | `UI/GTUIRoot.{h,cpp}` (`SGTUIRoot`), `UI/GTUIHost.{h,cpp}`, `UI/GTUISubsystem.{h,cpp}` (`UGTUISubsystem`, the only `UCLASS`), `UI/GTUIGallery.{h,cpp}` | Unreal, syntax-checked only |
| Plain-C++ tests | `UI/PlainTests/Test_UI.inc`, `UI/PlainTests/run_ui_tests.sh` | plain C++ |
| Colour-space check of a gallery run | `Content/GroundTruthData/UI/tools/check_swatches.py` | Python, self-tested |
| Layout preview without Unreal | `Content/GroundTruthData/UI/tools/preview/` | C++ and Python, run |

Design choice: one Slate leaf widget (`SGTUIRoot`) with no children. Each frame it hands its geometry to `FGTUIPainter`, and the screens draw in design pixels on a 1920 x 1080 canvas that is scaled to the widget and centred (letterboxed, never stretched). That makes every layout the same picture at 1080p, 1440p and 4K, and puts all positions in one readable place. It is hit-test invisible (the UI is gamepad only) and volatile (it repaints every frame, because the screens animate). The view-model is `FGTFlowSnapshot` itself (`Flow/GTFlowSnapshot.h`, WS5) plus the small `FGTUIExtras`; the UI only reads them. `UI_CONTRACT.md` lists every field read and what is still missing.

Module dependencies: none added. The UI uses Core, CoreUObject, Engine, Slate, SlateCore, Json, ImageWrapper (and ImageCore through Engine), all already in `GroundTruth.Build.cs`.

## 2. The screens

| Scene | State | What it shows (all from the snapshot) |
|---|---|---|
| 01 Wall | `Wall` | Cesium and Bentley logos top left (reversed Cesium, white Bentley, unmodified), the headline, one sentence, one pulsing prompt. "Today's best, by aircraft" only when real leaderboard rows are supplied. |
| 02 Choose your aircraft | `Choose` | Finished aircraft only (an entry with `bFinished` false is never drawn, and the cards reflow): line-art silhouette (placeholder), name, class, one handling sentence, two plain-language bars (Agility, Speed; see UI_CONTRACT.md for what they mean), terrain and mission length. No easy or hard labels, no "coming soon". The selection frame glides between cards, a countdown ("Starting PETREL in 4") and bar run while nobody has chosen, readiness chips show only what is ready (so no "Vector layers" chip until vector layers exist). |
| 03 Drop | `Drop` | Mission name, three stage cards (Orbit, Region, Arrival) that tick through the 8 s, a tile counter only when `TilesLoadedPeak > 0`, a vector counter only when real, the live camera altitude only when the camera supplies it. |
| 04 Brief | `Brief` | Mission card (objective, one fixed sentence, legend, distance, radar range, par time), the synthetic-mission label when the mission is synthetic, prompts (A Launch, Y Radar floor on or off, X Lens), auto-launch countdown, and a plan of the relay structures coloured by the lens. Vector layers appear in the legend, marked "technology preview", only when the aircraft's `bVectorLayersReady` is true. |
| 05A Fly, hidden | `Fly` | Objective and distance, clock and par, height above ground, the radar margin panel (big number, word, gauge, glide needle), mini-map with route, radar, relay and the aircraft arrow, three prompts that follow the aircraft (fixed wing never hovers or strafes; the multirotor says move and strafe, turn, climb and descend). |
| 05B Fly, seen | `Fly` | Same, plus the red screen edge, the red margin panel and the lock banner (seconds against the limit, a bar, "Drop into cover to break lock"). |
| 05C Relay scan | `Scan` | "Relay reached", the flight clock stopped note, the three camera stages with the live distance on the active one, the picked structure card (pale blue edge), the scan sweep bar and count. The card says "structure data" for the placeholder compound; it says "from tile metadata" only when `FGTUIExtras::bMetadataFromTiles` is set. |
| 06 Debrief | `Debrief` | Top-down map with the track (cyan hidden, red seen), the radar, structures, where you were seen, the replay cursor and scrubber, outcome headline and sentence, flight time, seen time, closest call, rank only when known, the initials boxes (cursor in amber), facilities hidden and seen, prompt to continue. |
| 06B What you just saw (with the 06C code) | `Recap` | Header line from the real result, then one card per capability entry that rendered (renumbered with no gaps, the grid reflows), the flight code as text, and the logos bottom right. Vector cards carry "technology preview". Splat cards never appear. |

Every screen also draws the footer from the snapshot (`FooterText`, plus `Mission.Attribution` in front of it when the mission has a data credit) and, in the gallery only, a corner tag "GALLERY SAMPLE DATA".

## 2b. Mouse and keyboard (added 2026-11-09)

The windowed game takes a mouse as a full input. `SGTUIRoot` is now hit-testable: while it paints, the screens register a rectangle for everything clickable (`GTUIInput.h`, design pixels, last registered on top), and the widget hit-tests the pointer against that list and reports hover and left clicks to an `IGTUIInputSink` that gt-flow implements (its director already declares it). Targets: a click anywhere on the Wall (WallStart); each Choose card (ChooseCard, click = select and confirm); every prompt pill with a button on it (A, X, Y); on the Debrief the scrubber (with a 0..1 value), play or pause, the 1X 2X 4X rates, and an up and a down arrow above and below each initial letter (click the letter to move the cursor there); the Recap pill and a click anywhere on the Recap; and the small "ESC TO QUIT" hint. Fly and Scan have no targets. Hover highlights are drawn by the UI itself (amber edge and fill on pills, amber frame on cards, brighter arrows and rates). The host shows the system cursor on Wall, Choose, Brief, Debrief and Recap and hides it in Drop, Fly and Scan (it sets the player controller's cursor and input mode to game and UI while shown, and back to game only when hidden); the gallery draws its own arrow cursor instead.

Every prompt shows the other device as small secondary text: with the gamepad active the pill carries the pad glyph and the keyboard words under the label (for example `LS STEER` over `A D OR ARROWS`); with `FGTUIExtras::bKeyboardActive` set the glyph is the key (`A D`, `WASD`, `ENTER`, `ESC`) and the second line names the pad button. Keys follow the greybox controls (`GREYBOX.md`): A and D or arrows bank, W and S or up and down hug terrain, E faster, Q slower, Enter or Space confirm, X lens, Y radar floor, Esc quit, arrows for the initials. The Fly prompts use the short storyboard labels (STEER, SPEED, HUG TERRAIN, or MOVE AND STRAFE, TURN, CLIMB AND DESCEND), never the flow's longer strings. `FGTUIExtras::bShowQuitHint` (the flow sets it in development mode only) shows "ESC TO QUIT" in the top left corner; it is never shown in kiosk mode because the flow never sets it there.

## 3. How to run the gallery

The gallery is a mode of the module: with `-GTUIGallery` the subsystem puts the UI on the game viewport, cycles every screen with sample data over a placeholder landscape, and writes one picture per frame. It needs a real window and GPU (Metal on the Mac); it works on any map, for example `/Engine/Maps/Entry`. It needs no Cesium token, and `-GTForceOffline` keeps the module from looking for one.

Preflight as in `BUILD.md` (no UnrealEditor, UnrealBuildTool or dotnet build running; `df -h`), and the module built. Then, on the Mac:

```
UE="/Users/Shared/Epic Games/UE_5.8"
PROJ=/Users/jake.steinerman/Developer/projects/IITSEC-DroneProtectFOB-Unreal/Unreal/GroundTruth/GroundTruth.uproject
"$UE/Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor" "$PROJ" /Engine/Maps/Entry \
  -game -windowed -ResX=1920 -ResY=1080 -ForceRes -NoSound -GTForceOffline -GTUIGallery -GTUIGalleryQuit -log
```

Switches: `-GTUIGalleryQuit` exits after the last picture; `-GTUIGalleryNoShots` cycles without writing pictures (to look at it; leave `-GTUIGalleryQuit` off); `-GTUIGalleryOnly=<text>` only the frames whose name contains the text (for example `05b`); `-GTUIGalleryHold=<s>` seconds per frame while cycling. Console variables (set with `-ExecCmds="gt.UI.GlassBlur 0"` or in the console): `gt.UI.TextScale` (multiplies every text size, default 1), `gt.UI.GlassBlur` (1 blurs behind glass panels, 0 draws flat glass), `gt.UI.LinearTokens` (0 converts the token sRGB values to linear for Slate, default; 1 passes them unconverted).

Output: `Saved/GroundTruth/UIGallery/<yyyymmdd_hhmmss>/<frame>.png` and `manifest.json` (viewport size, the fonts each slot really used, the frame list). The log lines to look for start with `GTUIGALLERY` (`start`, one `frame n of N` and `screenshot requested` per frame, `done: 21 pictures`), and `GTUI fonts:` and `GTUI logos:` lines say which font files and logos were loaded.

The 21 frames, in order (the first 15 below, then six mouse and keyboard variants): `00_swatches` (colour swatches, not a screen), `01_wall`, `02_choose_default` (PETREL highlighted, countdown running), `02_choose_lantern` (LANTERN chosen, no countdown), `02_choose_two_finished` (the data holds three aircraft but HALCYON is not finished: only two cards are drawn and they reflow), `03_drop`, `04_brief`, `05a_fly_hidden`, `05b_fly_seen_lock`, `05a_fly_lantern` (multirotor prompts), `05c_scan`, `06_debrief`, `06_debrief_locked` (rank not known: no rank is shown), `06b_recap` (four rendered entries, one of them a splat entry that must NOT appear: three cards, vector marked "technology preview"), `06b_recap_tiles_only` (one card). Then the variants: `01_wall_hover` (pill hovered, cursor, quit hint), `02_choose_hover_card`, `04_brief_hover_prompt`, `05a_fly_keyboard` (key glyphs), `06_debrief_hover_letter` (an arrow hovered), `06b_recap_hover`. Fly and Brief carry a long sample data credit so the footer can be judged.

Check the colours of a run: `python3 -I Content/GroundTruthData/UI/tools/check_swatches.py Saved/GroundTruth/UIGallery/<stamp>/00_swatches.png` samples the centre of each swatch and the glass over white and says PASS, or whether the picture looks too dark or washed out and which switch to try. `check_swatches.py --selftest` shows its three verdicts on synthetic pictures (run, section 7).

Send the pictures and the log to gt-ui. If `ui-slop-score` is available, run it on the real pictures, not on the preview.

## 4. Layout preview without Unreal

`Content/GroundTruthData/UI/tools/preview/run_preview.sh [filter]` compiles the real `GTUIScreens.cpp`, `GTUIScreensFlight.cpp`, `GTUILogic.cpp` and `GTUIGallerySamples.cpp` against a recording stand-in for `FGTUIPainter` and a few Unreal types, writes the draw calls of each gallery frame, then draws them with Pillow and the engine placeholder fonts and checks every frame: text overlap, text below 22 px, text off the canvas, and anything inside the bottom 64 px strip. It prints the folder of pictures. Needs clang, Python 3 with Pillow and numpy. The stand-in must be kept in step with `GTUIPainter.h` by hand; the real painter and the stand-in are both compiled against the same screen code, so a signature drift shows up as a compile error on one side. It is how the layout was iterated before any Unreal run. Its limits: no real blur, kerning or hinting, the preview draws antialiased lines at 1x, and every font is the placeholder.

## 5. The design system as built

- **Colours** (`GTUITokens.h`): Night `#070B10`, Amber `#FFB13B` (you, actions), Cyan `#3FE0D2` (hidden, safe), Red `#FF4A57` (seen, danger), plus the tile blue `#7FB2FF` for anything read from the world, white, and two greys. Glass is Night at 64 percent with a 6 px blur (`MakePostProcessBlur`, the same parameters `SBackgroundBlur` computes) and a hairline of white at 16 percent. The token hex values are sRGB and are converted to the linear values Slate expects; `check_swatches.py` is how a run proves that was right.
- **Type** (`GTUIFonts`): three roles, Display (headlines and numerals, capitals), Mono (labels, readouts and prompts, capitals with 0.14 em spacing) and Sans (the one sentence a brief needs). Slot table:

| Slot | Target file (drop into `Content/GroundTruthData/UI/Fonts/`) | Placeholder in use today |
|---|---|---|
| Display | `BigShouldersDisplay-ExtraBold.ttf` (Big Shoulders Display) | `Engine/Content/Slate/Fonts/Roboto-BoldCondensed.ttf` |
| Mono | `IBMPlexMono-Medium.ttf` or `-Regular.ttf` (IBM Plex Mono) | `Engine/Content/Slate/Fonts/DroidSansMono.ttf` |
| Sans | `IBMPlexSans-Regular.ttf` (IBM Plex Sans) | `Engine/Content/Slate/Fonts/Roboto-Regular.ttf` |

  **The real fonts are not in the repo and nothing here downloads them.** All three slots use the engine's own files today. When a target file appears in the Fonts folder the slot uses it with no code change (`font_slots.json` lists the candidates; names are bare file names only). The three engine files were checked to contain every special glyph the screens use (middle dot, en dash, minus sign); the check and cross marks are drawn as lines. When real fonts are added, their source, version and licence go in `ATTRIBUTION.md` (WS12), and `tools/preview/gen_widths.py` regenerates the preview's width table.
- **Text size, readable at 3 m.** Nothing is drawn below 22 design pixels at 1080 lines (`kMinTextPx`, enforced in the painter and checked by the preview), body text is 26 to 34, key numbers are 64 to 150. The rule of thumb for a wall (about 1 inch of letter height per 10 feet) wants more than 22 px on a 55 inch screen, so 22 px is the floor for secondary labels only, and `gt.UI.TextScale` raises everything at once. The wall size is not known to me; treat 3 m readability as unverified until someone stands at the booth screen.
- **Pills** carry the real button: A, X, Y as circles, LS, RS, LT, RT as small capsules, one instruction each, amber glyph on a dark pill. **Corner brackets** mark what is selectable or about to be entered. **The radar margin gauge** is red on the seen side (left), cyan on the hidden side (right), the needle glides, and the number, colour and word all say hidden or seen: "HIDDEN BY TERRAIN +38 m", "SEEN BY RADAR" with a real minus sign (U+2212).
- **Motion**: every entrance is an eased fade and rise of 26 px, staggered by 70 ms per group, started once per `StateSerial` change; the needle follows at a 50 ms half life; the red edge and the selection frame ease; the Wall prompt pulses. No exit animation (the flow switches state instantly) and nothing bounces.
- **The bottom of the screen (one layout on every screen)**, from the bottom up: the bottom 72 px are the credit band, left empty for the engine's own credit widget (Cesium's terms, and Google's if Google tiles are ever on; its real height in the flow pictures is about 50 px at 1080); above it the ILLUSTRATIVE disclaimer on its own line (22 px, y 980); above that up to three small (16 px, shrunk toward 12 px rather than cut), low-contrast, wrapped lines of data attribution (`Mission.Attribution`); and all screen content ends at y = 910 (`kContentBottom`), so nothing overlaps the footer. The footer is the only text allowed under the 22 px floor. The preview draws the credit band in magenta and fails any shape or text that enters it.
- **Logos**: the two files for dark backgrounds (`cesium-reversed.png`, `bentley-white.png`) drawn unmodified (no tint, outline, shadow or stretch), a thin divider between them, generous margin. The only processing is an in-memory area-average reduction to at most 800 px wide, so a 2000 px wordmark drawn about 300 px wide does not shimmer. Brand usage rules (decision d) are still missing; sizes and pairing must be checked against both brands' guidelines before the freeze.

## 6. Claims and honesty rules built into the code

Each is enforced in one place and has a test (section 7). Hidden is positive everywhere (`FormatMargin`, `GaugeFraction`, the gauge, the Debrief closest call, the structure rows). A capability card exists only for an entry marked rendered; splat entries are dropped whatever they say (`kSplatCardsParked`); vector cards are always marked "technology preview" even if the flow forgot the flag; a flight with a capability off shows no card for it and the others renumber. Nothing is invented: a counter, rank, leaderboard row or camera altitude is drawn only when the data for it is supplied. A synthetic mission shows its own label on the Brief; real terrain shows `Mission.Attribution` in the footer. No "easy", "hard" or "coming soon" text (scanned in the tests), no film names.

Items from the storyboard copy that the orchestrator should approve, because they state more than this build shows today: the Wall sentence "Fly a mission through real terrain, streamed live. Then take the flight with you." (the take-it-with-you part needs the follow-up service; the terrain is synthetic until the real missions land); the recap line "All of it was streamed live"; and the "Streaming the same 3D Tiles to Unreal, Unity, CesiumJS" line, which is built but OFF by default (`FGTUIExtras::bShowEcosystemLine`).

## 7. How it was verified (commands and results)

Plain C++ (29 tests, `-Werror -Wall -Wextra -Wshadow -Wundef`):

```
Source/GroundTruth/UI/PlainTests/run_ui_tests.sh
  ...
  29 tests run, 29 passed, 0 failed
run_ui_tests.sh margin | cards | splat | anim | gallery     # by name filter
```

What the tests cover: the token hex values; clock and tenths formatting; the margin text (`+38 m`, `-12 m` with the real minus sign and never an ASCII hyphen, one decimal under a metre); the gauge side, colour and word agreeing, the half ranges equal to the greybox HUD's; distance, count and altitude formats; capability cards (only rendered entries, splat entries parked by id and by name, vector always preview, cap of four, renumbering, all off gives none); prompts per aircraft (fixed wing never hover or strafe, multirotor strafe, live labels override only when exactly three); resolving the aircraft from the snapshot; card rows reflow; the map fit is north up and degenerate bounds are safe; drop stages are thirds; easing and the frame-rate-independent smoothing; outcome text has no difficulty words; the gallery covers every state with honest sample data (no vector chip, a seen frame has a negative margin and a hidden frame a positive one) and its recap builds three cards from four entries; the logo reduction keeps colour and does not bleed through transparency; the animation state enters once per state, keeps the margin sign, glides the selection; the hit list returns the topmost target and the scrubber value; the short Fly prompt labels, the device faces and a keyboard equivalent for every action; the visitor mission name never carries a developer tag; colliding labels are pushed apart; the Debrief map fits the track (86 percent of the map width in the test) and keeps a far radar off the fit; the footer geometry leaves room above the credit band; the recap card window reads the flight clock (a 32 s flight inside a 61 s session reads "In flight 0:00 - 0:32") and the tile count is worded "tiles in view at peak"; every parenthesised part is stripped from the visitor mission name; and a scan of 200 visitor-facing `TEXT("...")` literals in 7 source files finds no "coming soon", "trench", splat, easy or hard wording.

Mutation checks (a deliberate breakage of `GTUILogic.cpp`, each made at least one test fail, then reverted; the file was verified identical afterwards): splat gate removed (3 tests fail), margin sign swapped (1), gauge side flipped (1), vector preview flag dropped (1), unrendered entries shown (2), cards not renumbered (1).

Unreal syntax check (not UBT): a script reads the module's own compile response file `Intermediate/Build/Mac/arm64/UnrealEditor/Development/GroundTruth/GTGreyboxHUD.cpp.o.rsp`, drops the output and PCH options, adds `-fsyntax-only`, puts hand-made `*.generated.h` stand-ins in front of the include path and runs Apple clang from `Engine/Source`. All 11 `UI/*.cpp` files returned rc 0 with 0 warnings; the same script on the existing `Greybox/GTGreyboxHUD.cpp` returned rc 0, and a deliberate bad call returned rc 1 (so the check does detect errors). All non-Showcase module sources, including these, also compile together as one unity translation unit (rc 0). The script and stand-ins live in the session scratchpad, not in the project.

Layout preview: `run_preview.sh` renders the 21 frames and reports `total issues: 0` (no text overlap, no text under 22 px, nothing off canvas or in the bottom strip); before the fixes it reported 6 overlaps on the Choose screen, and the Drop and Scan screens had visible collisions, all fixed.

Colour check: `python3 -I check_swatches.py --selftest` returns `selftest: 3 of 3 behaved as expected` (an exact picture passes; a gamma 2.2 darker and a gamma 1/2.2 lighter picture fail with the right diagnosis).

## 8. Not verified (needs a build or the editor)

- UBT and UHT of the `UCLASS` header, the link, and every runtime behaviour. Whether the viewport widget draws, whether the subsystem is created, whether `-GTUIGallery` finds a game viewport in `-game` on `/Engine/Maps/Entry`.
- Pixels: that the colours match the tokens (the swatch check decides), that the font size scale is right (`FGTUIFonts::PointsPerSlateUnit` 0.75, from the header comment "points at 96 dpi"), text baseline and line-box placement, gradient direction (checked against the batcher source, not run), the rounded-box outline, the post-process blur, clipping for the maps, letter spacing, and how the screens look against the real 3D scene instead of the placeholder landscape.
- That the screenshot includes the Slate UI (`FScreenshotRequest::RequestScreenshot(file, true, false)`, the same call the splat director uses).
- Gamepad behaviour: the UI reads no input; the flow does.
- DPI scaling of the game layer (the widget works from its local size, so it should be independent).
- Packaging: the logos and the font table are loose files under `Content/GroundTruthData/UI`. They load in the editor and in `-game`; a packaged build needs `+DirectoriesToAlwaysStageAsNonUFS=(Path="GroundTruthData/UI")` in `DefaultGame.ini` (WS1's Config, not edited by me).
- Text readable at 3 m on the real wall; the 64 px credits strip against the real Cesium credit widget (its placement in the viewport was not inspected).
- Brand rules for the logos (decision d); the real fonts; the aircraft silhouettes are line-art placeholders, not thumbnails of the aircraft models.
- The follow-up QR image (WS15, last): the recap shows the flight code as text. There is no room for a scannable QR between the code box (ends y = 718) and the logos (start y = 873) in the right column; when the QR client lands, move the logos or the code box in `FGTUIScreenKit::Recap`.

## 9. What this needs from others

See `UI_CONTRACT.md` for field-level detail. In short:

- **Orchestrator**: build, run the gallery (section 3) and send the pictures and the `GTUIGALLERY`, `GTUI fonts:` and `GTUI logos:` log lines; run `check_swatches.py` on `00_swatches.png`.
- **gt-flow (WS5)**: call `UGTUISubsystem::ShowFlow(this, Extras)` once from the director when the booth loop starts, and turn the developer overlay in `AGTGreyboxHUD` off (`gt.Greybox.Hud 0`) while the UI is shown so two HUDs do not draw. Optional extras: the camera altitude of the Drop path.
- **WS10 leaderboard**: `FGTUIExtras::TodaysBest` rows (real ones, per aircraft); until then the Wall panel is hidden.
- **WS13**: `FGTUIExtras::DropVectorFeatures` and the aircraft card's `bVectorLayersReady` when vector layers exist; `bMetadataFromTiles` when the authored compound is read from a facilities tileset.
- **WS1 (through the orchestrator)**: the packaging line above, when packaging matters.
- **Jake**: the real font files if he wants them (not downloaded by me), each brand's logo rules, and a decision on the three copy lines in section 6.

## 10. Round 2 (2026-11-09, gt-ui): real place names, Brief fixes, VSM message, Fly framing, floor mesh, kiosk hints

**Verification level.** Built with UBT (editor target, `Result: Succeeded`), plain C++ tests run (main suite 108 of 108, was 107, one camera test added; UI suite 33 of 33, was 29; `world_gen_missions.py --check`, `world_missions_schema.py`, `world_test_world.py` 61 and `world_test_probe.py` 14 pass). Pictures looked at by me: UI gallery `Saved/GroundTruth/UIGallery/20261109_162333` (22 frames, I opened the Choose default and the two Briefs; the rest were not re-read), the flow runs `Saved/GroundTruth/FlowShots/20261109-212531` (Snake, both aircraft offered, Choose photographed), `20261109-212719` (Zion) and `20261109-212931` (Zion, `-GTKiosk`). All three runs have `completed: true` and quit by themselves. Not a person flying it.

### 10.1 Choose and mission names
- `Scripts/world_gen_missions.py` now has `display_name` "Hells Canyon, Snake River" (PETREL) and "Zion canyon country" (LANTERN); the LANTERN developer `name` no longer says "Zion Narrows". `Config/missions.json` was regenerated with `--write` (diff: those two strings and the place note only), not edited by hand. The place note keeps the plain caveat that this is a tributary slot canyon, not the Virgin River Narrows, and that the Orderville name is unchecked; no screen says Orderville or Narrows.
- The listing (`FGTMissionListing::DisplayName`, from `display_name`, else the trimmed terrain type) feeds a new `FGTAircraftChoice::PlaceName`. The card shows the place name under the thumbnail (two lines at most), the mission length beside the class line (only if it fits), and the aircraft name, handling sentence and two bars as before.
- **Thumbnails are generated illustrations, not photographs and not pictures of the real place**: ridge layers drawn by the painter from `ThumbRidge` (deterministic sine terms, no random numbers, tested), a wide V with a river line for a gorge, two close walls with a gap for a slot. The style comes from the terrain text (`ThumbStyleFor`: "slot" gives Slot, "gorge", "river" Gorge, "fjord" Coast, else Valley). The aircraft line art (still placeholder) flies over it. I did not crop screenshots, so no claim about the real place is made by the thumbnail.
- Only finished aircraft are offered: `gt.Flow.Finished` now defaults to `LANTERN,PETREL` (was `PETREL`, which skipped Choose). HALCYON is not offered anywhere; in the gallery it is unfinished in every frame, removed from the Wall sample "today's best", and a test pins that.
- Keyboard and mouse behaviour, the credit band and the dev or kiosk quit rule are unchanged.

### 10.2 Brief

- The Arcade briefing explains that any required checkpoints must be cleared in order before flying into the relay ring. Gate points still count without finishing; relay and finish bonuses require reaching the relay.
- Title: `VisitorMissionName` now prefers the mission's `DisplayName`, then the card's `PlaceName`, then (old data) the terrain text. The long text ("slot canyon with walls close on both sides", tag removed, first letter capital) is a wrapped sub-line under the title (`MissionTerrainSubline`), and the text below moves down to make room. Both titles fit on one line (the longer one shrinks to about 64 px).
- RADAR RANGE read 0.0 KM because the real missions have no `radar.max_range_m` (gt-radar invents none). **Chosen: show a computed value, labelled for what it is.** When the mission has a max range the tile reads "Radar range" as before; otherwise "Radar to route", the straight-line distance from the radar to the route point halfway along its length (`RadarToRouteMiddleM`, tested), from mission data. Seen: Snake 1.1 km, Zion 406 m (gt-radar's own note says 404 m for Zion, so it agrees). No radar means no tile.
- Fly short labels: PETREL (STEER, SPEED, HUG TERRAIN) and LANTERN (MOVE AND STRAFE, TURN, CLIMB AND DESCEND) fit their pills in the Fly pictures.

### 10.3 The yellow "[VSM] Non-Nanite Marking Job Queue overflow" message
- Cvar: `r.Shadow.Virtual.AllowScreenOverflowMessages` (engine source `VirtualShadowMapCacheManager.cpp`; its help text says overflows are still logged). It is set to 0 in `Config/DefaultEngine.ini` `[ConsoleVariables]` with a comment. In the three runs after the change no yellow text appears in any picture I opened. The message does not exist in a Shipping build.
- It does hide the whole VSM overflow family on screen, including the page pool and visible-instances ones that can cause missing shadows. Those are still in the log; if shadows look wrong at the booth, check the log for `VSM` lines.
- **Is it a real performance issue?** Partly. Reading the shader (`VirtualShadowMapBuildPerPageDrawCommands.usf`): a non-Nanite instance whose footprint in the shadow pages is "large" goes into a shared queue of `2 x threads` jobs; when the queue is full the instance is marked one thread at a time instead. That is a slower path in the shadow pass only, with the same result, and the message says "Performance may be affected". Cesium World Terrain tiles are non-Nanite meshes that cover a large part of the shadow map, which is the textbook trigger. I did not measure the GPU time (no GPU capture was taken), so I cannot say how many milliseconds it costs on this Mac or on the booth machine.
- **Suggested fixes (not applied, because I did not show that the pictures stay the same):** (1) `r.Shadow.Virtual.NonNanite.IncludeInCoarsePages 0` keeps non-Nanite meshes out of the coarse far clipmap pages (largest saving, but distant canyon walls would stop casting shadows into the far field); (2) lower `r.Shadow.Virtual.Clipmap.LastLevel` or the directional light's dynamic shadow distance; (3) `Cast Shadow` off on the far Cesium tiles only. Measure each with `stat gpu` or `ProfileGPU` on the booth machine and compare the same autopilot pictures (`GT_FLOW_EXEC` can set a cvar for a run) before adopting one.

### 10.4 Fly framing: the aircraft is no longer behind the radar margin panel
- Cause: the chase camera looked at a point ahead of the aircraft at the aircraft's own height, so the aircraft sat 8 to 9 degrees below the centre of the view, which is where the margin panel starts (y 660 at 1080 p).
- Fix (`Cameras/GTChaseCamera.h`, `AircraftBelowCentreDegrees`, default 0): the heading still follows the travel direction, but the pitch is the aircraft's own elevation seen from the camera, so the aircraft stays at the centre of the view for every aircraft and speed. Test `chase_camera_keeps_the_aircraft_clear_of_the_bottom_hud_panels`. In the new Fly pictures the LANTERN and PETREL models sit mid-frame, clear of all panels. Side effect: the camera looks a little lower than before, so a bit less of the way ahead is visible (it follows the same rule at all speeds).

### 10.5 The faint dark bands: the radar-floor mesh
- The floor is a translucent unlit mesh (opacity 0.32) over the whole map, visible in every state because nothing ever switched it (the Y toggle only changed a snapshot flag). The diagonal band at the top right of the Snake Fly picture is gone in the new Snake Fly picture, so that one was the floor mesh. The straight band on the Wall: the new Wall pictures show none, but the Wall camera view differs from run to run, so I call it probably the same cause, not proved.
- Now (`AGTFlowDirector::UpdateFloorVisibility`): the floor mesh is hidden everywhere except the Brief, where Y toggles it; `gt.Flow.FloorInFlight 1` (or `-GTFloorInFlight`) shows it in flight again. The log says `GTFLOW radar floor mesh shown` or `hidden`. The route and marker actors are not touched. I could not see the floor sheet clearly in the new Brief pictures either (it is very faint from that height); that it still shows there is from the log line, not from the picture.
- A large black disc at the bottom of the Zion Fly picture (behind the margin panel) is probably a route marker sphere near the camera; not investigated.

### 10.6 Kiosk and development modes
- Kiosk (`-GTKiosk`, `gt.Booth.Kiosk 1`, or the ini): "ESC TO QUIT" is not drawn (it was already so), and now the small second line of each prompt pill (`ENTER OR SPACE`, `WASD OR ARROWS`) is not drawn while the gamepad is the active device (`FGTUIExtras::bHideSecondaryHints`, `KioskSecondLine`, tested). Seen in the kiosk Wall and Fly pictures: pills read `PRESS A TO FLY`, `MOVE AND STRAFE` only. With the keyboard in use (staff) the pad hint stays. Quit is the staff chord only; the mouse cursor shows for 5 s after the pointer moves.
- Development (default): "ESC TO QUIT" top left, the keyboard words under every pad glyph, the cursor always visible, Esc or a click on the hint quits.

### 10.7 Runs and scripts
- `GT_FLOW_BOTH=1` (new, `Scripts/world_run_flow.sh`) offers both aircraft with no mission pin, so the Choose screen is reached and photographed (`02_choose.png` in `20261109-212531`); it picks PETREL by default, so run it on the Snake map. The value is quoted because `FParse::Value` stops an unquoted value at the comma (the first attempt offered LANTERN only; kept the lesson in the script). The Zion run uses the normal single-aircraft script.
- Gallery frames: 22 (new `04_brief_lantern`; the Choose and Brief samples use the two real names and no radar max range).

### 10.8 Not verified
The thumbnails next to real photographs or on the booth screen; readability at 3 m; GPU cost of the VSM overflow before and after; that hiding the floor in flight is what Jake wants (one cvar restores it); Windows; a person flying with the new camera framing; the Brief floor sheet in a picture.

## 11. Valley-run HUD and Debrief lines (2026-11-09, gt-flow2; minimal UI edits)

- **Fly, gates.** When `Live.bGates` is true, a small glass panel sits top right (300 x 150 design px, clear of the clock, the lock banner and the mini-map). It holds the label GATES, the counter `GatesPassed/GatesTotal` (`GateCounterText`, Display 64 px), `STREAK X3` in amber when the streak is 2 or more (`GateStreakText`), and a 1.6 s flash after each gate (`GateFlashText`): `+1,125` or `BULLSEYE +1,125` in cyan after a pass, `MISSED` in amber after a miss. A mission without gates draws nothing. New snapshot fields (`FGTLiveFlight`): `AssistMode`, `bGates`, `GatesTotal`, `GatesPassed`, `GatesMissed`, `GateStreak`, `GateMultiplier`, `LastGateEvent`, `LastGateEventAgeSeconds`, `LastGatePoints`, `bLastGateBullseye`, `NextGateDistanceM`.
- **Debrief, score lines.** When `Debrief.bScore` is true (every run since this change; `GTBuildDebrief` fills it from `GTScoreRun`), the right column changes:
  - The two stat rows use 56 px values instead of 72.
  - The second row shows **Score** (points and grade, `DebriefScoreTotal`, amber) where Par time was. A known rank still wins that slot.
  - Under them, "How the score adds up . par m:ss" heads the score cells, two to a row (`DebriefScoreCells`). Unfinished runs say RELAY NOT REACHED but keep their GATES points and, when radar is enabled, CLOSE points and the red SEEN deduction. Completed runs also show the relay, time, hidden (with radar), and acquisition (when attempted) awards. A ZERO FLOOR cell reconciles a negative sum to the displayed zero.
  - The facilities count becomes one mono line under the cells, and the initials stay where they were (y 640).
  - New fields (`FGTDebriefData`): `bScore`, `ScorePoints`, `ScoreMaxPoints`, `ScoreGrade`, `CompletionPoints`, `LinePoints`, `CloseHiddenPoints`, `TimePoints`, `HiddenBonusPoints`, `ExposurePenaltyPoints`, `bGates`, `GatesTotal`, `GatesPassed`, `GateBestStreak`, `GatePrecision`, `ScoreCloseHiddenSeconds`. The corridor-only fields are unchanged.
- **Tests:** `ui_debrief_score_cells_add_up_and_hide_the_gates_line_without_gates` and `ui_gate_counter_streak_and_flash` (UI suite 35 of 35). The forbidden-words scan covers the new literals. The gallery samples were not changed, so the gallery does not show the new panel or cells.
- **Not verified:** the readability of the 22 px score cells at 3 m, and the panel next to a real lock banner in a person's run.
- **Route claims are measured, never hand-typed (2026-11-09, review fix).**
  - The Na Pali terrain text is now neutral ("coastal valley run").
  - `Scripts/world_gen_missions.py` writes each real mission's `route_facts`, measured from its baked route profile:
    - crest: the highest hump of the ground along the route, the lesser of the rise to it and the fall after it;
    - drop: the largest continuous fall of the ground;
    - exposed stretches of 40 m or more, at the profile's assumed flight height;
    - bends, from gt-radar2's design metrics when present.
  - The thresholds live in `defaults.route_claims` (crest 15 m, drop 50 m, 3 bends, 1 exposed stretch, 1 gate).
  - `GTRouteClaims` (`Greybox/GTGreyboxMission.h`) builds the claims. The director puts them in `Mission.RouteClaims`. The Brief draws them as one muted line under the terrain sub-line (`BriefRouteLine`). A fact that is not measured, or is under its threshold, is not claimed.
  - Tests: `route_claims_come_only_from_measured_facts_above_thresholds` (main) and `ui_brief_route_line_shows_only_the_measured_claims` (UI).
  - Audit changes:
    - Debrief "Facilities along the valley" became "Facilities at the relay site".
    - The timed-out line no longer says "Fly the valley floor".
    - The capability sentence "Nothing was built for this valley" became "Nothing was built by hand for this place", in the log and in the gallery sample; the gallery's "down to the ridge you flew" became "the ground you flew over".

## 12. Input and flight prompts after the gamepad playtest (2026-11-10, gt-input; minimal UI edits)

- **Only the shown button advances a screen.** The Wall ("Press A to fly") and the Recap ("Next flight") move on only with A, Enter or Space, or a click. They no longer move on with "any input": a thumbstick touch used to wake the Wall and end the Recap. The Brief launches only with A, Enter or Space, or its timer. The left stick only steps the Choose highlight and the Debrief initials, where the prompts show the stick. It steps at 0.6 and re-arms under 0.35. Mouse movement only highlights (the pointer hover rule is unchanged). `FGTFlowInput::bAnyButton` is now activity only and never a stick. `Flow/GTFlowController.h`, `Flow/GTInputLayer.h`.
- **Fly prompt pills (`GTUI::FlyPrompts`, `UI/GTUILogic.cpp`): one pill per control, no stick shown twice.**
  - Fixed wing: `LS` / `WASD` Steer, climb ("A D steer, W S climb"); `RT` / `SHIFT` Faster ("Shift or E"); `LT` / `CTRL` Slower ("Ctrl or Q").
  - Multirotor: `LS` / `WASD` Move and strafe; `RS` / `Q E` Turn; `RT LT` / `SPACE` Climb and descend ("Space up, Ctrl down"; the old "Shift down" was wrong: Shift climbs).
  - The one-line override in `GTUIScreensFlight.cpp` that renamed the third pill to "Climb and descend" in Guard mode is gone: it would now rename "Slower". The pills are the same in every assist mode.
  - Keyboard faces follow the active device as before.
- **Brief radar-floor pill**: its keyboard face said `Y` / "Y key", but the keyboard key the input layer maps is T (there is no Y key binding), so the pill now shows `T` / "T key". The pad glyph stays Y.
- **New snapshot field** `FGTLiveFlight::SpeedFraction` (0..1, slow to boost, cruise about 0.5) for a speed readout. gt-hud owns the Fly HUD and may draw it; nothing draws it yet.
- **Tests:** `ui_prompts_follow_the_aircraft_and_the_device` checks the new labels and glyphs, that no glyph or key face repeats within an aircraft's pills, and that the keyboard words match the input layer. UI suite 39 of 39. The flow and input tests are in FLIGHT.md (2026-11-10).

## 13. Radar warning, lock ring and gate count after Jake's Waimea flight (2026-11-10, gt-hud)

Jake's words: the radar warning "popped up over everything", he had no way to know where the coverage was or how to get out of it; and he "couldn't get a sense of the count" of the gates and wanted to see only the next one, and the ones behind him when he looks back. Everything below is fictional and illustrative: the radar is a synthetic floor, and the HUD says so inside the warning.

**Verification level.** Plain tests: main suite 141 of 141 (11 new, file `GroundTruthTests/Test_FlightCues.cpp`), UI suite 39 of 39 (3 new: warning text and bearing, the pips and tiers, panel placement). Editor target builds. I flew the Waimea mission with the autopilot (`PLAY_AUTO=1`) about twenty times while fixing things and READ the pictures. Not a person flying it. Details and gaps at the end.

### 13.1 D. The radar warning
- **Compact and at the edge.** The old 660 x 176 px banner at the middle of the screen (y 258) is gone. The new panel is 480 x 204 design px on the RIGHT edge, under the gates panel (or at the top right when there are no gates): `FGTUIScreenKit::DrawRadarWarning`, rect in `GTUI::RadarWarningRect` so the layout is testable. The test `ui_radar_warning_and_gates_panels_stay_off_the_middle_of_the_screen` checks that it overlaps neither the middle third of the screen nor any other Fly panel. In every Fly picture I read (about 15 across the runs), the aircraft stays clear and the warning stays top right.
- **What it says**, all from the snapshot (`GTUI::BuildRadarWarningView`, rules in `Greybox/GTFlightCueLogic.h`):
  - Red heading `SEEN BY RADAR`, with a small arrow that points to the radar relative to the direction of travel (up = straight ahead) and `RADAR 910 M`.
  - A LOCK RING on the left: it fills toward the lock limit; the number in it is the SECONDS LEFT until the lock completes (counts down while seen). When the aircraft is hidden again but the timer has not emptied, the heading is amber `LOCK FADING`, the ring says `FADE`, the number is the timer, and the line says `STAY HIDDEN`.
  - HOW TO GET OUT, big: `DESCEND 8 M` = the margin above the floor at the aircraft plus a 2 m cushion, rounded up (`GTCue::DescendNeededM`). Under it: `TO BREAK LOCK`, or `OR COVER IN 240 M` when the baked floor rises above the aircraft's altitude within 600 m along the heading (`GTCue::FindCoverAhead`, never invented past the raster). If descending would take the aircraft under the ground guard's minimum height (20 m above ground for PETREL) the advice changes to `FLY FOR COVER` / `COVER IN 100 M`, or `TURN AWAY` / `TOO LOW TO DESCEND`.
  - `ILLUSTRATIVE SYNTHETIC RADAR` at the bottom of the panel. The full footer line is unchanged.
- **The in-world cue** (`Greybox/GTRadarCueActor.*`, spawned by `UGTFlightCuesSubsystem`, no other file spawns it):
  - CALMED 2026-11-18 (Jake: the old sheet, grid, rings and sweeping beam read as a messy wash). The world now shows three things in the HUD colours (cyan = hidden, red = seen), and only while the hidden margin is under about 40 m (`GTCue::ExposureGate`: full at 20 m or less, gone at 40 m; with more cover the world is clean and the HUD gauge speaks):
  - COVER LINE: a low curtain (foot 10 m up, 15 to 55 m high, faint skirt over a 5 to 14 m bright rail) standing on the radar floor where it meets the aircraft's height (marching squares, `GTCue::ContourSegments`, 29 x 29 grid of 28 m cells centred 250 m ahead). Terrain on the high side hides you. Fades 300 to 600 m from the aircraft and near the camera. `gt.Cue.RadarPatch 0` turns it off.
  - SIGHT LINE: radar antenna to the aircraft, camera-facing ribbon; red and complete when seen, cyan and stopping at the first floor that blocks the ray when hidden (`GTCue::SightLineEnd`). `gt.Cue.RadarBeacon 0` turns it off with the site column.
  - RADAR SITE: one steady, dim red column (two crossed strips). No rings, no sweep.
  - The red edge pulse in the screen margins is a different system (terrain proximity, `UI/GTUIFlightFx.cpp`), not radar.
  - OLD (replaced): local floor patch sheet with grid, expanding rings, sweep beam.
  - It never writes to the run; it reads the pawn's run, mapper and baked floor.
- **Fixes found on the way** (kept as lessons in `Scripts/hud_make_cue_material.py`): with this project's extended luminance range a plain emissive is invisible, so the material goes through EyeAdaptationInverse; DepthFade's input is `Opacity` and Power's is `Exp`; VertexColor's first output has three components.

### 13.2 E. The gates
- **Only the next ring** is drawn at full strength; the open gate after it is a dim hint (30 percent); later open gates and missed gates are not drawn. PASSED gates stay in the world: they show (cyan, up to 55 percent) only when the camera looks back at them, fading out between 250 and 700 m, plus a 1.2 s afterglow after the pass. `GTCue::GateAlpha`, `GTCue::LookBackAlpha`. Before a run (Drop, Brief) every open gate is drawn dim as an overview; after it, nothing. `Greybox/GTGateRingsActor.*` is rewritten: one dynamic mesh (`Greybox/GTCueMeshComponent.*`, translucent, no collision) instead of 20 cubes per gate. `ApplyStates` keeps its signature (the pawn calls it).
- **The count**: the Fly panel shows `4/7`, `NEXT 748 M` (or the points flash after a pass), and SEVEN PIPS: filled cyan for passed, the next one amber with a white edge and a pulse, hollow for still to come, red outline for missed (`GTCue::GatePips`, `GTUI::GatePipStates`). New snapshot fields `FGTLiveFlight::GateStates` (0 open, 1 passed, 2 missed) and `NextGateIndex`.
- **Pass burst and streak steps**: passing a gate opens rings around the aircraft (0.9 m to 3.2 m, they travel with it: the chase camera is only about 7 m behind a wing under 3 m wide, so rings at the gate's 18 m radius are off the picture). One cyan ring with no streak; at a streak of 2, 3 and 5 gates: 2, 3 and 4 rings, brighter and warmer (cyan, white-cyan, gold, white-gold: `GTCue::BurstColour`, `BurstRingCount`, `BurstIntensity`). The NEXT ring's colour and the gates panel's edge and streak text step up at the same streaks (amber, gold, pale gold, white). `GTCue::StreakTier`.
- **Sound hooks** (nothing audible is made here): `UGTFlightCuesSubsystem` (world subsystem, `Greybox/GTFlightCuesSubsystem.h`) raises dynamic multicast delegates `OnGatePassed(Streak, GateIndex, Points, bBullseye)` (streak AFTER the pass; pick a sound step with `GTCue::StreakTier(Streak)`), `OnGateMissed(GateIndex)` and `OnRadarLockStateChanged(State, LockFraction)` with states Clear, Seen, Fading and Locked, plus getters `GetLockState`, `GetLockFraction`, `GetGateStreak`. Use `GetWorld()->GetSubsystem<UGTFlightCuesSubsystem>()->OnGatePassed.AddDynamic(...)`. All fire from the game thread, only during a run.

### 13.3 Files
New: `Greybox/GTFlightCueLogic.h` (all the plain rules), `Greybox/GTCueMeshComponent.{h,cpp}`, `Greybox/GTRadarCueActor.{h,cpp}`, `Greybox/GTFlightCuesSubsystem.{h,cpp}`, `Scripts/hud_make_cue_material.py`, `Content/GroundTruth/Materials/M_GT_RadarCueBand.uasset` (made by that script, run once in the editor; rebuild it the same way), `GroundTruthTests/Test_FlightCues.cpp`. Changed: `UI/GTUIScreensFlight.cpp` (warning, gates panel, pips), `UI/GTUIScreenKit.h`, `UI/GTUILogic.{h,cpp}`, `UI/PlainTests/Test_UI.inc`, `Greybox/GTGateRingsActor.{h,cpp}`, `Flow/GTFlowSnapshot.h` (GateStates, NextGateIndex, bCoverAhead, CoverAheadM, MinAglM), `Flow/GTFlowDirector.cpp` (the snapshot fill lines, plus one review switch below), `Scripts/play_petrel.sh` (`PLAY_EXTRA` passes more Unreal arguments).

### 13.4 Review runs
- `-GTCueShots` (or `-GTCueShots=<seconds>`, `PLAY_EXTRA="-GTCueShots"` with `play_petrel.sh`): pictures during the flight (periodic, after each gate pass, after each lock change) in `Saved/GroundTruth/CueShots/<stamp>/`, named with flight time and margin.
- The scripted autopilot flies under the radar ceiling and through the gates, so it is rarely seen. New `-GTAutopilotSeen` removes its ceiling (director, one line). It only goes above the floor without gates and with the terrain-hug assist: `ASSIST=Hug`, `-GTNoGates`, `GT_FLOW_HUG=120` gave margins of -6 to -36 m, the warning and the ring filling; the lock timer started at 5.6 s and the run ended at its limit. (`GT_FLOW_HUG` alone does nothing while gates are on: the pilot flies the gate heights.)
- `gt.Cue.MaterialPath <asset>` swaps the cue material for debugging.
- Pictures I read (all in `Saved/GroundTruth/CueShots/`): `20261110-003635` (HUD only, the cue material was not working yet), `20261110-012723` and `20261110-012401` (seen: warning, ring, patch), `20261110-012831` (gates and rings, 7 gates, streak X2), `20261110-013902` (final: pass burst at tier 0 and tier 3, gold next ring and its hint).

### 13.5 Not verified
- The look-back view of PASSED gates in a picture: the chase camera has no look-back, so only the rule is tested (`cue_passed_gates_show_only_when_the_camera_looks_back`); in flight the passed ring shows only as the 1.2 s afterglow.
- The radar beacon as a clear object: I saw a soft pink glow where it should be, never the column against a clean sky. The patch's bright contour line was not photographed close up while hidden. The seen-side patch is faint by design in the pictures.
- That the colours and the 22 px warning text read at 3 m on a booth wall; the frame cost of the dynamic meshes (not measured); Windows; a person flying with a gamepad (the pass burst is sized for the current chase camera distance, about 7 m); `OnGatePassed` and `OnRadarLockStateChanged` have no listener yet. The burst looks pale at tier 3 against bright terrain.

## 14. Terrain warning, speed streaks, CRASHED Debrief and Fly again (2026-11-10, gt-flight3; minimal UI edits)
- New `UI/GTUIFlightFx.cpp` (`FGTUIScreenKit::DrawFlightFx`, one call line in `Fly()`; gt-hud's `GTUIScreensFlight.cpp` is otherwise untouched in the Fly screen): speed streaks (screen space, scaled by `FGTLiveFlight::SpeedFraction`, nearly off at cruise), the terrain-proximity warning (`bImpactWarning`, `ImpactSeconds`, `ImpactIntensity`, `bImpactWall`: a compact `TERRAIN 1.2 S  CLIMB` or `WALL ... TURN` line under the clock, 34 px mono, and a red pulse in the margins), the `CRASHED` beat (`bCrashed`) and a small `28 M/S` readout under the height panel (28 px, over the 22 px minimum).
- Debrief: `OutcomeHeadline/OutcomeLine` for `EGTRunOutcome::Crashed` ("CRASHED"), red head colour, a cross and the word IMPACT (or IMPACT (WALL)) on the map at `FGTDebriefData::CrashEastM/NorthM` (read from the last track sample), the score lines show "RELAY NOT REACHED" and the partial points, no grade, and the prompt pill reads "Fly again" (A) instead of "What you just saw". The flow takes it from there (FLIGHT.md 2026-11-10).
- UI suite 40 (`ui_crashed_debrief_data_and_proximity_snapshot_fields`, headline). Not verified: the text at 3 m, a person flying.

## Loading, Launch and MISSION START (2026-11-18)
The loading overlay, the Launch screen (pre-flight checks, then 3-2-1) and the MISSION START banner live in `UI/GTUIScreensLoading.cpp`; the overlay is drawn over any state while `Snapshot.Loading.bActive` (the state's own screen, prompts and click targets are skipped until the fade-out starts) and the host hides the cursor meanwhile. Gallery frames `04b` to `04f`. Not yet seen in the engine. See `LOADING.md`.

## 2026-11-29 addendum (Windows playtest; overrides the stick wording above)
- **Flight sticks:** the RIGHT stick flies (fixed wing: X steers, Y pitches; multirotor: moves and strafes) and the LEFT stick only looks around (the chase camera swings round the aircraft and springs back; the keyboard's J L I K do the same). Menus are unchanged (the left stick steps lists). The in-flight pills (`FlyPrompts`) show it: RS steer and pitch, RT LT faster slower, LS look around.
- **Mission select (`Choose`):** a list of three columns (Location, Aircraft with a kind icon: hexacopter / propeller wing / jet, Difficulty: Easy green, Medium yellow, Hard orange) on a dark backing; the globe pins carry only the place name; the selected aircraft's stats card sits bottom right with its portrait above it (`Content\GroundTruthData\UI\Aircraft\<NAME>.png`, a transparent cut-out; without a file a large icon is drawn). Tools: `Unreal\GroundTruth\Tools\aircraft_portraits`.
- **Wall:** the old "times seen" line is gone. 2026-12-02 (Jake): the leaderboard panel is one top-10 board per mission (a hard mission must not rank beside an easy one), rotating every 8 s, titled "I/ITSEC Top 10, <place>, <difficulty>" (the show's boards, only while today is inside the show's dates) and "All Time Top 10, <place>, <difficulty>" (always); outside the show only the all-time boards. Columns: rank, initials, score, aircraft, flight time. The show's name and dates are `DefaultGame.ini` `[/Script/GroundTruth.GTBooth]` `BoardEventName`, `BoardEventStart`, `BoardEventEnd`. Scripted (autopilot / input-script) runs never enter the ranked board.
- **Recap:** the QR is 340 design px, centred under the flight code.
- **Credits:** the Cesium ion credits widget and the game's own attribution line are hidden from the launch to the recap (still shown on the Wall, Choose and Brief screens).

## Cabinet check: aircraft and next-gate readability

On the cabinet, at normal standing distance, fly PETREL at Waimea in chase view. Check against both sunlit and shadowed terrain while banking: the airframe and moving surfaces should stay readable, with no conspicuous glowing outline. The rim uses the aircraft's existing Fresnel on dark solid finishes, not a screen-space outline.

Read the next-gate distance at a glance both beneath the brackets and beside the off-screen arrow. Repeat on each side of split-screen and check that the plate stays inside its view and clear of the lower instruments. The readout uses 38 design px (previously 28 solo and 26 split), respects the existing text scale, and keeps the existing distance units.
