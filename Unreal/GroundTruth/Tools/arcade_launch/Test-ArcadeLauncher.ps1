<#
  TERRAIN RUN ARCADE: the cabinet launcher (Scripts\arcade_launch_win.ps1) against STAND-IN games, in a temp folder. No Unreal, no network, no real token (the profile
  folder is redirected to one with dummy text), nothing installed (the logon shortcut goes to a temp folder; the real Startup folder is only looked at).

      powershell -NoProfile -ExecutionPolicy Bypass -File Unreal\GroundTruth\Tools\arcade_launch\Test-ArcadeLauncher.ps1 [-Keep] [-WorkDir <folder>] [-SkipUpdate]

  Some stand-ins are named TerrainRunARCADE.exe, as the launcher expects, so on a PC that other sessions share run it under the 'run' lock:
      powershell -NoProfile -ExecutionPolicy Bypass -File windows\With-ArcadeLock.ps1 -Name run -File Unreal\GroundTruth\Tools\arcade_launch\Test-ArcadeLauncher.ps1

  It checks:
    - the watchdog: a crash (exit code other than 0) is restarted with a doubling back-off, a clean exit ends the launcher, -Once, -MaxRestarts, -RestartAlways;
    - what the game is started with: the extra switches unchanged, kiosk, unattended, the window mode and size, BOOTH_FOLLOWUP=0, both tokens in its environment and
      gone from the launcher's own afterwards;
    - the logon shortcut: -Install -WhatIf creates nothing, -Install -InstallDir creates it in a temp folder, -Uninstall removes it;
    - one at a time: a second launcher is refused while a game or another launcher runs;
    - the installed layout (windows\Install-Arcade.ps1): the launcher in <install>\Launcher finds <install>\TerrainRunARCADE.exe, hands over the install's own
      tokens, passes -GTArcadeStatus and gives the updater its turns; -NoUpdate and -Once leave the updater out;
    - the self-update end to end (skipped with -SkipUpdate, or when the release scripts are not there): two releases cut by windows\Release-Arcade.ps1 from stand-in
      packages, the older one installed by windows\Install-Arcade.ps1, then the INSTALLED launcher fetches the newer one from a local feed inside a faked update
      window, lets the idle game leave, swaps, starts the new game without counting a crash, and stops on that game's own clean exit.
  Exit code 0 when every check passed.
#>
param([string]$WorkDir = "", [switch]$Keep, [switch]$SkipUpdate)
$ErrorActionPreference = "Stop"
$RepoRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot "..\..\..\.."))
$Launcher = Join-Path $RepoRoot "Unreal\GroundTruth\Scripts\arcade_launch_win.ps1"
$UpdaterScript = Join-Path $RepoRoot "Unreal\GroundTruth\Scripts\arcade_updater_win.ps1"
$UpdaterTest = Join-Path $RepoRoot "Unreal\GroundTruth\Tools\arcade_release\Test-ArcadeUpdater.ps1"
$ReleaseScript = Join-Path $RepoRoot "windows\Release-Arcade.ps1"
$InstallScript = Join-Path $RepoRoot "windows\Install-Arcade.ps1"
$PS = Join-Path $env:SystemRoot "System32\WindowsPowerShell\v1.0\powershell.exe"
$RealStartup = [Environment]::GetFolderPath("Startup")   # read before the profile folder is redirected
if (-not $WorkDir) { $WorkDir = Join-Path ([IO.Path]::GetTempPath()) ("tra-launch-" + $PID) }
if (Test-Path -LiteralPath $WorkDir) { Remove-Item -LiteralPath $WorkDir -Recurse -Force }
[void][IO.Directory]::CreateDirectory($WorkDir)

$script:Fails = 0; $script:Checks = 0
function Check { param($Ok, [string]$What) $script:Checks++; if ($Ok) { Write-Host "  ok    $What" } else { $script:Fails++; Write-Host "  FAIL  $What" -ForegroundColor Red } }
function Section { param([string]$Title) Write-Host ""; Write-Host ("== " + $Title) }
function Invoke-Launcher { param([string]$Script, [string[]]$LauncherArgs)   # returns @{ Code; Out }
  $out = (& $PS -NoProfile -ExecutionPolicy Bypass -File $Script @LauncherArgs 2>&1 | Out-String)
  return @{ Code = $LASTEXITCODE; Out = $out }
}

