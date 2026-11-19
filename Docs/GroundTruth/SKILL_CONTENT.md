# Ground Truth: skill content of the Fly scene, and the valley run

Status: 2026-11-09, analysis only, by gt-skill (Opus 5.5). Nothing was re-baked, no mission, config or flight code was changed, nothing was downloaded, nothing in `Unreal/DroneProtectFOB` was edited (its racer course JSON, offline height grid and source were read only). Everything here is ILLUSTRATIVE design analysis of Cesium World Terrain rasters with generic fictional aircraft and a generic fictional radar. Place names are labels only. Wow as a backdrop is judged by a separate picture review and is NOT judged here.

New tools (all under `Unreal/GroundTruth/Tools/radar_floor/`, numpy only, tests in `tests/test_skill_metrics.py`, 12 tests; whole suite 135 tests pass):

```
python3 -B skill_metrics.py all --json out.json          # the baked missions and the old racer courses (section 2)
python3 -B skill_survey.py --out survey.json             # every held raster, all three aircraft (section 4); about 2 min
python3 -I -B water_surface_scan.py --raster <f> --level 873.5   # defect scan plus reservoir surface check (section 4.3)
```

---

## 0. One-page plan: before and after (Jake's direction: the valley run, with skill inside it)

**In plain words.** The two baked missions are calm because we chose them for the wrong thing. We measured corridor width and wall height, and those numbers pick narrow, nearly straight reaches. Then we picked the radar that was most robust, and that radar fits the straightest stretch. On top of that, the terrain-hug assist holds the height, and the lowest height is hidden all the way along. So the only thing left to do is steer a gentle line. By the numbers, Snake asks for input on 4 % of the run. The old racer courses ask for 58 to 77 %.

The fix fits inside the original valley-run concept. Pick a winding route down a scenic valley, with a radar on a ridge whose horizon forms the red ceiling. The route needs 6 to 9 bends that each need a different bank, a drop and at least one crest to clear, and 2 or 3 exposed stretches where the pilot must decide when and how low to go. Turn the assist down to a ground guard by default. Add 5 to 7 optional gates on the best line. Score the line, closeness while hidden, and time. Fly PETREL at about 28 m/s, so 1.5 km takes about 53 s.

Every top candidate below already exists in the held data. At least 13 of the held rasters carry a PETREL route of this kind, and 7 of them pass the masking pattern in section 4.1. The same Snake raster holds a 1.5 km window with 10 bends, but its best radar shows only 16 % of it, too little for the pattern. The terrain was not the limit; the selection rule was.

**Numbers: current missions against the targets (PETREL first; LANTERN in brackets).**

| Metric (section 3) | Snake now (Zion now) | Old racer, fixed wing / quad | Target | Best held candidate: Big Sur PETREL (Na Pali LANTERN) |
|---|---|---|---|---|
| Abs turn, deg per km | 47 (67) | 41 to 164 / 40 to 579 | PETREL 150 or more; LANTERN 400 or more | 343 (908) |
| Bends needing over 15 deg bank | 0 (0) | 0 to 8 / 0 to 8 | 6 or more | 9 (5) |
| Bends needing over 30 deg bank | 0 (0) | 0 to 6 / 0 | 2 to 4 (LANTERN 1 or more) | 6 at 25 m/s (0; 3 at 14 m/s) |
| S-curves (opposite bends within 4 s) | 0 (0) | 0 to 7 / 0 to 9 | 3 or more | 8 (5) |
| Flown climb plus drop | 6 m (79 m) | 40 to 533 m / 17 to 236 m | 60 m or more, with at least one crest | 80 m drop, plus a 22 m crest on an optional spur cut (107 m drop) |
| Exposed at nominal height | 25 %, one stretch (37 %, one stretch) | no radar | 20 to 35 %, 2 or 3 stretches | 24 %, 2 stretches (25 %, 3 stretches) |
| Share of the run where the line must change (turn, height or gate) | 4 % (0 %; 51 % only holding a line between close walls) | 58 to 77 % (Tiefort 32 %) | 50 % or more | 79 % (89 %) before gates |
| Decisions per 10 s | 0.4 (1.0, all wall pinches) | 1.4 to 2.1 | 1.2 or more | 1.5 (0.9) before gates; with 6 gates 2.5 (2.0) |
| Cruise and par | 25 m/s, 50 s (12 m/s, 50 s) | 32 m/s wing, 11.7 m/s quad par | PETREL 28 m/s over 1.5 km is 53 s; LANTERN 13 m/s over 0.65 km is 50 s | as target |

