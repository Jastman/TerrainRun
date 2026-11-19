# Ground Truth (TERRAIN RUN): launch the PACKAGED Windows build for the booth. UNVERIFIED: written on a Mac, never run on Windows.
#
#   powershell -ExecutionPolicy Bypass -File Scripts\booth_launch_win.ps1 [-Exe <path\to\GroundTruth.exe>]
#
# The packaged build does not carry the Cesium ion token. This script reads it into the environment of the game process only, from
# CESIUM_ION_TOKEN or %USERPROFILE%\.config\groundtruth\cesium_ion_token. It is never printed, logged or written anywhere.
# Extra environment: BOOTH_RES=WxH (default 1920x1080), BOOTH_FULLSCREEN=1 for fullscreen.
param([string]$Exe = "")

$Here = Split-Path -Parent $MyInvocation.MyCommand.Path
if (-not $Exe) { $Exe = Join-Path $Here "..\Saved\Packaged\GroundTruth-Win\Windows\GroundTruth.exe" }
if (-not (Test-Path $Exe)) {
  $Alt = Join-Path (Split-Path -Parent $Exe) "..\GroundTruth.exe"
  if (Test-Path $Alt) { $Exe = $Alt } else { Write-Error "Refusing: no GroundTruth.exe at $Exe"; exit 2 }
}

if (-not $env:CESIUM_ION_TOKEN) {
  $TokenFile = Join-Path $env:USERPROFILE ".config\groundtruth\cesium_ion_token"
  if (Test-Path $TokenFile) { $env:CESIUM_ION_TOKEN = ((Get-Content -Raw $TokenFile) -replace '\s', '') }
}
if (-not $env:CESIUM_ION_TOKEN) { Write-Warning "No Cesium ion token found; terrain will not stream." }

$Res = if ($env:BOOTH_RES) { $env:BOOTH_RES } else { "1920x1080" }
$W, $H = $Res.Split("x")
$Mode = if ($env:BOOTH_FULLSCREEN -eq "1") { "-fullscreen" } else { "-windowed" }
& $Exe $Mode "-ResX=$W" "-ResY=$H" -NoVSync
