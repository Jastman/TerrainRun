<#
  Tests of the freeze watchdog and the planned nightly restart (arcade_updater_win.ps1: Get-ArcadeFreezeVerdict, Test-ArcadeKillAllowed, Test-ArcadeNightlyRestartDue, Invoke-ArcadeWatchdogTick).
  Pure functions with made-up status objects, then the whole tick against a throw-away install folder with a stand-in "game" (a copy of ping.exe named TerrainRunARCADE.exe that pings for 5 minutes)
  and a second sleeper OUTSIDE the install that must survive. No game, no network, no tokens.
      powershell -NoProfile -ExecutionPolicy Bypass -File Test-ArcadeWatchdog.ps1
#>
$ErrorActionPreference = "Stop"
$Here = Split-Path -Parent $MyInvocation.MyCommand.Path
. (Join-Path $Here "..\..\Scripts\arcade_updater_win.ps1")
$script:Checks = 0; $script:Fails = 0
function Check { param($Ok, [string]$What) $script:Checks++; if ($Ok) { Write-Host "  ok    $What" } else { $script:Fails++; Write-Host "  FAIL  $What" -ForegroundColor Red } }
function Section { param([string]$Title) Write-Host ""; Write-Host ("== " + $Title) }
function St { param([double]$Age, [string]$State = "Wall", [int]$ProcessId = 100, [bool]$Loading = $false, [bool]$Session = $false, [bool]$Attract = $false, [double]$Idle = 900, [bool]$Alive = $true)
  return @{ utc_unix = 1; age_seconds = $Age; state = $State; pid = $ProcessId; loading = $Loading; session = $Session; on_wall = (-not $Session); attract = $Attract; idle_seconds = $Idle; pid_alive = $Alive } }

Section "verdict"
Check ((Get-ArcadeFreezeVerdict -Status (St 5) -ProcessAgeSeconds 1000 -GamePids @(100)) -eq "ok") "a fresh heartbeat is ok"
Check ((Get-ArcadeFreezeVerdict -Status (St 95) -ProcessAgeSeconds 1000 -GamePids @(100)) -eq "frozen") "95 s without a heartbeat is frozen"
Check ((Get-ArcadeFreezeVerdict -Status (St 95 -Loading $true) -ProcessAgeSeconds 1000 -GamePids @(100)) -eq "ok") "95 s while loading is still ok (long level loads)"
Check ((Get-ArcadeFreezeVerdict -Status (St 250 -Loading $true) -ProcessAgeSeconds 1000 -GamePids @(100)) -eq "frozen") "250 s while loading is frozen"
Check ((Get-ArcadeFreezeVerdict -Status (St 30 -State "Exiting") -ProcessAgeSeconds 1000 -GamePids @(100)) -eq "ok") "an exit that began 30 s ago is fine"
Check ((Get-ArcadeFreezeVerdict -Status (St 120 -State "Exiting") -ProcessAgeSeconds 1000 -GamePids @(100)) -eq "exit-hung") "an exit that never finished is hung"
Check ((Get-ArcadeFreezeVerdict -Status (St 500 -ProcessId 999) -ProcessAgeSeconds 100 -GamePids @(100)) -eq "starting") "an old status of another process, young game: starting"
Check ((Get-ArcadeFreezeVerdict -Status (St 500 -ProcessId 999) -ProcessAgeSeconds 1000 -GamePids @(100)) -eq "no-beacon") "no beacon of this run, old game: no-beacon, never a kill by itself"
Check ((Get-ArcadeFreezeVerdict -Status $null -ProcessAgeSeconds 1000 -GamePids @(100) -Responding $false) -eq "no-beacon-hung") "no beacon and the window not responding for long"
Check ((Get-ArcadeFreezeVerdict -Status $null -ProcessAgeSeconds 1000 -GamePids @(100) -Responding $true) -eq "no-beacon") "no beacon but responding: left alone"