**Where (route sketches on held rasters, section 5; all pass the one-radar masking pattern unless noted):**
1. PETREL, Big Sur coastal canyon (36.370 N, 121.868 W to 36.366 N, 121.880 W), 1.5 km, 9 bends at 19 to 41 deg bank, 24 % exposed in 2 stretches, robust 3 of 4. Highest skill score held.
2. PETREL, Bright Angel side canyon (36.131 N, 112.096 W to 36.119 N, 112.092 W): 9 bends, 24 % exposed in 4 stretches, but the start is not hidden.
3. PETREL, Rimrock: the reservoir, then the Tieton canyon below the dam (46.658 N, 121.131 W to 46.664 N, 121.117 W): a 95 m drop into a gorge, 5 bends (3 over 30 deg), 27 % exposed in 2 stretches, robust 4 of 4, plus a 233 m spur cut over an 18 m crest. This is the only held route with a natural "drop into the gorge" moment. The valley south of the reservoir (46.613 N, 121.178 W to 121.162 W) is the higher-scoring alternative on the same raster: 9 bends, 23 % exposed.
4. PETREL, Na Pali (22.161 N, 159.617 W to 22.172 N, 159.616 W): 8 bends, 27 % exposed in 5 stretches.
5. PETREL, Yosemite (37.771 N, 119.612 W to 37.767 N, 119.601 W): 6 bends including a 106 deg turn at 45 deg bank, 24 % exposed, robust 4 of 4. This is a side drainage, not the valley floor (section 5).
- LANTERN: Na Pali, Bright Angel side canyon, Zion Narrows reach 5 m (robust 4 of 4), Waimea.
- HALCYON (only if it is kept): Havasu and Cataract, 7 to 8 km, 4 bends at 75 to 78 deg bank, 23 to 26 % exposed. Yosemite needs one bend at 82 deg against an 80 deg limit, and exposure there is only 14 %.

New terrain is **not needed** for any of these. One optional request needs Jake's approval: a 12 km Big Sur or Na Pali box for HALCYON, or a re-centred Yosemite box that holds the 8 km valley floor. **No download is proposed now.**

**What changes in code and tools, with effort in working days.** Gate 1 is Wed Nov 11; the freeze is Fri Nov 20.

| # | Change | Where | Days | When |
|---|---|---|---|---|
| 1 | Valley-run mission search: the pattern of 2 or 3 exposed stretches (not one); skill filters (bends, bank variety, crest); `skill_metrics` gates in the bake report | `design_mission.py` (new mode), `make_mission.py` | 1.0 | Nov 10 |
| 2 | Re-bake the PETREL mission on the chosen route (one command once the route is chosen); keep Snake and Zion behind the variant flag | missions JSON, Content | 0.5 | Nov 10 to 11 (for Gate 1) |
| 3 | Assist: default to a ground GUARD (acts only under the assist minimum, then hands back), with the full hug as an option; the wall bounce stays; no teleport | `GTAircraft.cpp` assist profile, `GTTerrainAssist` mode flag, tests | 0.5 to 1.0 | Nov 12 |
| 4 | PETREL cruise 25 to 28 m/s (data only; the tightest held bends then need 47 deg against the 48.7 deg limit) and speed cues (FOV, wind, wall whoosh, section 6.6) | `GTAircraft.cpp`, camera and audio owners | 0.5 plus cue work already planned | Nov 12 |
| 5 | Optional gates on the best line: mission data (s, lateral offset, height, radius), pass test (the old `SegmentPassesGate`), marker and HUD | `GTMission.h`, run core, UI | 1.5 to 2.0 | Nov 13 to 16 |
| 6 | Scoring: line (gate precision and streak), close and hidden (seconds within 1.6 s of a wall or the ceiling while hidden), time against par, exposure penalty; debrief lines | `GTScoring`, debrief UI | 1.0 to 1.5 | Nov 13 to 16 |
| 7 | OPTIONAL: ridge-peek spot on the route (a crest cut that is seen briefly; data only, scored by time) | mission data, one test | 0.5 | Nov 17 if green |
| 8 | OPTIONAL: second radar, combined floor = the lower of the two floors | `rfloor/mission.py` | 0.5 to 1.0 | cut first |
| 9 | LANTERN on its route (items 1, 2 and 5 again) | data | 1.0 | Nov 17 per plan |

Core for PETREL (items 1 to 6): about 5 to 6.5 days, which fits Nov 10 to 17 with one session. The Gate 1 greybox can fly the new route if Jake picks it on Nov 10 (item 2 is one command). Otherwise Gate 1 flies Snake, and the new route follows on Nov 12.

**What I would cut, in order:** (1) HALCYON (it needs a bigger box, and its bends sit at the bank limit); (2) the second radar; (3) the ridge-peek; (4) gate visuals beyond a simple ring (keep gates as data plus scoring); (5) LANTERN, which then falls back to PETREL only. Never cut: the winding route, the crest or drop, the assist default, the scoring line.

---

## 1. Was a pure canyon run the right translation of the north star? What our metrics missed

**No.** The north star was "the valley is the trench, the radar is the threat, dropping below the ridge to break lock is the pull-up". That is a sentence about DECISIONS: when to drop, when to climb over, how close to hug. "Trench" was the feel of walls going by, not the selection rule. We turned it into "find the most trench-shaped corridor" (width at a flight height, wall height, enclosure), and three things followed.

