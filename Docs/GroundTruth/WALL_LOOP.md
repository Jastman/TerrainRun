# Wall loop: cinematic attract storyboard (v1.1, 2026-11-18)

Current Arcade cut (2026-12-17): see section 8a for the five-aircraft loop. Sections 1-8 describe the original storyboard and v1 build.
v1.1: beat 2 is now a code-rendered tactical display (section 3a); pipeline rules added (section 6a). Inspired by robovac-pov and awesome-fable-5.2/cat-garden (video rendered purely by code); we borrow the pipeline discipline, not their from-scratch path tracers.

## 1. Decisions (Jake, 2026-11-18)
- Pre-rendered video, 60 s loop, all three aircraft (LANTERN, PETREL, HALCYON).
- Mission-ops beat: a code-rendered tactical display (section 3a), replacing the earlier idea of reusing the Brief view. Flight and scan beats stay in Unreal (Cesium terrain is the product).
- Plays on the player's monitor (16:9). Render 3840x2160 (or 2560x1440), 30 fps, H.264; the game plays it full-screen behind the live Wall UI.
- Render and edit pass runs on Fable 5.2, token-efficient (section 6), only after the gate in section 5.

## 2. Rules the footage must obey
- Footage comes from real autopilot runs of the finished game (`GT_FLOW_AUTO`, `-GTAutopilotNoGates` optional), never hand-keyframed fake flight. Fixed-wing shots show no hover, strafe, reverse, instant yaw or unrestricted climb.
- No film names, quotes or music anywhere visible (`AUDIO.md`). The ops beat is "mission ops", not a film reference.
- No ILLUSTRATIVE/fictional copy burned into the video (Jake, Nov 12).
- Google Photorealistic 3D Tiles are picture only; they never stand in for flight, collision or the radar floor.
- Logos: reversed Cesium, white Bentley, unmodified (`UI.md` 01 Wall). Logos and prompt are drawn live by the Wall UI, not baked into the video, so the video stays reusable (trailer, social).
- Silent first: the loop must read with sound off. Music is `mus_menu`, low, on the Wall only.

## 3. Storyboard (60 s, hard cut to Choose on any button, 0.4 s guard as today)

| # | Time | Beat | Footage source | Cut notes |
|---|---|---|---|---|
| 1 | 0:00-0:05 | Cold open: black, then the globe from orbit turning toward a coast | Globe picker spin-to-city (`GLOBE_PICKER.md`) | Slow push. Last frame lands on the Zion coordinates. |
| 2 | 0:05-0:12 | Mission ops: route draws across terrain, radar-floor overlay sweeps in (red = seen, cool = hidden), callsign and countdown tick | Code-rendered tactical display (section 3a), not an engine capture | Hard cut in from the globe's last frame. Same palette as the Wall UI. |
| 3 | 0:12-0:24 | LANTERN, Zion Narrows: tight canyon at speed | Fly state, chase plus a low forward cut | 3 cuts of 3-5 s. Walls going by is the point. |
| 4 | 0:24-0:36 | PETREL, Kauai Waimea coast: open sea and ridge lines, the aircraft ducks behind a headland and the exposure lens flips from red to hidden | Fly state, floor lens on | The "hidden" flip is the money shot of the mechanic. |
| 5 | 0:36-0:46 | HALCYON, Lauterbrunnen (was Wadi Rum): ridge hugging, SEEN lock meter climbs toward 5 s, aircraft drops under the ridge in time | Fly state at 1.3 x cruise per the handoff | Needs a run where the exposure is real and survived (use the `GTFLOW SEEN` log line to find the frames). |
| 6 | 0:46-0:54 | Target scan: clock freezes, 200 degree arc at 122, 64, 30 m, structures tagged one by one, mast last | Scan state (`GTShots::Scan`) | Uses the finalized targets (gate in section 5). |
| 7 | 0:54-1:00 | Payoff: result card with a leaderboard slice, low pass, loop point | Debrief / Recap, plus the AIRCRAFT_CHOICE low pass | Last 1 s eases to the cold-open black for a clean loop. Prompt "press any button" is the live UI. |

