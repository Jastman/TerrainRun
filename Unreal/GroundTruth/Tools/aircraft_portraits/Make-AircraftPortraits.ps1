<#
  Terrain Run: makes the mission-select aircraft portraits (the "character select" picture next to the aircraft stats).

  powershell -ExecutionPolicy Bypass -File Make-AircraftPortraits.ps1 [-Ids LANTERN,PETREL,HALCYON] [-Shot 3q] [-Zoom 1.3] [-Exposure 0] [-MatteExposure 2.5]
                                                                      [-ExecCmds "showflag.bloom 0"] [-OutDir <folder> -Tag <text>]      (try-out mode: nothing is installed)

  For each aircraft the PACKAGED game runs twice in its aircraft-showcase mode (one picture each, no floor, no terrain): a COLOUR picture at a fixed exposure that suits the
  aircraft (-Exposure, in stops: higher is brighter; the sunlit white aircraft needs about 0 to -1) and a MATTE picture of the same view at a brighter exposure
  (-MatteExposure) so the sky is far from every part of the aircraft, including the black ones. Key-AircraftPortrait.ps1 takes the alpha from the matte picture and the colours
  from the colour picture and writes   Content\GroundTruthData\UI\Aircraft\<ID>.png   in the project AND inside the packaged build, where the game's loader
  (FGTUILogos::LoadAircraftImages) picks it up. Re-run after changing an aircraft model or the showcase framing. With -OutDir the pictures go to that folder instead and
  nothing is installed (use it to tune the exposures).

  The background is the map's own sky (a smooth blue gradient, sampled from the picture's corners), lit by the real sun. The showcase's backdrop sphere does not render in the
  packaged game and a flat unlit backdrop plane (-GTAvisBackdrop) cannot be matched to the exposure without engine-side tuning, so neither is used (-Backdrop none is the default).
  Bloom is switched off through the console (showflag.bloom 0) so no glow smears the edge.

  Needs a packaged build made after the showcase gained -GTAvisView / -GTAvisZoom / -GTAvisNoFloor / -GTAvisExposure (2026-11-29). It starts one game process per picture (a private
  -ABSLOG so it never shares GroundTruth.log with another run) and waits for that process only; it never stops any other process. Do not run it while another session is
  building or packaging: that replaces the packaged files.
#>
param(
  [string[]]$Ids = @('LANTERN', 'PETREL', 'HALCYON'),
  [string]$Shot = '3q',
  [string]$Backdrop = 'none',
  [double]$Zoom = 1.3,
  [double]$Settle = 2.0,
  [double]$Exposure = 0.0,
  [double]$MatteExposure = 2.5,
  [double]$BackdropLum = [double]::NaN,
  [string]$ExecCmds = 'showflag.bloom 0',
  [string]$Res = '1920x1080',
  [string]$OutDir = '',
  [string]$Tag = '',
  [string]$PackagedRoot = '',
  [int]$TimeoutSeconds = 240
)
$ErrorActionPreference = 'Stop'
$Here = Split-Path -Parent $MyInvocation.MyCommand.Path
$Repo = (Resolve-Path (Join-Path $Here '..\..\..\..')).Path
if (-not $PackagedRoot) { $PackagedRoot = Join-Path $Repo 'Saved\Packaged\GroundTruth-Win\Windows' }
$Exe = Join-Path $PackagedRoot 'GroundTruth\Binaries\Win64\GroundTruth.exe'
if (-not (Test-Path $Exe)) { throw "No packaged game at $Exe (build with windows\Update-And-Build.ps1 -Package first)" }
$ProjectOut = Join-Path $Repo 'Unreal\GroundTruth\Content\GroundTruthData\UI\Aircraft'
$PackagedOut = Join-Path $PackagedRoot 'GroundTruth\Content\GroundTruthData\UI\Aircraft'
$ShowcaseRoot = Join-Path $PackagedRoot 'GroundTruth\Saved\GroundTruth\AircraftShowcase'
$W, $H = $Res.Split('x')
$Work = if ($OutDir) { $OutDir } else { Join-Path $env:TEMP 'gt_portraits' }
New-Item -ItemType Directory -Force $Work | Out-Null
if (-not $OutDir) { New-Item -ItemType Directory -Force $ProjectOut, $PackagedOut | Out-Null }

# One showcase run (one picture) at the given exposure; returns the path of a copy of the picture in $Work.
function Render-One([string]$Id, [double]$Ev, [string]$Name) {
  $Log = Join-Path $env:TEMP "gt_portrait_$Id.log"
  Remove-Item $Log -ErrorAction SilentlyContinue
  $Before = Get-Date
  $ArgList = @('-GTAircraftShowcase', "-GTAvisIds=$Id", "-GTAvisView=$Shot", "-GTAvisSettle=$Settle", "-GTAvisZoom=$Zoom", '-GTAvisNoFloor', "-GTAvisExposure=$Ev",
               '-windowed', "-ResX=$W", "-ResY=$H", '-NoVSync', '-nosplash', "-ABSLOG=$Log")
  if ($Backdrop -ne 'none') { $ArgList += "-GTAvisBackdrop=$Backdrop" }
  if (-not [double]::IsNaN($BackdropLum)) { $ArgList += "-GTAvisBackdropLum=$BackdropLum" }
  if ($ExecCmds) { $ArgList += "-ExecCmds=`"$ExecCmds`"" }
  Write-Host "[$Id] rendering $Name (exposure $Ev) ..."
  $p = Start-Process -FilePath $Exe -ArgumentList $ArgList -PassThru
  if (-not $p.WaitForExit($TimeoutSeconds * 1000)) {
    # Only the process started just above (by its own id) is ever stopped.
    try { Stop-Process -Id $p.Id -Force } catch { }
    throw "[$Id] the showcase did not finish within $TimeoutSeconds s (log: $Log)"
  }
  $Run = Get-ChildItem $ShowcaseRoot -Directory -ErrorAction SilentlyContinue | Where-Object { $_.LastWriteTime -ge $Before.AddSeconds(-5) } | Sort-Object LastWriteTime -Descending | Select-Object -First 1
  if (-not $Run) { throw "[$Id] no showcase output after $Before (log: $Log)" }
  $Pic = Get-ChildItem $Run.FullName -Filter "*_$($Id.ToLower())_$Shot.png" | Select-Object -First 1
  if (-not $Pic) { throw "[$Id] no '$Shot' picture in $($Run.FullName)" }
  $Dest = Join-Path $Work "${Id}_$Name$Tag.png"
  Copy-Item -LiteralPath $Pic.FullName -Destination $Dest -Force
  return $Dest
}

foreach ($Id in $Ids) {
  $Id = $Id.ToUpper()
  $Colour = Render-One $Id $Exposure 'colour'
  $Matte = Render-One $Id $MatteExposure 'matte'
  if ($OutDir) {
    & (Join-Path $Here 'Key-AircraftPortrait.ps1') -In $Colour -Matte $Matte -Out (Join-Path $OutDir "${Id}_key$Tag.png")
    Write-Host "[$Id] try-out written to $OutDir (nothing installed)"
  } else {
    $Target = Join-Path $ProjectOut "$Id.png"
    & (Join-Path $Here 'Key-AircraftPortrait.ps1') -In $Colour -Matte $Matte -Out $Target
    Copy-Item -LiteralPath $Target -Destination (Join-Path $PackagedOut "$Id.png") -Force
    Write-Host "[$Id] done: $Target (and the packaged copy)"
  }
}