1. **Width and enclosure reward straightness.** A narrow, tall-walled reach is usually a straight gorge; bends widen corridors and lower the in-band share. Snake's corridor is TRUE at 225 m wide, but it turns 47 deg per km. The same raster holds a 1.5 km window with 10 bends needing over 15 deg of bank (section 4).
2. **Radar robustness rewarded the straightest reach.** Section 17.1 of `RADAR_FLOOR.md` chose a robust radar (0.625 of the moves) over a knife-edge one, and the robust one fits the straight reach. The 1250 m Snake route turns 63 deg in all; its tightest bend is 490 m, nine times PETREL's 56 m turn radius.
3. **One exposed stretch, hidden at the assist minimum.** The pattern asked for a clean line that never locks: the floor at least 26 m above the ground, with the assist minimum at 20 m. Holding 22 m therefore hides the whole run. The minimum number of height changes a pilot needs is **0** on both missions (section 2), so the radar asks for no decision at all. The terrain-hug assist then removes height control, and steering a gentle line is all that is left. Zion has the same issue: hidden at 9 m throughout, with the walls the only demand (a precision task, not a decision).

What the metrics missed: heading change per km, bends weighted by the bank they need, sequences of different banks, elevation change along the flown line, the number of height changes the radar forces, and the share of the run where the line must change. Section 3 defines them. The old racer was already strong on these (Wash Run: 8 alternating bends at 25 to 38 deg of bank in 90 s, plus 11 gates). Our missions score near zero on every one.

Hypotheses from the brief, checked against the data:
- (1) True. Snake turns 47 deg/km with tightest radius 497 m; Zion 67 deg/km at 244 m. Neither needs more than 7.3 deg of bank at cruise.
- (2) True. Hidden at the assist minimum throughout, so 0 forced height changes. Snake's flown climb plus drop is 6 m.
- (3) True. Par is 49.6 s and 50.4 s, but ground optic flow (speed over height, 25/22 = 1.1 per second) is about the racer wing's (32/24 = 1.3). Sense of speed is lost mostly to the lack of events: 0 bends, 0 gates.
- (4) True. No gates, and only one radar transition.
- (5) Both. The autopilot hides any small input, but the route itself needs stick input on only 4 % of Snake.

---

## 2. Current missions against the old racer courses

Racer data: `Unreal/DroneProtectFOB/Content/FOBData/racer_courses.json` (read only). Each course is the gate polyline from the start through every gate, as a Catmull-Rom spline. Ground comes from the old offline grid `Content/FOBData/tiles/offline_fob/heights.bin` (read only), at the racer airframes' own speeds: fixed-wing racer PETREL 32 m/s with an 18 m gate radius; multirotor version at the LANTERN racer par of 11.7 m/s with a 9 m gate radius (`FOBApp_DroneFlightModel.cpp`, `RacerAirframe`; `ParSpeedMps`). Missions: route profile and corridor files at PETREL 25 m/s and LANTERN 12 m/s, from `GTAircraft.cpp`. Smoothing sigma: 20 m for the wing, 8 m for the multirotor.

| | Snake (PETREL) | Zion (LANTERN) | FOB Circuit wing / quad | Wash Run wing / quad | Tiefort Descent wing / quad |
|---|---|---|---|---|---|
| Length, par at speed | 1240 m, 50 s | 605 m, 50 s | 2860 m, 89 s / 1180 m, 101 s | 2880 m, 90 s / 1170 m, 100 s | 2860 m, 89 s / 1155 m, 99 s |
| Abs turn, deg/km (net turn) | **47** (13) | **67** (3) | 164 (455) / 398 (454) | 144 (33) / 579 (27) | 41 (82) / 40 (20) |
| Tightest radius, bank needed | 497 m, 7 deg | 244 m, 3 deg | 85 m, 51 deg / 31 m, 24 deg | 132 m, 38 deg / 36 m, 21 deg | 440 m, 13 deg / 144 m, 6 deg |
| Bends; over 15 deg; over 30 deg | **0; 0; 0** | **0; 0; 0** | 2; 2; 2 / 2; 1; 0 | 8; 8; 6 / 10; 8; 0 | 2; 0; 0 / 1; 0; 0 |
| S-curves | 0 | 0 | 0 / 0 | 7 / 9 | 0 / 0 |
| Ground climb / drop | 4 / 1 m | 0 / 76 m | 38 / 39 m | 45 / 0 m | 39 / **456** m (quad 232) |
| Flown climb / drop | 4 / 2 m | 1 / 78 m | 38 / 40 m | 46 / 1 m | 53 / 480 m |
| Height changes forced by the radar (minimum; from the assist default) | **0; 1** | **0; 0** | no radar | no radar | no radar |
| Narrowest hidden window | 4.0 m | 6.1 m | | | |
| Gates, bonus rings | none | none | 12, 11 / 14, 13 | 11, 10 / 12, 11 | 13, 12 / 14, 13 |
| Constrictions (half width under 0.6 x median) | 2 | 3 | | | |
| Line must change (turn over 3 deg/s, height change, gate within 1 s) | **4 %** | **0 %** (51 % holding a line between walls) | 77 / 73 % | 58 / 68 % | 32 / 32 % |
| Decisions per 10 s | 0.4 | 1.0 | 1.6 / 1.5 | 2.1 / 2.0 | 1.5 / 1.4 |

Wash Run's fixed-wing bank sequence is 25, 34, 33, 34, 37, 26, 38 and 33 deg, alternating right and left: a slalom. Tiefort Descent is straight but drops 456 m and carries 13 gates. Its skill came from the gates and the dive, not the turns. Both kinds of content fit the valley run.

---

