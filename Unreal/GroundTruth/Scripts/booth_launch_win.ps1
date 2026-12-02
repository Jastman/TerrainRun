# Ground Truth (TERRAIN RUN): launch the PACKAGED Windows build for the booth. UNVERIFIED: written on a Mac, never run on Windows.
#
#   powershell -ExecutionPolicy Bypass -File Scripts\booth_launch_win.ps1 [-Exe <path\to\GroundTruth.exe>]
#
# The packaged build does not carry the Cesium ion token. This script reads it into the environment of the game process only, from
# CESIUM_ION_TOKEN or %USERPROFILE%\.config\groundtruth\cesium_ion_token. It is never printed, logged or written anywhere.
# Extra environment: BOOTH_RES=WxH (default 1920x1080), BOOTH_FULLSCREEN=1 for fullscreen, BOOTH_FOLLOWUP=0 to skip the uploader, BOOTH_SPLAT=0 to disable the finale splat target.
# It also starts Tools\followup\booth_followup.py hidden (needs Python 3 and ffmpeg: winget install Python.Python.3.12 Gyan.FFmpeg, and the
# booth key in %USERPROFILE%\.config\groundtruth\booth_key). Its log: %LOCALAPPDATA%\TerrainRun\booth_followup.log.
# WINDOWS-FIX: anything after the known parameters is passed to the game unchanged (a map name, -GTLoadingStill=<mission_id>, ...), so tools can reuse this launcher and its token handling.
# [Gemini GEM-OPS] Added -AllowMultiple for the single-instance guard while preserving -Exe and remaining ExtraArgs forwarding.
param([string]$Exe = "", [switch]$AllowMultiple, [Parameter(ValueFromRemainingArguments = $true)][string[]]$ExtraArgs = @())

$Here = Split-Path -Parent $MyInvocation.MyCommand.Path
# [Gemini GEM-OPS] Script is at <RepoRoot>\Unreal\GroundTruth\Scripts; resolve packaged exe under <RepoRoot>\Saved\Packaged\...
$RepoRoot = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $Here))
if (-not $Exe) { $Exe = Join-Path $RepoRoot "Saved\Packaged\GroundTruth-Win\Windows\GroundTruth.exe" }
if (-not (Test-Path $Exe)) {
  $Alt = Join-Path (Split-Path -Parent $Exe) "..\GroundTruth.exe"
  if (Test-Path $Alt) { $Exe = $Alt } else { Write-Error "Refusing: no GroundTruth.exe at $Exe"; exit 2 }
}

# [Gemini GEM-OPS] Single-instance guard to stop accidental double-launches at the booth (bypassed for -AllowMultiple or -GT* tool flags).
$HasToolFlag = @($ExtraArgs | Where-Object { $_ -like "-GT*" }).Count -gt 0
if (-not $AllowMultiple -and -not $HasToolFlag) {
  $Running = Get-Process -Name "GroundTruth", "GroundTruth-Win64-*" -ErrorAction SilentlyContinue
  if ($Running) {
    Write-Warning ("GroundTruth is already running (PID: {0}). Pass -AllowMultiple to start another instance." -f (($Running | Select-Object -ExpandProperty Id) -join ", "))
    exit 0
  }
}