### 3a. Beat 2 as code (Python, numpy + Pillow, no engine run)
- Input: the baked per-mission data in `Content/GroundTruthData/RadarFloor/` (terrain raster, radar floor, exposure) and the route/gates JSON. Read-only.
- Draws per frame at 3840x2160: hillshaded terrain, route drawing in along its length, the exposure sweep (red = seen, cool = hidden), callsign, countdown, small data readouts. Frames pipe to `ffmpeg`; segments resume.
- Deterministic (fixed seed, time-driven), seconds to render, one Sonnet session (est. 400-600 lines), not Fable. Palette and type follow `Docs/GroundTruth/brand/` and the Wall UI.
- Licence note: the terrain under it is the same ion source as the game; covered by the open EOX/ion licence check on the handoff.

Pacing: no shot over 5 s except the scan; cut on the aircraft's motion; HUD stays minimal (speed, altitude) so the terrain carries it.

## 4. How the game plays it (small, do later in a Sonnet session)
- Wall state plays `Content/Movies/wall_loop.mp4` full screen via the engine media player, looping, behind `SGTUIRoot` Wall screen. Fall back to today's orbit if the media file or player fails to open (booth must never show black).
- The 5 s orbit stays as the fallback; `WallShot` is not removed.
- Packaged builds must stage the movie file (same fix pattern as `missions.json` in `GroundTruth.Build.cs`). Check Mac and Windows media codec support before relying on it.

## 5. Gate: do not start the render pass until all hold
1. Finalized targets implemented and seen in the engine (splat targets, `SPLAT_TARGET.md`) and the Scan beat shows them.
2. All three levels complete under the autopilot in the latest build (HALCYON lock margin settled, Lantern v2 hole/shadow/resolution items checked in stills).
3. Fly HUD declutter decided; fonts are the real brand fonts (not placeholders); Brief hologram asset present in the package.
4. Recap and leaderboard screens final.
5. Jake says go. Then preflight (`pgrep` clean, 25 GiB free).

## 6. Render and edit pass plan (Fable 5.2, token-efficient)
Fable does only the judgment. Everything mechanical is prepared first by Sonnet/Haiku so Fable's session is short.

Prep (Sonnet medium, before the Fable session):
- A capture script that runs each aircraft with fixed seeds and saves raw 4K clips plus a per-clip log line (timestamps of SEEN exposure, scan start, goal) into `Saved/GroundTruth/WallCapture/<stamp>/`.
- An edit list file (`wall_edl.json`: clip, in, out, speed, crossfade) and a script that turns it into the final mp4 with `ffmpeg` (no NLE). Fable edits the JSON, not video.
- A contact-sheet script: one JPEG per clip, 12 evenly spaced thumbnails at 480 px wide, so selecting shots never needs full frames.

Fable session (one task, hard stop about 60 turns):
1. Read this file and the contact sheets only (via the `shot-reviewer` agent; images never enter the main context).
2. Choose in and out points from the sidecar logs, not by scrubbing video.
3. Edit `wall_edl.json`, run the ffmpeg script, review three stills of the result (cut points and the loop seam), fix at most two rounds.
4. Rotate no more than that: no re-capturing unless a beat has no usable footage.
5. Write what was decided into `Docs/HANDOFF.md`; run `/handoff`; stop.

Expected deliverables: `wall_loop.mp4` (60 s), a 15 s social cut and a trailer cut for `Site/assets/trailer.mp4` from the same EDL.

### 6a. Pipeline rules (borrowed from the code-rendered projects)
- Fixed seeds and deterministic frame stepping for every capture.
- Segmented, resumable renders (about 2 s segments); a crash or low disk loses one segment, not the run.
- Post in code over the UE frames (grain, light bloom, one consistent grade across the three locations) so the cut reads as one film; keep it subtle.
- A frame-QC script (black or frozen frames, blown-out highlights, clip seams) writes a short report; Fable reads the report, not frames.
- SFX synthesised from the sidecar event logs (SEEN climb, scan tags, goal) with numpy; music stays `mus_menu`. Silent-first still holds.
- No from-scratch path tracer. UE stays the renderer for beats 1 and 3-7.

