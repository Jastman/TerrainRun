# ARCADE VERSUS: 2-player head-to-head (implementation spec)

Status 2026-12-10: FIRST CUT BUILT, uncommitted. Rules `Arcade/GTArcadeVersus.h` + `Test_ArcadeVersus.cpp` (14 tests pass; suite 650/655, only the 5 known failures); glue `Arcade/GTArcadeVersusSubsystem.*` (pilot 1 = the pawn on cabinet side 0, pilot 2 = a second `FGTFlightRun` on side 1 drawn as an aircraft); HUD bar `FGTUIScreenKit::DrawVersusHud`; Versus card enabled. Deviations from the plan below: the camera follows pilot 1 only (no shared lead camera); the gate rings show pilot 1's progress only; sabotage pickups are tracked but NOT drawn in the world; cash pickups are not counted in Versus score; only one packaged still seen (HUD + rival), no full round flown. Cosmetic: the "P2 BEHIND n M" line overlaps the bar's bottom edge. Not a cabinet-tested mode: nothing here has been flown by two people.
Status 2026-12-11 (Jake's feedback round): BUILT, uncommitted: LIVES (3 each, crash = -1 life and -150 points, respawn after 2 s at the last gate passed or the start, 2 s blinking invulnerability, never below 40 m above ground; `FGTFlightRun::SetRespawnOnCrash/Respawn/ForceEnd`), the third lost life gives the other pilot the win at once, a single battle with rematch is the default (best of three = `FMatch::Start(Gates, 2)`), PAUSE (either START; time dilation ~0; per-player cursor, Invert pitch per player, Restart, Exit; music ducked to 50 % through `MusicDuckRef`), results panel PLAYER N WINS with A = rematch / tap B = exit, and the crash screen's EXIT (tap of button 2; hold = retry) for single player. SPLIT SCREEN IS NOW REAL (2026-12-15): vertical split, P1 left and P2 right, each view exactly half the screen edge to edge with no bars (a second local player whose controller views a camera actor; `SplitscreenInfo` rects; per-view aspect and FOV via `SplitHorizontalFov`), each half with its own chase camera and in-flight HUD, lives as aircraft icons, a translucent score bar on top, one shared circular minimap over the divider with both pilots, each aircraft drawn only in its own pilot's view (owner-only visibility), the orbiting win camera and a PLAYER N WINS screen. NOT DONE: per-side gate rings and ghost (rings follow pilot 1's states), skim/power-up chips and the controls card in the split HUD, sabotage pickups drawn in the world, a Free Fly crash-screen Exit (Free Fly has no crash Debrief; unchecked), sudden death in the engine (rule and tests exist, a finished mission cannot fly on, so ties use the old tie-breaks). Pause Restart/Exit end pilot 1's run and land on the results screen (A = rematch, tap B = exit), not straight on the Wall.
Current menu controls supersede the historical bindings above and the original plan below: either START opens the pause menu, **Button 1** selects a pause item, and **Button 2** backs out to the flight. At the results, **Button 1** rematches on the same mission and **Button 2** exits to the title. In solo crash results Button 2 only exits, even if held.

Original status: DRAFT 2026-12-09. Supersedes the split-screen plan in ARCADE.md Task 6 (Jake agreed the change). Sibling work: gates-powerups (`Arcade/GTArcadePowerUps.h`, `GTArcadeGateSize.h`, `Greybox/GTGateRingsActor.*`), still uncommitted in the tree; this spec reads it, builds on its API, and must be re-checked once it lands.