# The Recap QR (terrainrun.netlify.app/f/<code>) only finds a flight that booth_followup.py uploaded. Start it before the ion token is read and
# without it in its environment. One copy only: a second one exits at once (lock file). It keeps running after the game quits so queued uploads land.
if ($env:BOOTH_FOLLOWUP -ne "0") {
  $FollowupLog = Join-Path $env:LOCALAPPDATA "TerrainRun\booth_followup.log"
  $Script = Join-Path $Here "..\Tools\followup\booth_followup.py"
  # Development packages (Update-And-Build.ps1 -Package) log to <exe folder>\GroundTruth\Saved\Logs; the uploader finds the board beside it.
  $GameLog = Join-Path (Split-Path -Parent (Resolve-Path $Exe).Path) "GroundTruth\Saved\Logs\GroundTruth.log"
  $Py = $null; $PyArgs = @()
  if (Get-Command py -ErrorAction SilentlyContinue) { $Py = (Get-Command py).Source; $PyArgs = @("-3") }
  else {
    $c = Get-Command python -ErrorAction SilentlyContinue | Where-Object { $_.Source -notlike "*WindowsApps*" } | Select-Object -First 1
    if ($c) { $Py = $c.Source }
  }
  # WINDOWS-FIX 2026-11-29: a shortcut started from Explorer can carry a PATH that is older than the winget installs of Python and ffmpeg, so also look in their standard per-user folders.
  if (-not $Py) {
    $PyLauncher = Join-Path $env:LOCALAPPDATA "Programs\Python\Launcher\py.exe"
    if (Test-Path $PyLauncher) { $Py = $PyLauncher; $PyArgs = @("-3") }
    else { $PyExe = Get-ChildItem (Join-Path $env:LOCALAPPDATA "Programs\Python\Python3*\python.exe") -ErrorAction SilentlyContinue | Select-Object -First 1; if ($PyExe) { $Py = $PyExe.FullName } }
  }
  if (-not (Get-Command ffmpeg -ErrorAction SilentlyContinue)) {
    $FfExe = Get-ChildItem (Join-Path $env:LOCALAPPDATA "Microsoft\WinGet\Packages\Gyan.FFmpeg*\*\bin\ffmpeg.exe") -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($FfExe) { $env:Path = (Split-Path -Parent $FfExe.FullName) + ";" + $env:Path }
  }
  $KeyFile = Join-Path $env:USERPROFILE ".config\groundtruth\booth_key"
  if (-not $Py) { Write-Warning "No Python 3 (winget install Python.Python.3.12): flights will NOT upload and the Recap QR will not find them." }
  elseif (-not $env:BOOTH_KEY -and -not ((Test-Path $KeyFile) -and (Get-Item $KeyFile).Length -gt 0)) {
    Write-Warning "No booth key ($KeyFile): flights will NOT upload and the Recap QR will not find them."
  } else {
    # [Gemini GEM-R2] Warn immediately if booth_key is suspiciously short (< 8 bytes, e.g. broken PS 5.1 Ctrl+V paste) without reading its content.
    if (-not $env:BOOTH_KEY -and (Test-Path $KeyFile) -and (Get-Item $KeyFile).Length -lt 8) {
      Write-Warning "Booth key ($KeyFile) is only $((Get-Item $KeyFile).Length) byte(s) (likely a broken Ctrl+V paste). Flights will queue locally until you re-run windows\Setup-TerrainRun.ps1 -Offline -PromptBoothKey (copy key first, then press Enter)."
    }
    if (-not (Get-Command ffmpeg -ErrorAction SilentlyContinue)) { Write-Warning "No ffmpeg (winget install Gyan.FFmpeg): flights upload score only, no video." }
    # [Gemini GEM-OPS] If an older booth_followup.py daemon is running from before booth_followup.py or booth_key was updated, stop it so the fresh code/key starts cleanly.
    try {
      $NewestMtime = (Get-Item $Script).LastWriteTime
      if (Test-Path $KeyFile) {
        $KeyMtime = (Get-Item $KeyFile).LastWriteTime
        if ($KeyMtime -gt $NewestMtime) { $NewestMtime = $KeyMtime }
      }
      $StaleProcs = @(Get-CimInstance Win32_Process -Filter "Name like 'python%' or Name = 'py.exe'" -ErrorAction SilentlyContinue |
        Where-Object { $_.CommandLine -and $_.CommandLine -like "*booth_followup.py*" -and $_.CreationDate -and $_.CreationDate -lt $NewestMtime })
      if ($StaleProcs.Count -gt 0) {
        foreach ($sp in $StaleProcs) {
          Stop-Process -Id $sp.ProcessId -Force -ErrorAction SilentlyContinue
        }
        Start-Sleep -Milliseconds 300
        Write-Host "Restarting stale follow-up uploader (updated script or booth key detected)."
      }
    } catch { }
    # [Gemini GEM-OPS] Clear both CESIUM_ION_TOKEN and GT_SPLAT_ION_TOKEN from child env before spawning booth_followup.py.
    $SavedToken = $env:CESIUM_ION_TOKEN; Remove-Item Env:CESIUM_ION_TOKEN -ErrorAction SilentlyContinue
    $SavedSplatToken = $env:GT_SPLAT_ION_TOKEN; Remove-Item Env:GT_SPLAT_ION_TOKEN -ErrorAction SilentlyContinue
    try {
      Start-Process -FilePath $Py -WindowStyle Hidden -ArgumentList ($PyArgs + @("-u", "`"$Script`"", "--log", "`"$GameLog`"", "--logfile", "`"$FollowupLog`""))
    } finally {
      if ($SavedToken) { $env:CESIUM_ION_TOKEN = $SavedToken }; $SavedToken = $null
      if ($SavedSplatToken) { $env:GT_SPLAT_ION_TOKEN = $SavedSplatToken }; $SavedSplatToken = $null
    }
    Write-Host "Follow-up uploader started (log: $FollowupLog)"
  }
}

if (-not $env:CESIUM_ION_TOKEN) {
  $TokenFile = Join-Path $env:USERPROFILE ".config\groundtruth\cesium_ion_token"
  if (Test-Path $TokenFile) { $env:CESIUM_ION_TOKEN = ((Get-Content -Raw $TokenFile) -replace '\s', '') }
}
if (-not $env:CESIUM_ION_TOKEN) { Write-Warning "No Cesium ion token found; terrain will not stream." }
# The finale splat target streams from a second token (GT_SPLAT_ION_TOKEN). The game's own fallback uses $HOME, which Windows does not set,
# so read it here like the terrain token: game process environment only, never printed, logged or written.
if (-not $env:GT_SPLAT_ION_TOKEN) {
  $SplatTokenFile = Join-Path $env:USERPROFILE ".config\groundtruth\cesium_ion_splat_token"
  if (Test-Path $SplatTokenFile) { $env:GT_SPLAT_ION_TOKEN = ((Get-Content -Raw $SplatTokenFile) -replace '\s', '') }
}
if (-not $env:GT_SPLAT_ION_TOKEN -and $env:BOOTH_SPLAT -ne "0") { Write-Warning "No splat ion token found; the finale target shows placeholder boxes." }

$Res = if ($env:BOOTH_RES) { $env:BOOTH_RES } else { "1920x1080" }
$W, $H = $Res.Split("x")
$Mode = if ($env:BOOTH_FULLSCREEN -eq "1") { "-fullscreen" } else { "-windowed" }
# [Gemini GEM-OPS] Parity with booth_launch_mac.sh: BOOTH_SPLAT=0 disables the finale splat target.
$SplatArgs = if ($env:BOOTH_SPLAT -eq "0") { @("-GTNoSplatTarget") } else { @() }
# [Gemini GEM-OPS] Drop -NoVSync and cap to 60 FPS to prevent 140 FPS menu heat-soak and tearing on 60 Hz booth monitors.
& $Exe @ExtraArgs @SplatArgs $Mode "-ResX=$W" "-ResY=$H" '-ExecCmds="t.MaxFPS 60"'
