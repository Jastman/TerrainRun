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
| Boost cue | rising pitch sweep | 300 ms | RT faster |
| Flight braking | aircraft-specific pitch change and procedural airflow | continuous | LT for fixed wings; horizontal deceleration for multirotors |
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

## UPDATE 2026-11-28: runtime sound is in (music by state, engine, wind, cues)
- Code: `Source/GroundTruth/Audio/GTAudioSubsystem.{h,cpp}` (world subsystem; reads `AGTFlowDirector::GetSnapshot()` and the player pawn, no director edits) and `Audio/GTAudioLogic.h` (pure logic: bed per state, cue edges, WAV reader, loop player, stereo mixer; tests `GroundTruthTests/Test_Audio.cpp`, 6 tests).
- Data: `Content/GroundTruthData/Audio/audio.json` + WAVs beside it (staged as loose files with GroundTruthData, so no cook entry). Licences: `Content/GroundTruthData/Audio/LICENSES.md`.
- Beds: calm (Wall/Choose/Drop/Brief), flight (Launch/Fly/Acquire/Scan), outro (Debrief/Recap; falls back to calm). 2.5 s crossfade.
- Engine: per aircraft layers, gain and pitch follow thrust blended with airspeed; fades in at Launch, out after the run, cuts on a crash; slow-motion lowers the pitch. 2D, no doppler. No file = the old procedural synth (Jet/Prop/LargeRotor/SmallRotor).
- Wind: gain = speed fraction squared. Cues: gate pass/bullseye/miss, crash, finish (relay), countdown tick/go. Keypad right/wrong stay on the director's acquisition synth.
- Settings: `gt.Audio.Master`, `gt.Audio.Music`, `gt.Audio.SFX` (0..1); `-GTNoAudio` turns all of it off (the acquisition synth too).

### Arcade braking: listening pass

The generic `slow` one-shot is no longer played. Braking bends the existing engine pitch and adds synthesized, airspeed-dependent airflow; no new sound files are needed. To audition, turn down `gt.Audio.Music`, then repeat with music at normal level to check the mix.

| Aircraft | What to listen for |
|---|---|
| HALCYON | A bright spoiler rush over a turbine note that spools down but never shuts off. |
| ANTIPODE (internal ID `Nightjar`) | A deeper, heavier rush and a smaller pitch drop. Listen below Mach 1 first, then make sure braking still reads alongside the existing Mach effects. |
| PETREL | A gentler prop wash and a small drop in blade-pass pitch, not a jet hiss. |
| LANTERN | The low octocopter chop should briefly tighten and rise as it slows toward hover. |
| WREN / MOTH | WREN should sound airier; MOTH should have the more pronounced, higher motor bite. |