## 1. Design
- Two pilots on a **true vertical split screen** (P1 left, P2 right, each half its own chase camera; this replaces the original one-shared-screen plan). Same mission, same clock, same aircraft (the mission's). Default camera: one **shared chase camera** on the lead aircraft, with an edge marker for the trailing one (one Cesium tile pass); confirm with R1/R2 in section 7.
- Each pilot sees the other as a **ghost** (translucent aircraft + distance chip), so there is no collision between them and nothing to sync.
- **Score** = gate points (existing `GTGates` scoring, tier-scaled) + **FIRST bonus**: whoever clears gate k first gets +`kFirstBonus` (start 100, untuned). Power-up cash adds as in 1P. Higher round score wins; tie = lower elapsed time at the last gate.
- **Best of three rounds**; round winners get a pip; first to 2 wins the match. After the match **Start = rematch** (same mission, same aircraft), idle 90 s returns to attract. Per-player difficulty (handicap) stays as ARCADE.md item 7.
- **Controls per player** (existing side fold): stick + A faster/up, B slower/down, hold C while moving to boost (LANTERN and WREN only), D view, E left, F right; ball unused in flight.
- **Sabotage power-ups** (new `EKind` values next to Boost/Double/Cash; Versus layout only): `Squeeze` (opponent's next 3 gates shrink x0.7 for 8 s), `Jam` (opponent's HUD readouts scramble 5 s; gate chevrons stay, so it stays fair), `Cloak` (hide my ghost from the opponent 6 s). Each pickup is **opponent-targeted**, picked up by me, applied to them. Boost/Double/Cash stay self-targeted.

## 2. What exists / what is missing
| Exists | Missing |
|---|---|
| `Arcade/GTArcadeModes.h`: `VersusBattle` card, `bAvailable=false`; `bVersusPreview` (`-GTArcadeVersusPreview`) opens cards -> missions -> Brief -> flight | Flip flag; card text now says "split screen" (done) |
| Snapshot: `Players[2]` (`FGTPlayerSlot`), `Session.bVersus`, `GetNumPlayers()==2`, both on mission aircraft; `DrawVersusChips` on the mission list | `GetNumPlayers()` still runs ONE aircraft in flight |
| `GTArcadeInputFold.h`: `FoldForFlight/FoldForFlow(Device, Player, ...)` with side select 0/1/-1; `SideControl(Player, Offset)`, `PlayerOfControl` | Two pawns each reading its own side; the -1 "either side" default must end at Start (the side that pressed Start owns P1 only in 1P) |
| `GTArcadeGhost.h`: show/hide hysteresis (`FGhostVisibility`), `GhostAllowed(Mode)` false for Versus; `UGTArcadeGhostSubsystem` spawns a ghost aircraft visual from a recorded run | Live ghost fed from the other pilot's pose (no recording); `GhostAllowed` stays false for the *record* ghost, add `LiveGhostAllowed` for Versus |
| `GTArcadePowerUps.h`: `Layout`, `FTracker` (pickup radius, Tick, Take*) ; `GTArcadeGateSize.h` (tiers, `PointScale`) | Per-player tracker instance, targeted effects, gate-radius override per player, FIRST bonus |
| Flight, scoring, gates in `Flight/`, `Scoring/`, `Greybox/` for one aircraft | A second `AGTGreyboxPawn` + `FGTFlightRun` per player; per-player gate state (the gate actors currently carry one "next gate" state) |

## 3. Data model (all engine-free, new `Arcade/GTArcadeVersus.h`)
```
struct FVersusPlayer { int Gates; int Points; int FirstBonuses; double LastGateT; int PowerUpsTaken; FEffects Fx; }
struct FEffects { double SqueezeLeftS; int SqueezeGates; double JamLeftS; double CloakLeftS; }
struct FVersusRound { FVersusPlayer P[2]; int Winner /* -1 none */; double ElapsedS; }
struct FVersusMatch { FVersusRound Rounds[3]; int RoundIdx; int Wins[2]; bool bOver; }
```
Pure functions: `OnGate(Round, Player, GateIdx, T)` (first-to-clear tracking `FirstBy[gate]`, bonus), `OnPowerUp(Round, Player, Kind)` (routes to opponent), `Tick(Round, Dt)` (decay effects), `RoundWinner`, `Advance(Match)`, `EffectiveGateRadius(Player, Gate, Base)`. Snapshot gets `FVersusSnapshot` (scores, pips, effects, round index) beside `Players[2]`; the HUD reads only the snapshot.

## 4. Flow states
`Mode -> Mission -> Brief -> Countdown(round r) -> Flight -> RoundEnd (3 s: winner, pips) -> next Countdown | MatchEnd -> (Start: rematch | idle 90 s: attract)`. A round ends when both finish or crash/time out; a pilot who finishes first waits (HUD "FINISHED", spectates). Crash = respawn rule of 1P (reuse), score kept. Add `ERoundPhase` to `GTFlowController.h`; the Debrief screen shows match totals. Idle/coin logic unchanged.

## 5. HUD (one screen, two readouts)
P1 amber left / P2 coral right (existing colours). Top corners: score, gate n/N, effect icons with countdown. Top centre: round pips, clock. Centre-bottom: gap chip "P2 +120 m / +0.8 s". Jam scrambles that player's own readouts only. Ghost label = "P1"/"P2" tag. Layout is per side so it holds at 16:9 and the 4:3-safe title area.

## 6. Test plan (engine-free, add `Test_ArcadeVersus.cpp`; run the whole suite, baseline 305/309)
First-bonus goes to the earlier clear, tie rule, both clear same tick; score = gates + bonus + cash; best-of-three (2-0, 2-1, tie rounds, rematch reset); sabotage routes to the opponent, never self; effect decay and `Squeeze` consumed per gate; `Cloak` hides ghost only for the opponent; `EffectiveGateRadius` respects `kMinRadiusM`; `GhostAllowed` stays false for record ghost in Versus; per-player fold: P1 stick never moves P2's aircraft, Start of either side confirms, admin chord still works (extend `Test_ArcadeInput`); mode card turns available. Then one packaged autopilot run with two scripted inputs and stills (state what was and was not run).

## 7. Risks
- **R1 frame time with two aircraft**: one camera = one Cesium tile pass; cost is a second pawn, ghost visual and gate/radar state. Measure 1 vs 2 aircraft with the CSV recipe at cabinet resolution BEFORE steps 4-5; if low, drop to the 2P quality preset.
- **R2 camera framing**: lead-chase camera loses the trailing pilot when paths diverge (canyon forks). Mitigation: edge arrow + distance chip; fallback each pilot chooses view with D (cockpit stays per-pilot only if you accept one view).
- **R3 input fold**: `-1` either-side default, `bMultirotorStickTurns` and the held replay scrub are per-mapper; two mappers must not share Scratch buffers; pressing Start on one side while the other flies must not steal focus.
- **R4 shared gate state**: gates and rings hold a single next-gate/visible state (gates-powerups is editing them now); needs per-player state or two ring sets. Do not start before that session lands.
- **R5** untuned: bonus values, sabotage durations, Squeeze x0.7 (flyable on HARD jets? check `kMinRadiusM`). Never flown; Google tiles stay picture only.

## 8. Steps (one session each)
1. **Rules core**: `GTArcadeVersus.h` + `Test_ArcadeVersus.cpp` (section 3, all pure). No engine edits.
2. **Measure**: frame time with two aircraft (stub second pawn under a flag), report numbers; decide camera (R1/R2).
3. **Two pawns + input**: spawn P2 pawn/`FGTFlightRun`, route `FoldForFlight` per side, end the -1 default at Start; extend input tests.
4. **Per-player gates and scoring**: per-player next-gate state, FIRST bonus into the run, snapshot `FVersusSnapshot`.
5. **Live ghost + camera**: opponent pose to the ghost subsystem (reuse `FGhostVisibility`), shared camera and edge markers.
6. **Round flow**: countdown, RoundEnd, best-of-three, MatchEnd, Start rematch, Debrief totals; flip `bAvailable`, reword the card.
7. **HUD**: two readouts, pips, gap chip, effect icons, Jam scramble.
8. **Sabotage power-ups**: new kinds in `GTArcadePowerUps.h` (after gates-powerups lands), targeted effects, gate-radius override, tests.
9. **Pack and verify**: packaged two-pilot autopilot run, stills, CSV frame times; tune values with Jake.

## 9. Cabinet-test round (2026-12-15)
- **Tiles in 2P:** both views stream the union of tiles, so `ApplyTileBudget` gives every visible Cesium tileset SSE x1.5 and cache x2 (max 2 GB) while Versus runs, restored after. Flags `-GTVersusNoTileBudget`, `-GTVersusTileSseScale=`, `-GTVersusTileCacheScale=`. The 5 s log prints "GTVERSUS tiles".
- **Pilot 2 engine:** same flame (HALCYON, NIGHTJAR; PETREL has none) and a second synth voice at x0.55. `-GTVersusP2Boost=<s>` fakes a P2 boost (scripted cabinet input reaches P1 only).
- **Gates per player:** each pilot has their own ring actors, visible only in their view (`OnlyOwnerSee`), so a gate P1 passed stays for P2.
- **Both aircraft visible in both views**, started side by side (spacing 4 x hull radius, 8..20 m, same heading). A tag (triangle, P1/P2, distance) fades inside 25-70 m; an edge arrow when off screen.
- **Countdown (changed 2026-12-15):** split view first. At the start of Launch the divider slides in over `WipeDur` (0.5 s, `-GTVersusWipeS=`), both halves and the opponent tags show, then the 3-2-1 runs over the split view, then GO. No single-view cinematic.
- **Minimap:** Bing basemap through `FindBasemap` + `ImageCircleUV`.
- **Race length:** `CourseGateCap` cuts the gate list so the course is about 105 s at cruise (min 6 gates); a multirotor uses its top speed. Round also ends 15 s after the first pilot finishes and at 150 s. `-GTVersusFullCourse` skips the cut.
- Not done: gate bursts/pickups for P2's rings; engine panning; the P1-passes-first case is not shown in a still.