## 8. v1 as built (2026-12-01)
- Game: `-GTWallCapture` (`Flow/GTWallCapture.{h,cpp}`, hooked in `GTFlowDirector`): fixed 1/30 s game step, one UI-free PNG per frame while the flow is in Choose, Drop, Launch, Fly, Scan, Debrief or Recap and the loading screen is down, `frames.csv` and `events.jsonl` sidecars (state, camera, SEEN, gates, boost, crash). In Fly it cuts to the first-person camera for the last 4 s of every 12 s (the "low forward cut"). Needs `-dumpmovie`.
- Game: the Wall plays `Content/GroundTruthData/Movies/wall_loop.mp4` (`UI/GTWallMovie.{h,cpp}`, `GTUIHost`, `GTUIScreens.cpp` Wall()), looping, restarted on each visit, behind the live logos, headline, prompt and leaderboard; falls back to the hero still on no file, open error or no frame within 6 s. `-GTNoWallMovie`, `gt.UI.WallMovie 0`, `-GTWallMovie=<file>`. `GroundTruth.Build.cs` adds `MediaAssets`. Staged with GroundTruthData (not `Content/Movies` as section 4 said).
- Tools: `Unreal/GroundTruth/Tools/wall_loop/` (README there): capture driver, contact sheets and QC, the beat 2 ops renderer (Python, numpy and Pillow), the EDL cutter (`edit/wall_edl.json`, ffmpeg, one grade: contrast, saturation, light bloom, vignette, grain).
- Footage: three autopilot visits of the packaged game, 2560x1440 (a 4K window does not fit this laptop's 3200x2000 desktop, and `-RenderOffScreen` ignores the size). Fixed-step capture took 10 to 21 minutes per visit.
- Cut (59 s): HALCYON globe-to-Alps cold open, Lauterbrunnen ops display, HALCYON x4, PETREL x3, LANTERN x4 (including the drop onto the East River), scans of the PETREL compound, One Manhattan Square and the HALCYON radar dish, fade to black for the loop. Also a 15 s social cut and a 66 s trailer cut (an ops beat before each aircraft).
- Changes from the storyboard: order HALCYON, PETREL, LANTERN (the globe lands on the Alps, then the matching ops map); LANTERN is Glass Canyon (New York), not Zion; MOTH has no mission and is not in it; no SEEN beat (the autopilot stays hidden on all three; `-GTAutopilotSeen` would give one); no result card (the Wall's live leaderboard already shows it); no SFX (silent, `mus_menu` plays live).
- Known: LANTERN is the river route that the Glass Canyon re-route replaces: re-capture and swap the `lantern_*` clips. The first second of each Fly and all of Launch are untextured (tiles still streaming), so they are not used. Some HALCYON frames have black shadow streaks; the cut avoids the worst. The raw v1 captures were deleted after the cut (2026-12-01); `edit/cache/` still rebuilds the v1 cuts, but new in/out points need a fresh capture (10 to 21 min per aircraft).

### 8a. Arcade refresh (2026-12-17)

- `Content/GroundTruthData/Movies/wall_loop.mp4`: 60 s, 1,800 frames, 2560x1440 at 30 fps, H.264 High, yuv420p, fast start, no audio. The Wall supplies `mus_menu`.
- Gameplay and Hangar tiles come from the published Windows package `arcade-2026.12.15-1` (manifest `c9b8baa`, `dirty: true`), not a rebuild. The order is LANTERN in Manhattan, WREN in Zion, PETREL in Waimea, HALCYON in Lauterbrunnen and ANTIPODE at Jungfrau. Use `-ForceRes` with windowed capture and check the dimensions throughout each shot, not just the first frame.
- The New York and Matterhorn flyovers come from `UI/Clips`. The HALCYON sequence at 0:31-0:40 uses the separate `halcyon_rollout_silent.mp4` master (see [Arcade cutscenes, section 10](ARCADE_CUTSCENES.md)), cutting from the crew, engine and runway to a real gate pass.
- Only the recorded aircraft selector strip is composited over gameplay, between the tagline and PRESS START. Keep the logos, title, prompt, leaderboard, facts, credits and controls live. For review, use `-GTWallMovie=<file>` in the packaged game and watch through the sunset-to-globe loop and Start transition. The movie can start behind the initial loading screen, before the Wall input clock starts.

## 7. Open items for Jake (later)
- Music license/credit for the final loop once `mus_menu` is generated.
- Whether the wall loop and the trailer share one soundtrack.
- Copy for any text card (marketing review, as with the Site).