On each fixed wing, compare feathering the left trigger with holding it for several seconds at high speed. The rush should sustain but ease as speed falls, then fade on release without a chirp or click. On a multirotor, build forward or sideways speed and release the stick; the effect should fade at hover. Accelerating backward or climbing in place should not sound like braking. Check that a crash or exit cuts the effect and doesn't carry it into the next flight. Automated checks cannot judge this listening pass.
- Still missing (synth or silence until added): music/*.wav, engine/*_loop.wav, wind/wind_loop.wav, sfx/gate_miss.wav, sfx/crash.wav, sfx/count_go.wav.

### 2026-11-28 (later): menu track + one action track per mission
Jake: "need background music for menu, and unique action packed background music for each mission". `audio.json` `music.calm` is now `music/menu.wav` (Wall, Choose, Drop, Brief); `music.missions` maps PETREL / LANTERN / HALCYON (or a mission id) to its own action track, which plays from Launch to Scan; `flight` is the fallback. The track is picked only while the flight bed is silent, so it never cuts mid-play. Files come from ElevenLabs Music (prompts: MUSIC_PROMPTS.md, last section); `Unreal/GroundTruth/Audio/prep_music.py` converts kept takes to 48 kHz stereo -16 LUFS WAVs in `Content/GroundTruthData/Audio/music/`. Code: `GTAudioSubsystem` (`MissionBeds`, `FlightNow`). Not compiled or heard yet.

## UPDATE 2026-11-29: Jake's two tracks, a muffled title screen that opens at the launch, per-mission slots
Jake: "for loading, menus, etc use rebel base loop; for the missions you can use AugustUltraAmbience", plus a low-pass that keeps the mission track muffled on the title screen and sweeps open when the player launches. Done on the Windows PC (the Mac repo needs the same files and code: `WINDOWS_FIXES.md`, items M1 to M6).

### What plays where

| Flow state | Bed | Track | Low-pass on the mission track |
|---|---|---|---|
| App-start loading screen, mission loading screen | menu | `music/rebel_base_loop.wav` | track silent |
| Wall (title, "Press A to fly") | mission | `music/august_ultra_ambience.wav` | closed (800 Hz) |
| Choose, Drop, Brief | menu | `rebel_base_loop` | track silent, parked closed |
| Launch | mission | `august_ultra_ambience` (or the mission's own file) | enters muffled, opens over 3.5 s |
| Fly, Acquire, Scan | mission | same | open (filter off) |
| Debrief, Recap | outro, which falls back to the menu track | `rebel_base_loop` | the mission track fades out still open |

Beds crossfade over about 2.5 s. A loading screen always plays the menu bed. The mission track is parked once it is inaudible (`ParkedGain`: below -60 dB, with another bed playing, it gets exactly zero gain, which is what makes the mixer rewind a slot), so it comes in from its beginning each time: the title and the launch both start with its soft intro. Before that rule the track kept running silently under the menu music and came in wherever it had got to.

### Title screen setting
`audio.json` `music.title`: `"mission"` (set now) = the title plays the mission track muffled, as in the table. `"menu"` = the title plays `rebel_base_loop` like the other menus, and the mission track enters muffled at the Launch and sweeps open the same way. Jake's two notes pull apart on the title screen ("menus use rebel base loop" against "keep the mission track muffled while on the title screen"); `"mission"` follows the second, and one word flips it. Jake chose `"mission"` on 2026-11-29: the muffled mission track stays on the title screen.

### The low-pass
- Where: the C++ mixer (`Audio/GTAudioLogic.h`: `FStereoLowPass`, `FLowPassSweep`, `MissionLowPassTick`, and a per-slot cutoff on `FMixer::SetLoop`). The music does not go through a MetaSound in this project, so none was added and no `.uasset` was touched.
- Filter: two 2-pole Butterworth sections in series (24 dB per octave, -6 dB at the cutoff, no resonance), stable while the cutoff moves. Fully open means no filter at all (bit-exact).
- `audio.json` `music.lowpass`: `closed_hz` 800, `open_hz` 22000 (where the sweep ends), `open_s` 3.5, `close_s` 1.5 (used only if a muffled state returns while the track is still audible). The sweep runs along a log frequency axis with a smoothstep, starts when the Launch begins, and parks closed whenever the mission track is silent, so every entrance starts muffled.
- Measured on the real track through the game's own mixer (August, 15 to 25 s): below 500 Hz unchanged, 0.5 to 2 kHz -5 dB, 2 to 6 kHz -44 dB, 6 to 16 kHz -79 dB, total power -0.4 dB (a bass-heavy track gets duller, not quieter). In the sweep the energy above 2 kHz is back at its open level about 2.5 s after the Launch begins (cutoff near 6 kHz); the top octaves carry little of this track, so the sweep sounds finished a little before its 3.5 s.
- To try by ear: `closed_hz` (600 to 1200), `open_s` (2 to 5), `title`.

### Files, levels and loops
- Both tracks are 48 kHz 16-bit stereo at about -16 LUFS integrated (`rebel_base_loop` -16.2 LUFS, peak -1.5 dBFS; `august_ultra_ambience` -16.0 LUFS, peak -6.2 dBFS), made with `Audio/prep_music_win.ps1` (see LICENSES.md for the sources and hashes). Gains in `audio.json` stay at the earlier plan's: menu 0.55, mission 0.40.
- `rebel_base_loop` wraps seamlessly (the step at the wrap is smaller than a normal sample step), so it keeps the short default seam guard.
- `august_ultra_ambience` fades in from silence and out to silence, so `audio.json` gives it `loop_fade_s: 8`: the last 8 s of the track are blended (equal power) into its first 8 s at each wrap, and the loop then resumes after the head (the head plays once, as the intro). Offline, without the blend the level drops to -32 dB at the wrap (16 dB under the body); with it the wrap stays within 4 to 7 dB of the body, which is the track's own ebb in its last 10 s. To flatten that too, trim the tail with the prep tool (`-TrimEndSeconds`).
- The mixer's seam blend is now equal power and its length can be set per track (`loop_fade_s`, in seconds); without it the old 256-frame guard applies.

### Per-mission tracks (add the file and it plays; no rebuild)
| Mission | Key in `music.missions` | File to add in `Content/GroundTruthData/Audio/music/` |
|---|---|---|
| PETREL, Waimea | `PETREL` | `mission_petrel_waimea.wav` |
| LANTERN, Zion | `LANTERN` | `mission_lantern_zion.wav` |
| HALCYON, Swiss Alps (Lauterbrunnen) | `HALCYON` | `mission_halcyon_lauterbrunnen.wav` |
| LANTERN, NYC / Glass Canyon (Lower Manhattan, hidden candidate) | `real_lantern_manhattan` | `mission_lantern_manhattan.wav` |

A mission id wins over the aircraft key. A missing file is skipped (one warning in the log) and that mission plays `august_ultra_ambience`. Convert a take: `powershell -ExecutionPolicy Bypass -File Unreal\GroundTruth\Audio\prep_music_win.ps1 -In "<take>" -Out mission_halcyon_lauterbrunnen.wav` (add `-Loop` for a seamless loop, or `-LoopFadeSeconds 6` plus `loop_fade_s` in `audio.json` for one that is not), then add the file to `LICENSES.md`. The files are staged loose with `GroundTruthData`, so a packaged build only needs them copied in.

Where Jake suggested looking (nothing downloaded or checked for licence): Swiss Alps, clean cold arpeggiators from the itch.io cyberpunk / sci-fi electronic packs (for example "CYBER Tracks Vol. 5 - CORPO") and the colder ambient and synth loops on OpenGameArt; NYC / Glass Canyon, itch.io "Sci-Fi Music Pack Vol. 1" (industrial, high-focus tech) and a Free Music Archive or ccMixter search for "cyberpunk breakbeat" or "dark electro" (https://itch.io/game-assets/free/tag-ambient/tag-science-fiction). Booth use is commercial: this folder's rules allow CC0, Pixabay licence, CC-BY with the credit shown in the Recap credits, and ElevenLabs output; they rule out CC-BY-NC and "personal use". Free Music Archive and ccMixter tracks are often CC-BY-NC and itch.io packs differ pack by pack, so check each page before downloading and record it in `LICENSES.md`.

### Verified and not verified (2026-11-29)
- Compiled: the editor target and the packaged game (another session's `-Package` build, which also compiled these edits), plus a UBT single-file compile of `GTAudioSubsystem.cpp`. The last change, the parking rule (`ParkedGain` and three lines in `Tick`), came after that build: it passed a front-end compile with the engine's own flags (`cl /Zs` on the UBT response file: no errors, no shadowing warnings) and the unit tests, but is not yet in a full UBT build or a packaged run. Unit tests: 13 of 13 in `Test_Audio.cpp` with MSVC (7 new: title bed rules, filter response, sweep, a whole visitor flow through the same rules the subsystem uses, the mission track coming in from its intro every time, mixer cutoff and bit-exact bypass, the equal-power blend); seven deliberate breakages of the logic (on scratch copies) each made its test fail.
- Offline: both shipped WAVs read by the game's own WAV reader and rendered through the game's own mixer (the numbers above).
- Packaged game, log only (the other session's autopilot runs at 19:42 and 19:47, before the parking rule): both tracks load (`rebel_base_loop` 153.6 s, `august_ultra_ambience` 79.7 s with the 8 s blend) and two complete cycles show loading screen: menu bed, Wall: mission bed with the low-pass closed, Drop: menu bed, Brief: menu bed, Launch: mission bed with the low-pass opening, Fly, Acquire, Scan: mission bed, Debrief: outro bed, Recap: outro bed (the menu track, since `outro.wav` is missing), then the Wall with the mission bed and the low-pass closed again. No fatal lines. `LogGTAudio` writes one line per state or bed change ("sweeping open" there means open or opening, from the Launch on).
- NOT done: nobody has listened. The muffle depth, the sweep time, the levels, the August seam and the title choice are unjudged. The parking rule has not run in the packaged game yet, and `run_tests.sh` (clang or g++) was not run on this PC.