Section "crash that never exits, and the planned-restart reasons"
Check ((Get-ArcadeFreezeVerdict -Status (St 40) -ProcessAgeSeconds 1000 -GamePids @(100) -CrashLine "appError called: Assertion failed: CurrentBlock < FNameMaxBlocks") -eq "crashed-hung") "a late heartbeat plus a fatal line in the log: crashed-hung after 30 s, not 90"
Check ((Get-ArcadeFreezeVerdict -Status (St 10) -ProcessAgeSeconds 1000 -GamePids @(100) -CrashLine "Assertion failed: x") -eq "ok") "a fatal-looking line while the heartbeat is fresh: ok"
Check ((Get-ArcadeFreezeVerdict -Status (St 40) -ProcessAgeSeconds 1000 -GamePids @(100)) -eq "ok") "40 s without a crash line is still ok"
$noon = [DateTime]::new(2026, 12, 16, 12, 0, 0)
Check ((Get-ArcadePlannedRestartReason -Status (St 5 -Attract $true) -LocalNow $noon -UptimeSeconds (5 * 3600)) -like "uptime 5.0 h") "idle on the Wall after 5 h: planned restart for uptime"
Check ((Get-ArcadePlannedRestartReason -Status (St 5) -LocalNow $noon -UptimeSeconds (3 * 3600)) -eq "") "after 3 h: nothing"
Check ((Get-ArcadePlannedRestartReason -Status (St 5 -Session $true) -LocalNow $noon -UptimeSeconds (9 * 3600)) -eq "") "never during a visitor session, however long it ran"
Check ((Get-ArcadePlannedRestartReason -Status (St 5 -Idle 30) -LocalNow $noon -UptimeSeconds (9 * 3600)) -eq "") "never while somebody touched it 30 s ago"
$rn = St 5; $rn["restart-needed"] = $true
Check ((Get-ArcadePlannedRestartReason -Status $rn -LocalNow $noon -UptimeSeconds 600) -eq "restart-needed") "restart-needed (key with a dash) when idle: planned restart at any uptime"
$rn2 = St 5; $rn2["restart_needed"] = $true
Check ((Get-ArcadePlannedRestartReason -Status $rn2 -LocalNow $noon -UptimeSeconds 600) -eq "restart-needed") "restart_needed (underscore) is read too"
Check ((Get-ArcadePlannedRestartReason -Status (St 5 -State "restart-needed") -LocalNow $noon -UptimeSeconds 600) -eq "restart-needed") "restart-needed as the state is read too"
$rn3 = St 5 -Session $true; $rn3["restart-needed"] = $true
Check ((Get-ArcadePlannedRestartReason -Status $rn3 -LocalNow $noon) -eq "") "restart-needed waits for the visitor to finish"

Section "restart_needed exit"
$rr = Join-Path $env:TEMP ("arcade_rn_test_" + [Guid]::NewGuid().ToString("N").Substring(0, 8))
New-Item -ItemType Directory -Path (Join-Path $rr "GroundTruth\Saved") -Force | Out-Null
$stf = Join-Path $rr "GroundTruth\Saved\arcade_status.json"
Write-ArcadeJson $stf @{ utc_unix = (Get-ArcadeRealUnix) - 5; pid = 1; state = "Exiting"; restart_needed = $true; fname_mb = 650; last_quit = "" }
Check (Test-ArcadeRestartNeededExit $rr) "Exiting + restart_needed true, 5 s old: restart owed"
Write-ArcadeJson $stf @{ utc_unix = (Get-ArcadeRealUnix) - 5; pid = 1; state = "Exiting"; restart_needed = $false }
Check (-not (Test-ArcadeRestartNeededExit $rr)) "Exiting without the flag: a normal exit"
Write-ArcadeJson $stf @{ utc_unix = (Get-ArcadeRealUnix) - 600; pid = 1; state = "Exiting"; restart_needed = $true }
Check (-not (Test-ArcadeRestartNeededExit $rr)) "an old status never restarts a game somebody closed"
Write-ArcadeJson $stf @{ utc_unix = (Get-ArcadeRealUnix) - 5; pid = 1; state = "Wall"; restart_needed = $true }
Check (-not (Test-ArcadeRestartNeededExit $rr)) "not an Exiting status: not an exit"
Remove-Item -LiteralPath $rr -Recurse -Force -ErrorAction SilentlyContinue

Section "kill limit"
$n = 1000000L
Check (Test-ArcadeKillAllowed -Kills @() -NowUnix $n) "no kills yet: allowed"
Check (Test-ArcadeKillAllowed -Kills @(($n - 100), ($n - 200)) -NowUnix $n) "two kills in the hour: a third is allowed"
Check (-not (Test-ArcadeKillAllowed -Kills @(($n - 100), ($n - 200), ($n - 300)) -NowUnix $n)) "three in the hour: no fourth"
Check (Test-ArcadeKillAllowed -Kills @(($n - 100), ($n - 200), ($n - 4000)) -NowUnix $n) "a kill older than an hour does not count"