## 3. Metric definitions (`skill_metrics.py`)

Stations every 10 m (PETREL) or 5 m (LANTERN). Headings come from the route smoothed with a Gaussian (sigma 20 m for PETREL and 8 m for LANTERN on missions; 40 and 20 m on survey flow lines, so a D8 staircase is not a turn). Bank is `atan(V^2 kappa / g)` at the stated speed: the bank for a fixed wing, the tilt for a multirotor.

- **Abs turn:** sum of |heading change|, also per km. **Net turn:** |final heading minus initial heading|.
- **Bend:** a run of one curvature sign at a radius under 800 m, turning at least 15 deg. Its bank is taken at the tightest point. **Bank bins:** 0 to 15, 15 to 30, 30 to 45, over 45 deg.
- **S-curve:** consecutive opposite bends with at most 4 s of straight between them.
- **Climb and drop:** sums of rises and falls of the smoothed ground (sigma 30 m) and of the flown line (ground plus the clean-line height).
- **Height changes forced by the radar:** greedy interval stabbing on the hidden window [assist minimum + 2 m, floor - 2 m] per station. This is the minimum number of times a pilot holding a constant height above ground must change it to stay hidden. Stations where the window is empty are forced exposure. A second figure starts from the assist's default height.
- **Line must change:** stations with a turn above 3 deg/s at speed, the 3 s run-in to a forced height change, a hidden window under 6 m, or a gate within 1 s. **Precision** is reported apart: a wall inside the 1.2 s alert distance of the centreline.
- **Decisions:** bends over 15 deg of bank, forced height changes, constrictions and gates; also given per 10 s of par.
- **Valley depth** (survey): median over stations of the lower of the two side rises within the side reach (LANTERN 300 m, PETREL 900 m, HALCYON 4 km). It tests that the route is in a valley with masking terrain; it is not a width test.
- **Masking pattern** (survey): a radar on a ridge or bench at least 30, 60 or 200 m above the route, within the stand-off ring. Wanted: 20 to 35 % exposed at the nominal height (20, 40 or 120 m), hidden start and finish, at least one exposed stretch, forced exposure (floor under the assist minimum) at most 5 %. Robustness: the pattern holds (12 to 45 % exposed) when the radar moves half a grid step in four directions.
- **Crests to clear:** a spur cut is a chord across the inside of a bend, at least 120 m, saving at least 25 % of the along-route distance, over a crest at least 10 m (LANTERN 8 m) above the flight line and climbable at the aircraft's grade (PETREL 0.2; a 3 s run-in is allowed). A saddle hop is a climbable crossing to another valley line.

---

## 4. Re-ranked held terrain for the valley run (not by width)

Method (`skill_survey.py`, deterministic): valley-floor flow lines on each raster, every mission-length window the aircraft can fly (tightest radius at least 64 m for PETREL, 15 m for LANTERN and 470 m for HALCYON) and that lies in a valley. Windows are scored by winding: abs turn / 90 deg + bends over 15 deg + S-curves + relief, capped. The best 3 windows per raster get the radar search (up to 500 ridge or bench sites, 2 antenna heights), spur cuts and saddle hops. The valley score adds the masking fit, crest options and valley depth to the winding score. Mission lengths: LANTERN 650 m at 12 m/s, PETREL 1500 m at 25 m/s, HALCYON 8 km at 160 m/s (and a 7 km relaxed run, section 4.2).

### 4.1 PETREL (1.5 km), best window per raster

| # | Raster | Valley score | Abs turn deg/km | Bends over 15 / over 30 deg | S | Drop m | Valley depth m | Exposed at 40 m, stretches | Pattern fit, robust of 4 | Crest options |
|---|---|---|---|---|---|---|---|---|---|---|
| 1 | Big Sur | 32.6 | 343 | 9 / 6 | 8 | 80 | 253 | 24 %, 2 | yes, 3 | spur cut 101 m saving, 22 m crest; 3 saddle hops |
| 2 | Bright Angel | 27.9 | 273 | 8 / 4 | 8 | 186 | 100 | 24 %, 4 | yes, 3 (start not hidden) | none |
| 3 | Na Pali | 26.4 | 285 | 7 / 5 | 6 | 167 | 98 | 27 %, 5 | yes, 2 (start not hidden) | 4 saddle hops (38 m crest) |
| 4 | Waimea | 25.1 | 275 | 8 / 3 | 8 | 511 | 284 | 15 %, 2 | no (too little exposure) | none |
| 5 | Snake (5 m) | 24.7 | 247 | 10 / 3 | 8 | 3 | 523 | 16 %, 1 | no (too little exposure) | 1 hop |
| 6 | Rimrock (new) | 24.0 | 247 | 8 / 4 | 6 | 20 | 200 | 23 %, 2 | yes, 2 (end not hidden) | 1 hop (80 m crest) |
| 7 | Havasu | 23.0 | 184 | 6 / 0 | 6 | 136 | 152 | 29 %, 3 | yes, 1 | 2 hops |
| 8 | Horseshoe | 22.6 | 340 | 7 / 5 | 5 | 51 | 339 | 15 %, 1 | no | spur cuts |
| 9 | Yosemite | 22.4 | 280 | 6 / 2 | 5 | 35 | 96 | 24 %, 2 | yes, 4 | 4 hops (39 m crest) |
| 10 | Zion main | 22.2 | 311 | 6 / 3 | 4 | 40 | 307 | 20 %, 3 | no (7 % forced) | spur cuts |
| 11 | Hells Canyon 12 km | 22.1 | 184 | 6 / 0 | 7 | 6 | 455 | 25 %, 2 | yes, 1 (start not hidden) | none |
| 12 | Bright Angel gorge | 21.9 | 308 | 7 / 5 | 4 | 289 | 175 | 23 %, 3 | no (8 % forced) | 3 hops |
| 13 | Kachess (new) | 21.4 | 207 | 6 / 2 | 4 | 214 | 120 | 24 %, 2 | yes, 3 (start not hidden) | 3 hops |
| 14 | Verdon | 21.2 | 224 | 5 / 2 | 4 | 316 | 107 | 20 %, 1 | yes, 2 | many spur cuts |
| | Milford, Zion Narrows 5 m, Marble, Black Canyon, hells2 | 15 to 21 | 154 to 221 | 3 to 6 / 1 to 2 | | | | 12 to 29 % | mixed | |
| | Corinth, Petra, Zion Narrows 2.5 m | no flyable valley window | | | | | | | | |

