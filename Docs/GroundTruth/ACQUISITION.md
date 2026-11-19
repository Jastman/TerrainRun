# Ground Truth: TARGET ACQUISITION SEQUENCE (in-flight climax at the relay)

Status: DESIGN PLAN, 2026-11-09 (orchestrator, from Jake's request relayed by the review session). Nothing is built. The visible name is TARGET ACQUISITION SEQUENCE. No film or game name appears in any visitor-visible string, label, file name or sound. The outside design reference Jake pasted is treated as ideas, not requirements.

## Jake's requirements (must hold)

1. At the relay the player is asked to enter a UNIQUE 4-input combination, shown on screen, with keyboard glyphs or controller glyphs depending on the last-used device.
2. Only a correct 4-in-sequence entry gives FULL MISSION SUCCESS; anything else is a partial (relay reached, data not acquired) with a visibly lower result.
3. It counts toward the score.
4. It is the climax of the flight, not a separate menu.

## Decisions I make (change any on Jake's word)

| Question | Decision | Why |
|---|---|---|
| Sequence | RANDOM EACH RUN (Jake's decision, chosen over a fixed sequence per mission): each run draws a fresh sequence from a seed as 4 DISTINCT inputs from a pool of 8 (A, B, X, Y, LB, RB, LT, RT; 1,680 ordered sequences, no input repeated so it stays unambiguous), never the same as the previous run's; the abstract sequence maps to keyboard keys or pad buttons for the glyphs, so one run reads correctly on either device; the sequence and seed are recorded in the track and the flow snapshot (ghost replay, Debrief, Recap and tests reproduce it exactly); a mission keeps a mode flag (`random` default; `fixed` with an explicit sequence stays possible for tests and any later per-mission choice) | fairness and no memorising; reproducible via the seed |
| Inputs | pool of 8; controller: face buttons A, B, X, Y, shoulder buttons LB, RB and triggers LT, RT (edge-detected: press above 0.6, release below 0.3); the sticks NEVER (the stick-as-Enter bug); keyboard: eight keys that are not flight keys, default `I J K L U O N M` (same order) (data table; never W, S, A, D, Q, E, arrows used in flight, Space, Shift, Esc, Enter) | the aircraft is on rails during the sequence, so both hands are free; keys are data, so Jake can change them |
| Strictness | a wrong press breaks the sequence at once (glitch, partial result); no retry | high stakes is the point; the window is generous instead |
| Window | REAL time: 4 inputs in about 6 s real time (data: `window_s`, per-input timeout `0.0` means none); UI and audio timers ignore time dilation, so slow motion can never extend it | fairness, and the booth queue length |
| Whole sequence shown | the full sequence is shown large and clear BEFORE the live prompt for about 1.5 s (was 1.0 s: nobody can learn it from the queue any more), then the live prompt; glyphs and per-input progress pips stay big | readable at 3 m |
| Radar lock timer | PAUSES for the sequence (the drone is on rails; the sequence is not a second stealth test) | fairness; the margin and seen time still record |
| Aircraft | PETREL remains a fixed wing: the "fly-by" is a smooth rail along the mission's route extension past the relay at 0.9 to 1.0x cruise; NO hover, no stall; "afterburner" is NOT used: the payoff speed-up is a "sprint boost" within the aircraft envelope (no instant climb) | hard flight constraints |
| Time dilation | 0.4x slow motion on entering the target radius, camera pulls in tighter; real time for the window; at the end time snaps back | Jake's pasted idea, he likes it |
| Truthfulness | data tags show only values we really have (lat/long, terrain elevation, height above ground, mission data, tileset names); no invented statuses such as "VERIFIED" unless a check really passed; ILLUSTRATIVE label stays | capability honesty rule |
| Where it fits the flow | relay reached, then the Acquisition Sequence IN FLIGHT, then the payoff, then Debrief; the existing Scan scene (8 s) BECOMES the payoff (scan wave, tags, finish) instead of a separate scene; the Debrief shows the outcome | keeps total time near today's |
| Scoring (all in data, like the other knobs) | relay reached alone is a PARTIAL: relay award 6,000 (was 10,000); a correct sequence adds the ACQUISITION BONUS 4,000 plus a timing bonus of up to 250 per input pressed within 1.2 s of its prompt; S and A grades REQUIRE a full success; a wrong or missing input scores partial points (progress x 250 per correct input) | total of a perfect run stays comparable (10,000 + 1,000), thresholds retuned in data |
| Wording | success: "TARGET DATA ACQUIRED"; partial: "RELAY REACHED, DATA NOT ACQUIRED"; the same wording in the Debrief, Recap, capability log and follow-up (only what happened) | truthfulness |
| Spectators | the spectator draw is the "ACQUIRING TARGET DATA" call-out, the rings and the rising tension (the sequence can no longer be learned by watching) | booth |

## What the player sees and does (v2 target)

1. Final approach (existing): the aircraft reaches the target radius (a sphere around the relay, data radius about 150 m).
2. ENTER: time slows to 0.4x, the camera pulls tight, the aircraft goes onto a smooth rail (a spline past the relay, bank limited); "ACQUIRING TARGET DATA" appears; four holographic rings hang in 3D between the drone and the target, each with the glyph of the required input; the whole sequence is shown, then the first ring pulses.
3. Each correct press: ring contracts into a laser link to the target, a pitch-stepped ping, progress pip fills; the next ring pulses.
4. SUCCESS: time snaps back, a scan wave sweeps the real terrain (a grid or tech-mesh material tracing the contours), data tags pop beside features, a sprint boost to the finish; score award; Debrief says TARGET DATA ACQUIRED.
5. FAILURE (wrong press or timeout): glitch effect, time snaps back, "DATA NOT CAPTURED", no scan wave, lower score; Debrief says RELAY REACHED, DATA NOT ACQUIRED.
6. The lock timer is paused throughout; the track recorder keeps recording; the ghost replays it.

## Architecture (plain C++ first, deterministic, testable)

- `Flow/GTAcquisition.h`: pure state machine `FGTAcquisition` with states Idle, Armed (target radius entered), Showing (sequence preview), Entering(i), Success, Failed(reason: wrong input, timeout), Done. Inputs are abstract `EGTAcqInput {A,B,X,Y}`, mapped from the device-specific raw inputs by the input layer (gt-input's scheme); the clock is REAL time passed in by the caller (never game time); config from data (`acquisition` block in the mission JSON and a defaults block: sequence per device kind, `window_s`, `show_s`, `radius_m`, `time_dilation`, scoring weights).
- Only on-screen-prompted inputs count: the machine ignores everything except the four mapped inputs; sticks and triggers are never mapped.
- Sequence generation (`GTAcquisitionSequence`, pure C++): `Draw(seed, previous) -> [4 distinct of 0..7]` using a small deterministic generator (a counter-based hash, not the engine's global random), skipping an immediate repeat of `previous` (re-draw from the seed stream); the real game derives the seed from time and entropy; tests use fixed seeds. The abstract sequence is device-independent; the input layer maps abstract 0..7 to the keyboard keys or the pad buttons and triggers for the glyphs, preserving order.
- Mission data: `acquisition: {mode: "random"|"fixed", sequence: [0..3 x4] (only for fixed), radius_m, rail_extension_m, ...}`; default `random`.
- Track and snapshot: the sequence, the seed, the mode and the device kind are recorded in the track (a new optional field, version 2 stays compatible) and carried in the flow snapshot, so the ghost replay, Debrief, Recap and tests reproduce the run exactly.
- Flow: the director adds a step between Fly and Scan: `Acquire`; the Scan scene is reworked into the payoff (v2); the flow snapshot carries the acquisition state for UI, audio and recap.
- Time dilation: `UGameplayStatics::SetGlobalTimeDilation` plus custom-time-dilation for the UI and audio; all UI/audio timers use real time (a test with a simulated dilation proves the window does not stretch).
- Rail: a spline built at run time from the route end and the corridor/terrain (above ground by the guard minimum), smooth and bank-limited; v1 uses the last route segment extended straight with the guard on.
- Scoring: `GTScoring` gains `AcquisitionPoints`, rank rule updated (full success required for S and A), track version stays compatible (a new optional field).
- UI: prompts and rings use the existing glyph system (`GTUI` glyph atlas for keyboard and pad; last-used device from the input layer).
- Audio hooks: `OnAcquisitionStateChanged`, `OnAcquisitionInput(index, correct)`; sounds: `acquire_start`, `acquire_input_ok` (pitch steps across the four), `acquire_fail` (glitch), `acquire_success`, `scan_wave`, `data_tag_pop` (generated by the review session with ElevenLabs; wired by the sound agent); music: a climax change on entry (the HIGH take or a stinger) and a success or fail sting before the Debrief piece (add to the AUDIO.md cue sheet).

## Staging, estimates and what I defer (working days of agent effort)

P0 flyability (A to D) still comes first and is running; the Acquisition work follows it. Dependency: gt-input's control scheme (face buttons, last-used device, sticks never confirm) must land first, and gt-hud's snapshot and warning rework touches the same UI file.

| Stage | Content | Days | Target |
|---|---|---|---|
| v1 | `FGTAcquisition` state machine and tests (injected input, wrong press, timeout, real-time clock under dilation; seed reproducibility, all 1,680 sequences reachable, no immediate repeat, device mapping preserves the order); mission mode flag and the random draw; keyboard and pad mapping; glyph prompts; progress pips; scoring and rank rule; Debrief, Recap, capability-log wording; fail and success states; no cinematic extras; audio hooks | 2.5 | Fri Nov 13 slice |
| v2 | time dilation and rail camera (Opus: flow, time and camera choreography); 3D rings and laser links; "ACQUIRING TARGET DATA" call-out; scan-wave material and data tags with real values; sprint boost; Scan scene reworked into the payoff | 5.5 to 6 | Tue Nov 17 full loop (tight) |
| v3 | capability-driven restyle of features (Blueprint-driven styling) and a vector overlay in the payoff, ONLY when those spikes exist; the capability log lists them only then | not scheduled | after the vector and Blueprint slices |

Defer if time runs short (in this order): laser links, data-tag polish, the glitch effect polish, the sprint boost, the scan-wave shader (fall back to a simple expanding ring), then v2 camera choreography (fall back to v1 with a plain slow-motion pull). Never cut: the unique 4-input sequence, the strict rule, the score effect, the honest Debrief wording.

## Risks and open questions

- TIME: v2 on top of P0, P1, sound and music is more than three agents can do before the freeze (Fri Nov 20, soak Nov 21 to 22). The cut order above, and the existing cut list (HALCYON, second radar, ridge peek, gate visuals, LANTERN), must be applied if P0 slips.
- Flow length: the Fly step is already about 53 s (par); adding about 8 s of sequence and payoff makes the loop about 2:10; Jake accepted 2:10 (see Risks: decided).
- The window (6 s real time) and the slow-motion factor are guesses and must be re-checked with random sequences (a random sequence is harder to read than a learned one): Jake's flights decide.
- DECIDED (Jake, 2026-11-09, "accept 2:10"): the visitor flow target is now about 2:10, not under 2:00. Do NOT trim the Choose, Brief or Debrief timers just to get under two minutes because of the sequence and payoff. It is a MEASURED number: report the real per-scene times when the full loop runs; if the loop grows beyond about 2:20, tell the review session / Jake BEFORE cutting anything.
- Real controllers on Mac: face-button mapping through raw HID must be flown by Jake.
- The keyboard default `I J K L` and the face-button order are data; Jake may prefer others.
- LANTERN: a multirotor may hover; its sequence can use a hover-and-scan instead of a rail fly-by; decide when LANTERN is built.
- Opus agent recommended for the choreography (time dilation, rail, camera); a Sonnet agent for the state machine, mapping, scoring and wording.
