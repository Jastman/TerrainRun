<#
  TERRAIN RUN ARCADE: the overnight self-update, end to end, with the REAL packaged game and the REAL launcher (Docs\GroundTruth\ARCADE_RELEASE.md).

      powershell -NoProfile -ExecutionPolicy Bypass -File Unreal\GroundTruth\Tools\arcade_release\Test-ArcadeUpdateRealGame.ps1 [-Runs outside,mission,update] [-Keep]

  It cuts two releases of the current package with windows\Release-Arcade.ps1 (test tags arcade-2000.01.01-1 and -2), installs the first into a temp
  folder with windows\Install-Arcade.ps1, and starts the launcher of THAT install the way its Desktop shortcut does, with the second release as a local
  feed. Three runs of the game, in a 1280x720 window:
      outside   the clock says 15:00 US Eastern. The cabinet idles into the attract flight for longer than the idle time: nothing is fetched, nothing asked.
      mission   23:30 Eastern. A scripted visitor (the P1 side of the cabinet) flies a mission: while they play nothing is fetched or unpacked, the
                launcher asks nothing, and a quit flag put there by hand is not even read by the game.
      update    01:00 Eastern, nobody there. The release is fetched, unpacked and verified; the launcher asks; the game accepts during the attract
                flight, leaves by itself on the Wall; the swap; the restart; the health watch; the version reported.
  Test-only settings, each written into the updater's own log: the clock (ARCADE_UPDATER_FAKE_NOW_UTC), the feed (ARCADE_UPDATER_FEED), the launcher's
  idle time (ARCADE_UPDATER_MIN_IDLE: -MinIdleSeconds, 120 s instead of 600), and -GTIdleAttract so the attract flight starts after 20 s instead of
  5 minutes. The game's own rules are as on the cabinet: its 120 s floor, its one-second look for the flag, "only on the Wall".

  It takes the arcade 'run' lock for the game runs (one packaged game at a time on this PC; the release script takes 'build' and 'run' itself), puts
  nothing outside its work folder (the shortcut goes to a temp folder, there is no startup entry, C:\TerrainRunARCADE is not touched) and deletes the
  work folder at the end, because the install and the feeds hold copies of the token files. Exit code 0 when every check passed.
#>
param(
  [string]$WorkDir = "",
  [string[]]$Runs = @("outside", "mission", "update"),
  [string]$Res = "1280x720",
  [int]$MinIdleSeconds = 120,
  [int]$IdleAttractSeconds = 20,
  [int]$MissionPressSeconds = 25,
  [int]$LockWaitMinutes = 90,
  [switch]$Keep
)
$ErrorActionPreference = "Stop"
$RepoRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot "..\..\..\.."))
$UpdaterScript = Join-Path $RepoRoot "Unreal\GroundTruth\Scripts\arcade_updater_win.ps1"
$ReleaseScript = Join-Path $RepoRoot "windows\Release-Arcade.ps1"
$InstallScript = Join-Path $RepoRoot "windows\Install-Arcade.ps1"
$Package = Join-Path $RepoRoot "Saved\Packaged\TerrainRun-ARCADE\Windows"
. $UpdaterScript
$PS = Join-Path $env:SystemRoot "System32\WindowsPowerShell\v1.0\powershell.exe"
$Runs = @($Runs | ForEach-Object { $_ -split "," } | ForEach-Object { $_.Trim().ToLowerInvariant() } | Where-Object { $_ })
foreach ($r in $Runs) { if (@("outside", "mission", "update") -notcontains $r) { throw "-Runs: unknown run '$r' (outside, mission, update)" } }

