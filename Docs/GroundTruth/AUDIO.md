# Ground Truth: audio plan (WS: sound)

Status: PLAN plus a first generated SFX set, 2026-11-09 (orchestrator and the review session). Nothing here is built yet except the old flight synth (`Source/GroundTruth/Audio/GTFlightAudio`, `GTFlightSynth`, copied from the old project: engine and rotor tone). Jake, after flying Waimea: "The first thing that jumped out: we need sound effects, good feeling UI sound effects, like when you move between buttons." Also flight sounds (engine pitch with speed, boost and slow), a richer gate sound, a radar lock/warning tone, debrief score ticks.

## Source of sounds (decision pending)

- DEFAULT until Jake answers: sounds SYNTHESISED IN UNREAL (MetaSounds or the procedural `USoundWaveProcedural` generator already in `GTFlightSynth`), so there is no licence issue and nothing to attribute. Every sound is an asset id behind one data table (`Content/GroundTruthData/Audio/audio_events.json`: event id, asset, volume, pitch range, cooldown, bus), so a recorded or generated file can replace any event without code changes.
- OPEN QUESTION to Jake: may we generate sound effects with ElevenLabs (his credits; commercial-use terms to be checked before anything ships)? Until he says yes, nothing is generated and nothing leaves this machine. If yes: provenance (prompt, date, model, licence terms) is recorded per file in this document.
- No sample from a film, game or library is used without a recorded licence. The film Jake mentioned is a trademark: its name, quotes and music never appear anywhere visitors see or hear.

## Event list (character, length, trigger)

| Event | Character | Length | Trigger / owner |
|---|---|---|---|
| UI move | soft short tick, slight pitch variation | 40 to 80 ms | focus moves between buttons, Choose cards, initials |
| UI confirm | warm two-note rise | 150 to 250 ms | the on-screen confirm key or button only |
| UI back | single falling tick | 100 ms | back/cancel |
| UI error / not allowed | dull low tick | 120 ms | rare |
| Auto-launch tick | quiet metronome tick, last 3 s louder | 50 ms | Brief countdown |
| Scene change whoosh | filtered air sweep | 400 to 700 ms | Wall to Choose to Drop to Brief to Fly |
| Engine / rotor loop | wing: turbine-prop whine; hex: rotor chop; jet: low roar; pitch and volume follow speed fraction | loop | Fly; parameter `SpeedFraction` from the pawn (gt-input exposes it) |
| Boost / slow cue | rising or falling pitch sweep with the trigger | 300 ms | RT faster, LT slower |
| Wind | noise band rising with speed, louder near walls | loop | Fly |
| Wall proximity | low rumble rising as the wall warning distance shrinks | loop | corridor missions |
| Gate pass | bright chime; each streak step raises the pitch by a semitone or adds a layer (x2, x3, x5 tiers) | 200 to 400 ms | `OnGatePassed(streak)` (gt-hud exposes it) |
| Gate miss | short low thud | 150 ms | a skipped gate |
| Radar warning | soft two-tone beep, repeating faster as the lock fills | 100 ms per beep | seen by radar (`OnRadarLockStateChanged`) |
| Lock acquired | sustained low tone, clearly bad | 600 ms | lock timer reaches its limit |
| Break lock | falling release sweep | 400 ms | back under the floor |
| Relay reached | rising three-note motif | 800 ms | goal |
| Scan pass | slow sweep tone | 2 to 3 s | Scan scene |
| Debrief score tick | fast tick that rises in pitch while the numbers count up | per number | Debrief |
| Rank stinger | one short motif per grade (S, A, B, C) | 1 s | Debrief |
| Recap | quiet bed, no stinger | loop | Recap |

## Mixing rules

- Buses: Master, UI, Flight, Alerts, Music (empty for now). UI at 70 percent of Flight; Alerts ducks Flight by 3 dB.
- Kiosk: a safe volume ceiling and a staff mute chord (to be decided with the staff-exit design); sounds must be readable in a noisy exhibition hall: no sound is the only carrier of information (every alert also has a visual).
- Platform: the audio uses only engine features (MetaSounds, USoundWaveProcedural), so Mac and Windows behave the same. Windows is unverified.

## Minimal set for Gate 1 (Wed Nov 11) and the Fri Nov 13 slice

