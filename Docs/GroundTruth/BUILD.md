# Ground Truth: build and open (Mac and Windows)

Owner: WS1 `gt-skeleton`. Status 2026-11-09: skeleton, config and copy script are written and the copy script has had a DRY RUN only. Nothing here has been built or opened in Unreal. Every command below is untested until the orchestrator runs it; the "Verified" and "Not verified" lists at the end say exactly what was and was not run.

Rules that apply to every step: the old project `Unreal/DroneProtectFOB` is read-only (Copilot edits it live); no builds or editor launches while Copilot or another session is building; check free disk first; delete nothing without Jake's yes; no credential goes into any file in the repo.

## 1. What is in `Unreal/GroundTruth`

| Path | What |
|---|---|
| `GroundTruth.uproject` | UE 5.8 (`EngineAssociation` 5.8), module `GroundTruth`, plugins: CesiumForUnreal, EnhancedInput, Niagara, PythonScriptPlugin (editor only), EditorScriptingUtilities (editor only). Cesium's own dependencies (SunPosition, Water) are pulled in by its `.uplugin`. |
| `Config/Default*.ini` | Renderer and platform settings carried from the old project (SM6 on Metal and D3D12). No credentials. No default map or game mode yet. Python remote execution is off (the old project bound it to 0.0.0.0). |
| `Source/GroundTruth/GroundTruth.{Build.cs,cpp,h}` | Primary game module. `StartupModule` sets the Cesium ion token in memory only (section 5). |
| `Source/GroundTruth.Target.cs`, `GroundTruthEditor.Target.cs` | Game and Editor targets (`BuildSettingsVersion.V7`, `Unreal5_8`, same as the old project). |
| `Plugins/CesiumForUnreal` | Created by the copy script (section 3); absent until `--apply` is run. |
| `Scripts/copy_from_fob.py`, `Scripts/setup_project.py` | The plugin copy and a preflight wrapper. |
| `.gitignore` | Covers `Saved/`, `Intermediate/`, `Binaries/`, `DerivedDataCache/`, IDE files, token files and `Config/Private/`. Applies inside this folder only. |

Module dependencies (`GroundTruth.Build.cs`), public: Core, CoreUObject, Engine, PhysicsCore, InputCore, EnhancedInput, UMG, Slate, SlateCore, CesiumRuntime, Niagara, HTTP, Json, JsonUtilities, RenderCore, RHI, DeveloperSettings, CinematicCamera, ApplicationCore; private: AudioExtensions, Projects, ImageWrapper. This is the old project's list plus DeveloperSettings, CinematicCamera, ApplicationCore, Projects and ImageWrapper (all verified to exist as modules in the installed UE 5.8.3 source tree). Editor-only modules are not listed. WS3 to WS14 request further modules through the orchestrator.

Note for WS3: a plain-C++ test module under `Source/GroundTruthTests/` is fine, but if it contains a `*.Build.cs`, UnrealBuildTool will see it as a module. It is only built if a target lists it in `ExtraModuleNames`, which none does.

## 2. Preflight: disk, processes, engine

```
# Mac
df -h /Users/jake.steinerman/Developer
ps -axo pid,comm,args | grep -E "UnrealEditor|UnrealBuildTool|dotnet.*Build" | grep -v grep     # must print nothing relevant
cat "/Users/Shared/Epic Games/UE_5.8/Engine/Build/Build.version"                                # PatchVersion 3 for UE 5.8.3
```

```
# Windows (PowerShell)
Get-PSDrive C | Select-Object Used, Free
Get-Process UnrealEditor, UnrealBuildTool, dotnet, MSBuild -ErrorAction SilentlyContinue         # must print nothing relevant
Get-Content "C:\Program Files\Epic Games\UE_5.8\Engine\Build\Build.version"
```

Disk thresholds (PLAN 9.7): `--apply` refuses unless free space after the copy stays above 25 GiB; tell Jake before free space falls below about 20 GiB. A first build adds several GB of `Intermediate/` and `Binaries/`.

`Scripts/setup_project.py` does these checks and then runs the copy script (dry run unless `--apply`):

```
python3 /Users/jake.steinerman/Developer/projects/IITSEC-DroneProtectFOB-Unreal/Unreal/GroundTruth/Scripts/setup_project.py
```

## 3. Copy the plugin (one command)

The copy is a plain file copy of the old WORKING TREE of `Unreal/DroneProtectFOB/Plugins/CesiumForUnreal`, never git, because the tree carries uncommitted patches and untracked files that a git-based copy drops. `Binaries/` and `Intermediate/` are excluded (prebuilt binaries are keyed to the old project; the plugin is rebuilt here). `Saved/` and credential-looking files are excluded and never read. Plan from the dry run on 2026-11-09:

