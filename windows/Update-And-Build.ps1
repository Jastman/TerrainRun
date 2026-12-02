<#
  Terrain Run (Windows): check the repo for updates, pull, and build the latest.
  UNVERIFIED: written on a Mac and never run on Windows. Expect to fix things on the first run.

  powershell -ExecutionPolicy Bypass -File windows\Update-And-Build.ps1                 # pull if newer, build the editor
  powershell -ExecutionPolicy Bypass -File windows\Update-And-Build.ps1 -Package        # also cook and package a play build
  powershell -ExecutionPolicy Bypass -File windows\Update-And-Build.ps1 -CheckOnly      # just say whether an update exists
  powershell -ExecutionPolicy Bypass -File windows\Update-And-Build.ps1 -WatchMinutes 30 -Package   # keep checking

  -Force      build even when nothing is new     -Launch  start the editor (or the packaged game with -Package) afterwards
  -Zip        zip the packaged build to Saved\Packaged\TerrainRun-Win-<commit>.zip (to hand to someone without Unreal)
  -Offline    build the folder as it is, with no git at all (a copy from a thumbstick, or GitHub unreachable). Implies -Force.

  Never discards local work: it refuses to pull when tracked files are modified, or when you are not on -Branch.
  Never prints or writes the Cesium ion token.
#>
[CmdletBinding()]
param(
  [string]$RepoRoot = "",
  [string]$UERoot = "",
  [string]$Branch = "main",
  [switch]$Force,
  [switch]$CheckOnly,
  [switch]$Package,
  [switch]$Zip,
  [switch]$Launch,
  [int]$WatchMinutes = 0,
  [switch]$Offline
)
$ErrorActionPreference = "Stop"
# [Gemini GEM-OPS] Resolve RepoRoot after param() so PowerShell 5.1 wrapped/-File invocations where $PSScriptRoot is empty inside param() still work.
if (-not $RepoRoot) {
  $scriptDir = if ($PSScriptRoot) { $PSScriptRoot } else { Split-Path -Parent $MyInvocation.MyCommand.Path }
  $RepoRoot = Split-Path -Parent $scriptDir
}
$MinFreeGiB = 25

function Say($m) { Write-Host ("[{0}] {1}" -f (Get-Date -Format "HH:mm:ss"), $m) }
function Short($c) { if (-not $c) { "never" } elseif ($c -like "offline-*" -or $c.Length -le 8) { $c } else { $c.Substring(0,8) } }
function Fail($m) { Write-Host "REFUSING: $m" -ForegroundColor Red; throw $m }

function Find-UE {
  if ($UERoot -and (Test-Path "$UERoot\Engine\Build\Build.version")) { return $UERoot }
  if ($env:UE_ROOT -and (Test-Path "$env:UE_ROOT\Engine\Build\Build.version")) { return $env:UE_ROOT }
  $reg = "HKLM:\SOFTWARE\EpicGames\Unreal Engine\5.8"
  if (Test-Path $reg) {
    $d = (Get-ItemProperty $reg).InstalledDirectory
    if ($d -and (Test-Path "$d\Engine\Build\Build.version")) { return $d }
  }
  $def = "C:\Program Files\Epic Games\UE_5.8"
  if (Test-Path "$def\Engine\Build\Build.version") { return $def }
  Fail "Unreal Engine 5.8 not found. Install 5.8.3 from the Epic Games Launcher, or pass -UERoot / set UE_ROOT."
}

