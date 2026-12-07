<#
  Run the packaged TERRAIN RUN ARCADE exe through an input script and list the stills it saved. Takes the arcade 'run' lock (one game run at a time on this PC).

  powershell -NoProfile -ExecutionPolicy Bypass -File windows\Run-ArcadeShots.ps1 -Script C:\path\my_script.txt [-Res 1440x810] [-TimeoutSec 480] [-ExtraArgs "-GTHideUI"]

  The script format is the game's -GTInputScript (lines "<State> <seconds> <KeyName | shot name | quit>"; times count from the FIRST visit to a state, so they only increase within a state;
  "Any <seconds> ..." counts from the start). Stills land in Saved\Packaged\TerrainRun-ARCADE\Windows\GroundTruth\Saved\GroundTruth\FlowShots\<stamp>\ and the game log is written to -Log.
  Never prints the Cesium ion token (booth_launch_win.ps1 reads it from its file and passes it on).
#>
param(
  [Parameter(Mandatory = $true)][string]$Script,
  [string]$Res = "1440x810",
  [int]$TimeoutSec = 480,
  [string]$Log = "",
  [string[]]$ExtraArgs = @(),
  [string]$Root = "C:\TerrainRun-Arcade",
  [int]$WaitMinutes = 60
)
$ErrorActionPreference = "Stop"
$exe = Join-Path $Root "Saved\Packaged\TerrainRun-ARCADE\Windows\TerrainRunARCADE.exe"
$launch = Join-Path $Root "Unreal\GroundTruth\Scripts\booth_launch_win.ps1"
if (-not (Test-Path $exe)) { throw "No arcade exe at $exe (run windows\Build-Arcade.ps1 first)." }
if (-not (Test-Path $Script)) { throw "No input script at $Script" }
if (-not $Log) { $Log = Join-Path $env:TEMP ("arcade_run_{0}.log" -f (Get-Date -Format "HHmmss")) }

$mutex = New-Object System.Threading.Mutex($false, "Global\TerrainRunARCADE-run")
$held = $false
try {
  Write-Host ("[{0}] waiting for the arcade 'run' lock ..." -f (Get-Date -Format "HH:mm:ss"))
  try { $held = $mutex.WaitOne([TimeSpan]::FromMinutes($WaitMinutes)) } catch [System.Threading.AbandonedMutexException] { $held = $true }
  if (-not $held) { throw "could not get the 'run' lock in $WaitMinutes minutes" }
  if (Get-Process -Name TerrainRunARCADE -ErrorAction SilentlyContinue) { throw "TerrainRunARCADE is already running" }
  $env:BOOTH_FOLLOWUP = "0"     # no uploader in the arcade
  $env:BOOTH_RES = $Res
  $t0 = Get-Date
  $argList = @("-NoProfile", "-ExecutionPolicy", "Bypass", "-File", "`"$launch`"", "-Exe", "`"$exe`"", "-GTFlowShots") + $ExtraArgs + @("`"-GTInputScript=$Script`"", "`"-ABSLOG=$Log`"")
  $p = Start-Process -FilePath "powershell" -ArgumentList $argList -PassThru -WindowStyle Hidden
  if (-not $p.WaitForExit($TimeoutSec * 1000)) { Write-Host "TIMEOUT: stopping"; Get-Process -Name TerrainRunARCADE -ErrorAction SilentlyContinue | Stop-Process -Force; Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue }
  Start-Sleep -Milliseconds 300
  while (Get-Process -Name TerrainRunARCADE -ErrorAction SilentlyContinue) { if (((Get-Date) - $t0).TotalSeconds -gt $TimeoutSec) { Get-Process -Name TerrainRunARCADE | Stop-Process -Force; break }; Start-Sleep -Seconds 2 }
  Write-Host ("done after {0:N0} s; log: {1}" -f ((Get-Date) - $t0).TotalSeconds, $Log)
  $shotsRoot = Join-Path $Root "Saved\Packaged\TerrainRun-ARCADE\Windows\GroundTruth\Saved\GroundTruth\FlowShots"
  $shots = Get-ChildItem $shotsRoot -Directory -ErrorAction SilentlyContinue | Sort-Object LastWriteTime | Select-Object -Last 1
  if ($shots) { Write-Host "stills: $($shots.FullName)"; Get-ChildItem $shots.FullName -Filter *.png | Select-Object Name, Length | Format-Table -AutoSize | Out-String | Write-Host }
}
finally {
  if ($held) { $mutex.ReleaseMutex() }
  $mutex.Dispose()
}