- 3,382 files, 1,232,676,095 bytes (1.15 GiB, 1.233 GB decimal). Of that, `Source/ThirdParty/lib` is about 1.13 GiB: Windows 615 MiB, Android 328 MiB, Darwin 99 MiB, Linux 68 MiB, iOS 45 MiB. Everything else is about 20 MiB.
- Excluded directories present in the source: `Binaries` (683 MB) and `Intermediate` (3.7 GB). No credential-looking files and no symlinks were found.
- The manifest of paths, sizes and SHA-256 is `Docs/GroundTruth/COPY_MANIFEST.json` (the file currently holds the dry-run plan with status `dry-run-plan (NOT copied)`; `--apply` overwrites it with status `applied`). It includes the 14 uncommitted patch files (8 modified, 6 untracked) in `Source/CesiumRuntime`, which Copilot may still be editing: re-run the dry run immediately before `--apply` and compare `tree_sha256`.

```
# Dry run (writes nothing; safe any time)
python3 /Users/jake.steinerman/Developer/projects/IITSEC-DroneProtectFOB-Unreal/Unreal/GroundTruth/Scripts/copy_from_fob.py
python3 .../copy_from_fob.py --list                      # every path and size
python3 .../copy_from_fob.py --hash --write-manifest     # dry run that also hashes and writes the plan manifest

# Real copy: orchestrator only, after reviewing the dry run, with no Unreal build running
python3 .../copy_from_fob.py --apply
python3 .../copy_from_fob.py --apply --exclude-lib-platforms Android,iOS,Linux   # saves about 440 MiB; Mac and Windows builds read only their own lib folder
python3 .../copy_from_fob.py --self-test                 # unit tests (temp directories only)
```