1. UI move, confirm and back (on-screen buttons only), auto-launch tick.
2. Gate pass with a streak step-up.
3. Radar warning beeps tied to the lock timer, and the lock acquired tone.
4. Engine pitch and volume with speed, boost and slow sweep.
5. Debrief score tick. (Deferred inside the slice if time runs out: scene whooshes, wind, wall rumble, rank stingers.)

## Open items

- Jake's answer on ElevenLabs (above).
- Who builds it: a sound agent after the input, HUD and aircraft-model work frees a slot; it uses the hooks `SpeedFraction`, `OnGatePassed(streak)`, `OnRadarLockStateChanged` and the UI input sink's focus-change events.
- Not verified: everything (nothing built yet).


## UPDATE 2026-11-09 (later): decisions from Jake, first SFX set, music and ambience

Quality bar: AAA. Ignore any "arcade" wording in older FOB documents; the bar is AAA game quality (cinematic scoring, adaptive, polished). No film's name, quotes or music appears anywhere visitors see or hear; no sample is used without a recorded licence.

### Decisions and provenance

- ElevenLabs for SOUND EFFECTS: Jake said YES (account is enterprise tier with plenty of credits). COMMERCIAL TERMS STILL TO BE CONFIRMED against his contract before anything ships; record the outcome here. The first SFX set was generated by the review session (the tool is there, not in the agents).
- Files (all under `Unreal/GroundTruth/Audio/`): `elevenlabs_raw/<event>/*.mp3` (originals), `elevenlabs_wav/<event>.wav` (prepared 48 kHz mono 16-bit, trimmed, peak -3 dBFS), `audio_manifest.json` (exact prompt, date, lengths, `audited_by_ear: false`; 14 entries), `prep_sfx.py` (re-runs the prep), `audition.sh` (plays them for Jake). Total about 1 MB.
- 14 events generated: ui_move, ui_confirm, ui_back, ui_error, autolaunch_tick, gate_pass, gate_bullseye (a layer for the bullseye), radar_beep, lock_acquired, break_lock, relay_reached, debrief_tick, boost_cue, slow_cue.
- CAVEATS: nobody has HEARD them yet (only measured); the generator returned near-silent files for very short ticks after three tries, so `autolaunch_tick` and `debrief_tick` are ALIASES of `ui_move` (pitch and volume set in `audio_events.json`); engine, wind, wall rumble, scene whooshes and rank stingers are NOT generated (the engine stays on the existing synth in `GTFlightSynth`; streak tiers use pitch steps of the `gate_pass` base). Wire them behind `audio_events.json` (swappable assets); none is final until Jake auditions it.
- Music source: NOT DECIDED (options put to Jake: a licensed library with commercial rights; ElevenLabs' music generator via its website if his plan includes it; a composer; Unreal-synthesised adaptive music as the safe fallback). Until he answers: design the music system so any stems drop in, and prototype with a synthesised placeholder bed so the structure can be heard.

### MUSIC cue sheet (one distinct piece per place; loops with clean loop points)

| Cue id | Where | Character | Length and structure |
|---|---|---|---|
| `mus_menu` | Wall, Choose, Brief (one menu family; Brief an arrangement variant with more pulse) | cinematic, open, slow build, no fixed meter feeling | 90 s loop, 3 layers: pad, motif, pulse |
| `mus_mission_petrel_waimea` | Drop and Fly, PETREL on Waimea Canyon | driving, tense, fast pulse for 28 m/s; canyon-wide strings, low brass swells | 120 s loop, stems: bed, pulse, tension, stinger bank |
| `mus_mission_lantern` | LANTERN mission (location open) | lighter, more precise, hovering motif, close tension | 120 s loop, same stem layout, own key |
| `mus_mission_halcyon` | HALCYON (stretch only) | big, fast, heroic-tense | placeholder entry in the sheet; not built |
| `mus_mission_2` | any second PETREL mission (Na Pali/Big Sur if they come back) | same family as PETREL with a different motif | optional |
| `mus_debrief_s`, `_a`, `_b`, `_c` | Debrief | rewarding (S/A) or reflective (B/C); each 45 to 60 s, loops softly under the score count-up | one piece per grade family; a failure/locked outcome gets a muted variant |
| `mus_recap` | Recap | calm, understated bed, same family as `mus_menu`, resolves | 60 s loop, quiet so a visitor can talk to staff |

Scene crossfades: 1.5 s equal-power between cues; Fly starts from the Drop's build; Debrief enters on the Scan's last bar; every cue is authored with a loop point on a bar line and a tail for the crossfade.

### ADAPTIVE DESIGN (Fly)

- Layers (stems) per mission: bed (always), pulse (rises with `SpeedFraction`), tension (rises with radar exposure: margin below a threshold, and lock timer fraction), danger (only when the lock timer exceeds 50 percent), stinger bank (in key).
- Parameters (hooks that gt-input and gt-hud expose): `SpeedFraction`, `OnGatePassed(streak)`, `OnRadarLockStateChanged`, the lock timer fraction, scene state from the flow snapshot.
- Gate stingers: quantised to the next beat (Quartz), pitched in the mission's key by streak tier (x2, x3, x5), never louder than the alert bus.
- Break-lock: tension and danger layers fall away over 1.5 s with a release stinger.
- Implementation: MetaSounds with Quartz for beat-quantised triggers; stems are Wave assets behind `audio_events.json`/a `music_cues.json` table (cue id, stems, bpm, bars, loop points, key), so ANY source (library, generated, composed, synthesised) drops in without code changes.
- Prototype now: a synthesised placeholder bed (pad plus pulse plus tension layer) in MetaSounds so the structure can be heard; replaced when the real source is chosen.

### AMBIENCE (beds under the music, per place; no sound is the only carrier of information)

- Waimea Canyon: canyon wind (low, directional by wall proximity), distant birds, light rustle; NO sea.
- Na Pali (only if it returns): add surf, gulls, wind off the sea.
- Zion slot (variant): narrow wind with strong reverb, water trickle.
- Snake river (variant): river rush, wind.
- Menu and Debrief: none or a very quiet air bed.
- Level: ambience about -30 LUFS under music; wind rises with speed and near walls (shares the speed parameter).

### MIX AND LOUDNESS

- Targets: music about -16 LUFS short-term in Fly (menu a little lower), SFX peaks -6 dBFS, alerts above music by 6 dB, ambience -30 LUFS; true peak below -1 dBTP on Master.
- Ducking: Alerts duck Music by 4 dB and Flight by 3 dB; UI sounds duck Music by 2 dB for 300 ms.
- Exhibition hall: readable at 85 dB(A) room noise: bass-light mix, strong midrange motif, a staff volume ceiling and a staff mute chord (kiosk design); every alert has a visual twin.
- Provenance: every music or ambience file records source, tool/model, prompt or licence, date and the permitted use in `audio_manifest.json` style entries.

### WHAT FITS WHEN

- Gate 1 (Wed Nov 11): the SFX table `audio_events.json` wired to the 14 generated events plus the existing synth engine tone with `SpeedFraction` pitch; a synthesised placeholder music bed with the layer structure for Waimea and the menu; no crossfade polish.
- Fri Nov 13 slice: music cue table with crossfades, tension layer driven by radar state, gate stingers in key, Debrief grade pieces (placeholders if the music source is undecided), ambience bed for Waimea.
- Not before the freeze unless the music source is decided early: finished composed or licensed stems for every mission; stems for LANTERN and HALCYON; wall rumble, whooshes, rank stingers beyond placeholders.
- Risks: nobody has heard the generated SFX; the music source is undecided; commercial terms for ElevenLabs output are unconfirmed; the loudness numbers are targets, not measurements.


## UPDATE 2026-11-09 (music source decided): ElevenLabs music, hand-generated; LOW/HIGH pair design

Jake chose ELEVENLABS MUSIC (his enterprise account). No music tool is connected to any Claude session, so Jake generates the pieces by hand in ElevenLabs' music generator (website) and drops them into `Unreal/GroundTruth/Audio/music_raw/<cue>/`. The prompt sheet is `Docs/GroundTruth/MUSIC_PROMPTS.md` (cue list, prompts, lengths, tempo and key per cue, checks by ear, provenance rules; written by the review session) and `Audio/music_raw/PROVENANCE.md` records each take. Commercial terms against his contract are still to be confirmed before ship (same as the SFX).

Cues and musical targets: `mus_menu` (90 s, 90 BPM, D minor); `mus_mission_petrel_waimea` LOW and HIGH (120 s each, 100 BPM, E minor); `mus_mission_lantern` LOW and HIGH (96 BPM, A minor); `mus_debrief_s`, `_a`, `_b`, `_c` and an optional muted outcome variant (60 s loops); `mus_recap` (60 s). HALCYON and a second mission later. Priority order of pieces: `mus_menu`, the Waimea pair, the Debrief pieces, `mus_recap`, the LANTERN pair.

### Design change: do not depend on stems

ElevenLabs may not deliver separate stems, so the system works with PAIRS OF FULL-MIX TAKES at the same tempo and key per mission, LOW intensity and HIGH intensity, played together in sync on a shared clock and cross-faded:
- Tension (radar exposure and the lock fraction) drives the LOW to HIGH crossfade (equal-power, 1.5 s slew; the HIGH take is silent at full cover and full at lock above 50 percent).
- `SpeedFraction` drives a gentler gain and low-pass filter on the bed (faster means brighter and a little louder), never the crossfade.
- Gate stingers are SYNTHESISED in the mission key (E minor for Waimea, A minor for LANTERN), quantised to the next beat with Quartz, pitched up by streak tier; they do not need recorded stems.
- If a pair's tempo drifts, cross-fade on the nearest bar; if the drift is audible the prep script flags the pair for a re-take.
- The STEM structure (bed, pulse, tension, danger, stinger bank) stays supported in the table, so real stems can replace a pair later without code changes; a cue can mix both forms.
- The synthesised placeholder bed stays until real files land. The swap is a data change in `music_cues.json`; no code change.

### `music_cues.json` (data table, `Content/GroundTruthData/Audio/music_cues.json`)

Per cue: `cue` (id), `scene` (Wall/Choose/Brief/Fly/Debrief/Recap or mission id), `takes`: a list of `{role: "base"|"low"|"high"|"stem_<name>", file, bpm, bars, key, loop_in_s, loop_out_s, gain_db, lufs, true_peak_db}`, `loop` (bool), `crossfade_to_next_s`, `intensity_params` (which parameters drive which role: `tension -> high`, `speed -> filter and gain`), `stingers` (key, scale, tier pitch steps), `audited_by_ear` (false until Jake approves), `provenance` (tool, prompt, date, take id, permitted use).

### Music prep tool (to be written by the sound agent)

`Audio/prep_music.py` (like `prep_sfx.py`): decode each dropped file; check length against the sheet; measure tempo drift against the sheet BPM and the bar grid; find or confirm loop points on bar lines; build an equal-power loop-seam crossfade; normalise to about -16 LUFS integrated with a true-peak ceiling of -1 dBTP; write 48 kHz stereo 16-bit WAV to `Audio/music_wav/<cue>.wav`; write `audio_manifest`-style entries with provenance and `audited_by_ear: false`; REPORT problems (too short, drifting tempo, a click at the seam, clipping, silence) per file BEFORE anything is wired. A one-command audition (`Audio/audition_music.sh [cue]`) plays a cue, its loop seam, and a LOW to HIGH crossfade for Jake's ears. Jake generates, the sound agent checks and reports; nobody wires a file that failed the checks.

## UPDATE 2026-11-09 (target acquisition sequence): added events and music

Source: `Docs/GroundTruth/ACQUISITION.md`. New SFX events (to be generated by the review session with ElevenLabs, wired by the sound agent; none exists yet): `acquire_start` (warning swell), `acquire_input_ok` (short ping, pitch steps up across the four inputs), `acquire_fail` (glitch), `acquire_success` (big hit), `scan_wave` (sweep), `data_tag_pop`. Every one has a visual twin. Music additions to the cue sheet: on entering the sequence a CLIMAX CHANGE (the HIGH take of the mission pair or a stinger in the mission key), then a SUCCESS or FAIL sting before the Debrief piece (`mus_sting_acquire_success`, `mus_sting_acquire_fail`, short, in the mission key). Hooks: `OnAcquisitionStateChanged`, `OnAcquisitionInput(index, correct)`. The lock-timer-driven tension layer is paused during the sequence (the lock timer pauses).