Rimrock, Tieton canyon below the dam (a targeted run of the same tools on lines east of 121.13 W below the dam level, 873.5 m):

| Window | Abs turn | Bends over 15 / over 30 | Drop | Exposed, stretches | Fit, robust | Radar | Crest |
|---|---|---|---|---|---|---|---|
| 46.6578 N 121.1311 W to 46.6636 N 121.1174 W | 191 deg/km | 5 / 3 (tightest 65 m) | 95 m | 27 %, 2 | yes, 4 of 4 (start not hidden) | 46.6506 N 121.1326 W, 61 m above route, antenna 25 m | spur cut s 410 to 1310 m: chord 667 m, saves 233 m (9 s), crest 18 m |

Plain reading. Almost every held raster carries a PETREL valley window with 6 to 10 bends and 2 to 6 bends over 30 deg of bank. Winding is not scarce. Two things separate the candidates:
- **Masking fit:** 7 of the 14 ranked rows pass, with the PETREL masking table above as the check.
- **Crest options:** a crest or drop on or next to the route.

Big Sur, Rimrock (both reaches), Yosemite, Kachess and Havasu fit with hidden ends or nearly so. Waimea and Snake are winding enough, but the best ridge radar sees only 15 to 16 % there.

### 4.2 LANTERN (650 m) and HALCYON (8 km; 7 km relaxed)

LANTERN, best window: Na Pali 26.1 (908 deg/km, 5 bends, 25 % exposed in 3 stretches, fit; spur cut saving 154 m, see 6.4); Bright Angel 24.3 (772, 5 bends, 26 %, fit); Zion Narrows 2.5 m 24.3 (fit, robust 0); Zion Narrows 5 m 23.8 (579, 4 bends, 31 %, fit, robust 4 of 4); Big Sur 23.3; Waimea 23.3 (fit, robust 4 of 4, spur cut); then Bright Angel gorge, Hells, Zion main, Horseshoe, Snake, Havasu, Black Canyon, Milford, Rimrock (15.8), Kachess (20.1), Marble, Yosemite, Verdon, hells2, Corinth and Petra (3.8). At 12 m/s, LANTERN bends need 5 to 31 deg of tilt (the 0.7 g cap is 35 deg). Even the twistiest slot rarely needs more than 30 deg. LANTERN's skill comes from rhythm, height and crests, not hard banking. A 14 m/s cruise lifts the top bends to 30 to 35 deg.

HALCYON at 8 km needs a 12 km box. Results:
- Havasu: 19.2; 4 bends at 75 to 78 deg bank; 26 % exposed in 3 stretches; fit; 647 m drop.
- Black Canyon: 13.9; 14 % exposed; no fit.
- Waimea, Hells: 9.2 and 8.4.
- Relaxed run (7 km, valley rise 150 m, radius at least 370 m): Havasu 18.9 (fit), Yosemite 18.5 (tightest 379 m needs 82 deg against the 80 deg limit; 14 % exposed; no fit), Rimrock 12.5 (2 bends, 24 % exposed, fit), Waimea 12.3 (no bends), Hells 11.7, Kachess 7.4.

At 160 m/s every valley bend sits at 74 to 82 deg of bank: the jet's line is at its envelope everywhere. That is skill, but it is the hardest mission to tune; section 0 cuts it first.

### 4.3 Data cleanliness (report only)

Held rasters: as `RADAR_FLOOR.md` 15.3b (Big Sur, Na Pali, Havasu, Yosemite, Black Canyon, Hells clean; Bright Angel 362 constant runs on benches; Horseshoe 31 % planar; Milford has a lid; Petra coarse). The two new 12 km rasters (`water_surface_scan.py`; CWT level 14, 10 m):