# The plain stand-in game: it records how it was started (the tokens only as present / absent), waits, and exits with the code its plan gives for this run.
$PlainSource = @'
using System; using System.IO; using System.Threading;
public static class FakeArcadeGamePlain {
  public static int Main(string[] args) {
    string dir = Environment.GetEnvironmentVariable("FAKE_ARCADE_DIR");
    if (string.IsNullOrEmpty(dir)) { return 9; }
    string counter = Path.Combine(dir, "runs.txt");
    int n = 0;
    if (File.Exists(counter)) { int.TryParse(File.ReadAllText(counter).Trim(), out n); }
    n++;
    File.WriteAllText(counter, n.ToString());
    string plan = Environment.GetEnvironmentVariable("FAKE_ARCADE_PLAN");
    if (string.IsNullOrEmpty(plan)) { plan = "0"; }
    string[] codes = plan.Split(',');
    int code = int.Parse(codes[Math.Min(n, codes.Length) - 1]);
    string sleep = Environment.GetEnvironmentVariable("FAKE_ARCADE_SLEEP_MS");
    int sleepMs = string.IsNullOrEmpty(sleep) ? 300 : int.Parse(sleep);
    string ion = string.IsNullOrEmpty(Environment.GetEnvironmentVariable("CESIUM_ION_TOKEN")) ? "absent" : "present";
    string splat = string.IsNullOrEmpty(Environment.GetEnvironmentVariable("GT_SPLAT_ION_TOKEN")) ? "absent" : "present";
    File.AppendAllText(Path.Combine(dir, "seen.txt"), string.Format("run {0} at {1:HH:mm:ss.fff}: ion={2} splat={3} BOOTH_FOLLOWUP={4} exit={5} args=[{6}]\r\n",
      n, DateTime.Now, ion, splat, Environment.GetEnvironmentVariable("BOOTH_FOLLOWUP"), code, string.Join(" | ", args)));
    Thread.Sleep(sleepMs);
    return code;
  }
}
'@
$Fake = Join-Path $WorkDir "FakeArcadeGame.exe"
$Fake2 = Join-Path $WorkDir "FakeArcadeGame2.exe"
Add-Type -TypeDefinition $PlainSource -OutputAssembly $Fake -OutputType ConsoleApplication
Copy-Item -LiteralPath $Fake -Destination $Fake2

$Data = Join-Path $WorkDir "data"; [void][IO.Directory]::CreateDirectory($Data)
$ProfDummy = Join-Path $WorkDir "profile-with-dummies"; $ProfEmpty = Join-Path $WorkDir "profile-empty"
[void][IO.Directory]::CreateDirectory((Join-Path $ProfDummy ".config\groundtruth")); [void][IO.Directory]::CreateDirectory($ProfEmpty)
[IO.File]::WriteAllText((Join-Path $ProfDummy ".config\groundtruth\cesium_ion_token"), "DUMMY-ION-PROFILE`n")       # dummy text made here: these are nobody's tokens
[IO.File]::WriteAllText((Join-Path $ProfDummy ".config\groundtruth\cesium_ion_splat_token"), "DUMMY-SPLAT-PROFILE`n")
$LogFile = Join-Path $WorkDir "launcher.log"
function Runs { if (Test-Path (Join-Path $Data "runs.txt")) { return [int](Get-Content (Join-Path $Data "runs.txt")) }; return 0 }
function Seen { if (Test-Path (Join-Path $Data "seen.txt")) { return (Get-Content (Join-Path $Data "seen.txt") -Raw) }; return "" }
function Run-Case { param([string]$Name, [string]$Plan, [string]$Script, [string[]]$LauncherArgs)
  Remove-Item (Join-Path $Data "runs.txt"), (Join-Path $Data "seen.txt") -ErrorAction SilentlyContinue
  $env:FAKE_ARCADE_PLAN = $Plan
  $r = Invoke-Launcher $Script $LauncherArgs
  $r.Runs = Runs; $r.Seen = Seen
  Write-Host ("  [{0}: plan {1}, launcher exit {2}, game starts {3}]" -f $Name, $Plan, $r.Code, $r.Runs)
  return $r
}

