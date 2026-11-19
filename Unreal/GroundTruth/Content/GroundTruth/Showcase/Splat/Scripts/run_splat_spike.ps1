# Ground Truth WS14 (gt-splat): spike S standalone run on Windows / D3D12. UNVERIFIED: written on a Mac, never run.
# TEST STAND-IN, NOT FOR BOOTH. Same director, data and outputs as run_splat_spike.sh.
#
# Usage (PowerShell, from any folder):
#   .\run_splat_spike.ps1 -Project "D:\repo\Unreal\GroundTruth\GroundTruth.uproject"
#   .\run_splat_spike.ps1 -Project ... -Tileset standin_6136402 -Site PETREL_placeholder -Extra "-GTSplatScale=0.05","-GTSplatUp=-Y"
#   .\run_splat_spike.ps1 -Project ... -Dry
# The Cesium ion token must already be in $env:CESIUM_ION_TOKEN (set it in your own shell); it is never printed.
param(
  [Parameter(Mandatory = $true)][string]$Project,
  [string]$Engine = "C:\Program Files\Epic Games\UE_5.8",
  [string]$Tileset = "standin_6136402",
  [string]$Site = "PETREL_placeholder",
  [string]$Map = "/Engine/Maps/Entry",
  [int]$ResX = 1920,
  [int]$ResY = 1080,
  [string[]]$Extra = @(),
  [switch]$Dry
)
$ErrorActionPreference = "Stop"
$Editor = Join-Path $Engine "Engine\Binaries\Win64\UnrealEditor.exe"
$ProjDir = Split-Path -Parent $Project
$Stamp = (Get-Date).ToUniversalTime().ToString("yyyyMMdd-HHmmss")
$Log = Join-Path $ProjDir "Saved\Logs\GTSplatSpike-$Stamp.log"

Write-Host "== Ground Truth spike S (TEST STAND-IN, NOT FOR BOOTH) on D3D12 =="
Write-Host "tileset=$Tileset site=$Site map=$Map res=${ResX}x${ResY}"
Get-PSDrive (Split-Path -Qualifier $Project).TrimEnd(':') | Select-Object Used, Free | Format-Table | Out-String | Write-Host

$busy = Get-Process UnrealEditor, UnrealBuildTool, MSBuild -ErrorAction SilentlyContinue
if ($busy) { Write-Host "Refusing: an Unreal editor or build process is running."; exit 2 }
if (-not $env:CESIUM_ION_TOKEN) { Write-Host "token: CESIUM_ION_TOKEN is not set; ion streaming will fail." }
else { Write-Host "token: CESIUM_ION_TOKEN is set (value not shown)" }

$UeArgs = @($Project, $Map, "-game", "-windowed", "-ResX=$ResX", "-ResY=$ResY", "-log", "-abslog=$Log", "-dx12",
          "-NoVSync", "-ExecCmds=t.MaxFPS 0", "-NoSound", "-GTSplatSpike", "-GTSplatTileset=$Tileset",
          "-GTSplatSite=$Site", "-GTSplatQuit") + $Extra
Write-Host ("command: `"$Editor`" " + ($UeArgs -join " "))
if ($Dry) { Write-Host "dry run: not launching"; exit 0 }

# Start-Process joins arguments with spaces, so quote any that contain a space (paths, "-ExecCmds=t.MaxFPS 0").
$Quoted = $UeArgs | ForEach-Object { if ($_ -match " ") { '"' + $_ + '"' } else { $_ } }
$p = Start-Process -FilePath $Editor -ArgumentList $Quoted -Wait -PassThru
Write-Host "exit code: $($p.ExitCode)"
Write-Host "log: $Log"
Select-String -Path $Log -Pattern "GTSPLAT" | Where-Object { $_.Line -notmatch "token|access_token|Authorization" } |
  Select-Object -Last 80 | ForEach-Object { $_.Line }
Write-Host "results: $ProjDir\Saved\GroundTruth\SplatSpike\<stamp>\TEST_STAND_IN_not_for_booth_results.json"
exit $p.ExitCode
