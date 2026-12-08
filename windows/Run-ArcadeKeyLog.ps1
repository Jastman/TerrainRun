<#
  TERRAIN RUN ARCADE: read the cabinet's REAL keys (the key logger, -GTKeyLog). The key-map table in the game is the expected MAME defaults and every row is UNVERIFIED until this
  has been run on the unit. How to:

    1. Control panel in Keyboard mode. Run   powershell -ExecutionPolicy Bypass -File windows\Run-ArcadeKeyLog.ps1   (or start TerrainRunARCADE.exe -GTKeyLog yourself).
    2. The screen goes black. Press each control ONCE, in the order of the table: P1 stick up, down, left, right, buttons 1 to 8, Start, coin; the same for P2; then the two
       admin buttons. Each new key appears with its Unreal key name, numbered in the order pressed; a key is bright while it is held.
    3. Hold any one control for 3 seconds to finish (a line fills along the bottom edge).
    4. The result is printed here and kept in <game folder>\GroundTruth\Saved\arcade_keylog.txt: the keys in the order pressed, then every table row with "pressed" or "NOT pressed".
    5. Put the names in the UEKey column of Unreal\GroundTruth\Source\GroundTruth\Arcade\GTArcadeKeyMap.h, set bVerified to true for the rows read on the unit, and rebuild.
       A control that shows nothing, or "Unmapped_vk<n>", sends no key the game can name: remap it on the encoder.

  Options: -Windowed [-Res 1440x810] for a desk (full screen otherwise); -Exe <path> for another copy of the game; -TimeoutMinutes <n> (default 30) stops a forgotten session;
  -NoLock when the caller already holds the arcade 'run' lock (windows\With-ArcadeLock.ps1 -Name run -File windows\Run-ArcadeKeyLog.ps1 -NoLock ...). Anything else is passed to
  the game unchanged.
  It starts the exe itself with -GTKeyLog -GTIdleAttract=0 -GTNoAudio and a 60 fps cap. The logger streams no terrain, so no Cesium ion token is read, passed or needed here.
#>
param(
  [string]$Exe = "",
  [switch]$Windowed,
  [string]$Res = "",
  [int]$TimeoutMinutes = 30,
  [switch]$NoLock,
  [int]$WaitMinutes = 60,
  [Parameter(ValueFromRemainingArguments = $true)][string[]]$ExtraArgs = @()
)
$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
if (-not $Exe) { $Exe = Join-Path $Root "Saved\Packaged\TerrainRun-ARCADE\Windows\TerrainRunARCADE.exe" }
if (-not (Test-Path $Exe)) { throw "No arcade exe at $Exe (run windows\Build-Arcade.ps1 first, or pass -Exe)." }
$Exe = (Resolve-Path $Exe).Path
$result = Join-Path (Split-Path -Parent $Exe) "GroundTruth\Saved\arcade_keylog.txt"

$gameArgs = @("-GTKeyLog", "-GTIdleAttract=0", "-GTNoAudio", '-ExecCmds="t.MaxFPS 60"')
if ($Windowed) {
  if (-not $Res) { $Res = "1440x810" }
  $gameArgs += "-windowed"
} else {
  $gameArgs += "-fullscreen"
}
if ($Res) {
  $w, $h = $Res.ToLower().Split("x")
  $gameArgs += @("-ResX=$w", "-ResY=$h")
}
# A value with a space ("-ABSLOG=C:\my logs\run.log") is quoted for the one command line Start-Process builds.
$gameArgs += @($ExtraArgs | ForEach-Object { if ($_ -match '\s' -and $_ -notmatch '^".*"$') { '"' + $_ + '"' } else { $_ } })

$mutex = $null
$held = $false
try {
  if (-not $NoLock) {
    $mutex = New-Object System.Threading.Mutex($false, "Global\TerrainRunARCADE-run")
    Write-Host ("[{0}] waiting for the arcade 'run' lock ..." -f (Get-Date -Format "HH:mm:ss"))
    try { $held = $mutex.WaitOne([TimeSpan]::FromMinutes($WaitMinutes)) } catch [System.Threading.AbandonedMutexException] { $held = $true }
    if (-not $held) { throw "could not get the 'run' lock in $WaitMinutes minutes" }
  }
  if (Get-Process -Name TerrainRunARCADE -ErrorAction SilentlyContinue) { throw "TerrainRunARCADE is already running: close it first (hold both admin buttons for 2 s)." }
  if (Test-Path $result) { Remove-Item $result -Force }
  Write-Host "Starting the key logger. Press each control once; hold any one control for 3 seconds to finish."
  $p = Start-Process -FilePath $Exe -ArgumentList $gameArgs -PassThru
  if (-not $p.WaitForExit($TimeoutMinutes * 60 * 1000)) {
    Write-Host "Still running after $TimeoutMinutes minutes: stopping it."
    Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
  }
  Start-Sleep -Milliseconds 500
  if (Test-Path $result) {
    Write-Host ""
    Get-Content $result | Where-Object { $_ -notmatch '^GTKEYLOG (down|up|axis|rest|pointer) ' } | ForEach-Object { Write-Host $_ }
    Write-Host ""
    Write-Host "Every key event and this summary: $result"
  } else {
    Write-Host "No result file at $result (the game did not start, or it is not a build with the key logger)."
    exit 1
  }
}
finally {
  if ($held) { $mutex.ReleaseMutex() }
  if ($mutex) { $mutex.Dispose() }
}
