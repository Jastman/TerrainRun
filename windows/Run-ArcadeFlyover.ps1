<#
  Render a place's loading-cutscene flyover frames with the packaged TERRAIN RUN ARCADE exe (Look/GTFlyoverCaptureSubsystem.h, Arcade/GTArcadeFlyover.h). Takes the arcade 'run' lock.

  powershell -NoProfile -ExecutionPolicy Bypass -File windows\Run-ArcadeFlyover.ps1 -Place matterhorn [-Step 30] [-Res 1920x1080] [-Out C:\path\frames_dir] [-ExtraArgs "-GTFlyoverSolarTime=6.2"]

  Frames land in <Out>\frames\f_NNNNNN.png (default Saved\GroundTruth\FlyoverCapture\<place>\ of the packaged game); -Step n saves every n-th frame (a quick preview of the path).
  Then encode with Tools\wall_loop-style ffmpeg (see ARCADE_CUTSCENES.md section 8). Never prints the Cesium ion token (booth_launch_win.ps1 reads it from its file and passes it on).
#>
param(
  [Parameter(Mandatory = $true)][string]$Place,
  [string]$Res = "1920x1080",
  [int]$Step = 1,
  [string]$Out = "",
  [string[]]$ExtraArgs = @(),
  [int]$TimeoutMin = 150,
  [string]$Log = "",
  [string]$Root = "C:\TerrainRun-Arcade",
  [int]$WaitMinutes = 120
)
$ErrorActionPreference = "Stop"
$exe = Join-Path $Root "Saved\Packaged\TerrainRun-ARCADE\Windows\TerrainRunARCADE.exe"
$launch = Join-Path $Root "Unreal\GroundTruth\Scripts\booth_launch_win.ps1"
if (-not (Test-Path $exe)) { throw "No arcade exe at $exe (run windows\Build-Arcade.ps1 first)." }
if (-not $Out) { $Out = Join-Path $Root "Saved\Packaged\TerrainRun-ARCADE\Windows\GroundTruth\Saved\GroundTruth\FlyoverCapture\$Place" }
if (-not $Log) { $Log = Join-Path $env:TEMP ("arcade_flyover_{0}.log" -f (Get-Date -Format "HHmmss")) }
$free = (Get-PSDrive ((Split-Path -Qualifier $Root).TrimEnd(':'))).Free / 1GB
if ($free -lt 30) { throw ("Only {0:N0} GiB free; keep 25 GiB free." -f $free) }

$mutex = New-Object System.Threading.Mutex($false, "Global\TerrainRunARCADE-run")
$held = $false
try {
  Write-Host ("[{0}] waiting for the arcade 'run' lock ..." -f (Get-Date -Format "HH:mm:ss"))
  try { $held = $mutex.WaitOne([TimeSpan]::FromMinutes($WaitMinutes)) } catch [System.Threading.AbandonedMutexException] { $held = $true }
  if (-not $held) { throw "could not get the 'run' lock in $WaitMinutes minutes" }
  if (Get-Process -Name TerrainRunARCADE -ErrorAction SilentlyContinue) { throw "TerrainRunARCADE is already running" }
  $env:BOOTH_FOLLOWUP = "0"
  $env:BOOTH_RES = $Res
  $t0 = Get-Date
  $gameArgs = @("-GTFlyover=$Place", "-GTFlyoverOut=`"$Out`"", "-GTFlyoverStep=$Step", "-dumpmovie", "-GTNoAudio", "-NoVSync", "-unattended", "-nosplash", "-GTNoLoadingClips") + $ExtraArgs
  $argList = @("-NoProfile", "-ExecutionPolicy", "Bypass", "-File", "`"$launch`"", "-Exe", "`"$exe`"") + $gameArgs + @("`"-ABSLOG=$Log`"")
  $p = Start-Process -FilePath "powershell" -ArgumentList $argList -PassThru -WindowStyle Hidden
  if (-not $p.WaitForExit($TimeoutMin * 60 * 1000)) { Write-Host "TIMEOUT: stopping"; Get-Process -Name TerrainRunARCADE -ErrorAction SilentlyContinue | Stop-Process -Force; Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue }
  Start-Sleep -Milliseconds 500
  while (Get-Process -Name TerrainRunARCADE -ErrorAction SilentlyContinue) { if (((Get-Date) - $t0).TotalMinutes -gt $TimeoutMin) { Get-Process -Name TerrainRunARCADE | Stop-Process -Force; break }; Start-Sleep -Seconds 3 }
  $n = (Get-ChildItem (Join-Path $Out "frames") -Filter *.png -ErrorAction SilentlyContinue).Count
  Write-Host ("done after {0:N1} min; {1} frames in {2}; log: {3}" -f ((Get-Date) - $t0).TotalMinutes, $n, $Out, $Log)
}
finally {
  if ($held) { $mutex.ReleaseMutex() }
  $mutex.Dispose()
}