| | Rimrock (46.65 N, 121.15 W) | Kachess (47.29 N, 121.20 W) |
|---|---|---|
| One-cell drops (60 m or 100 m per 10 m) | 0 / 0 | 0 / 0 |
| Spikes or pits over 40 m | 0 / 0 | 0 / 0 |
| Constant-height runs of 4 or more cells | 3 | 47 |
| Planar share; steep over 45 deg | 10.8 %; 1.0 % | 20.7 %; 1.3 % |
| Cliff-bounded flat plateau (lid) | none | none |
| Reservoir surface at the given level (+-0.6 m) | 873.5 m: 8.31 km2 in one patch, flat to 1.2 m (the tolerance) | 669.8 m: 13.79 km2 in one patch, flat to 1.2 m |
| Shoreline | slope median 7.3 deg, p90 12.7 deg; no step over 30 m; 0.3 % of shore cells below the water | median 5.2 deg, p90 10.4 deg; no step; 0.04 % below |
| Flat patches above the water touching the shore (lid signal) | none | none |

Both are clean; shorelines are gentle slopes with no lid or cut. Kachess has a higher planar share (bigger mesh triangles), so expect softer detail. The other few hundred tiny "water" patches at each level are contour slices of slopes, not water. None of the survey's routes runs over the water: the Rimrock routes run 9 to 58 m above the reservoir level, south of it and in the Tieton canyon east of it.

---

## 5. Route sketches for the top candidates (lon, lat; full polylines are reproducible with `skill_survey.py`)

Every bend is listed as (direction, turn, tightest radius, start along the route), with the bank needed at cruise (and at 28 m/s for PETREL). Floor heights above ground are every 10 % of the route at the found radar. All of these sketches follow flow lines. A mission would smooth the line, add the crest option and pick the gates (section 6).

**P1. Big Sur coastal canyon, PETREL, 1490 m (par 60 s at 25 m/s, 53 s at 28)**
- Sketch: (-121.86756, 36.36989) (-121.86995, 36.36938) (-121.87212, 36.36833) (-121.87366, 36.36680) (-121.87598, 36.36698) (-121.87817, 36.36611) (-121.88030, 36.36601).
- Bends: L50 r87 at 130 m; R32 r121 at 260; L50 r117 at 380; R100 r94 at 570; L56 r90 at 810; R20 r186 at 960; L47 r101 at 1060; R82 r74 at 1200; L58 r80 at 1380.
- Bank at 25 m/s: 36, 28, 29, 34, 35, 19, 32, 41, 39 deg. At 28 m/s: 42, 33, 35, 40, 41, 23, 38, 47, 45 deg.
- Radar: (-121.87938, 36.37261), 251 m above the route, antenna 10 m. Floor: 103, 116, 117, 112, 85, 36, 40, 29, 62, 84, 131 m. Hidden start, exposed in the middle third, hidden finish.
- Spur cut: from (-121.87203, 36.36838) to (-121.87511, 36.36735), saves 101 m (4 s) over a 22.5 m crest. Not seen by this radar, so it is a free "crest to clear" (flow).
- Saddle hop at 1150 m: chord 567 m over a 67 m crest. Exposure there not evaluated.

**P2. Bright Angel side canyon, PETREL, 1490 m**
- Sketch: (-112.09557, 36.13116) (-112.09591, 36.12906) (-112.09421, 36.12752) (-112.09308, 36.12562) (-112.09303, 36.12366) (-112.09204, 36.12205) (-112.09217, 36.11998) (-112.09194, 36.11947).
- 9 bends: 28, 23, 15, 34, 30, 22, 42, 42, 16 deg at 25 m/s. Drop 186 m.
- Radar: (-112.09877, 36.11496), 138 m above, antenna 25 m. Floor: 34, 55, 60, 39, 44, 39, 46, 66, 76, 75, 62 m. Four short exposures, so a pilot at 40 m weaves in and out. Start not hidden: begin 100 m earlier or lower.

**P3. Rimrock: reservoir and Tieton canyon, PETREL, about 1.5 km**
- Below the dam: (-121.13105, 46.65776) to (-121.11736, 46.66357). 5 bends, 3 over 30 deg (tightest 65 m), 95 m drop, 27 % exposed in 2 stretches, robust 4 of 4.
- Radar on a low spur by the dam: (-121.13263, 46.65063), 61 m above the route, antenna 25 m.
- Spur cut over an 18 m crest saves 233 m.
- A route that starts over the reservoir and drops past the dam into this canyon makes the "drop into the gorge". Whether a dam structure exists in the terrain mesh is NOT checked; the CWT surface may show it as a ramp.
- Alternative on the same raster, south of the reservoir: (-121.17840, 46.61264) to (-121.16240, 46.61426). 9 bends at 16, 17, 16, 42, 19, 36, 31, 33, 12 deg; 23 % exposed in 2 stretches; radar (-121.14439, 46.62203), 153 m above.

**P4. Na Pali, PETREL, 1490 m**
- Sketch: (-159.61658, 22.16089) (-159.61527, 22.16257) (-159.61539, 22.16428) (-159.61500, 22.16639) (-159.61469, 22.16837) (-159.61430, 22.17027) (-159.61593, 22.17225).
- 8 bends at 20, 40, 34, 13, 27, 37, 36, 31 deg. Drop 167 m.
- Radar: (-159.61403, 22.15681), 190 m above. 27 % exposed in 5 short stretches.
- Saddle hop at 150 m: 493 m over a 38 m crest.

