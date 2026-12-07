<#
  Run a script while holding a named lock, so several Claude sessions sharing C:\TerrainRun-Arcade take turns.
    -Name run    one packaged-game run at a time (the game owns the GPU, the window and the single-instance guard)
    -Name build  the same lock windows\Build-Arcade.ps1 takes itself (only needed to wrap your own UBT/UAT calls)
    -Name unit   one plain-C++ unit-test compile at a time (windows\Run-UnitTests.ps1 writes to ONE shared folder, so two at once corrupt each other)
  Example:  powershell -NoProfile -ExecutionPolicy Bypass -File windows\With-ArcadeLock.ps1 -Name run -File C:\path\my_capture.ps1 -Res 1440x810      (everything after -File <script> is passed to that script unchanged)
#>
param(
  [Parameter(Mandatory = $true)][ValidateSet("run", "build", "unit")][string]$Name,
  [Parameter(Mandatory = $true)][string]$File,
  [int]$WaitMinutes = 60,
  [Parameter(ValueFromRemainingArguments = $true)][string[]]$ArgList = @()
)
$ErrorActionPreference = "Stop"
$mutex = New-Object System.Threading.Mutex($false, "Global\TerrainRunARCADE-$Name")
$held = $false
try {
  Write-Host ("[{0}] waiting for the arcade '{1}' lock ..." -f (Get-Date -Format "HH:mm:ss"), $Name)
  try { $held = $mutex.WaitOne([TimeSpan]::FromMinutes($WaitMinutes)) } catch [System.Threading.AbandonedMutexException] { $held = $true }
  if (-not $held) { throw "could not get the '$Name' lock in $WaitMinutes minutes" }
  # A child powershell.exe, so "-Name value" tokens in -ArgList reach the target script as real parameters (splatting a string array would pass them as plain values).
  & powershell -NoProfile -ExecutionPolicy Bypass -File $File @ArgList
  $rc = $LASTEXITCODE
}
finally {
  if ($held) { $mutex.ReleaseMutex() }
  $mutex.Dispose()
}
exit $rc
