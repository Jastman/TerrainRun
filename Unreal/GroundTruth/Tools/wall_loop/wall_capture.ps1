<#
Wall loop capture (Docs/GroundTruth/WALL_LOOP.md section 6): one deterministic autopilot visit of the packaged game per mission, every frame saved.

  powershell -ExecutionPolicy Bypass -File wall_capture.ps1 -Mission vr_petrel_kauai_waimea [-Res 3840x2160] [-Fps 30] [-ExtraArgs "-GTAutopilotHug=30"]

Writes Saved\GroundTruth\WallCapture\<stamp>_<mission>\ under the repo root: frames\f_NNNNNN.png, frames.csv, events.jsonl, capture.json and the game log.
Uses -GTWallCapture (Flow/GTWallCapture.h), which needs -dumpmovie. The Cesium tokens are put into the child process only and never printed.
Do not run while another GroundTruth.exe, UnrealEditor or UnrealBuildTool is running (CLAUDE.md), and keep 25 GiB free (4K PNG frames are about 10 MB each).
#>
param(
  [Parameter(Mandatory = $true)][string]$Mission,
  [string]$Res = "2560x1440",
  [int]$Fps = 30,
  [string]$States = "",
  [string]$Fpv = "",
  [string]$ExtraArgs = "",
  [switch]$OffScreen,
  [string]$RepoRoot = ""
)
$ErrorActionPreference = "Stop"
if (-not $RepoRoot) { $RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..\..")).Path }
$game = Join-Path $RepoRoot "Saved\Packaged\GroundTruth-Win\Windows"
$exe = Join-Path $game "GroundTruth\Binaries\Win64\GroundTruth.exe"
if (-not (Test-Path $exe)) { throw "No packaged game at $exe (run windows\Update-And-Build.ps1 -Offline -Package)" }
$busy = Get-Process GroundTruth, UnrealEditor, UnrealBuildTool -ErrorAction SilentlyContinue
if ($busy) { throw "Busy: $($busy.Name -join ', ') running; capture needs the machine to itself." }
$free = (Get-PSDrive ((Split-Path -Qualifier $RepoRoot).TrimEnd(':'))).Free / 1GB
if ($free -lt 60) { throw ("Only {0:N0} GiB free; a 4K capture needs about 30-50 GiB and 25 must stay free." -f $free) }

$missions = Get-Content (Join-Path $RepoRoot "Unreal\GroundTruth\Config\missions.json") -Raw -Encoding UTF8 | ConvertFrom-Json
$m = $missions.missions | Where-Object { $_.mission_id -eq $Mission }
if (-not $m) { throw "Unknown mission $Mission" }
$map = if ($m.map) { $m.map } else { "/Game/GroundTruth/Maps/GT_Halcyon_WadiRum" }
$aircraft = $m.aircraft_id

$stamp = Get-Date -Format "yyyyMMdd-HHmmss"
$out = Join-Path $RepoRoot "Saved\GroundTruth\WallCapture\${stamp}_$Mission"
New-Item -ItemType Directory -Force $out | Out-Null
$w, $h = $Res.Split("x")
$gameArgs = @("GroundTruth", "`"$map`?game=/Script/GroundTruth.GTGreyboxGameMode`"",
  "-GTMission=$Mission", "-GTFinished=$aircraft", "-GTFlowAutopilot", "-GTFlowQuit", "-GTFlowVisits=1", "-GTAcqSeed=7",
  "-GTWallCapture=`"$out`"", "-GTWallCaptureFps=$Fps", "-GTWallCaptureTag=$aircraft", "-dumpmovie", "-GTNoAudio",
  "-ResX=$w", "-ResY=$h", "-NoVSync", "-unattended", "-nosplash")
if ($States) { $gameArgs += "-GTWallCaptureStates=$States" }
if ($Fpv) { $gameArgs += "-GTWallCaptureFpv=$Fpv" }
if ($OffScreen) { $gameArgs += @("-windowed", "-RenderOffScreen") } else { $gameArgs += @("-windowed", "-WinX=0", "-WinY=0") }  # off-screen ignores -ResX/-ResY (888x500 on 2026-11-30); a real window must fit the desktop (4K does not on this 3200x2000 laptop)
if ($ExtraArgs) { $gameArgs += $ExtraArgs }

$psi = New-Object System.Diagnostics.ProcessStartInfo
$psi.FileName = $exe
$psi.Arguments = ($gameArgs -join " ")
$psi.UseShellExecute = $false
$cfg = Join-Path $env:USERPROFILE ".config\groundtruth"
foreach ($pair in @(@("CESIUM_ION_TOKEN", "cesium_ion_token"), @("GT_SPLAT_ION_TOKEN", "cesium_ion_splat_token"))) {
  $f = Join-Path $cfg $pair[1]
  if (Test-Path $f) { $psi.EnvironmentVariables[$pair[0]] = (Get-Content $f -Raw).Trim() }
}
Write-Host "Capturing $Mission ($aircraft) at $Res, $Fps fps -> $out"
$t0 = Get-Date
$p = [System.Diagnostics.Process]::Start($psi)
$psi.EnvironmentVariables.Remove("CESIUM_ION_TOKEN"); $psi.EnvironmentVariables.Remove("GT_SPLAT_ION_TOKEN")
$p.WaitForExit()
$mins = ((Get-Date) - $t0).TotalMinutes
$log = Join-Path $game "GroundTruth\Saved\Logs\GroundTruth.log"
if (Test-Path $log) { Copy-Item $log (Join-Path $out "GroundTruth.log") }
# -dumpmovie writes a few MovieFrame*.png before the capture switches it off; drop them.
Get-ChildItem (Join-Path $game "GroundTruth\Saved\Screenshots") -Recurse -Filter "MovieFrame*.png" -ErrorAction SilentlyContinue | Remove-Item -Force
$n = (Get-ChildItem (Join-Path $out "frames") -File -ErrorAction SilentlyContinue).Count
Write-Host ("Done: exit {0}, {1} frames in {2:N1} min -> {3}" -f $p.ExitCode, $n, $mins, $out)