**P5. Yosemite side drainage, PETREL, 1490 m**
- Sketch: (-119.61170, 37.77080) (-119.61018, 37.77258) (-119.60755, 37.77253) (-119.60561, 37.77208) (-119.60509, 37.77007) (-119.60256, 37.76978) (-119.60100, 37.76748).
- Bends: R65 r116, L25 r187, **R106 r64** (45 deg at 25 m/s: the hardest held bend), L97 r83, R84 r124, L27 r194. A real sequence of different banks.
- Radar: (-119.61802, 37.75765), 177 m above. 24 % exposed in 2 stretches, robust 4 of 4.
- This is NOT the Yosemite Valley floor. The valley floor line is straighter and scored lower. As a backdrop, the floor is the wow; a broad-valley route there would be authored (section 6.1).

**L1. Na Pali, LANTERN, 645 m:** (-159.66780, 22.15238) to (-159.67220, 22.15211). 6 bends at 13 to 26 deg tilt, 5 S-curves, 25 % exposed in 3 stretches, radar 153 m above at (-159.66192, 22.15090). Two spur cuts, in section 6.4.

**L2. Zion Narrows reach, 5 m raster, LANTERN, 645 m:** (-112.95736, 37.28876) to (-112.95160, 37.28658). 8 bends, 7 S-curves, 31 % exposed in 3 stretches, robust 4 of 4, radar 132 m above at (-112.96308, 37.28856), antenna 8 m. This reach lies downstream of the narrow Narrows (section 17.3 of `RADAR_FLOOR.md`), where the canyon is wide enough for a height-dependent floor.

**H1. Havasu and Cataract, HALCYON, 7.95 km (50 s at 160 m/s):** (-112.66667, 36.22411) (-112.68447, 36.21497) (-112.69334, 36.22980) (-112.69694, 36.23964) (-112.69924, 36.25591) (-112.70657, 36.26066). 4 bends at 75 to 78 deg bank; 26 % exposed in 3 stretches; radar (-112.68364, 36.26775), 339 m above, antenna 40 m; 647 m drop. On an 8 km box (edge effects not checked).

---

## 6. How a broad scenic valley still carries skill, with numbers

### 6.1 Route: author the line, do not trace the river

A broad valley's river is gentle; the skill comes from where the line goes inside the valley. Seen from the radar on one rim, the far wall's spurs and side bays are the masking terrain. The line then alternates:
- tucks behind spurs (hidden);
- crossings of open reaches (exposed);
- a cut over a low spur (a crest to clear);
- a run into a side bay and out again (a bend pair).

In the data, almost every held raster's valley windows carry 6 to 10 bends of 70 to 250 m radius (section 4.1). The targets in section 0 are met by picking those windows, or by authoring the line through spurs with `design_mission.py`'s window search plus the new skill filter (item 1). Bank sequence target: no two consecutive bends in the same 15 deg bin more than twice, at least one bend over 35 deg, and at least one long sweeper under 20 deg as a breather. Big Sur P1 at 28 m/s runs 42, 33, 35, 40, 41, 23, 38, 47 and 45 deg.

### 6.2 Elevation: a drop, a crest, a pull-up

At least 60 m of flown climb plus drop:
- **The drop:** Rimrock's dam drop (95 m), Bright Angel 186 m, Na Pali 167 m, Big Sur 80 m. A drop of 60 m at PETREL's 6 m/s descent limit takes 10 s.
- **One crest:** a spur cut of 18 to 30 m. At 28 m/s and the 6 m/s climb limit, a 25 m crest needs a 4 s pull-up starting about 110 m before the crest.
- **The pull-up at the end:** the relay site on a bench 30 to 60 m above the valley floor, so the run ends with a climb. Pick the site in `make_mission.py` by relief and height above the route.

With the assist as a ground guard, each of these is a pilot input, not an autopilot move.

### 6.3 Gates (optional, on the best line)

- 5 to 7 gates per PETREL run (one per 7 to 9 s), placed on the inside line of the 3 or 4 hardest bends, on the spur-cut crest and at the exit of each exposed stretch, at the height that is hidden there (floor minus 5 m).
- Radius: PETREL 18 m (as the old racer; 0.65 s of travel at 28 m/s); LANTERN 9 m. Bullseye within 25 % of the radius, as the old `FScoreKeeper`.
- Missing a gate never ends the run; it only costs points.
- Effect: decisions per 10 s rise from 1.5 to about 2.5 on P1 at 25 m/s (2.8 at 28 m/s), and the line-must-change share by about 10 points.

### 6.4 Ridge-peek risk and reward (optional layer; fits the data on LANTERN routes)

Exposure on each spur cut at its found radar: flight from one end to the other over the crest at half the assist minimum, compared against the floor along the chord. Roughly estimated (section 8).