Section "nightly restart rule"
$at = [DateTime]::new(2026, 12, 16, 5, 35, 0)
Check (Test-ArcadeNightlyRestartDue -Status (St 5 -Attract $true) -LocalNow $at) "05:35, idle on the Wall/attract: due"
Check (-not (Test-ArcadeNightlyRestartDue -Status (St 5) -LocalNow ([DateTime]::new(2026, 12, 16, 14, 0, 0)))) "mid-afternoon: not due"
Check (-not (Test-ArcadeNightlyRestartDue -Status (St 5) -LocalNow ([DateTime]::new(2026, 12, 16, 5, 29, 0)))) "05:29: not yet"
Check (-not (Test-ArcadeNightlyRestartDue -Status (St 5) -LocalNow ([DateTime]::new(2026, 12, 16, 6, 31, 0)))) "after the hour window: not due"
Check (-not (Test-ArcadeNightlyRestartDue -Status (St 5) -LocalNow $at -LastDate "2026-12-16")) "already done today"
Check (-not (Test-ArcadeNightlyRestartDue -Status (St 5 -Session $true) -LocalNow $at)) "a visitor session: not due"
Check (-not (Test-ArcadeNightlyRestartDue -Status (St 5 -Idle 30) -LocalNow $at)) "touched 30 s ago: not due"
Check (-not (Test-ArcadeNightlyRestartDue -Status (St 5) -LocalNow $at -At "off")) "off turns it off"
Check (-not (Test-ArcadeNightlyRestartDue -Status (St 90) -LocalNow $at)) "a stale heartbeat is the watchdog's business, not a planned restart"

