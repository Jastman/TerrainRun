<#
  TERRAIN RUN ARCADE: build, cook and package the arcade game as its OWN executable.

  powershell -ExecutionPolicy Bypass -File windows\Build-Arcade.ps1

  Output (never the booth's GroundTruth.exe):
    Saved\Packaged\TerrainRun-ARCADE\Windows\TerrainRunARCADE.exe      (the exe to run; its game folder is GroundTruth\ beside it, as in every UE package)
  The booth keeps building the GroundTruth target with windows\Update-And-Build.ps1; the two never share an exe, a build folder, a process name or a Saved folder.

  Serialised: only one arcade build at a time (named mutex Global\TerrainRunARCADE-build; other sessions wait up to -LockWaitMinutes). Never builds while UnrealEditor
  or UnrealBuildTool is running, and wants 25 GiB free. Source edits while this runs end up in (or break) the build: coordinate before and during.
  Never prints or writes the Cesium ion token.
#>
[CmdletBinding()]
param(
  [string]$RepoRoot = "",
  [string]$UERoot = "",
  [int]$LockWaitMinutes = 90,
  [switch]$SkipEditorBuild
)
$ErrorActionPreference = "Stop"
if (-not $RepoRoot) {
  $scriptDir = if ($PSScriptRoot) { $PSScriptRoot } else { Split-Path -Parent $MyInvocation.MyCommand.Path }
  $RepoRoot = Split-Path -Parent $scriptDir
}
$MinFreeGiB = 25
$Target = "TerrainRunARCADE"
function Say($m) { Write-Host ("[{0}] {1}" -f (Get-Date -Format "HH:mm:ss"), $m) }
function Fail($m) { Write-Host "REFUSING: $m" -ForegroundColor Red; throw $m }

function Find-UE {
  if ($UERoot -and (Test-Path "$UERoot\Engine\Build\Build.version")) { return $UERoot }
  if ($env:UE_ROOT -and (Test-Path "$env:UE_ROOT\Engine\Build\Build.version")) { return $env:UE_ROOT }
  $reg = "HKLM:\SOFTWARE\EpicGames\Unreal Engine\5.8"
  if (Test-Path $reg) { $d = (Get-ItemProperty $reg).InstalledDirectory; if ($d -and (Test-Path "$d\Engine\Build\Build.version")) { return $d } }
  $def = "C:\Program Files\Epic Games\UE_5.8"
  if (Test-Path "$def\Engine\Build\Build.version") { return $def }
  Fail "Unreal Engine 5.8 not found (pass -UERoot or set UE_ROOT)."
}

$Proj = Join-Path $RepoRoot "Unreal\GroundTruth\GroundTruth.uproject"
if (-not (Test-Path $Proj)) { Fail "No GroundTruth.uproject under $RepoRoot" }
if (-not (Test-Path (Join-Path $RepoRoot "Unreal\GroundTruth\Source\TerrainRunARCADE.Target.cs"))) { Fail "TerrainRunARCADE.Target.cs is missing: this is not the arcade branch." }
$UE = Find-UE

# One arcade build at a time, across every session on this PC.
$mutex = New-Object System.Threading.Mutex($false, "Global\TerrainRunARCADE-build")
$held = $false
try {
  Say "Waiting for the arcade build lock (up to $LockWaitMinutes min) ..."
  try { $held = $mutex.WaitOne([TimeSpan]::FromMinutes($LockWaitMinutes)) } catch [System.Threading.AbandonedMutexException] { $held = $true }
  if (-not $held) { Fail "Another arcade build held the lock for $LockWaitMinutes minutes." }

  if (Get-Process UnrealEditor, UnrealBuildTool -ErrorAction SilentlyContinue) { Fail "UnrealEditor or UnrealBuildTool is running; close it or wait for it." }
  $free = [math]::Floor((Get-PSDrive -Name ($RepoRoot.Substring(0,1))).Free / 1GB)
  if ($free -lt $MinFreeGiB) { Fail "Only $free GiB free; need at least $MinFreeGiB GiB." }

  $logDir = Join-Path $RepoRoot "Saved\Logs\sync"; New-Item -ItemType Directory -Force $logDir | Out-Null
  $log = Join-Path $logDir ("arcade-build-{0}.log" -f (Get-Date -Format "yyyyMMdd-HHmmss"))
  Say "Log: $log"

  # The cook runs in the editor build; it is shared with the booth target and incremental.
  if (-not $SkipEditorBuild) {
    Say "Building GroundTruthEditor Win64 Development (for the cook) ..."
    & "$UE\Engine\Build\BatchFiles\Build.bat" GroundTruthEditor Win64 Development "-project=$Proj" -waitmutex 2>&1 | Tee-Object -FilePath $log | Out-Null
    if ($LASTEXITCODE -ne 0) { Write-Host "EDITOR BUILD FAILED. Last 40 lines:" -ForegroundColor Red; Get-Content $log -Tail 40; throw "editor build failed" }
  }

  $archive = Join-Path $RepoRoot "Saved\Packaged\ARCADE-archive"
  $final   = Join-Path $RepoRoot "Saved\Packaged\TerrainRun-ARCADE\Windows"
  # Stage outside the repo (OneDrive turns staged folders into read-only placeholders; see WINDOWS_FIXES.md).
  $stageDir = Join-Path $env:LOCALAPPDATA "TerrainRun\StagedArcade"
  Say "Cooking and packaging $Target (slow: the first build of a new target compiles the game and the Cesium plugin again) ..."
  & "$UE\Engine\Build\BatchFiles\RunUAT.bat" BuildCookRun "-project=$Proj" -noP4 -platform=Win64 -clientconfig=Development "-target=$Target" `
    -build -cook -stage -pak -archive "-archivedirectory=$archive" "-stagingdirectory=$stageDir" `
    "-map=GT_Petrel_Waimea+GT_Lantern_Zion+GT_Halcyon_WadiRum+GT_Lantern_Manhattan_OSM" -unattended -utf8output -nocompileeditor -NoHotReload 2>&1 | Tee-Object -FilePath $log -Append | Out-Null
  if ($LASTEXITCODE -ne 0) { Write-Host "PACKAGE FAILED. Last 40 lines of ${log}:" -ForegroundColor Red; Get-Content $log -Tail 40; throw "package failed" }

  $staged = Join-Path $archive "Windows"
  if (-not (Test-Path "$staged\$Target.exe")) { Write-Warning "No $Target.exe in $staged; check the log."; throw "no exe" }
  # version.json belongs to the release updater. Stamp the archive before mirroring it to the local package.
  $now = [DateTime]::UtcNow
  $stamp = [ordered]@{
    tag = "local-" + $now.ToString("yyyy.MM.dd-HHmmss", [Globalization.CultureInfo]::InvariantCulture)
    built_utc = $now.ToString("yyyy-MM-ddTHH:mm:ssZ", [Globalization.CultureInfo]::InvariantCulture)
  }
  $stamp | ConvertTo-Json | Set-Content -LiteralPath "$staged\arcade-build.json" -Encoding ASCII
  New-Item -ItemType Directory -Force $final | Out-Null
  # Replacing the exe needs the game not to be running: take the 'run' lock (windows\Run-ArcadeShots.ps1 holds it for a whole run) for the copy only.
  $runLock = New-Object System.Threading.Mutex($false, "Global\TerrainRunARCADE-run")
  $runHeld = $false
  try {
    Say "Waiting for any game run to finish before replacing the exe ..."
    try { $runHeld = $runLock.WaitOne([TimeSpan]::FromMinutes(30)) } catch [System.Threading.AbandonedMutexException] { $runHeld = $true }
    if (-not $runHeld) { throw "a game run held the 'run' lock for 30 minutes" }
    # /XD Saved keeps the arcade's own logs, high scores and stills; /XF keeps the tile cache between builds.
    robocopy $staged $final /MIR /XD Saved /XF cesium-request-cache.sqlite* /NFL /NDL /NJH /NJS /NP | Out-Null
    if ($LASTEXITCODE -ge 8) { throw "robocopy failed ($LASTEXITCODE)" }
    $global:LASTEXITCODE = 0
  }
  finally { if ($runHeld) { $runLock.ReleaseMutex() }; $runLock.Dispose() }

  $exe = Join-Path $final "$Target.exe"
  Say ("ARCADE BUILD OK: {0} ({1:N1} MB)" -f $exe, ((Get-Item $exe).Length / 1MB))
}
finally {
  if ($held) { $mutex.ReleaseMutex() }
  $mutex.Dispose()
}