function Invoke-Once {
  $Proj = Join-Path $RepoRoot "Unreal\GroundTruth\GroundTruth.uproject"
  if (-not (Test-Path $Proj)) { Fail "No GroundTruth.uproject under $RepoRoot (is this the Terrain Run clone?)" }
  $UE = Find-UE
  $ver = Get-Content "$UE\Engine\Build\Build.version" -Raw | ConvertFrom-Json
  Say ("Unreal {0}.{1}.{2} at {3}" -f $ver.MajorVersion, $ver.MinorVersion, $ver.PatchVersion, $UE)
  if ($ver.MajorVersion -ne 5 -or $ver.MinorVersion -ne 8) { Fail "Need UE 5.8.x" }
  if ($ver.PatchVersion -ne 3) { Write-Warning "Project was built on 5.8.3; you have 5.8.$($ver.PatchVersion). A mismatch rebuilds everything." }

  $stateFile = Join-Path $RepoRoot "Saved\terrainrun_build_state.json"
  New-Item -ItemType Directory -Force (Split-Path $stateFile) | Out-Null
  $state = if (Test-Path $stateFile) { Get-Content $stateFile -Raw | ConvertFrom-Json } else { $null }

  $lastBuilt = if ($state) { $state.lastBuiltCommit } else { "" }
  if ($Offline) {
    # No git: the folder is the source of truth. Name the build after the Mac commit in MIRROR_INFO.txt, else the time.
    $info = Join-Path $RepoRoot "MIRROR_INFO.txt"
    $local = if ((Test-Path $info) -and ((Get-Content $info -Raw) -match 'at ([0-9a-f]{7,40})')) { "offline-$($Matches[1])" } else { "offline-" + (Get-Date -Format "yyyyMMddHHmm") }
    $remote = $local; $cur = $Branch; $needPull = $false; $needBuild = $true
  } else {
  & git -C $RepoRoot fetch origin $Branch --quiet
  if ($LASTEXITCODE -ne 0) { Fail "git fetch failed (network or sign-in: run 'gh auth login'). To build this folder as it is, add -Offline." }
  $local  = (& git -C $RepoRoot rev-parse HEAD).Trim()
  $remote = (& git -C $RepoRoot rev-parse "origin/$Branch").Trim()
  $cur    = (& git -C $RepoRoot rev-parse --abbrev-ref HEAD).Trim()
  $needPull  = ($local -ne $remote)
  $needBuild = $Force -or $needPull -or ($lastBuilt -ne $remote) -or ($Package -and -not (Test-Path (Join-Path $RepoRoot "Saved\Packaged\GroundTruth-Win\Windows\GroundTruth.exe")) )
  }
  Say ("local {0}  remote {1}  last built {2}" -f (Short $local), (Short $remote), (Short $lastBuilt))
  if ($CheckOnly) { Say $(if ($needPull) { "UPDATE AVAILABLE" } elseif ($needBuild) { "up to date, but not built yet" } else { "up to date and built" }); return }
  if (-not $needBuild) { Say "Nothing new. (use -Force to rebuild)"; return }

  # Safety gates (same rules as the Mac side)
  if (Get-Process UnrealEditor, UnrealBuildTool -ErrorAction SilentlyContinue) { Say "UnrealEditor or UnrealBuildTool is running; skipping this round (close it, or retry)."; return }
  $free = [math]::Floor((Get-PSDrive -Name ($RepoRoot.Substring(0,1))).Free / 1GB)
  if ($free -lt $MinFreeGiB) { Fail "Only $free GiB free; need at least $MinFreeGiB GiB before a build." }

  if ($needPull) {
    if ($cur -ne $Branch) { Fail "You are on '$cur', not '$Branch'. Switch back (git switch $Branch) or build as-is with -Force." }
    if (& git -C $RepoRoot status --porcelain --untracked-files=no) { Fail "Tracked files are modified here. Commit or stash them first; this script never discards work." }
    Say "Pulling $Branch ..."
    & git -C $RepoRoot pull --ff-only origin $Branch
    if ($LASTEXITCODE -ne 0) { Fail "git pull --ff-only failed (diverged history?)." }
    & git -C $RepoRoot lfs pull
    if ($LASTEXITCODE -ne 0) { Fail "git lfs pull failed." }
  }

  $logDir = Join-Path $RepoRoot "Saved\Logs\sync"; New-Item -ItemType Directory -Force $logDir | Out-Null
  $stamp = Get-Date -Format "yyyyMMdd-HHmmss"
  $log = Join-Path $logDir "build-$stamp.log"
  $head = if ($Offline) { $local } else { (& git -C $RepoRoot rev-parse HEAD).Trim() }
  $ok = $false

  Say "Building GroundTruthEditor Win64 Development (log: $log) ..."
  & "$UE\Engine\Build\BatchFiles\Build.bat" GroundTruthEditor Win64 Development "-project=$Proj" -waitmutex 2>&1 | Tee-Object -FilePath $log | Out-Null
  if ($LASTEXITCODE -eq 0) {
    $ok = $true
    if ($Package) {
      Say "Cooking and packaging (slow) ..."
      $out = Join-Path $RepoRoot "Saved\Packaged"
      # WINDOWS-FIX: stage outside the repo. When the repo sits in OneDrive, OneDrive turns the staged folders into read-only cloud placeholders and
      # UAT then fails with "Failed to delete staging directory ... Access denied" on the next run. See WINDOWS_FIXES.md.
      $stageDir = Join-Path $env:LOCALAPPDATA "TerrainRun\Staged"
      & "$UE\Engine\Build\BatchFiles\RunUAT.bat" BuildCookRun "-project=$Proj" -noP4 -platform=Win64 -clientconfig=Development `
        -build -cook -stage -pak -archive "-archivedirectory=$out" "-stagingdirectory=$stageDir" `
        "-map=GT_Petrel_Waimea+GT_Lantern_Zion+GT_Halcyon_WadiRum+GT_Lantern_Manhattan_OSM" -unattended -utf8output -nocompileeditor -NoHotReload 2>&1 | Tee-Object -FilePath $log -Append | Out-Null
      if ($LASTEXITCODE -ne 0) { $ok = $false }
      else {
        # booth_launch_win.ps1 expects Saved\Packaged\GroundTruth-Win\Windows\GroundTruth.exe
        # WINDOWS-FIX: -archivedirectory puts the finished package in <out>\Windows; the old path (repo-root Saved\StagedBuilds) never exists
        # (UE stages under <project>\Saved\StagedBuilds). See WINDOWS_FIXES.md.
        $staged = Join-Path $out "Windows"
        $final  = Join-Path $out "GroundTruth-Win\Windows"
        if (Test-Path "$staged\GroundTruth.exe") {
          # WINDOWS-FIX 2026-11-29: /XD Saved. A plain /MIR deleted the packaged game's own data on every package: GroundTruth\Saved holds the leaderboard
          # (Leaderboard\*.tsv), the flight records the Recap QR looks up, the logs and the screenshots. /XD also protects the destination's Saved from the purge.
          # [Gemini GEM-OPS] Also exclude cesium-request-cache.sqlite* so /MIR never wipes cached tile DBs in the packaged folder.
          robocopy $staged $final /MIR /XD Saved /XF cesium-request-cache.sqlite* /NFL /NDL /NJH /NJS /NP | Out-Null
          if ($LASTEXITCODE -ge 8) { $ok = $false } else { $global:LASTEXITCODE = 0 }
        } else { Write-Warning "No GroundTruth.exe in $staged; check the log."; $ok = $false }
      }
    }
  }

  @{ lastBuiltCommit = $(if ($ok) { $head } else { $lastBuilt }); lastAttemptCommit = $head; lastAttemptOk = $ok; at = (Get-Date).ToString("o"); log = $log } |
    ConvertTo-Json | Set-Content $stateFile
  if (-not $ok) {
    Write-Host "BUILD FAILED. Last 40 lines of $log :" -ForegroundColor Red
    Get-Content $log -Tail 40
    throw "build failed"
  }
  Say ("BUILD OK at commit {0}" -f (Short $head))

  if ($Package -and $Zip) {
    $zip = Join-Path $RepoRoot ("Saved\Packaged\TerrainRun-Win-{0}.zip" -f (Short $head))
    Say "Zipping to $zip (excluding *.pdb) ..."
    # [Gemini GEM-OPS] Exclude *.pdb at any depth (saves ~569 MB) via ZipArchive while preserving relative folder layout.
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    if (Test-Path $zip) { Remove-Item $zip -Force }
    $srcRoot = (Resolve-Path (Join-Path $RepoRoot "Saved\Packaged\GroundTruth-Win\Windows")).Path.TrimEnd('\')
    $archive = [System.IO.Compression.ZipFile]::Open($zip, [System.IO.Compression.ZipArchiveMode]::Create)
    try {
      Get-ChildItem -Path $srcRoot -Recurse -File | Where-Object { $_.Extension -ne ".pdb" } | ForEach-Object {
        $rel = $_.FullName.Substring($srcRoot.Length + 1).Replace('\', '/')
        [System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, $_.FullName, $rel, [System.IO.Compression.CompressionLevel]::Optimal) | Out-Null
      }
    } finally {
      $archive.Dispose()
    }
    Say "Zip ready. (It does not contain the Cesium ion token; the recipient needs their own, see README.)"
  }
  if ($Launch) {
    if ($Package) { & (Join-Path $RepoRoot "Unreal\GroundTruth\Scripts\booth_launch_win.ps1") }
    else { Start-Process "$UE\Engine\Binaries\Win64\UnrealEditor.exe" -ArgumentList "`"$Proj`"" }
  }
}

do {
  try { Invoke-Once } catch { Write-Host $_.Exception.Message -ForegroundColor Red; if ($WatchMinutes -le 0) { exit 1 } }
  if ($WatchMinutes -gt 0) { Say "Next check in $WatchMinutes min (Ctrl+C to stop)"; Start-Sleep -Seconds ($WatchMinutes * 60) }
} while ($WatchMinutes -gt 0)