`--apply` prints `df -h` before and after, refuses if free space after the copy would be below 25 GiB (`--i-accept-low-disk` exists for Jake's own use), is idempotent (identical files are skipped, changed files re-copied), verifies each file by SHA-256 after copying, never deletes anything and refuses any destination outside `Unreal/GroundTruth`.

## 4. cesium-native and plugin version (recorded 2026-11-09, read from the old working tree)

- Plugin: Cesium for Unreal `VersionName` 2.31.0 (`Version` 97), `EngineVersion` 5.8.0, from `CesiumForUnreal.uplugin`.
- cesium-native: `ThirdParty.json` lists it only as version "Latest" (Apache 2.0), which pins nothing. `CHANGES.md` for v2.31.0 (2026-11-02) states the release "updates cesium-native from v0.65.0 to v0.66.0", so the bundled prebuilt cesium-native is v0.66.0 according to the changelog. I did not confirm it from the binaries (the headers and `cesium-nativeConfig.cmake` carry no version string).
- Other `ThirdParty.json` entries: Font Awesome Icons (CC BY 4.0; see `Content/FontAwesome/attribution.txt`), MikkTSpace (Zlib), HTML Tidy (HTML Tidy License). Carry these into `ATTRIBUTION.md` (WS12).
- The old tree has local patches (credit, observed asset accessor, offline policy and tests; 14 files uncommitted at the time of writing, see the manifest). The copy is a snapshot; it will not follow later changes in the old project.

## 5. Cesium ion token (never in a file in the repo)

The project contains no token. At startup the `GroundTruth` module sets the default ion server's runtime token from, in order:

1. the environment variable `CESIUM_ION_TOKEN` of the launching process, else
2. the gitignored file `Config/Private/cesium_ion_token.txt` (one line), which Jake supplies.

The value is held in memory only, never logged, and never written to an asset. It is skipped in commandlets (a cook must not bake it into assets) and with `-GTForceOffline`. The authoring token at `/Users/jake.steinerman/.config/groundtruth/cesium_ion_token` is for the offline downloader scripts only; the shipped build uses a separate restricted read-only token. Example for one editor session (the token comes from the user's own shell, not from this repo):

```
CESIUM_ION_TOKEN="$(cat /Users/jake.steinerman/.config/groundtruth/cesium_ion_token)" "$UE/Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor" "$PROJ"   # Jake or the orchestrator runs this; sessions do not
```

### 5a. Bing Maps basemap for the minimap and Recap map (added 2026-11-18)

`UI/GTUIBingBasemap.cpp` fetches Bing Maps Aerial (Cesium ion asset 2) at run time for each real mission's map extent and draws it under the Fly minimap and the Recap/Debrief map. It reads the same runtime token as section 5 (env, else the private file), sends it only as an `Authorization` header to `api.cesium.com`, and never logs or stores it or any URL. The composed image lives in memory for the session only (nothing is cached on disk). With no token, no network, or ion refusing the asset, the baked EOX Sentinel-2 map (PETREL only) or the vector-only map stays.

Terms to confirm before the booth (read from Cesium's public pages 2026-11-18; Jake or Cesium legal should confirm, I am not a lawyer):
- Bing assets from ion may only be used to access and display maps; no tracking, fleet or routing use. Fine for a minimap.
- Bing assets may not be combined with non-Bing maps or imagery, **including Google Photorealistic 3D Tiles** (cesium.com/platform/cesium-ion/content/bing-maps-imagery, content-usage-and-attribution-guide). The Fly screen shows the Bing minimap over a Google-tiles scene. Whether a 2D HUD inset counts as "combining" is a question for Cesium; if the answer is yes, switch the minimap back to the baked or vector map.
- Bing requires its logo and data-supplier credit on screen. The map shows a text credit ("Bing Maps © Microsoft", full supplier line on the Recap map); the Bing logo image is NOT drawn yet. Add it (Bing metadata `brandLogoUri`) if Cesium confirms Bing stays.
- Microsoft closed standard Bing accounts on 2025-06-30; Cesium serves it as an enterprise customer, latest end date 2028-06-30. Check the ion account still lists asset 2 before the show.

## 6. Open and build on Mac (UE 5.8.3 at `/Users/Shared/Epic Games/UE_5.8`)

Run after section 2 is clean and section 3 `--apply` has been done. The first build compiles the Cesium plugin from source (its `Binaries/` are not copied) and takes several minutes.

```
UE="/Users/Shared/Epic Games/UE_5.8"
PROJ=/Users/jake.steinerman/Developer/projects/IITSEC-DroneProtectFOB-Unreal/Unreal/GroundTruth/GroundTruth.uproject

# Build the editor target
"$UE/Engine/Build/BatchFiles/Mac/Build.sh" GroundTruthEditor Mac Development -project="$PROJ" -waitmutex

# Open the project in the editor (run the binary directly: apps started with `open` do not inherit the shell's CESIUM_ION_TOKEN)
"$UE/Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor" "$PROJ"
```

The editor offers to build missing modules if the build step is skipped. Xcode 26.4.1 is installed on this Mac; UE 5.8's supported Xcode range was not checked.

Expected on first open: the Cesium plugin loads (Cesium panel in the editor), an empty level, no ion errors if a token is supplied. Streaming Cesium World Terrain into an empty level is the WS1 acceptance test and has not been run.

## 7. Windows (UNVERIFIED: none of this was run; this Mac cannot check it)

The project must build on Mac and Windows (decision n, four machines). Intended path:

1. Install Unreal Engine 5.8.3 with the Epic Games Launcher (default `C:\Program Files\Epic Games\UE_5.8`). Match 5.8.3; a 5.8.x mismatch rebuilds everything.
2. Install Visual Studio 2022 with the "Game development with C++" workload, the .NET SDK component and the latest Windows 10/11 SDK. The exact MSVC toolset UE 5.8.3 requires was not checked (Epic's UE 5.8 "Setting Up Visual Studio" page lists it); install what that page lists.
3. Long paths: turn on `LongPathsEnabled` (registry or group policy) and keep the repo checkout near the drive root; the Cesium plugin has deep include paths. Unverified whether this project hits the 260 character limit.
4. Get the plugin into `Unreal\GroundTruth\Plugins\CesiumForUnreal`. Two options, both unverified:
   - Copy the finished `Plugins\CesiumForUnreal` folder from the Mac (without `Binaries\` and `Intermediate\`) or from the repo once it is committed with its LFS files. Recommended, because the copy script reads the old project's working tree, and a fresh Windows clone will NOT contain the uncommitted patches in the old plugin unless Jake commits them.
   - Or, on a machine that has the old working tree, run `py -3 Unreal\GroundTruth\Scripts\copy_from_fob.py --apply --exclude-lib-platforms Android,iOS,Linux,Darwin` (the script uses `pathlib` and `shutil` only; Python 3.9+).
5. Build and open (PowerShell):
   ```
   $UE = "C:\Program Files\Epic Games\UE_5.8"
   $PROJ = "<repo>\Unreal\GroundTruth\GroundTruth.uproject"
   & "$UE\Engine\Build\BatchFiles\Build.bat" GroundTruthEditor Win64 Development -project="$PROJ" -waitmutex
   & "$UE\Engine\Binaries\Win64\UnrealEditor.exe" "$PROJ"
   ```
   Or right-click the `.uproject` and choose "Generate Visual Studio project files", then build from Visual Studio.
6. The prebuilt cesium-native libraries for Windows (`Source/ThirdParty/lib/Windows-AMD64-Release`, 615 MiB) are in the copy; the plugin module itself is compiled by UBT, as on Mac.
7. D3D12 SM6 is configured in `DefaultEngine.ini`. Whether the weakest of the four machines supports SM6 and Nanite is for WS17 to measure (decision n); do not assume it.

### 7a. Packaged booth builds (Mac done 2026-11-18; Windows NOT run)
Command (Mac; same on Windows with `-platform=Win64` and `RunUAT.bat`; run from `Unreal/GroundTruth`):
```
RunUAT.sh BuildCookRun -project="$PWD/GroundTruth.uproject" -noP4 -platform=Mac -clientconfig=Development -build -cook -stage -pak -archive -archivedirectory="$PWD/Saved/Packaged" -map=GT_Petrel_Waimea+GT_Lantern_Zion+GT_Halcyon_WadiRum -unattended -utf8output -nocompileeditor -NoHotReload
```
- The `-archive` dir holds only the bare shell on Mac. The real build is `Saved/StagedBuilds/<Mac|Windows>`; copy that folder to `Saved/Packaged/GroundTruth-<Mac|Win>` and run from there.
- `Config/missions.json` and `Config/splat_targets.json` are staged through `RuntimeDependencies` in `GroundTruth.Build.cs` (not by `DefaultGame.ini`). Without them the app shows "The mission could not be loaded." Never stage `Config/Private`.
- The token is supplied at run time: `Scripts/booth_launch_mac.sh` or `Scripts/booth_launch_win.ps1` (both read `CESIUM_ION_TOKEN` or `~/.config/groundtruth/cesium_ion_token`).
- Mac: the packaged app is sandboxed; its log is `~/Library/Containers/com.YourCompany.GroundTruth/Data/Library/Logs/GroundTruth/GroundTruth.log`.
- Windows needs a Windows machine with the section 7 setup. Expect to fix things on the first run.

## 8. Rollback

Everything created by this workstream lives in `Unreal/GroundTruth/` plus two files in `Docs/GroundTruth/` (`BUILD.md`, `COPY_MANIFEST.json`). To roll back, delete the folder `Unreal/GroundTruth` (and the manifest, if wanted). Deleting needs Jake's yes (PLAN rule 3); no step in this workflow touches or removes anything in `Unreal/DroneProtectFOB`, so the old booth build is unaffected either way. Other workstreams also write into `Unreal/GroundTruth`; deleting the folder removes their work as well, so check with the orchestrator first. To undo only the plugin copy, delete `Unreal/GroundTruth/Plugins`.

## 9. Verified and not verified (2026-11-09)

Verified by running it:
- `copy_from_fob.py --self-test`: 10 tests pass (excludes `Saved/`, `Binaries/`, `Intermediate/`, `DerivedDataCache/` and token files; never lists or opens excluded folders; refuses an out-of-tree destination, a `..` escape, the project root, the source tree and a symlinked destination; refuses a manifest path outside `Unreal/GroundTruth` and `Docs/GroundTruth`; dry run writes nothing; apply copies, hashes, is idempotent and deletes nothing; the 25 GiB guard blocks and the override allows; source symlinks are skipped). The tests were also checked by mutation: removing the `Saved` exclusion or the destination check makes them fail.
- Dry run against the real old tree: 3,382 files, 1,232,676,095 bytes, matching an independent `find` count of 3,382 files outside `Binaries/` and `Intermediate/`.
- `setup_project.py` preflight (dry mode) passes on this Mac: UE 5.8.3 found, 50.4 GiB free, no editor or build processes running, `.uproject` parses, no credential-shaped strings in the files WS1 owns.
- Module names in `GroundTruth.Build.cs` exist in the installed UE 5.8.3 source; `UCesiumIonServer::GetDefaultServer` and `SetRuntimeIonAccessToken` exist in the copied plugin version.

Not verified:
- Any build, editor launch, plugin load or Cesium World Terrain stream (not allowed for this session; the orchestrator runs them).
- That `GroundTruth.cpp` and `GroundTruth.Build.cs` compile (written by analogy with the old, compiling `DroneProtectFOB` module; never compiled).
- `--apply` (never run by design): the real copy, its manifest and its disk guard against the real disk are only covered by temp-directory tests.
- Everything in section 7 (Windows), including the toolchain versions, long paths and the LFS or commit question.
- Whether UE 5.8.3 accepts every key in `Config/Default*.ini` without warnings, and the Xcode version range.
