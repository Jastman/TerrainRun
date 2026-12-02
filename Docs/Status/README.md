# Status as of 2026-11-29 (what changed on the Mac in the last 24 hours)

Everything below is in this folder's source. None of it is committed on the Mac yet, and none of it has been built on Windows.
The detail is in the notes next to this file; read the one you need, not all of them.

| Area | What changed | Checked on the Mac? | Note |
|---|---|---|---|
| HALCYON level | Moved from Wadi Rum to **Lauterbrunnen** (12.5 km downhill, 7 gates, clouds per mission). Runs in the `GT_Halcyon_WadiRum` map. Dive fix: banking no longer cuts the nose-down command. | Jake flew it: "mostly great". The dive fix and the autopilot hairpin fix are source and tests only | `halcyon-lauterbrunnen.md` |
| Boost | 4 s of boost, 8 s refill (PETREL, HALCYON). HUD bar READY/BOOST/RECHARGE, camera FOV kick, shake and fringe | Seen in packaged stills; feel not judged by Jake yet | `boost_2026-11-28.md` |
| Afterburner | HALCYON nozzle flame and light while boosting | Seen in packaged stills | `boost_2026-11-28.md` |
| Control surfaces | Moving elevons/rudders (HALCYON 6) and ailerons/ruddervators (PETREL 4) | The log says they load; too small to see in stills | `boost_2026-11-28.md` |
| Keypad + brief | Acquisition keypad in order; Brief left card removed | In the 23:48 Mac package | (HANDOFF_MAC.md) |
| Sound + music | Audio system, 4 sound effects, menu music + one action track per mission | Sound effects load. **Music is silent until Jake makes the 4 tracks** (expected) | `sound_2026-11-28.md` |
| QR / flight codes | The booth launcher starts the flight uploader; Windows support written | Works on the Mac (live code DZ6R8J). Never run on Windows | `qr-flight-code-fix.md` |
| Welcome screen | New full-screen hero image on the Wall (`Content/GroundTruthData/UI/Hero/wall-hero.jpg`, `GTUIScreens.cpp`, `GTUILogos.*`) | Was NOT in the 23:48 Mac package (edited 00:14); a new Mac package was started 2026-11-29. The Windows build compiles it from this source | - |
| Idle autoplay | **Does not exist yet.** The Wall loops its attract camera until a button press. The flow autopilot is only a QA switch (`-GTFlowAutopilot`); with it on, it plays every visit, so never ship with it on | - | - |
| Splat finale | Launchers pass the splat token so the packaged finale loads | Packaged log only | `halcyon-lauterbrunnen.md` |
| **Glass Canyon (TR-01)** | LANTERN now flies Lower Manhattan: a 629 m run up Church Street to the foot of **One World Trade Center**, which is the scan target (a real building, `scene_target`, no splat); new route, radar and 7 gates; hand-built hero tower; Zion hidden. Windows PC, 2026-11-29 | Windows only: data, tests, tools and one scripted-autopilot run of the packaged game checked (23 stills viewed, whole loop, no error in the log); no human has flown it, no Mac build; what is not verified is at the end of the note | `glass_canyon.md` |

## Known test failures (not caused by these changes)
C++ plain tests 290/294: 3 Milford PETREL flows and one gamepad input test. `world_test_world.py` has 26 old expectations from before Lauterbrunnen.

## Still open (Jake)
- Fly the latest build and judge boost feel, the surfaces in turns and the gate 2->3 dive.
- Generate the 4 music tracks (`Docs/GroundTruth/MUSIC_PROMPTS.md`), confirm the ElevenLabs terms cover trade-show use.
- GitHub mirror push is blocked by the repo's LFS budget, which is why this came on a stick.
- Booth PC: use a read-only scoped ion token (see README.md).

`HANDOFF_MAC.md` is the Mac's rolling handoff (2026-11-28 snapshot). It mentions Mac paths and scripts; on Windows use the `.ps1` equivalents.
