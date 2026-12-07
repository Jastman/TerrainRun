# Ground Truth audio: sources and licences

Every file in this folder is listed here. A file not listed must not ship. Public display use is commercial (trade-show booth or office arcade), so each source must allow that.

| File | Source | Licence / terms | Status |
|---|---|---|---|
| sfx/gate_pass.wav, sfx/gate_bullseye.wav, sfx/relay_reached.wav, sfx/autolaunch_tick.wav | ElevenLabs text-to-sound-effects, generated 2026-11-09 on the Bentley enterprise account (prompts and trims in `Unreal/GroundTruth/Audio/audio_manifest.json`) | ElevenLabs paid-plan output: commercial use allowed per ElevenLabs terms | **Jake to confirm the enterprise account terms cover trade-show use** |
| Engine, wind, gate miss, crash, countdown "go" (until files exist) | Procedural synth in `Source/GroundTruth/Audio/GTFlightSynth.cpp` | Original code in this repo, no third-party audio | OK |
| music/rebel_base_loop.wav (the menu track: loading screens, Choose, Drop, Brief, Debrief, Recap) | Given by Jake on 2026-11-29 as `rebel_base_loop.flac` (21,730,516 bytes, SHA-256 `282eb76a314bcde8bb9760ed4f1094503c86dfb8d35262572ec595274735a468`; 24-bit, 48 kHz, stereo, 153.6 s, no tags in the file). Converted with `Audio/prep_music_win.ps1`: decoded, -0.34 dB, 16-bit with dither. The FLAC itself is not in the repo. | Not known: who made it, and under what terms | **Jake to confirm the origin and that the terms cover trade-show (commercial) use before this ships** |
| music/august_ultra_ambience.wav (the mission track: Launch to Scan, and the muffled title screen) | Given by Jake on 2026-11-29 as `AugustUltraAmbience.wav` (14,063,104 bytes, SHA-256 `5657d8b3cc0a5cd5d8a6919ee6c9fdc1c8e23d5727f3e2bdeb7f18d902747a3b`; 16-bit, 44.1 kHz, stereo, 79.7 s; the file's tag says it was rendered by FL Studio 12). Converted with `Audio/prep_music_win.ps1`: resampled to 48 kHz, -7.2 dB (to -16 LUFS), 16-bit with dither. The original is not in the repo. | Not known: who made it, and under what terms | **Jake to confirm the origin and that the terms cover trade-show (commercial) use before this ships** |
| music/mission_petrel_waimea.wav, music/mission_lantern_zion.wav, music/mission_halcyon_lauterbrunnen.wav (Swiss Alps), music/mission_lantern_manhattan.wav (NYC, Glass Canyon), music/outro.wav (all optional) | ElevenLabs Music, enterprise account (Jake's choice 2026-11-09; prompts in Docs/GroundTruth/MUSIC_PROMPTS.md, update 2026-11-28) | Generation ids in Audio/music_raw/PROVENANCE.md | Missing: a mission without its own file plays `august_ultra_ambience.wav`, and without `outro.wav` the Debrief and Recap play the menu track. Add each file here before it ships. |
| engine/*_loop.wav, wind/wind_loop.wav, sfx/gate_miss.wav, sfx/crash.wav, sfx/count_go.wav | Not chosen yet | - | Missing: synth plays instead |

## Allowed sources (pick per file, record it in the table)
- ElevenLabs Music / SFX on the enterprise account (prompts in `Docs/GroundTruth/MUSIC_PROMPTS.md`); record the generation id in `Audio/music_raw/PROVENANCE.md`.
- CC0 (public domain): Freesound files marked CC0, Kenney.nl audio packs. No attribution needed; keep the source URL here.
- Pixabay Content Licence (music and SFX): commercial use, no attribution; keep the page URL and download date here.
- CC-BY (for example Kevin MacLeod / incompetech): allowed only with the credit line shown somewhere visitors can read it (the Recap credits). Avoid unless needed.
- Not allowed: anything "personal use", "non-commercial" (CC-BY-NC), ripped game or film audio, YouTube downloads.