| Route | Cut | Saving | Seen on the cut | Reading |
|---|---|---|---|---|
| Na Pali LANTERN | (-159.66902, 22.15213) to (-159.67128, 22.15177), crest 8 m | 154 m, 12.8 s | about 5.2 s | over a 4 s lock: a real gamble (lock decay 0.5 per s) |
| Waimea LANTERN | (-159.60257, 22.09094) to (-159.60383, 22.09199), crest 9 m | 66 m, 5.5 s | about 3.6 s | just under the lock: the best risk and reward found |
| Big Sur LANTERN | (-121.86539, 36.36954) to (-121.86739, 36.36992), crest 11 m | 66 m, 5.5 s | about 6.9 s | too costly; keep as a trap |
| Big Sur PETREL | (-121.87203, 36.36838) to (-121.87511, 36.36735), crest 22 m | 101 m, 4.0 s | 0 s | no risk: a flow crest only |
| Rimrock Tieton PETREL | s 410 to 1310 m, crest 18 m | 233 m, 9 s | not evaluated | candidate |

For PETREL routes, the cuts found are hidden from their radar, so they are flow features, not peeks. A peek for PETREL needs the radar placed to see the crest (a second radar, 6.5) or a re-search with that goal.

### 6.5 Second radar (optional)

The combined floor is the lower of the two floors at each node: the aircraft is hidden only below both. It needs one generator change; the runtime stays one floor raster. Its value: the safe side changes along the route (hug the left wall, then the right), which turns bends into height-and-side decisions. Not evaluated on routes; cut first if time is short.

### 6.6 Assist and speed

**Assist.** Default to a GROUND GUARD: it acts only when the aircraft would pass under the assist minimum (PETREL 20 m, LANTERN 3 m) within the look-ahead, then hands back. The climb stick then controls height directly, within the airframe's climb limit. The full hug stays as an option for staff or a first-timer setting. The wall bounce stays (restitution 0.3, 15 % speed loss, no teleport). Both are fixed-wing safe: no hover, no instant yaw, no climb beyond 6 m/s.

**Speed.** The old racer wing cruised 32 m/s. Ground optic flow on Snake is already 1.1 per second, about the same as the racer's 1.3. Felt speed comes from events (bends at 15 to 25 deg/s of turn rate, walls sweeping by, gates every 7 s) and from cues (`RADAR_FLOOR.md` 15.4). PETREL at 28 m/s gives 53 s for 1.5 km and keeps the tightest held bends inside the bank limit (47 deg against 48.7). At 30 m/s the 74 and 80 m bends need 49 to 51 deg, so the pilot must slow for them: a fair skill, but then pick routes with bends of 90 m or more. LANTERN at 13 m/s gives 50 s for 650 m.

### 6.7 Scoring (inside the existing `GTScoring` draft)

Five terms, in this order on the debrief:
1. **Completion:** as now.
2. **Clean:** never locked.
3. **Line:** gate passes at 1000 each, precision up to 500 for a bullseye, and a streak multiplier up to 5 that any exposure second resets.
4. **Close and hidden:** 200 points a second while within 1.6 s of travel of a wall or within 10 m under the ceiling and hidden, times the streak.
5. **Time against par:** as now, 5000 at par, doubling at 0.7 x par.

Exposure stays a penalty of 1000 per second. Ranking stays per aircraft: completed first, then score.

---

## 7. Appendix: options A, B and C (short)

- **A, flow and speed (Jake's chosen direction):** a winding valley route (P1, P3 or P5), a drop and a crest, assist as a ground guard, 6 gates, PETREL at 28 m/s, scoring on line, closeness and time. About 5 to 6.5 days.
- **B, stealth puzzle:** the same route, plus a second radar and ridge-peek spots (Waimea or Na Pali LANTERN), no gates; scoring on exposure seconds saved and time. About 4 to 5 days. Not the main loop by Jake's direction.
- **C, both:** A, plus one ridge-peek spot and an optional second radar on the hero route. About 6.5 to 8 days: tight before Nov 17.

---

## 8. Not verified

- **Nothing was flown.** No headless or editor run of any candidate; "line must change" and "decisions" are terrain-and-geometry estimates, not flown inputs. The flow-line windows are D8 valley floors smoothed with sigma 20 to 250 m. A real mission line would be smoothed and authored, so its bend count can differ by a few.
- **Radar searches are coarse:** a 25 m (LANTERN), 60 m (PETREL) or 250 m (HALCYON) site grid, two antennas, at most 500 sites per window. Robustness is 4 moves of half a step. The exposure fractions are at one nominal height; the ridge-peek exposure on cuts is a straight ramp over the crest, a rough estimate.
- **Spur-cut counts** are all qualifying pairs, many overlapping. **Saddle hops** count distinct lines reachable; for HALCYON, with a 3 km reach, that number is not meaningful.
- **Not checked:** which features the routes follow (names and whether they are side canyons or main valleys come from coordinates only); whether the Rimrock dam exists in the CWT mesh; imagery and wow (another review).
- **Not done:** the racer comparison takes the old courses at their own speeds and gate splines, not as flown by a pilot. The old racer's `heights.bin` is USGS 3DEP, not CWT; its 4 m std difference from CWT does not matter at this scale.
- **Assumed:** HALCYON's 160 m/s cruise and 80 deg bank limit are the retuned values in `GTAircraft.cpp`, not playtested. LANTERN's 12 m/s cruise is the mission's assumption.
- **No new terrain was downloaded;** the Rimrock and Kachess rasters were provided by the coordinator.