$EnvNames = @("USERPROFILE", "CESIUM_ION_TOKEN", "GT_SPLAT_ION_TOKEN", "ARCADE_LAUNCH_LOG", "ARCADE_EXE", "ARCADE_RES", "BOOTH_SPLAT", "ARCADE_UPDATER_FEED", "ARCADE_UPDATER_FAKE_NOW_UTC",
              "ARCADE_UPDATER_MIN_IDLE", "ARCADE_UPDATER_CHECK_MINUTES", "FAKE_ARCADE_DIR", "FAKE_ARCADE_PLAN", "FAKE_ARCADE_SLEEP_MS")
$SavedEnv = @{}; foreach ($n in $EnvNames) { $SavedEnv[$n] = [Environment]::GetEnvironmentVariable($n, "Process") }   # put back at the end; never printed
try {
  foreach ($n in $EnvNames) { [Environment]::SetEnvironmentVariable($n, $null, "Process") }
  $env:USERPROFILE = $ProfDummy
  $env:ARCADE_LAUNCH_LOG = $LogFile
  $env:FAKE_ARCADE_DIR = $Data
  $env:FAKE_ARCADE_SLEEP_MS = "300"

  Section "the watchdog (the repository's launcher, -Exe a stand-in game)"
  $Base = @("-Exe", $Fake, "-AllowMultiple", "-Windowed")
  $A = Run-Case "crash, crash, clean" "3,3,0" $Launcher ($Base + @("-BackoffSeconds", "1", "-BackoffMaxSeconds", "4"))
  Check ($A.Runs -eq 3 -and $A.Code -eq 0) "two crashes are restarted, the clean exit ends the launcher with 0"
  $Times = @($A.Seen -split "`n" | ForEach-Object { if ($_ -match 'at (\d\d:\d\d:\d\d\.\d\d\d)') { [datetime]::ParseExact($Matches[1], "HH:mm:ss.fff", $null) } })
  $Gap1 = 0.0; $Gap2 = 0.0; if ($Times.Count -eq 3) { $Gap1 = ($Times[1] - $Times[0]).TotalSeconds; $Gap2 = ($Times[2] - $Times[1]).TotalSeconds }
  Check ($Gap1 -ge 1.2 -and $Gap2 -ge 2.2 -and $Gap2 -gt $Gap1 -and $Gap2 -lt 8) ("the back-off doubles: {0:N1} s, then {1:N1} s between starts (1 s, then 2 s, plus the run)" -f $Gap1, $Gap2)
  $B = Run-Case "-Once" "7" $Launcher ($Base + @("-Once"))
  Check ($B.Runs -eq 1 -and $B.Code -eq 7) "-Once starts it one time and returns the game's exit code"
  $C = Run-Case "-MaxRestarts 1" "3" $Launcher ($Base + @("-MaxRestarts", "1", "-BackoffSeconds", "1"))
  Check ($C.Runs -eq 2 -and $C.Code -eq 3) "-MaxRestarts 1 stops after one restart"
  $D = Run-Case "-RestartAlways" "0" $Launcher ($Base + @("-RestartAlways", "-MaxRestarts", "2", "-BackoffSeconds", "1"))
  Check ($D.Runs -eq 3 -and $D.Code -eq 0) "-RestartAlways restarts after a clean exit too"

  Section "what the game is started with"
  $E = Run-Case "switches" "0" $Launcher ($Base + @("-Once", "-GTFlowShots", "-GTInputScript=C:\a b\c.txt", "-GTScoresFile=verify"))
  Check ($E.Seen.Contains('args=[-GTFlowShots | -GTInputScript=C:\a b\c.txt | -GTScoresFile=verify | -GTKiosk | -unattended | -windowed | -ResX=1440 | -ResY=810 | -ExecCmds=t.MaxFPS 60]')) "the extra switches unchanged, then kiosk, unattended, the window mode, the size and the 60 FPS cap"
  Check ($E.Seen -match 'BOOTH_FOLLOWUP=0 ') "BOOTH_FOLLOWUP=0 reaches the game (no uploader)"
  Check ($E.Seen -match 'ion=present splat=present') "both tokens are in the game's environment (from the profile folder's files; dummies here)"
  $After = & $PS -NoProfile -ExecutionPolicy Bypass -Command "& '$Launcher' -Exe '$Fake' -AllowMultiple -Windowed -Once | Out-Null; if (`$env:CESIUM_ION_TOKEN -or `$env:GT_SPLAT_ION_TOKEN) { 'still set' } else { 'clean' }" 2>&1 | Select-Object -Last 1
  Check ($After -eq "clean") "a token read from a file is gone from the launcher's own environment once the game has started"
  $F = Run-Case "-NoKiosk, -Res" "0" $Launcher ($Base + @("-Once", "-NoKiosk", "-Res", "1280x720"))
  Check ($F.Seen -match 'args=\[-unattended \| -windowed \| -ResX=1280 \| -ResY=720 ') "-NoKiosk leaves -GTKiosk out; -Res sets the size"
  $G = Invoke-Launcher $Launcher @("-Exe", $Fake, "-CheckOnly")
  Check ($G.Code -eq 0 -and $G.Out -match "Would start: .* -GTKiosk -unattended -fullscreen -ResX=\d+ -ResY=\d+" -and $G.Out -match "Nothing was started or changed") "-CheckOnly starts nothing and shows the full screen command at the monitor's size"
  $LogText = if (Test-Path $LogFile) { Get-Content $LogFile -Raw } else { "" }
  Check (($A.Out + $E.Out + $G.Out + $LogText) -notmatch "DUMMY") "no token text in the launcher's output or log"

  Section "the logon shortcut (never the real Startup folder)"
  $LinkDir = Join-Path $WorkDir "links"; [void][IO.Directory]::CreateDirectory($LinkDir)
  $Lnk = Join-Path $LinkDir "TERRAIN RUN ARCADE.lnk"
  $W = Invoke-Launcher $Launcher @("-Install", "-InstallDir", $LinkDir, "-WhatIf")
  Check (-not (Test-Path $Lnk) -and $W.Out -match "Nothing was created") "-Install -WhatIf says what it would create and creates nothing"
  [void](Invoke-Launcher $Launcher @("-Install", "-InstallDir", $LinkDir, "-Res", "1920x1080"))
  $Sc = $null; if (Test-Path $Lnk) { $Sc = (New-Object -ComObject WScript.Shell).CreateShortcut($Lnk) }
  Check ($Sc -and $Sc.TargetPath -like "*powershell.exe" -and $Sc.Arguments -like "*-WindowStyle Hidden -File `"$Launcher`" -Res 1920x1080" -and $Sc.WindowStyle -eq 7) "-Install -InstallDir creates a shortcut that runs this launcher hidden with the options given"
  [void](Invoke-Launcher $Launcher @("-Uninstall", "-InstallDir", $LinkDir))
  Check (-not (Test-Path $Lnk)) "-Uninstall removes it"
  Check (-not $RealStartup -or -not (Test-Path -LiteralPath (Join-Path $RealStartup "TERRAIN RUN ARCADE.lnk"))) "this test put nothing in the real Startup folder"

  Section "one at a time"
  if (Get-Process -Name TerrainRunARCADE -ErrorAction SilentlyContinue) { Write-Host "  skipped: a TerrainRunARCADE process is running on this PC (run this test under the 'run' lock)" }
  else {
    Remove-Item (Join-Path $Data "runs.txt"), (Join-Path $Data "seen.txt") -ErrorAction SilentlyContinue
    $env:FAKE_ARCADE_PLAN = "0"; $env:FAKE_ARCADE_SLEEP_MS = "14000"
    $P1 = Start-Process $PS -ArgumentList @("-NoProfile", "-ExecutionPolicy", "Bypass", "-File", "`"$Launcher`"", "-Exe", "`"$Fake`"", "-Windowed", "-Once") -PassThru -WindowStyle Hidden
    for ($i = 0; $i -lt 60 -and (Runs) -lt 1; $i++) { Start-Sleep -Milliseconds 250 }
    Check ((Runs) -eq 1) "launcher 1 started the stand-in game"
    $env:FAKE_ARCADE_SLEEP_MS = "300"
    $R2 = Invoke-Launcher $Launcher @("-Exe", $Fake, "-Windowed", "-Once")
    Check ((Runs) -eq 1 -and $R2.Code -eq 0 -and $R2.Out -match "already running") "a second launcher for the same game is refused by the process check"
    $R3 = Invoke-Launcher $Launcher @("-Exe", $Fake2, "-Windowed", "-Once")
    Check ((Runs) -eq 1 -and $R3.Code -eq 0 -and $R3.Out -match "Another arcade launcher") "a second launcher is refused by the launcher lock even when no game process matches"
    [void]$P1.WaitForExit(40000)
    $R4 = Invoke-Launcher $Launcher @("-Exe", $Fake2, "-Windowed", "-Once")
    Check ((Runs) -eq 2 -and $R4.Code -eq 0) "once the first is gone, a new launcher starts the game again"
  }
  $env:FAKE_ARCADE_SLEEP_MS = "700"

  Section "the installed layout (<install>\Launcher beside the updater; an empty local feed, an empty profile folder, dummy tokens in <install>\Tokens)"
  if (-not (Test-Path -LiteralPath $UpdaterScript -PathType Leaf)) { Write-Host "  skipped: no Scripts\arcade_updater_win.ps1" }
  else {
    $Inst = Join-Path $WorkDir "inst1"; $EmptyFeed = Join-Path $WorkDir "emptyfeed"
    foreach ($d in @((Join-Path $Inst "Launcher"), (Join-Path $Inst "Tokens"), $EmptyFeed)) { [void][IO.Directory]::CreateDirectory($d) }
    Copy-Item -LiteralPath $Fake -Destination (Join-Path $Inst "TerrainRunARCADE.exe")
    Copy-Item -LiteralPath $Launcher -Destination (Join-Path $Inst "Launcher"); Copy-Item -LiteralPath $UpdaterScript -Destination (Join-Path $Inst "Launcher")
    [IO.File]::WriteAllText((Join-Path $Inst "version.json"), '{"tag":"arcade-2026.01.01-1"}')
    [IO.File]::WriteAllText((Join-Path $Inst "Tokens\cesium_ion_token"), "DUMMY-ION-INSTALL`n"); [IO.File]::WriteAllText((Join-Path $Inst "Tokens\cesium_ion_splat_token"), "DUMMY-SPLAT-INSTALL`n")
    $InstLauncher = Join-Path $Inst "Launcher\arcade_launch_win.ps1"
    $env:USERPROFILE = $ProfEmpty
    $env:ARCADE_UPDATER_FEED = $EmptyFeed
    Remove-Item -LiteralPath $LogFile -ErrorAction SilentlyContinue
    $Ia = Run-Case "check only" "0" $InstLauncher @("-CheckOnly", "-Windowed")
    Check ($Ia.Runs -eq 0 -and $Ia.Out -match 'launcher: \S.*\\inst1\\TerrainRunARCADE\.exe' -and $Ia.Out -notmatch "Cannot bind") "with no -Exe it takes the game of the install it sits in (and an account with no Startup folder is no error)"
    Check ($Ia.Out -match "Installed release arcade-2026\.01\.01-1\. Self-update: on" -and $Ia.Out -match "Would start: .* -GTKiosk -GTArcadeStatus -unattended -windowed") "it names the installed release, says the self-update is on, and the game would get -GTArcadeStatus"
    Check ($Ia.Out -match "Cesium ion token: bundled with this install") "it finds the install's own token (looked at, not opened)"
    Check (-not (Test-Path (Join-Path $Inst "Updates")) -and -not (Test-Path $LogFile)) "the dry run wrote nothing (no Updates folder, no launcher log)"
    $env:ARCADE_UPDATER_FAKE_NOW_UTC = "2026-01-10T18:00:00Z"   # 13:00 US Eastern: outside the window
    $Ib = Run-Case "crash then clean, outside the window" "3,0" $InstLauncher @("-Windowed", "-AllowMultiple", "-BackoffSeconds", "1", "-UpdateTickSeconds", "0.25")
    Check ($Ib.Runs -eq 2 -and $Ib.Code -eq 0) "with the updater in the loop a crash is still restarted and a clean exit still ends the launcher"
    Check (@([regex]::Matches($Ib.Seen, "ion=present splat=present")).Count -eq 2 -and @([regex]::Matches($Ib.Seen, "-GTKiosk \| -GTArcadeStatus \| -unattended")).Count -eq 2) "both starts got both tokens from <install>\Tokens, and -GTArcadeStatus"
    $UpdLog = Join-Path $Inst "Updates\updater.log"
    Check (-not (Test-Path $UpdLog) -or (Get-Content $UpdLog -Raw) -notmatch "release check") "outside the window the updater asked nobody for a release"
    $env:ARCADE_UPDATER_FAKE_NOW_UTC = "2026-01-10T04:00:00Z"   # 23:00 US Eastern: inside the window
    $env:FAKE_ARCADE_SLEEP_MS = "1500"
    $Ic = Run-Case "inside the window, empty feed" "0" $InstLauncher @("-Windowed", "-AllowMultiple", "-UpdateTickSeconds", "0.25")
    Check ($Ic.Runs -eq 1 -and $Ic.Code -eq 0 -and (Test-Path $UpdLog) -and (Get-Content $UpdLog -Raw) -match "release check failed .*no latest\.json in the feed folder") "inside the window the updater took its turns while the game ran, against the local feed only"
    $env:FAKE_ARCADE_SLEEP_MS = "700"
    $Id = Run-Case "-NoUpdate" "0" $InstLauncher @("-Windowed", "-AllowMultiple", "-NoUpdate")
    Check ($Id.Runs -eq 1 -and $Id.Seen -notmatch "GTArcadeStatus" -and $Id.Seen -match "ion=present splat=present" -and $Id.Out -match "Self-update: off \(-NoUpdate\)") "-NoUpdate: no -GTArcadeStatus, the tokens are still handed over"
    $Ie = Run-Case "-Once" "7" $InstLauncher @("-Windowed", "-AllowMultiple", "-Once")
    Check ($Ie.Runs -eq 1 -and $Ie.Code -eq 7 -and $Ie.Seen -notmatch "GTArcadeStatus") "-Once: one start, the game's exit code, no updater"
    $After = & $PS -NoProfile -ExecutionPolicy Bypass -Command "& '$InstLauncher' -Windowed -AllowMultiple -Once | Out-Null; if (`$env:CESIUM_ION_TOKEN -or `$env:GT_SPLAT_ION_TOKEN) { 'still set' } else { 'clean' }" 2>&1 | Select-Object -Last 1
    Check ($After -eq "clean") "tokens taken from the install are gone from the launcher's own environment once the game has started"
    $env:CESIUM_ION_TOKEN = "DUMMY-ENV"
    $Ig = Run-Case "a token in the environment" "0" $InstLauncher @("-CheckOnly", "-Windowed")
    Check ($Ig.Out -match "Cesium ion token: set in the environment") "a token in the environment wins over the install's"
    $env:CESIUM_ION_TOKEN = $null
    $LogText = if (Test-Path $LogFile) { Get-Content $LogFile -Raw } else { "" }
    Check (($Ia.Out + $Ib.Out + $Ic.Out + $Id.Out + $LogText) -notmatch "DUMMY") "no token text in the launcher's output or log"
  }

  Section "the self-update end to end (real Release-Arcade.ps1 and Install-Arcade.ps1, stand-in games, a local feed)"
  $Double = $null
  if (-not $SkipUpdate -and (Test-Path -LiteralPath $UpdaterTest -PathType Leaf)) { $Double = [regex]::Match([IO.File]::ReadAllText($UpdaterTest), "(?s)\`$FakeSource = @'\r?\n(.*?)\r?\n'@") }
  if ($SkipUpdate) { Write-Host "  skipped: -SkipUpdate" }
  elseif (-not $Double -or -not $Double.Success -or -not (Test-Path -LiteralPath $ReleaseScript) -or -not (Test-Path -LiteralPath $InstallScript) -or -not (Test-Path -LiteralPath $UpdaterScript)) {
    Write-Host "  skipped: the release scripts or the updater's stand-in game (Tools\arcade_release\Test-ArcadeUpdater.ps1) are not there"
  } else {
    # The game here is the updater's own test double: it keeps the game's side of the status file / quit flag contract.
    $Tags = @{ A = "arcade-2026.01.01-1"; B = "arcade-2026.01.02-1" }; $Feeds = @{}
    foreach ($b in @("A", "B")) {
      $exe = Join-Path $WorkDir ("exe-" + $b + ".exe")
      Add-Type -TypeDefinition $Double.Groups[1].Value.Replace("@BUILD@", $b).Replace("@BROKEN@", "").Replace("FakeArcadeGame", ("FakeArcadeGame" + $b)) -OutputAssembly $exe -OutputType ConsoleApplication
      $pkg = Join-Path $WorkDir ("pkg-" + $b)
      $rng = New-Object Random ([int][char]$b[0])
      $files = @{ "Engine\Binaries\ThirdParty\dummy.dll" = 30000; "GroundTruth\Content\Paks\GroundTruth-Windows.ucas" = 260000; "GroundTruth\Content\Paks\GroundTruth-Windows.utoc" = 9000
                  "GroundTruth\Content\GroundTruthData\Audio\music\rebel_base_loop.wav" = 12000; "GroundTruth\Content\GroundTruthData\Audio\music\august_ultra_ambience.wav" = 9000 }
      foreach ($rel in $files.Keys) { $full = Join-Path $pkg $rel; [void][IO.Directory]::CreateDirectory((Split-Path -Parent $full)); $bytes = New-Object byte[] $files[$rel]; $rng.NextBytes($bytes); [IO.File]::WriteAllBytes($full, $bytes) }
      $text = @{ "GroundTruth\Content\GroundTruthData\Audio\LICENSES.md" = "fake licence notes"; "GroundTruth\Content\GroundTruthData\build.txt" = $b; "GroundTruth\Config\missions.json" = '{"build":"' + $b + '"}'
                 "Manifest_NonUFSFiles_Win64.txt" = "manifest " + $b; "NOTICES.txt" = "notices" }
      foreach ($rel in $text.Keys) { $full = Join-Path $pkg $rel; [void][IO.Directory]::CreateDirectory((Split-Path -Parent $full)); [IO.File]::WriteAllText($full, $text[$rel]) }
      [void][IO.Directory]::CreateDirectory((Join-Path $pkg "GroundTruth\Binaries\Win64"))
      Copy-Item -LiteralPath $exe -Destination (Join-Path $pkg "TerrainRunARCADE.exe"); Copy-Item -LiteralPath $exe -Destination (Join-Path $pkg "GroundTruth\Binaries\Win64\TerrainRunARCADE.exe")
      $tok = Join-Path $WorkDir ("tok-" + $b); [void][IO.Directory]::CreateDirectory($tok)
      [IO.File]::WriteAllText((Join-Path $tok "cesium_ion_token"), "DUMMY-ION-$b`n"); [IO.File]::WriteAllText((Join-Path $tok "cesium_ion_splat_token"), "DUMMY-SPLAT-$b`n")
      $Feeds[$b] = Join-Path $WorkDir ("feed-" + $b)
      # -TokenDir is always given: the release script must never look in the real profile folder from here.
      $r = Invoke-Launcher $ReleaseScript @("-Version", $Tags[$b], "-PackageDir", $pkg, "-OutDir", $Feeds[$b], "-TokenDir", $tok, "-MaxPartBytes", "1048576", "-AllowIncomplete", "-NoLock")
      Check ($r.Code -eq 0 -and (Test-Path (Join-Path $Feeds[$b] "latest.json"))) ("release " + $Tags[$b] + " cut by windows\Release-Arcade.ps1")
      if ($r.Code -ne 0) { Write-Host $r.Out }
    }
    $Inst2 = Join-Path $WorkDir "i"
    $r = Invoke-Launcher $InstallScript @("-InstallRoot", $Inst2, "-Feed", $Feeds.A, "-NoShortcut")
    $InstLauncher = Join-Path $Inst2 "Launcher\arcade_launch_win.ps1"
    Check ($r.Code -eq 0 -and (Test-Path $InstLauncher) -and (Test-Path (Join-Path $Inst2 "Launcher\arcade_updater_win.ps1")) -and (Test-Path (Join-Path $Inst2 "TerrainRunARCADE.exe"))) "release A installed by windows\Install-Arcade.ps1: the game, the launcher and the updater are there"
    if ($r.Code -ne 0) { Write-Host $r.Out }
    Check ((Test-Path $InstLauncher) -and (Get-FileHash -LiteralPath $InstLauncher).Hash -eq (Get-FileHash -LiteralPath $Launcher).Hash) "the installed launcher is Scripts\arcade_launch_win.ps1, byte for byte"
    $env:USERPROFILE = $ProfEmpty
    $env:ARCADE_UPDATER_FEED = $Feeds.B
    $env:ARCADE_UPDATER_FAKE_NOW_UTC = "2026-01-10T04:00:00Z"   # 23:00 US Eastern: inside the window
    Remove-Item -LiteralPath $LogFile -ErrorAction SilentlyContinue
    $t0 = Get-Date
    $r = Invoke-Launcher $InstLauncher @("-Windowed", "-AllowMultiple", "-MaxRestarts", "0", "-UpdateTickSeconds", "0.25", "-FakeScenario=wall", "-FakeIdle=700", "-FakeLife=40")
    Write-Host ("  [the installed launcher ran {0:N0} s and ended with exit code {1}]" -f ((Get-Date) - $t0).TotalSeconds, $r.Code)
    $log = if (Test-Path $LogFile) { Get-Content $LogFile -Raw } else { "" }
    $ver = ""; try { $ver = [string](Get-Content (Join-Path $Inst2 "version.json") -Raw | ConvertFrom-Json).tag } catch { }
    $gameLog = Join-Path $Inst2 "GroundTruth\Saved\fake_game.log"
    $starts = @(); if (Test-Path $gameLog) { $starts = @(Get-Content $gameLog) }
    Check ($r.Code -eq 0 -and $log -match "Installed release arcade-2026\.01\.01-1\. Self-update: on") "it started as release A with the self-update on, and ended with 0"
    Check ($log -match "Restarting for the updater \(update applied: arcade-2026\.01\.02-1\)" -and $log -notmatch "crashed or was killed") "it restarted for the update and did not call that a crash"
    Check ($ver -eq $Tags.B -and $starts.Count -eq 2 -and $starts[0] -match "build=A" -and $starts[1] -match "build=B") ("game A ran, then game B; version.json says " + $ver)
    Check ($log -match "A clean exit: the launcher stops too") "game B's own clean exit ended the launcher"
    Check ((Test-Path (Join-Path $Inst2 "Previous")) -and ($r.Out + $log) -notmatch "DUMMY") "the previous version is kept in Previous\; no token text in the launcher's output or log"
  }
}
finally {
  foreach ($n in $EnvNames) { [Environment]::SetEnvironmentVariable($n, $SavedEnv[$n], "Process") }
  if (-not $Keep) { try { Remove-Item -LiteralPath $WorkDir -Recurse -Force -ErrorAction Stop } catch { Write-Host "note: could not remove $WorkDir" } }
}
Write-Host ""
Write-Host ("{0} checks, {1} failed{2}" -f $script:Checks, $script:Fails, $(if ($Keep) { " (kept: $WorkDir)" } else { "" }))
if ($script:Fails -gt 0) { exit 1 }
exit 0
