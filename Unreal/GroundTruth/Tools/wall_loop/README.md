# Wall loop tools (Docs/GroundTruth/WALL_LOOP.md)

Python 3 with numpy and Pillow, plus ffmpeg on PATH. Everything here reads the game's data read-only and writes under `Saved/` or this folder.

| Step | Command | Output |
|---|---|---|
| 1. Capture a visit (packaged game, autopilot, fixed 30 fps game time, every frame) | `powershell -ExecutionPolicy Bypass -File wall_capture.ps1 -Mission vr_petrel_kauai_waimea` | `Saved/GroundTruth/WallCapture/<stamp>_<mission>/` frames, `frames.csv`, `events.jsonl`, `capture.json`, log |
| 2. Contact sheets and QC | `python wall_review.py contact <dir>` and `python wall_review.py qc <dir>` | `<dir>/contact/*.jpg`, `<dir>/qc.txt` |
| 3. Beat 2, the mission-ops display (code only, no engine) | `python wall_ops.py --mission real_halcyon_lauterbrunnen --out ops.mp4` | 7 s, 3840x2160 |
| 4. Edit | change `wall_edl.json` (clip, in, out, speed, xfade); `python wall_cut.py wall_edl.json --preview` for a fast 540p check | `out/wall_loop.mp4`, `out/wall_social_15s.mp4`, `out/trailer.mp4` |
| 5. Check the cut | `python wall_review.py qcvideo out/wall_loop.mp4`, `python wall_review.py stills out/wall_loop.mp4 0.2 7.1 59.5` | black/freeze report, stills |
| 6. Ship | copy `out/wall_loop.mp4` to `Content/GroundTruthData/Movies/wall_loop.mp4` (staged with GroundTruthData; for a packaged build already made, copy it to the same path under the packaged `GroundTruth/Content/`) | the Wall plays it |

Game switches: `-GTWallCapture[=dir]`, `-GTWallCaptureFps=`, `-GTWallCaptureStates=`, `-GTWallCaptureFpv=<period>,<seconds>`, `-GTWallCaptureExt=`, `-GTWallCaptureTag=` (needs `-dumpmovie`; `Flow/GTWallCapture.h`). Playback: `UI/GTWallMovie.h`; `-GTNoWallMovie` or `gt.UI.WallMovie 0` shows the hero still instead, `-GTWallMovie=<file>` plays another file.

Captures contain no UI (Slate is never in the frames); the Wall's logos, headline, prompt and leaderboard draw live over the movie.
