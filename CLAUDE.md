# Terrain Run: Windows build repo (instructions for Claude Code)

This repo is a one-way **mirror** of Jake's Mac monorepo (`Unreal/GroundTruth`, `Docs/GroundTruth`). Unreal 5.8.3 + Cesium. Public title TERRAIN RUN; internal name GroundTruth. `MIRROR_INFO.txt` says which Mac commit was mirrored.

## "Build this for Windows" on a folder with no `.git` (copied from a thumbstick)
Do section 4 of `START_HERE.md` end to end: `windows\Setup-TerrainRun.ps1 -Offline`, get every `FIX` cleared (install what you can with winget; tell the user exactly what they must install themselves, e.g. Unreal 5.8.3 from the Epic launcher), check the token files exist (never read them; if missing, ask the user to run `windows\Setup-TerrainRun.ps1 -Offline -PromptToken` themselves), then `windows\Update-And-Build.ps1 -Offline -Package`, fix build errors, log every change in `WINDOWS_FIXES.md`, and launch with `Unreal\GroundTruth\Scripts\booth_launch_win.ps1`.

## The usual task: "update and build the latest"
1. `powershell -ExecutionPolicy Bypass -File windows\Update-And-Build.ps1` (add `-Package` for a playable build, `-Launch` to open it, `-CheckOnly` to just look).
2. On failure, read only `Get-Content <log> -Tail 60` (logs are in `Saved\Logs\sync\`; never read a whole UE log) and report the first real error with file:line and the likely cause.
3. **No `.git` folder here (a copy from a thumbstick)?** Read `START_HERE.md` if present, add `-Offline` to both scripts, and log every change you make in `WINDOWS_FIXES.md` instead of a branch.
4. First time on this PC: `windows\Setup-TerrainRun.ps1` and fix what it marks `FIX`. The Windows path has never been run; expect first-run problems (toolchain version, long paths, missing LFS files, Windows-only compile errors).

## Hard rules
- `main` is a mirror. Do not commit to `main` or push to `main`. If a Windows-only fix is needed, make it on a branch `windows/<topic>`, keep it small, and tell the user so it can be ported back to the Mac monorepo. No commit, push, branch push, delete or force-push without the user's explicit yes in chat.
- Never run builds while `UnrealEditor` or `UnrealBuildTool` is running, and keep 25 GiB free on the drive (tell the user below 30).
- The Cesium ion token (`%USERPROFILE%\.config\groundtruth\cesium_ion_token` or `CESIUM_ION_TOKEN`): never print, log, commit or paste it. Do not ask the user to paste it into chat; `Setup-TerrainRun.ps1 -PromptToken` takes it with hidden input.
- Never edit `.uasset` / `.umap` by hand. Do not tidy, reformat or delete files you did not create.
- Google Photorealistic 3D Tiles are picture only (never for flight, collision or the radar floor). Flight rules are in `Docs/GroundTruth/FLIGHT.md`: read it before touching anything under `Unreal/GroundTruth/Source/GroundTruth/Flight`.
- Never claim a visual or gameplay result from source or a log alone; say what was and was not run.

## Where things are
- Plan and decisions: `Docs/GroundTruth/PLAN.md` (large: grep, then read a range). Build notes: `Docs/GroundTruth/BUILD.md` section 7 (Windows) and 7a (packaging).
- Game code: `Unreal/GroundTruth/Source/GroundTruth`. Scripts: `Unreal/GroundTruth/Scripts`. Radar-floor tools and tests: `Unreal/GroundTruth/Tools/radar_floor`.
- Cesium plugin (patched copy, prebuilt native libs in Git LFS): `Unreal/GroundTruth/Plugins/CesiumForUnreal`.
- Keep sessions short: one task, then stop. Do not read big docs whole.
