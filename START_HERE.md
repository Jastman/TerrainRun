# Terrain Run: build it on a Windows PC from this folder

This folder is a complete copy of the Terrain Run game (Unreal 5.8 + Cesium), taken from Jake's Mac on 2026-11-29.
`MIRROR_INFO.txt` names the Mac commit; the copy also has all the uncommitted work up to 2026-11-29 20:05 UTC (Lauterbrunnen HALCYON, keypad, brief, boost, afterburner, control surfaces, music hooks, QR uploader, new welcome screen).
**What changed and what is still unchecked: `Docs/Status/README.md`** (the detailed hand-over notes are next to it).
There is no git history and no GitHub needed: build it with the `-Offline` switch.
The Windows build has **never been run before**, so expect to fix a few things on the first build.

## 1. Jake: move it to the PC

1. Copy the whole `TerrainRun-PC` folder to the thumbstick (use an exFAT or NTFS stick; it is about 1 GB in many files).
2. On the PC, copy it to **`C:\TerrainRun`** (short path near the drive root: the Cesium plugin has very deep paths).
3. Do not copy any token onto the stick. You'll type the Cesium ion token on the PC (hidden input) in step 3 below.

## 2. Jake: install on the PC (once)

- **Unreal Engine 5.8.3** from the Epic Games Launcher.
- **Visual Studio 2022** with "Game development with C++", the .NET SDK component and the latest Windows 11 SDK.
- **Long paths** (admin PowerShell, then reboot):
  `Set-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control\FileSystem' LongPathsEnabled 1`
- **Claude Code** on the PC, opened in `C:\TerrainRun`.
- About **60 GB free** on C:.
- For the Recap QR uploader on booth days: `winget install Python.Python.3.12 Gyan.FFmpeg`, and the booth key from your password manager in `%USERPROFILE%\.config\groundtruth\booth_key`.

## 3. Jake: the Cesium ion token

Terrain, imagery and splat scenes stream from Jake's Cesium ion account. The token is not in this folder.
Run this in PowerShell in `C:\TerrainRun`, and paste the token at the hidden prompt (from your password manager):

```
powershell -ExecutionPolicy Bypass -File windows\Setup-TerrainRun.ps1 -Offline -PromptToken
```

It saves the token to `%USERPROFILE%\.config\groundtruth\cesium_ion_token` and `cesium_ion_splat_token`.
For the booth PC, use a read-only token scoped to the assets listed in `README.md` ("Cesium ion token"), not the broad development token.

## 4. What to tell Claude on the PC

Open Claude Code in `C:\TerrainRun` and paste:

> Read START_HERE.md, CLAUDE.md and Docs/Status/README.md. This folder came from a thumbstick, so there is no git. Run
> `windows\Setup-TerrainRun.ps1 -Offline` and fix anything it marks FIX (tell me what needs installing).
> Then run `windows\Update-And-Build.ps1 -Offline -Package` to build the editor and a packaged Windows game.
> If a build fails, read only the last 60 lines of the newest log in `Saved\Logs\sync\`, fix the first real error,
> and rebuild. Keep a list of every fix you make in `WINDOWS_FIXES.md` so it can be ported back to the Mac.
> When the package builds, tell me, and start it with `Unreal\GroundTruth\Scripts\booth_launch_win.ps1`.

## 5. Notes for Claude on the PC

- **Build commands** (PowerShell, in `C:\TerrainRun`, each after `powershell -ExecutionPolicy Bypass -File`):

  | Goal | Command |
  |---|---|
  | Machine check (no git) | `windows\Setup-TerrainRun.ps1 -Offline` |
  | Build the editor only | `windows\Update-And-Build.ps1 -Offline` |
  | Editor + packaged game | `windows\Update-And-Build.ps1 -Offline -Package` |
  | ...and launch it | add `-Launch` |
  | Zip the game for another PC | add `-Zip` |

- The packaged maps are `GT_Petrel_Waimea`, `GT_Lantern_Zion` and `GT_Halcyon_WadiRum` (that map now hosts the Lauterbrunnen HALCYON mission; missions are chosen at run time from `Config/missions.json`).
- The packaged game lands in `Saved\Packaged\GroundTruth-Win\Windows\GroundTruth.exe`. The first build is slow (the Cesium plugin compiles from source).
- `-Offline` was written on a Mac and never run; if PowerShell rejects it, fix the script and note it in `WINDOWS_FIXES.md`.
- No git here, so the "branch `windows/<topic>`" rule in `CLAUDE.md` becomes: record every change in `WINDOWS_FIXES.md` (file, what changed, why).
- The background music plays silence until Jake generates the four tracks (see `Docs/GroundTruth/MUSIC_PROMPTS.md` and `Docs/GroundTruth/AUDIO.md`). That is expected.
- Never print, log or copy the Cesium ion token. Never claim something looks or plays right without running it.
- Design docs: `Docs/GroundTruth/` (start at `BUILD.md` section 7 for Windows, 7a for packaging; `PLAN.md` is large: search it, don't read it whole).
