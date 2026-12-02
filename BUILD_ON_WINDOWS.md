# Terrain Run (Unreal Engine 5.8, Cesium)

I/ITSEC 2026 booth demo: fly a fictional low-observable aircraft through real-world terrain (Cesium) that masks a synthetic radar floor.
This repo is a **mirror** of the development tree on Jake's Mac. `main` is updated from the Mac; the Windows build is produced from it here.
Internal project and code name: `GroundTruth` (`Unreal/GroundTruth`). Design docs: `Docs/GroundTruth/` (start at `PLAN.md`, `BUILD.md`).

> Status: the Windows path below has been written but **never run on Windows**. Expect to fix things on the first build and report them (see `CLAUDE.md`).

## Get it on a Windows PC

You need: Windows 10/11 x64, about 60 GB free, a GitHub account with access to this repo, and Epic and Visual Studio installs below.

1. Install tools (PowerShell):
   ```
   winget install Git.Git GitHub.GitLFS GitHub.cli
   git lfs install
   ```
   Install **Unreal Engine 5.8.3** from the Epic Games Launcher, and **Visual Studio 2022** with "Game development with C++", the .NET SDK component and the latest Windows 11 SDK (see Epic's UE 5.8 "Setting Up Visual Studio" page for exact versions).
2. Turn on Windows long paths once (admin PowerShell), then reboot: `Set-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control\FileSystem' LongPathsEnabled 1`
3. Clone near the drive root (the Cesium plugin has deep paths; the clone pulls about 1 GB of Git LFS files):
   ```
   gh auth login
   gh repo clone Jastman/TerrainRun C:\TerrainRun
   cd C:\TerrainRun
   ```
4. Check the machine and store your Cesium ion token (hidden input, kept outside the repo):
   ```
   powershell -ExecutionPolicy Bypass -File windows\Setup-TerrainRun.ps1 -PromptToken
   ```
   Fix anything it marks `FIX`, then run it again until it is clean.
5. Pull, build and open the latest:
   ```
   powershell -ExecutionPolicy Bypass -File windows\Update-And-Build.ps1 -Launch
   ```
   The first build takes a long time (the Cesium plugin compiles). Later runs only rebuild what changed.

## Keeping the PC in sync with the Mac

`windows\Update-And-Build.ps1` fetches `origin/main`, fast-forwards, pulls LFS files, builds `GroundTruthEditor Win64 Development`, and remembers the commit it built (`Saved\terrainrun_build_state.json`).

| Goal | Command (after `powershell -ExecutionPolicy Bypass -File`) |
|---|---|
| Is there an update? | `windows\Update-And-Build.ps1 -CheckOnly` |
| Update and build the editor | `windows\Update-And-Build.ps1` |
| Update, build and make a playable packaged build | `windows\Update-And-Build.ps1 -Package -Launch` |
| Keep checking every 30 min and rebuild on change | `windows\Update-And-Build.ps1 -Package -WatchMinutes 30` |
| Zip the packaged build for someone without Unreal | `windows\Update-And-Build.ps1 -Package -Zip` |
| Rebuild the same commit | add `-Force` |

It skips a round if `UnrealEditor` or `UnrealBuildTool` is running, refuses below 25 GiB free, and never discards local changes (it refuses to pull if tracked files are modified or you are not on `main`). Logs: `Saved\Logs\sync\`.
The packaged game is `Saved\Packaged\GroundTruth-Win\Windows\GroundTruth.exe`; start it with `Unreal\GroundTruth\Scripts\booth_launch_win.ps1`.
That launcher also starts the flight uploader that makes the Recap QR work (`Unreal\GroundTruth\Tools\followup\booth_followup.py`). Before a booth day: `winget install Python.Python.3.12 Gyan.FFmpeg` (open a new PowerShell afterwards), and put the booth key Jake gives you (password manager) in `%USERPROFILE%\.config\groundtruth\booth_key`. The launcher warns if any of these is missing. Uploader log: `%LOCALAPPDATA%\TerrainRun\booth_followup.log`.

## Cesium ion token (important)

The terrain, aircraft imagery and splat scenes stream from Jake's Cesium ion account, so **a token from your own free ion account will not load them**. Ask Jake for the read-only Terrain Run token (shared through a password manager, never email or chat history). One token covers everything. Jake creates it in Cesium ion (Access Tokens) as read-only (`assets:read` only, no write or account scopes) and limits it to these assets: 1 (Cesium World Terrain), 2 (Bing Maps Aerial), 3954 (Sentinel-2), 2275207 (Google Photorealistic 3D Tiles) and the splat scenes 6153019, 6153020, 6153023, 6153024, 6153034, 6153038, 6153042, 6153046, 6153528, 6153534, 6153538, 6153542.
The token is never committed. `Setup-TerrainRun.ps1 -PromptToken` saves it to `%USERPROFILE%\.config\groundtruth\cesium_ion_token` and `cesium_ion_splat_token` (the splat scenes read the second one), or set the `CESIUM_ION_TOKEN` and `GT_SPLAT_ION_TOKEN` environment variables. It is read when the game or editor starts.

## For the Mac side (Jake)

Keep working in the monorepo (`Unreal/GroundTruth`). To publish to this repo:
```
Tools/terrainrun/publish_mirror.sh            # dry run
Tools/terrainrun/publish_mirror.sh --apply    # copy, stamp MIRROR_INFO.txt, token scan
cd ~/Developer/projects/TerrainRun && git status --short | head -40   # review, then commit and push with your say-so
```
The mirror is one-way. Windows fixes land on `windows/*` branches here; port them back into the monorepo by hand before the next publish, or the next publish will overwrite them.