if (-not $WorkDir) { $WorkDir = Join-Path (Get-ArcadeLongPath ([IO.Path]::GetTempPath())) "tra-e2e" }
$WorkDir = [IO.Path]::GetFullPath($WorkDir).TrimEnd("\")
if ($WorkDir.Length -gt 70) { throw "the work folder path is too long ($($WorkDir.Length) characters): the install below it must stay under 80" }
if ($WorkDir -like "C:\TerrainRunARCADE*" -or $WorkDir.StartsWith($RepoRoot, [StringComparison]::OrdinalIgnoreCase)) { throw "the work folder must be a temp folder, not $WorkDir" }
$Marker = Join-Path $WorkDir "tra-e2e.marker"
if (Test-Path -LiteralPath $WorkDir) {
  if (-not (Test-Path -LiteralPath $Marker)) { throw "$WorkDir exists and is not a work folder of this test: not touching it" }
  if ((Get-ArcadeGameProcesses $WorkDir).Count -gt 0) { throw "a game from $WorkDir is still running: stop it first" }
  Remove-Item -LiteralPath $WorkDir -Recurse -Force
}
[void][IO.Directory]::CreateDirectory($WorkDir)
[IO.File]::WriteAllText($Marker, "work folder of Test-ArcadeUpdateRealGame.ps1; it may be deleted`r`n")
$WorkDir = Get-ArcadeLongPath $WorkDir
$Inst = Join-Path $WorkDir "inst"; $FeedA = Join-Path $WorkDir "feed-1"; $FeedB = Join-Path $WorkDir "feed-2"; $Logs = Join-Path $WorkDir "logs"; $Desk = Join-Path $WorkDir "desktop"
[void][IO.Directory]::CreateDirectory($Logs)
$TagA = "arcade-2000.01.01-1"; $TagB = "arcade-2000.01.01-2"   # a date no real release has
$Flag = Get-ArcadeQuitFlagPath $Inst
$UpdLog = Join-Path $Inst "Updates\updater.log"

$script:Fails = 0; $script:Checks = 0; $script:W = $null; $script:RunMutex = $null; $script:Facts = New-Object Collections.ArrayList
function Check { param($Ok, [string]$What) $script:Checks++; if ($Ok) { Write-Host "  ok    $What" } else { $script:Fails++; Write-Host "  FAIL  $What" -ForegroundColor Red } }
function Section { param([string]$Title) Write-Host ""; Write-Host ("== " + $Title) }
function Fact { param([string]$Text) [void]$script:Facts.Add($Text); Write-Host ("  note  " + $Text) }
function Get-Lines { param([string]$Path) $t = Read-ArcadeText $Path; if (-not $t) { return @() }; return @($t -split "`r?`n" | Where-Object { $_ }) }
function Run-Child { param([string[]]$ChildArgs)
  $psi = New-Object Diagnostics.ProcessStartInfo($PS, ($ChildArgs -join " ")); $psi.UseShellExecute = $false; $psi.CreateNoWindow = $true; $psi.RedirectStandardOutput = $true
  $p = [Diagnostics.Process]::Start($psi); $out = $p.StandardOutput.ReadToEnd(); $p.WaitForExit()
  return @{ Code = $p.ExitCode; Out = $out }
}

# ---------------------------------------------------------------- the 'run' lock: one packaged game at a time on this PC
function Enter-RunLock {
  if ($script:RunMutex) { return }
  $m = New-Object Threading.Mutex($false, "Global\TerrainRunARCADE-run")
  Write-Host ("  [{0}] waiting for the arcade 'run' lock ..." -f (Get-Date -Format "HH:mm:ss"))
  $held = $false
  try { $held = $m.WaitOne([TimeSpan]::FromMinutes($LockWaitMinutes)) } catch [Threading.AbandonedMutexException] { $held = $true }
  if (-not $held) { $m.Dispose(); throw "could not get the 'run' lock in $LockWaitMinutes minutes" }
  $script:RunMutex = $m
  # Somebody's game may still be closing, or was started without the lock: the launcher refuses to start beside any TerrainRunARCADE.
  for ($i = 0; $i -lt 60 -and @(Get-Process -Name "TerrainRunARCADE*" -ErrorAction SilentlyContinue).Count -gt 0; $i++) { Start-Sleep -Seconds 5 }
  if (@(Get-Process -Name "TerrainRunARCADE*" -ErrorAction SilentlyContinue).Count -gt 0) { Exit-RunLock; throw "another TerrainRunARCADE is running and did not end within 5 minutes" }
}
function Exit-RunLock { if ($script:RunMutex) { try { $script:RunMutex.ReleaseMutex() } catch { }; $script:RunMutex.Dispose(); $script:RunMutex = $null } }

# ---------------------------------------------------------------- one run of the launcher, watched from outside
function Say-T { param([string]$Text) Write-Host ("  +{0,5:N0} s  {1}" -f ([DateTime]::UtcNow - $script:W.T0).TotalSeconds, $Text) }

function Start-Run {
  param([string]$Name, [string]$FakeNowUtc, [string[]]$GameArgs = @())
  Enter-RunLock
  $launchLog = Join-Path $Logs ("launch-" + $Name + ".log")
  $launcher = Join-Path $Inst "Launcher\arcade_launch_win.ps1"
  # Exactly the Desktop shortcut's command (windows\Install-Arcade.ps1), plus a window instead of full screen. Game switches go in unquoted: the launcher
  # takes a QUOTED one for its -Exe (found with its own -WhatIf, 2026-12-07), and an unquoted -Name=C:/path reaches the game whole.
  $arguments = '-NoProfile -ExecutionPolicy Bypass -File "' + $launcher + '" -Windowed -Res ' + $Res + ' ' + ($GameArgs -join " ")
  $set = @{ ARCADE_UPDATER_FEED = $FeedB; ARCADE_UPDATER_FAKE_NOW_UTC = $FakeNowUtc; ARCADE_UPDATER_MIN_IDLE = [string]$MinIdleSeconds; ARCADE_LAUNCH_LOG = $launchLog }
  $clear = @("ARCADE_EXE", "ARCADE_RES", "ARCADE_UPDATER_ECHO", "ARCADE_UPDATER_CHECK_MINUTES", "CESIUM_ION_TOKEN", "GT_SPLAT_ION_TOKEN", "BOOTH_SPLAT")
  $old = @{}
  foreach ($k in (@($set.Keys) + $clear)) { $old[$k] = [Environment]::GetEnvironmentVariable($k, "Process") }
  $left = Read-ArcadeStatus $Inst   # the last status of an earlier run's game: the launcher may judge by it, the watch below must not take it for this run's
  $proc = $null
  try {
    foreach ($k in $set.Keys) { [Environment]::SetEnvironmentVariable($k, $set[$k], "Process") }
    foreach ($k in $clear) { [Environment]::SetEnvironmentVariable($k, $null, "Process") }
    $psi = New-Object Diagnostics.ProcessStartInfo($PS, $arguments); $psi.UseShellExecute = $false; $psi.CreateNoWindow = $true; $psi.WorkingDirectory = $Inst
    $proc = [Diagnostics.Process]::Start($psi)
  } finally { foreach ($k in @($old.Keys)) { [Environment]::SetEnvironmentVariable($k, $old[$k], "Process") } }
  $script:W = @{ Name = $Name; Launcher = $proc; T0 = [DateTime]::UtcNow; LaunchLog = $launchLog; Key = ""; Status = $null; Pids = @(); States = @{}; Quits = @(); At = @{}
                 StalePid = $(if ($left) { [int]$left.pid } else { 0 })
                 SeenAttract = $false; SeenSession = $false; MaxIdleUnattended = 0.0; MaxIdleSession = 0.0; FlagSeen = $false
                 UpdBase = (Get-Lines $UpdLog).Count; UpdShown = (Get-Lines $UpdLog).Count; LaunchShown = 0; Upd = @(); Launch = @() }
  Say-T ("launcher started (pid {0}); its clock starts at {1}" -f $proc.Id, $FakeNowUtc)
}

function Mark { param([string]$Name) if (-not $script:W.At.ContainsKey($Name)) { $script:W.At[$Name] = ([DateTime]::UtcNow - $script:W.T0).TotalSeconds } }

function Step-Watch {
  $w = $script:W
  $s = Read-ArcadeStatus $Inst
  if ($s -and [int]$s.pid -eq $w.StalePid) { $s = $null }   # the status the game of an earlier run left behind is not this run's
  $w.Status = $s
  if ((Test-Path -LiteralPath $Flag) -and -not $w.FlagSeen) { $w.FlagSeen = $true; Mark "flag"; Say-T "the quit flag is in the game's Saved folder" }
  if ($s) {
    if ($w.Pids -notcontains [int]$s.pid) { $w.Pids += [int]$s.pid }
    $w.States[[string]$s.state] = $true
    if ($s.on_wall) { Mark "wall" }
    if ($s.attract) { $w.SeenAttract = $true; Mark "attract" }
    if ($s.session) { $w.SeenSession = $true; Mark "session"; if ([double]$s.idle_seconds -gt $w.MaxIdleSession) { $w.MaxIdleSession = [double]$s.idle_seconds } }
    elseif ([double]$s.idle_seconds -gt $w.MaxIdleUnattended) { $w.MaxIdleUnattended = [double]$s.idle_seconds }
    if ([string]$s.last_quit -ne "none" -and $w.Quits -notcontains [string]$s.last_quit) { $w.Quits += [string]$s.last_quit; Mark ("quit-" + [string]$s.last_quit) }
    if ($s.quit_armed) { Mark "armed" }
    $key = "{0}|{1}|{2}|{3}|{4}|{5}" -f $s.state, $s.attract, $s.session, $s.quit_armed, $s.last_quit, $s.pid
    if ($key -ne $w.Key) {
      $w.Key = $key
      $who = $(if ($s.session) { "a visitor's session" } elseif ($s.attract) { "attract flight" } elseif ($s.on_wall) { "nobody there" } else { "-" })
      Say-T ("game status: {0} ({1}), untouched {2:N0} s, armed {3}, last_quit {4}, pid {5}" -f $s.state, $who, [double]$s.idle_seconds, [bool]$s.quit_armed, $s.last_quit, $s.pid)
    }
  }
  $u = Get-Lines $UpdLog
  for ($i = $w.UpdShown; $i -lt $u.Count; $i++) { Say-T ("updater log: " + ($u[$i] -replace '^\S+\s', '')) }
  $w.UpdShown = [Math]::Max($w.UpdShown, $u.Count)
  $w.Upd = @(if ($u.Count -gt $w.UpdBase) { $u[$w.UpdBase..($u.Count - 1)] })
  $l = Get-Lines $w.LaunchLog
  for ($i = $w.LaunchShown; $i -lt $l.Count; $i++) { if ($l[$i] -match "Started |ended after|Restarting|Update applied|Installed release|ion token|clean exit|restart \d|already|Refusing|Self-update") { Say-T ("launcher log: " + ($l[$i] -replace '^\S+\s\S+\s', '')) } }
  $w.LaunchShown = [Math]::Max($w.LaunchShown, $l.Count); $w.Launch = $l
}

function Wait-Until {
  # Samples twice a second until the condition holds. $false when the time runs out, or when the launcher and the game are both gone.
  param([scriptblock]$Condition, [int]$TimeoutSec, [string]$What)
  $end = [DateTime]::UtcNow.AddSeconds($TimeoutSec)
  while ($true) {
    Step-Watch
    if (& $Condition) { return $true }
    if ([DateTime]::UtcNow -ge $end) { Say-T ("TIMED OUT after {0} s waiting for: {1}" -f $TimeoutSec, $What); return $false }
    if ($script:W.Launcher.HasExited -and (Get-ArcadeGameProcesses $Inst).Count -eq 0) { Step-Watch; if (& $Condition) { return $true }; Say-T ("the launcher and the game are gone while waiting for: " + $What); return $false }
    Start-Sleep -Milliseconds 500
  }
}
function Watch-For { param([int]$Seconds) $end = [DateTime]::UtcNow.AddSeconds($Seconds); while ([DateTime]::UtcNow -lt $end) { Step-Watch; Start-Sleep -Milliseconds 500 } }

function Stop-Run {
  # The launcher first (it would start the game again), then the game it leaves behind. This is the test ending its own run, not the updater.
  param([switch]$KeepLock)
  $w = $script:W
  if ($w) {
    Step-Watch
    if (-not $w.Launcher.HasExited) { try { Stop-Process -Id $w.Launcher.Id -Force -ErrorAction Stop } catch { } ; [void]$w.Launcher.WaitForExit(10000) }
    foreach ($p in (Get-ArcadeGameProcesses $Inst)) { try { Stop-Process -Id $p.Id -Force -ErrorAction Stop } catch { } }
    for ($i = 0; $i -lt 40 -and (Get-ArcadeGameProcesses $Inst).Count -gt 0; $i++) { Start-Sleep -Milliseconds 500 }
    Say-T "run ended by the test (launcher stopped, then the game)"
    if (Test-Path -LiteralPath $Flag) { try { [IO.File]::Delete($Flag) } catch { } }
  }
  if (-not $KeepLock) { Exit-RunLock }
}

function Get-StageSnapshot {
  # What the updater has fetched and unpacked for the new release so far: file count and bytes.
  $dir = Join-Path $Inst ("Updates\" + $TagB)
  if (-not (Test-Path -LiteralPath $dir)) { return "nothing" }
  $n = 0; $bytes = 0L
  foreach ($f in @(Get-ChildItem -LiteralPath $dir -Recurse -Force -File -ErrorAction SilentlyContinue)) { $n++; $bytes += $f.Length }
  return ("{0} files, {1:N0} bytes" -f $n, $bytes)
}
function Test-UpdLine { param([string]$Pattern) return (@($script:W.Upd | Where-Object { $_ -match $Pattern }).Count -gt 0) }

# The NTFS file ID: a rename keeps it, another file has another one. It tells "the same exe, moved to Previous" from "a new exe in its place", which
# neither the bytes (both test releases are cut from one package) nor the file times (tar puts the packaged ones back) can.
Add-Type -TypeDefinition @'
using System; using System.IO; using System.Runtime.InteropServices; using Microsoft.Win32.SafeHandles;
public static class TraFileId {
  [StructLayout(LayoutKind.Sequential)] struct Info { public uint Attributes, CreationLow, CreationHigh, AccessLow, AccessHigh, WriteLow, WriteHigh, Volume, SizeHigh, SizeLow, Links, IndexHigh, IndexLow; }
  [DllImport("kernel32.dll", SetLastError = true)] static extern bool GetFileInformationByHandle(SafeFileHandle handle, out Info info);
  public static string Of(string path) {
    using (FileStream fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete)) {
      Info i; if (!GetFileInformationByHandle(fs.SafeFileHandle, out i)) return "";
      return i.Volume.ToString("X8") + "-" + i.IndexHigh.ToString("X8") + i.IndexLow.ToString("X8");
    }
  }
}
'@
function Get-FileId { param([string]$Path) try { return [TraFileId]::Of($Path) } catch { return "" } }

$startupLink = Join-Path ([Environment]::GetFolderPath("Startup")) "Terrain Run ARCADE.lnk"
$desktopLink = Join-Path ([Environment]::GetFolderPath("Desktop")) "Terrain Run ARCADE.lnk"
$linksBefore = "{0}|{1}" -f (Test-Path -LiteralPath $startupLink), (Test-Path -LiteralPath $desktopLink)
$realInstallBefore = Test-Path -LiteralPath "C:\TerrainRunARCADE"
$sw = [Diagnostics.Stopwatch]::StartNew()

try {
  # ---------------------------------------------------------------- releases and the install
  Section "two releases of the current package (windows\Release-Arcade.ps1) and a first install (windows\Install-Arcade.ps1)"
  $exe = Get-Item -LiteralPath (Join-Path $Package "GroundTruth\Binaries\Win64\TerrainRunARCADE.exe")
  Fact ("the package under test: TerrainRunARCADE.exe of {0:yyyy-MM-dd HH:mm} local time, {1:N0} bytes" -f $exe.LastWriteTime, $exe.Length)
  foreach ($pair in @(@($TagA, $FeedA), @($TagB, $FeedB))) {
    $r = Run-Child @("-NoProfile", "-ExecutionPolicy", "Bypass", "-File", ('"' + $ReleaseScript + '"'), "-IgnoreNextNotes", "-Version", $pair[0], "-OutDir", ('"' + $pair[1] + '"'), "-NoSymbols", "-LockWaitMinutes", "$LockWaitMinutes")
    Check ($r.Code -eq 0 -and (Test-Path -LiteralPath (Join-Path $pair[1] "latest.json"))) ("release " + $pair[0] + " cut from the package")
    if ($r.Code -ne 0) { Write-Host $r.Out; throw "the release could not be cut" }
    if ($r.Out -match "cesium_ion") { Check $false "the release output names no token file" }
  }
  $verB = Read-ArcadeJson (Join-Path $FeedB "version.json")
  Fact ("release {0}: {1} files, {2:N0} bytes unpacked, parts {3}" -f $TagB, @($verB.files).Count, [long]$verB.payload_bytes, ((@($verB.parts) | ForEach-Object { $_.name }) -join " "))
  $r = Run-Child @("-NoProfile", "-ExecutionPolicy", "Bypass", "-File", ('"' + $InstallScript + '"'), "-InstallRoot", ('"' + $Inst + '"'), "-Feed", ('"' + $FeedA + '"'), "-DesktopDir", ('"' + $Desk + '"'))
  if ($r.Code -ne 0) { Write-Host $r.Out }
  $v = Get-InstalledVersion $Inst
  Check ($r.Code -eq 0 -and $v -and $v.tag -eq $TagA) ("Install-Arcade.ps1 installed " + $TagA + " into the temp folder")
  Check ((Test-Path -LiteralPath (Join-Path $Inst "TerrainRunARCADE.exe")) -and (Test-Path -LiteralPath (Join-Path $Inst "Launcher\arcade_launch_win.ps1")) -and (Test-Path -LiteralPath (Join-Path $Inst "Launcher\arcade_updater_win.ps1")) -and (Test-Path -LiteralPath (Join-Path $Inst "Icon\TerrainRunARCADE.ico"))) "the install has the game, the launcher, the updater and the icon"
  Check (@(Get-ChildItem -LiteralPath (Join-Path $Inst "Tokens") -Force -File -ErrorAction SilentlyContinue).Count -ge 1) "the install has its Tokens folder (looked at, never opened here)"
  Check ((Test-Path -LiteralPath (Join-Path $Desk "Terrain Run ARCADE.lnk")) -and ("{0}|{1}" -f (Test-Path -LiteralPath $startupLink), (Test-Path -LiteralPath $desktopLink)) -eq $linksBefore) "the shortcut went to the temp folder; the real Desktop and Startup folders are as they were"
  # The cabinet's own file, which no update may move.
  $cabinetFile = Join-Path $Inst "GroundTruth\Saved\SaveGames\e2e_keep.txt"
  [void][IO.Directory]::CreateDirectory((Split-Path -Parent $cabinetFile)); [IO.File]::WriteAllText($cabinetFile, "kept")

  # ---------------------------------------------------------------- outside the window
  if ($Runs -contains "outside") {
    Section "run 'outside': 15:00 US Eastern, release $TagB is published, the cabinet is left alone"
    Start-Run "outside" "2026-12-07T20:00:00Z" @("-GTIdleAttract=$IdleAttractSeconds")
    $okWall = Wait-Until { $script:W.Status -and $script:W.Status.on_wall } 300 "the game on the Wall"
    $okAttract = Wait-Until { $script:W.SeenAttract } 240 "the attract flight"
    $okIdle = Wait-Until { $script:W.MaxIdleUnattended -ge ($MinIdleSeconds + 20) } ($MinIdleSeconds + 240) "untouched for longer than the idle time"
    Step-Watch
    $w = $script:W
    Check ($okWall -and $okAttract) ("the game reached the Wall ({0:N0} s after the launcher started) and began an attract flight by itself ({1:N0} s)" -f $w.At["wall"], $w.At["attract"])
    Check $okIdle ("nobody touched it for {0:N0} s (the updater's idle time in this test is {1} s)" -f $w.MaxIdleUnattended, $MinIdleSeconds)
    Check ((Test-UpdLine "TEST OVERRIDES in force") -and (Test-UpdLine "now: outside-window") -and @($w.Upd | Where-Object { $_ -match " now: " -and $_ -notmatch "outside-window" }).Count -eq 0) "the updater's only answer in this run: outside-window"
    Check (-not (Test-Path -LiteralPath (Join-Path $Inst ("Updates\" + $TagB))) -and ([string](Get-ArcadeUpdateState $Inst).latest_source) -notmatch [regex]::Escape($FeedB)) "nothing was fetched; the feed was not even asked"
    Check (-not $w.FlagSeen -and $w.Quits.Count -eq 0 -and -not (Test-UpdLine "asked the game to leave")) "no quit request was written and the game saw none"
    Check ($w.Pids.Count -eq 1 -and (Get-Process -Id $w.Pids[0] -ErrorAction SilentlyContinue) -and (Get-InstalledVersion $Inst).tag -eq $TagA) "the same game process ran throughout; the install is still $TagA"
    Check (@($w.Launch | Where-Object { $_ -match "Cesium ion token: bundled with this install" }).Count -ge 1) "the launcher took the Cesium ion token from the install's Tokens folder (its log says where from, never the value)"
    Stop-Run
  }

  # ---------------------------------------------------------------- a mission in play
  if ($Runs -contains "mission") {
    Section "run 'mission': 23:30 US Eastern, a scripted visitor flies a mission"
    $visitor = Join-Path $WorkDir "visitor.txt"
    $lines = @("# Test-ArcadeUpdateRealGame.ps1: a visitor on the P1 side of the cabinet. Through the menus into a flight, then hands off the controls.",
               "Wall $MissionPressSeconds ArcP1B1", "Choose 3.0 ArcP1B1", "Choose 7.0 ArcP1B1", "Choose 11.0 ArcP1B1", "Brief 3.5 ArcP1B1", "Brief 8.0 ArcP1B1", "Any 1500 quit")
    [IO.File]::WriteAllText($visitor, (($lines -join "`n") + "`n"), (New-Object Text.ASCIIEncoding))
    Start-Run "mission" "2026-12-08T04:30:00Z" @("-GTInputScript=" + $visitor.Replace("\", "/"))
    $okWall = Wait-Until { $script:W.Status -and $script:W.Status.on_wall } 300 "the game on the Wall"
    $okSession = Wait-Until { $script:W.Status -and $script:W.Status.session } ($MissionPressSeconds + 300) "the visitor's session"
    $sessionAt = [DateTime]::UtcNow
    $okFly = Wait-Until { $script:W.Status -and $script:W.Status.session -and $script:W.Status.state -eq "Fly" } 420 "the visitor flying"
    Check ($okWall -and $okSession -and $okFly) ("the scripted visitor pressed a button on the Wall and is flying a mission (states seen: {0})" -f ((@($script:W.States.Keys) | Sort-Object) -join " "))
    $pidBefore = $(if ($script:W.Status) { [int]$script:W.Status.pid } else { 0 })
    # The game's own rule, tried directly: a quit request written by hand the moment the visitor flies (it asks for no idle time at all). With nobody
    # at the controls the aircraft meets the terrain within seconds, so the flag is watched through the flight first, then on into the session.
    $flagText = "quit reason=update min_idle=0 utc={0}`n" -f (Get-ArcadeRealUnix)
    [IO.File]::WriteAllText($Flag, $flagText, (New-Object Text.ASCIIEncoding))
    $flagAt = [DateTime]::UtcNow; $flySeconds = 0.0
    Say-T "the test wrote a quit flag by hand (min_idle=0)"
    while (([DateTime]::UtcNow - $flagAt).TotalSeconds -lt 20) {
      Step-Watch
      $s = $script:W.Status
      if (-not ($s -and $s.session -and $s.state -eq "Fly" -and [string]$s.last_quit -eq "none" -and (Read-ArcadeText $Flag) -eq $flagText)) { break }
      $flySeconds = ([DateTime]::UtcNow - $flagAt).TotalSeconds
      Start-Sleep -Milliseconds 500
    }
    Check ($flySeconds -ge 3 -and (Read-ArcadeText $Flag) -eq $flagText) ("in flight (state Fly) the flag lay there unread for the {0:N0} s the flight was watched: the game looks for it once a second, but never in a session" -f $flySeconds)
    # A step the updater began while the cabinet was still empty may run on for some seconds; after this pause it has ended.
    $rest = 45 - ([DateTime]::UtcNow - $sessionAt).TotalSeconds; if ($rest -gt 0) { Watch-For ([int]$rest) }
    $snap1 = Get-StageSnapshot; $snap1At = [DateTime]::UtcNow
    Watch-For 20
    $s = $script:W.Status
    $flagStill = (Test-Path -LiteralPath $Flag) -and (Read-ArcadeText $Flag) -eq $flagText
    Check ($flagStill -and $s -and $s.session -and [string]$s.last_quit -eq "none" -and [int]$s.pid -eq $pidBefore -and (Get-Process -Id $pidBefore -ErrorAction SilentlyContinue)) ("{0:N0} s after it was written the flag still lies there unread; the same session is now in state {1} and the game says last_quit none" -f ([DateTime]::UtcNow - $flagAt).TotalSeconds, $(if ($s) { $s.state } else { "?" }))
    # (It is taken away well before the session can end: back on the Wall the game would read it, as it should.)
    try { [IO.File]::Delete($Flag) } catch { }
    Say-T "the test took its flag away again"
    [void](Wait-Until { -not ($script:W.Status -and $script:W.Status.session) -or ([DateTime]::UtcNow - $snap1At).TotalSeconds -ge 75 } 120 "75 more seconds of the session")
    $snap2 = Get-StageSnapshot
    $w = $script:W
    $sessionSeconds = ([DateTime]::UtcNow - $sessionAt).TotalSeconds
    Fact ("fetched and unpacked for {0} before the visitor came: {1}" -f $TagB, $snap1)
    Check ($snap1 -eq $snap2) ("while the visitor played ({0:N0} s watched) the updater fetched and unpacked nothing more: {1}" -f ([DateTime]::UtcNow - $snap1At).TotalSeconds, $snap2)
    Check ((Test-UpdLine "now: in-play") -and -not (Test-UpdLine "asked the game to leave") -and -not (Test-UpdLine "applied ")) "the updater's answer during the session: in-play. It asked for nothing and applied nothing"
    Check ($w.MaxIdleSession -le 1 -and $sessionSeconds -ge 60) ("the game's status said session, untouched 0 s, for the {0:N0} s the session was watched" -f $sessionSeconds)
    Check ($w.Pids.Count -eq 1 -and (Get-Process -Id $w.Pids[0] -ErrorAction SilentlyContinue) -and (Get-InstalledVersion $Inst).tag -eq $TagA -and @($w.Launch | Where-Object { $_ -match "ended after" }).Count -eq 0) "the game was never stopped or restarted; the install is still $TagA"
    Stop-Run -KeepLock:($Runs -contains "update")
  }

  # ---------------------------------------------------------------- the update
  if ($Runs -contains "update") {
    Section "run 'update': 01:00 US Eastern, nobody there"
    $exeRel = "GroundTruth\Binaries\Win64\TerrainRunARCADE.exe"
    $exeIdBefore = Get-FileId (Join-Path $Inst $exeRel)
    $stagedBefore = Test-Path -LiteralPath (Join-Path $Inst ("Updates\" + $TagB + "\staged.ok"))   # the run before may have got that far before its visitor came
    Start-Run "update" "2026-12-08T06:00:00Z" @("-GTIdleAttract=$IdleAttractSeconds")
    $okWall = Wait-Until { $script:W.Status -and $script:W.Status.on_wall } 300 "the game on the Wall"
    $pid1 = $(if ($script:W.Status) { [int]$script:W.Status.pid } else { 0 })
    Check ($okWall -and @($script:W.Launch | Where-Object { $_ -match "Update applied before this start" }).Count -eq 0) "the game came up as ${TagA}: a start right after a visitor's session is not used for the update"
    $okStaged = Wait-Until { $stagedBefore -or (Test-UpdLine "is downloaded, unpacked and verified") } 900 "the release fetched, unpacked and verified"
    if ($okStaged) { Mark "staged" }
    if ($stagedBefore) { Check $true ("{0} was already fetched, unpacked and verified in the run before (before its visitor came)" -f $TagB) }
    else { Check $okStaged ("the launcher fetched (or finished fetching), unpacked and verified {0} while the game ran unattended ({1:N0} s after the launcher started)" -f $TagB, $script:W.At["staged"]) }
    $okAsked = Wait-Until { Test-UpdLine "asked the game to leave" } ($MinIdleSeconds + 600) "the quit request"
    if ($okAsked) { Mark "asked" }
    $asked = [string](@($script:W.Upd | Where-Object { $_ -match "asked the game to leave" }) | Select-Object -First 1)
    Check ($okAsked -and $asked -match "untouched for (\d[\d,]*) s" -and [int]($Matches[1] -replace ",", "") -ge $MinIdleSeconds) ("the launcher asked only after the idle time: " + ($asked -replace '^\S+\s', ''))
    $okAnswer = Wait-Until { $script:W.Quits.Count -gt 0 } 60 "the game's answer"
    Check ($okAnswer -and $script:W.Quits[0] -eq "armed") ("the game read the request and accepted it: last_quit {0}" -f ($script:W.Quits -join ", "))
    $armedIn = $(if ($script:W.Status) { "{0}{1}" -f $script:W.Status.state, $(if ($script:W.Status.attract) { " (attract flight)" } else { "" }) } else { "?" })
    $okLeft = Wait-Until { -not (Get-Process -Id $pid1 -ErrorAction SilentlyContinue) } 1000 "the game leaving by itself"
    if ($okLeft) { Mark "left" }
    $okApplied = Wait-Until { Test-UpdLine ("applied " + [regex]::Escape($TagB)) } 180 "the swap"
    if ($okApplied) { Mark "applied" }
    $w = $script:W
    $endLine = [string](@($w.Launch | Where-Object { $_ -match "ended after \d+ s with exit code" }) | Select-Object -First 1)
    Check ($okLeft -and $w.Quits -contains "honoured" -and $endLine -match "exit code 0\.") ("accepted in {0}, the game then left by itself on the Wall ({1:N0} s after it was asked): last_quit honoured, exit code 0" -f $armedIn, ($w.At["left"] - $w.At["asked"]))
    Check ($okApplied -and (Test-UpdLine ("applied " + [regex]::Escape($TagB) + " \(was " + [regex]::Escape($TagA) + "\)"))) "the launcher swapped the new release in with the game gone"
    $okNew = Wait-Until { $script:W.Status -and [int]$script:W.Status.pid -ne $pid1 -and $script:W.Status.on_wall } 420 "the new game on the Wall"
    if ($okNew) { Mark "newwall" }
    $okConfirmed = Wait-Until { Test-UpdLine ("update confirmed: " + [regex]::Escape($TagB)) } 240 "the health watch"
    if ($okConfirmed) { Mark "confirmed" }
    $w = $script:W
    Check ($okNew -and @($w.Launch | Where-Object { $_ -match ("Restarting for the updater \(update applied: " + [regex]::Escape($TagB)) }).Count -eq 1) "the launcher started the game again at once and says why in its log (update applied: $TagB)"
    Check $okConfirmed ("the new game reached the Wall and passed the health watch ({0:N0} s after the swap)" -f ($w.At["confirmed"] - $w.At["applied"]))
    $now = Get-InstalledVersion $Inst; $prev = Read-ArcadeJson (Join-Path $Inst "Previous\version.json")
    Check ($now -and $now.tag -eq $TagB -and $prev -and $prev.tag -eq $TagA -and (Test-Path -LiteralPath (Join-Path $Inst "Previous\GroundTruth\Binaries\Win64\TerrainRunARCADE.exe"))) "version.json says $TagB; $TagA is kept whole in Previous"
    $exeIdNow = Get-FileId (Join-Path $Inst $exeRel); $exeIdPrev = Get-FileId (Join-Path $Inst ("Previous\" + $exeRel))
    Check ($exeIdBefore -and $exeIdNow -and $exeIdNow -ne $exeIdBefore -and $exeIdPrev -eq $exeIdBefore) "the game exe in the install is another file than before the update; the one that was there is the same file, now in Previous (NTFS file IDs)"
    Check ((Test-Path -LiteralPath $cabinetFile) -and [IO.File]::ReadAllText($cabinetFile) -eq "kept" -and @(Get-ChildItem -LiteralPath (Join-Path $Inst "GroundTruth\Saved\Logs") -Filter *.log -ErrorAction SilentlyContinue).Count -ge 2) "GroundTruth\Saved was not moved: the test's file and the earlier games' logs are still there"
    Check ((Get-ArcadeUpdateState $Inst).phase -eq "idle" -and -not (Test-UpdLine "ROLLED BACK") -and -not (Test-Path -LiteralPath (Join-Path $Inst ("Updates\" + $TagB)))) "the updater is idle again, nothing was rolled back, the download folder is cleaned up"
    Check (-not (Test-Path -LiteralPath (Join-Path $Inst "Updates\swap.journal.json")) -and @(Get-ChildItem -LiteralPath (Join-Path $Inst "Tokens") -Force -File -ErrorAction SilentlyContinue).Count -ge 1) "no swap journal is left; the Tokens folder is in place"
    $t = $w.At
    if ($okConfirmed) { Fact ("timeline of the update run, seconds after the launcher started: Wall {0:N0}, attract flight {1:N0}, verified {2:N0}, asked {3:N0}, accepted {4:N0}, game gone {5:N0}, swapped {6:N0}, new game on the Wall {7:N0}, confirmed {8:N0}" -f $t["wall"], $t["attract"], $t["staged"], $t["asked"], $t["armed"], $t["left"], $t["applied"], $t["newwall"], $t["confirmed"]) }
    Stop-Run
    $r = Run-Child @("-NoProfile", "-ExecutionPolicy", "Bypass", "-File", ('"' + (Join-Path $Inst "Launcher\arcade_updater_win.ps1") + '"'), "-Status")
    Check ($r.Code -eq 0 -and $r.Out -match ("installed: " + [regex]::Escape($TagB))) ("the staff command reports the version: " + ($r.Out -replace "\s+", " ").Trim())
    $gameLogs = @(Get-ChildItem -LiteralPath (Join-Path $Inst "GroundTruth\Saved\Logs") -Filter *.log -ErrorAction SilentlyContinue)
    $honoured = @($gameLogs | ForEach-Object { Select-String -LiteralPath $_.FullName -Pattern "GTARCADE quit request honoured on the Wall" -ErrorAction SilentlyContinue }).Count
    Check ($honoured -ge 1) "the game's own log has the line: quit request honoured on the Wall"
  }
  Check ((Test-Path -LiteralPath "C:\TerrainRunARCADE") -eq $realInstallBefore -and ("{0}|{1}" -f (Test-Path -LiteralPath $startupLink), (Test-Path -LiteralPath $desktopLink)) -eq $linksBefore) "nothing was installed on this PC: C:\TerrainRunARCADE, the Desktop and the Startup folder are as before"
}
catch {
  $script:Fails++
  Write-Host ("  ERROR the test itself stopped: " + $_.Exception.Message) -ForegroundColor Red
  Write-Host $_.ScriptStackTrace
}
finally {
  try { if ($script:W -and -not $script:W.Launcher.HasExited) { Stop-Process -Id $script:W.Launcher.Id -Force -ErrorAction SilentlyContinue } } catch { }
  foreach ($p in (Get-ArcadeGameProcesses $WorkDir)) { try { Stop-Process -Id $p.Id -Force } catch { } }
  Exit-RunLock
}

Write-Host ""
foreach ($f in $script:Facts) { Write-Host ("note: " + $f) }
Write-Host ("{0} of {1} checks passed{2}   ({3:N0} s)" -f ($script:Checks - $script:Fails), $script:Checks, $(if ($script:Fails) { "  ($script:Fails FAILED)" } else { "" }), $sw.Elapsed.TotalSeconds)
if ($Keep) { Write-Host ("work folder kept (it holds copies of the token files; delete it when done): " + $WorkDir) }
else {
  for ($i = 0; $i -lt 10 -and (Get-ArcadeGameProcesses $WorkDir).Count -gt 0; $i++) { Start-Sleep -Seconds 1 }
  for ($i = 0; $i -lt 5 -and (Test-Path -LiteralPath $WorkDir); $i++) { Remove-Item -LiteralPath $WorkDir -Recurse -Force -ErrorAction SilentlyContinue; if (Test-Path -LiteralPath $WorkDir) { Start-Sleep -Seconds 2 } }
  if (Test-Path -LiteralPath $WorkDir) { Write-Host ("WARNING: the work folder could not be deleted and holds copies of the token files: " + $WorkDir) -ForegroundColor Red; $script:Fails++ }
  else { Write-Host "work folder deleted (the temp install, both feeds, the token copies)" }
}
if ($script:Fails) { exit 1 }
exit 0