Section "the tick against a throw-away install"
$root = Join-Path $env:TEMP ("arcade_wd_test_" + [Guid]::NewGuid().ToString("N").Substring(0, 8))
New-Item -ItemType Directory -Path (Join-Path $root "GroundTruth\Saved\Logs") -Force | Out-Null
$gameExe = Join-Path $root "TerrainRunARCADE.exe"
Copy-Item -LiteralPath (Join-Path $env:SystemRoot "System32\PING.EXE") -Destination $gameExe
$outside = $null; $game = $null
try {
  $game = Start-Process -FilePath $gameExe -ArgumentList "-n 300 127.0.0.1" -PassThru -WindowStyle Hidden
  $outside = Start-Process -FilePath (Join-Path $env:SystemRoot "System32\PING.EXE") -ArgumentList "-n 300 127.0.0.1" -PassThru -WindowStyle Hidden
  Start-Sleep -Milliseconds 800
  Set-Content -LiteralPath (Join-Path $root "GroundTruth\Saved\Logs\GroundTruth.log") -Value @("LogGroundTruth: Display: Wall movie playing", "LogCesium: GET https://example.invalid/x?access_token=SECRETVALUE123&y=1 done") -Encoding UTF8
  function Put-Status { param([long]$Ago, [string]$State = "Wall", [int]$ProcessId, [bool]$Attract = $false, [double]$Idle = 900)
    Write-ArcadeJson (Join-Path $root "GroundTruth\Saved\arcade_status.json") @{ utc_unix = ((Get-ArcadeRealUnix) - $Ago); pid = $ProcessId; state = $State; session = $false; on_wall = $true; attract = $Attract; loading = $false; idle_seconds = $Idle; quit_armed = $false; last_quit = "" } }
  $wd = New-ArcadeWatchdog -InstallRoot $root -NightlyAt "05:30"
  $wd.NowLocal = { [DateTime]::new(2026, 12, 16, 12, 0, 0) }
  Put-Status -Ago 3 -ProcessId $game.Id
  Check ((Invoke-ArcadeWatchdogTick $wd $game) -eq "ok") "a healthy game: ok"
  Put-Status -Ago 200 -ProcessId $game.Id
  Check ((Invoke-ArcadeWatchdogTick $wd $game) -eq "stale-1") "the first stale look only counts"
  Check (-not $game.HasExited) "... and kills nothing"
  Check ((Invoke-ArcadeWatchdogTick $wd $game) -eq "killed-frozen") "the second stale look kills"
  $game.WaitForExit(5000) | Out-Null
  Check $game.HasExited "the game process is gone"
  Check (-not $outside.HasExited) "a process outside the install is untouched"
  $log = Get-Content -LiteralPath (Join-Path $root "Updates\updater.log") -Raw
  Check ($log -match "watchdog: game frozen \(frozen\)") "the log says 'game frozen' with the verdict"
  Check ($log -match "watchdog: log\| .*Wall movie playing") "the last game log lines are in the log"
  Check (($log -notmatch "SECRETVALUE123") -and ($log -match "access_token=REDACTED")) "a token-shaped value in the game log is redacted"
  Check ($wd.Kills.Count -eq 1) "the kill is on record"

  # Limit: three kills in an hour, then it leaves the game alone and says so.
  $wd2 = New-ArcadeWatchdog -InstallRoot $root -MaxKills 3
  $script:Stubbed = 0
  $wd2.KillAction = { param($r, $v, $s, $resp) $script:Stubbed++ }
  Put-Status -Ago 300 -ProcessId 4242
  $words = @(); for ($i = 0; $i -lt 10; $i++) { $words += (Invoke-ArcadeWatchdogTick $wd2 $null) }
  Check ($script:Stubbed -eq 3) ("exactly 3 kills in a row, then none (got " + $script:Stubbed + "; " + ($words -join ",") + ")")
  Check ($words -contains "kill-limit") "then it says kill-limit"
  Check (Test-Path -LiteralPath (Join-Path $root "GroundTruth\Saved\watchdog_stopped.txt")) "and leaves a visible file for the staff"
  Check ((Get-Content -LiteralPath (Join-Path $root "Updates\updater.log") -Raw) -match "limit: leaving it alone") "and logs it once"

  # A hung exit.
  Remove-Item -LiteralPath (Join-Path $root "GroundTruth\Saved\watchdog_stopped.txt") -Force
  $wd3 = New-ArcadeWatchdog -InstallRoot $root
  $wd3.KillAction = { param($r, $v, $s, $resp) $script:LastVerdict = $v }
  Put-Status -Ago 150 -State "Exiting" -ProcessId 4242
  [void](Invoke-ArcadeWatchdogTick $wd3 $null); $w = Invoke-ArcadeWatchdogTick $wd3 $null
  Check (($w -eq "killed-exit-hung") -and ($script:LastVerdict -eq "exit-hung")) "an exit that never finishes is killed as exit-hung"

  # A crash whose handler never lets go: the log ends in the assertion, the heartbeat is 40 s old.
  Set-Content -LiteralPath (Join-Path $root "GroundTruth\Saved\Logs\GroundTruth.log") -Value @("LogGroundTruth: Display: Wall", "[2026.12.14-22.06.01]LogWindows: Error: appError called: Assertion failed: CurrentBlock < FNameMaxBlocks [FName overflow] access_token=SECRETVALUE456") -Encoding UTF8
  (Get-Item -LiteralPath (Join-Path $root "GroundTruth\Saved\Logs\GroundTruth.log")).LastWriteTime = (Get-Date).AddMinutes(-3)
  $wd5 = New-ArcadeWatchdog -InstallRoot $root
  $script:V5 = ""; $wd5.KillAction = { param($r, $v, $s, $resp) $script:V5 = $v }
  Put-Status -Ago 40 -ProcessId 4242
  [void](Invoke-ArcadeWatchdogTick $wd5 $null); $w5 = Invoke-ArcadeWatchdogTick $wd5 $null
  Check (($w5 -eq "killed-crashed-hung") -and ($script:V5 -eq "crashed-hung")) "a dead-in-the-handler game is killed after ~30 s of silence (two looks)"
  Check ((Get-ArcadeCrashLine $root) -match "FName overflow") "the crash line is found in the log"
  Check ((Get-ArcadeCrashLine $root) -notmatch "SECRETVALUE456") "and is redacted"
  Write-ArcadeCrashNote $root 3
  $lg = Get-Content -LiteralPath (Join-Path $root "Updates\updater.log") -Raw
  Check ($lg -match "game crashed \(exit code 3\): .*CurrentBlock < FNameMaxBlocks") "after an exit, updater.log says 'game crashed: <assertion>'"
  # A log that is still being written is not a crash, whatever it says.
  (Get-Item -LiteralPath (Join-Path $root "GroundTruth\Saved\Logs\GroundTruth.log")).LastWriteTime = Get-Date
  Check ((Get-ArcadeCrashLine $root) -eq "") "a log written seconds ago is not a crash"

  # Planned restart by uptime and by restart-needed, through the real tick.
  Remove-Item -LiteralPath (Join-Path $root "GroundTruth\Saved\arcade_quit.flag") -Force -ErrorAction SilentlyContinue
  $wd6 = New-ArcadeWatchdog -InstallRoot $root -NightlyAt "off"
  $wd6.NowLocal = { [DateTime]::new(2026, 12, 16, 13, 0, 0) }; $wd6.UptimeOverrideSeconds = 5 * 3600
  $g6 = Start-Process -FilePath $gameExe -ArgumentList "-n 300 127.0.0.1" -PassThru -WindowStyle Hidden
  Start-Sleep -Milliseconds 500
  Put-Status -Ago 2 -ProcessId $g6.Id
  Check ((Invoke-ArcadeWatchdogTick $wd6 $g6) -eq "nightly-requested") "idle after 5 h: the planned restart is requested"
  Check ((Get-Content -LiteralPath (Join-Path $root "Updates\updater.log") -Raw) -match "planned restart requested \(uptime 5\.0 h\)") "and logged as 'planned restart requested (uptime 5.0 h)'"
  $wd6.NightlyRequestedUnix = (Get-ArcadeRealUnix) - 1000
  Check ((Invoke-ArcadeWatchdogTick $wd6 $g6) -eq "nightly-given-up") "untaken: withdrawn"
  Check ((Invoke-ArcadeWatchdogTick $wd6 $g6) -eq "ok") "and not asked again at once (30 min back-off)"
  try { $g6.Kill() } catch { }

  # Nightly restart: a fresh idle status at 05:35 writes the quit request once; withdrawn after the give-up time.
  Remove-Item -LiteralPath (Join-Path $root "GroundTruth\Saved\arcade_quit.flag") -Force -ErrorAction SilentlyContinue
  $game2 = Start-Process -FilePath $gameExe -ArgumentList "-n 300 127.0.0.1" -PassThru -WindowStyle Hidden
  Start-Sleep -Milliseconds 500
  $wd4 = New-ArcadeWatchdog -InstallRoot $root -NightlyAt "05:30" -NightlyGiveUpSeconds 900
  $wd4.NowLocal = { [DateTime]::new(2026, 12, 16, 5, 35, 0) }
  Put-Status -Ago 2 -ProcessId $game2.Id -Attract $true
  Check ((Invoke-ArcadeWatchdogTick $wd4 $game2) -eq "nightly-requested") "05:35 and idle: the planned restart is requested"
  Check (Test-Path -LiteralPath (Join-Path $root "GroundTruth\Saved\arcade_quit.flag")) "through the orderly quit request file"
  Check ((Invoke-ArcadeWatchdogTick $wd4 $game2) -eq "ok") "and not requested a second time"
  Check (-not $game2.HasExited) "the watchdog itself never kills for a planned restart"
  $wd4.NightlyRequestedUnix = (Get-ArcadeRealUnix) - 1000
  Check ((Invoke-ArcadeWatchdogTick $wd4 $game2) -eq "nightly-given-up") "a request nobody took in 15 min is withdrawn"
  Check (-not (Test-Path -LiteralPath (Join-Path $root "GroundTruth\Saved\arcade_quit.flag"))) "the request file is gone"
  Check ((Invoke-ArcadeWatchdogTick $wd4 $game2) -eq "ok") "no second try the same day"
  try { $game2.Kill() } catch { }
} finally {
  foreach ($p in @($game, $outside)) { if ($p) { try { if (-not $p.HasExited) { $p.Kill() } } catch { } } }
  Start-Sleep -Milliseconds 300
  Remove-Item -LiteralPath $root -Recurse -Force -ErrorAction SilentlyContinue
}
Write-Host ""
Write-Host ("{0} of {1} checks passed" -f ($script:Checks - $script:Fails), $script:Checks)
if ($script:Fails -gt 0) { exit 1 }
