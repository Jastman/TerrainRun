<#
  TERRAIN RUN ARCADE: the whole release / install / self-update cycle against a LOCAL FEED, in a temp folder. No GitHub, no real install, no real tokens,
  nothing left on the PC (the shortcuts go to temp folders too).

      powershell -NoProfile -ExecutionPolicy Bypass -File Unreal\GroundTruth\Tools\arcade_release\Test-ArcadeUpdater.ps1 [-Keep] [-WorkDir <folder>]

  It builds small fake packages (a stand-in TerrainRunARCADE.exe compiled here, which keeps the game's side of the contract: the status file, the quit
  flag, leaving only on the Wall), cuts releases of them with the real windows\Release-Arcade.ps1 (parts forced into pieces), installs one with the real
  windows\Install-Arcade.ps1, and then plays launcher with Invoke-ArcadeGameWithUpdates from Scripts\arcade_updater_win.ps1:
    - the update window, tag order, the JSON writer, the 30 minute check interval, a feed that is gone;
    - download in slices, a resumed piece, a corrupt piece fetched again, a tampered unpack refused;
    - NO action outside the window, in a visitor's session, before the idle time, near the end of the window; a declined and an unread request;
    - the update itself during the attract loop: asked while a flight is on, the game leaves on the Wall, swap, restart, health check, version;
      Saved, a tile cache and a stranger's file stay; Tokens are replaced; the old version is in Previous;
    - rollback of a build that dies at start and of one that never reaches the Wall; a swap that fails half way, and one cut off by a dead process;
    - tokens carried over when a release has none; -Once, -Status and -Rollback from the command line;
    - a game that accepted the request and vanished without its last status file; a swap that fails after the game left on request;
      a status file that can be replaced while it is being read.
  Exit code 0 when every check passed.
#>
param([string]$WorkDir = "", [switch]$Keep)
$ErrorActionPreference = "Stop"
$RepoRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot "..\..\..\.."))
$UpdaterScript = Join-Path $RepoRoot "Unreal\GroundTruth\Scripts\arcade_updater_win.ps1"
$ReleaseScript = Join-Path $RepoRoot "windows\Release-Arcade.ps1"
$InstallScript = Join-Path $RepoRoot "windows\Install-Arcade.ps1"
. $UpdaterScript
if (-not $WorkDir) { $WorkDir = Join-Path ([IO.Path]::GetTempPath()) ("tra-upd-" + $PID) }
if (Test-Path -LiteralPath $WorkDir) { Remove-Item -LiteralPath $WorkDir -Recurse -Force }
[void][IO.Directory]::CreateDirectory($WorkDir)
$WorkDir = Get-ArcadeLongPath $WorkDir   # the temp folder often comes with 8.3 names
$PS = Join-Path $env:SystemRoot "System32\WindowsPowerShell\v1.0\powershell.exe"

$script:Fails = 0; $script:Checks = 0
function Check { param($Ok, [string]$What) $script:Checks++; if ($Ok) { Write-Host "  ok    $What" } else { $script:Fails++; Write-Host "  FAIL  $What" -ForegroundColor Red } }
function Section { param([string]$Title) Write-Host ""; Write-Host ("== " + $Title) }
function Utc { param([string]$Text) return [DateTime]::SpecifyKind([DateTime]::ParseExact($Text, "yyyy-MM-dd HH:mm", [Globalization.CultureInfo]::InvariantCulture), [DateTimeKind]::Utc) }
function Run-Child { param([string[]]$ChildArgs)
  $psi = New-Object Diagnostics.ProcessStartInfo($PS, ($ChildArgs -join " ")); $psi.UseShellExecute = $false; $psi.CreateNoWindow = $true; $psi.RedirectStandardOutput = $true
  $p = [Diagnostics.Process]::Start($psi); $out = $p.StandardOutput.ReadToEnd(); $p.WaitForExit()
  return @{ Code = $p.ExitCode; Out = $out }
}
function Get-TreeHash { param([string]$Root)   # the payload of an install as one hash: every file outside Updates, Previous and Saved
  $prefix = $Root.TrimEnd("\") + "\"; $rows = @()
  foreach ($f in @(Get-ChildItem -LiteralPath $Root -Recurse -Force -File | Sort-Object FullName)) {
    $rel = $f.FullName.Substring($prefix.Length)
    if ($rel -like "Updates\*" -or $rel -like "Previous\*" -or $rel -like "GroundTruth\Saved\*") { continue }
    $rows += ($rel + "|" + (Get-ArcadeSha256 $f.FullName))
  }
  return ($rows -join "`n")
}

# ---------------------------------------------------------------- the stand-in game
$FakeSource = @'
using System; using System.IO; using System.Diagnostics; using System.Threading; using System.Globalization;
public static class FakeArcadeGame {
  static readonly string Build = "@BUILD@";
  static readonly string Broken = "@BROKEN@";   // "", "crash" (dies at start), "hang" (never leaves Starting)
  static void Write(string path, int pid, string state, bool wall, bool attract, bool session, double idle, double up, bool poll, bool armed, string last) {
    long now = (long)(DateTime.UtcNow - new DateTime(1970, 1, 1, 0, 0, 0, DateTimeKind.Utc)).TotalSeconds;
    string json = string.Format(CultureInfo.InvariantCulture,
      "{{\"schema\":1,\"pid\":{0},\"utc\":\"{1}\",\"utc_unix\":{2},\"state\":\"{3}\",\"on_wall\":{4},\"attract\":{5},\"session\":{6},\"loading\":false,\"idle_seconds\":{7:0},\"uptime_seconds\":{8:0},\"quit_poll\":{9},\"quit_armed\":{10},\"last_quit\":\"{11}\",\"fake_build\":\"{12}\"}}\n",
      pid, DateTime.UtcNow.ToString("yyyy-MM-ddTHH:mm:ssZ"), now, state, wall ? "true" : "false", attract ? "true" : "false", session ? "true" : "false", idle, up, poll ? "true" : "false", armed ? "true" : "false", last, Build);
    for (int i = 0; i < 5; i++) { try { File.WriteAllText(path + ".tmp", json); if (File.Exists(path)) File.Delete(path); File.Move(path + ".tmp", path); return; } catch (IOException) { Thread.Sleep(20); } catch (UnauthorizedAccessException) { Thread.Sleep(20); } }
  }
  static int Main(string[] args) {
    string dir = Path.GetDirectoryName(Process.GetCurrentProcess().MainModule.FileName);
    string real = Path.Combine(dir, "GroundTruth", "Binaries", "Win64", "TerrainRunARCADE.exe");
    if (File.Exists(real)) {   // at the package root this is the bootstrap exe: it starts the real one and waits, like Unreal's
      ProcessStartInfo psi = new ProcessStartInfo(real, string.Join(" ", args)); psi.UseShellExecute = false;
      using (Process child = Process.Start(psi)) { child.WaitForExit(); return child.ExitCode; }
    }
    string scenario = "wall", decline = ""; double idle = 0, life = 0, floor = 120; bool status = false, deaf = false, silent = false;
    foreach (string a in args) {
      if (a == "-GTArcadeStatus") status = true; else if (a == "-FakeDeaf") deaf = true; else if (a == "-FakeSilentExit") silent = true;
      else if (a.StartsWith("-FakeScenario=")) scenario = a.Substring(14);
      else if (a.StartsWith("-FakeDecline=")) decline = a.Substring(13);
      else if (a.StartsWith("-FakeIdle=")) idle = double.Parse(a.Substring(10), CultureInfo.InvariantCulture);
      else if (a.StartsWith("-FakeLife=")) life = double.Parse(a.Substring(10), CultureInfo.InvariantCulture);
      else if (a.StartsWith("-GTArcadeQuitFloor=")) floor = double.Parse(a.Substring(19), CultureInfo.InvariantCulture);
    }
    if (Broken == "crash") return 3;
    string saved = Path.GetFullPath(Path.Combine(dir, "..", "..", "Saved"));
    Directory.CreateDirectory(saved);
    string statusPath = Path.Combine(saved, "arcade_status.json"), flagPath = Path.Combine(saved, "arcade_quit.flag");
    File.AppendAllText(Path.Combine(saved, "fake_game.log"), "start build=" + Build + " scenario=" + scenario + "\r\n");
    if (File.Exists(flagPath)) File.Delete(flagPath);
    int pid = Process.GetCurrentProcess().Id;
    Stopwatch clock = Stopwatch.StartNew();
    bool armed = false; string last = "none", shown = ""; double armedAt = 0, nextWrite = 0;
    while (true) {
      double t = clock.Elapsed.TotalSeconds;
      string state = "Wall"; bool wall = true, attract = false, session = false;
      if (Broken == "hang") { state = "Starting"; wall = false; }
      else if (scenario == "session") { state = "Fly"; wall = false; session = true; }
      else if (scenario == "attract" && (t % 3.0) > 0.4) { state = "Fly"; wall = false; attract = true; }   // the Wall for a blink, then the next attract flight
      double idleNow = session ? 0 : Math.Max(0, idle + t);
      bool unattended = Broken == "" && !session && (wall || attract);
      if (status && !deaf && unattended && !armed && File.Exists(flagPath)) {
        // A flag that cannot be read this instant (a scanner has it open) is not answered: look again on the next turn, as the game does one second later.
        string text = null; try { text = File.ReadAllText(flagPath); } catch (IOException) { } catch (UnauthorizedAccessException) { }
        if (text != null) {
          try { File.Delete(flagPath); } catch (IOException) { } catch (UnauthorizedAccessException) { }
          double minIdle = 0; long utc = 0;
          foreach (string tok in text.Trim().Split(' ')) {
            if (tok.StartsWith("min_idle=")) double.TryParse(tok.Substring(9), NumberStyles.Float, CultureInfo.InvariantCulture, out minIdle);
            if (tok.StartsWith("utc=")) long.TryParse(tok.Substring(4), out utc);
          }
          long now = (long)(DateTime.UtcNow - new DateTime(1970, 1, 1, 0, 0, 0, DateTimeKind.Utc)).TotalSeconds;
          if (!text.StartsWith("quit ") || utc == 0) last = "declined-malformed";
          else if (Math.Abs(now - utc) > 120) last = "declined-stale";
          else if (decline == "busy" || idleNow < Math.Max(minIdle, floor)) last = "declined-busy";
          else { armed = true; armedAt = t; last = "armed"; }
        }
      }
      if (armed && decline == "touched" && t - armedAt > 1.0) { armed = false; last = "declined-touched"; idle = -t; }
      bool leave = armed && wall && decline != "touched";
      if (leave && silent) return 0;   // gone with no last status file: what a last write that did not get through, or a crash in the attract flight, leaves behind
      if (leave) { armed = false; last = "honoured"; }
      if (t > 90) return 9;   // no stand-in game outlives a broken test
      bool dying = leave || (life > 0 && t >= life);
      string key = state + armed + last + dying;
      if (status && (key != shown || t >= nextWrite)) { Write(statusPath, pid, dying ? "Exiting" : state, wall, attract, session, idleNow, t, unattended && !armed, armed, last); shown = key; nextWrite = t + 0.5; }
      if (dying) return 0;
      Thread.Sleep(50);
    }
  }
}
'@
function New-FakeExe { param([string]$Build, [string]$Broken = "")
  $exe = Join-Path $WorkDir ("exe-" + $Build + ".exe")
  Add-Type -TypeDefinition $FakeSource.Replace("@BUILD@", $Build).Replace("@BROKEN@", $Broken).Replace("FakeArcadeGame", ("FakeArcadeGame" + $Build)) -OutputAssembly $exe -OutputType ConsoleApplication
  return $exe
}
function New-FakePackage { param([string]$Build, [string]$Broken = "")
  $exe = New-FakeExe $Build $Broken
  $pkg = Join-Path $WorkDir ("pkg-" + $Build)
  $rng = New-Object Random ([int][char]$Build[0])
  $files = @{ "Engine\Binaries\ThirdParty\dummy.dll" = 300000; "GroundTruth\Binaries\Win64\TerrainRunARCADE.pdb" = 200000; "GroundTruth\Content\Paks\GroundTruth-Windows.ucas" = 2600000
              "GroundTruth\Content\Paks\GroundTruth-Windows.utoc" = 9000; "GroundTruth\Content\GroundTruthData\Audio\music\rebel_base_loop.wav" = 120000
              "GroundTruth\Content\GroundTruthData\Audio\music\august_ultra_ambience.wav" = 90000; "GroundTruth\Saved\Logs\packaging.log" = 5000; "Engine\Saved\marker.txt" = 25 }
  foreach ($rel in $files.Keys) { $full = Join-Path $pkg $rel; [void][IO.Directory]::CreateDirectory((Split-Path -Parent $full)); $b = New-Object byte[] $files[$rel]; $rng.NextBytes($b); [IO.File]::WriteAllBytes($full, $b) }
  $text = @{ "GroundTruth\Content\GroundTruthData\Audio\LICENSES.md" = "fake licence notes"; "GroundTruth\Content\GroundTruthData\build.txt" = $Build; "GroundTruth\Config\missions.json" = '{"build":"' + $Build + '"}'
             "Manifest_NonUFSFiles_Win64.txt" = "manifest " + $Build; "NOTICES.txt" = "notices" }
  foreach ($rel in $text.Keys) { $full = Join-Path $pkg $rel; [void][IO.Directory]::CreateDirectory((Split-Path -Parent $full)); [IO.File]::WriteAllText($full, $text[$rel]) }
  Copy-Item -LiteralPath $exe -Destination (Join-Path $pkg "TerrainRunARCADE.exe")
  Copy-Item -LiteralPath $exe -Destination (Join-Path $pkg "GroundTruth\Binaries\Win64\TerrainRunARCADE.exe")
  return $pkg
}
function New-FakeTokens { param([string]$Name)   # dummy values made here: these are not anybody's tokens
  $dir = Join-Path $WorkDir ("tok-" + $Name); [void][IO.Directory]::CreateDirectory($dir)
  [IO.File]::WriteAllText((Join-Path $dir "cesium_ion_token"), "DUMMY-ION-$Name`n"); [IO.File]::WriteAllText((Join-Path $dir "cesium_ion_splat_token"), "DUMMY-SPLAT-$Name`n")
  return $dir
}

$Tags = [ordered]@{ A = "arcade-2026.01.01-1"; B = "arcade-2026.01.02-1"; C = "arcade-2026.01.03-1"; D = "arcade-2026.01.04-1"; E = "arcade-2026.01.05-1"; G = "arcade-2026.01.05-2"; H = "arcade-2026.01.06-1"; I = "arcade-2026.01.07-1" }
$Broken = @{ C = "crash"; D = "hang" }
$Feeds = @{}
$Inst = Join-Path $WorkDir "inst"
$script:Game = $null

try {
  Section "fake packages and their releases (windows\Release-Arcade.ps1, parts cut at 1 MB)"
  $jobs = @()
  foreach ($b in $Tags.Keys) {
    $pkg = New-FakePackage $b ([string]$Broken[$b])
    $Feeds[$b] = Join-Path $WorkDir ("feed-" + $b)
    $a = @("-NoProfile", "-ExecutionPolicy", "Bypass", "-File", ('"' + $ReleaseScript + '"'), "-IgnoreNextNotes", "-Version", $Tags[$b], "-PackageDir", ('"' + $pkg + '"'), "-OutDir", ('"' + $Feeds[$b] + '"'), "-MaxPartBytes", "1048576", "-AllowIncomplete", "-NoLock")
    if ($b -eq "E") { $a += "-NoTokens" } else { $a += @("-TokenDir", ('"' + (New-FakeTokens $b) + '"')) }
    if ($b -eq "B") { $envFile = Join-Path $WorkDir "cabinet.env"; [IO.File]::WriteAllText($envFile, "# test`nexport GT_SPLAT_ION_TOKEN=`"DUMMY-ENV-B`"`n"); $a += @("-EnvFile", ('"' + $envFile + '"')) }
    $psi = New-Object Diagnostics.ProcessStartInfo($PS, ($a -join " ")); $psi.UseShellExecute = $false; $psi.CreateNoWindow = $true; $psi.RedirectStandardOutput = $true
    $jobs += , @{ Build = $b; Proc = [Diagnostics.Process]::Start($psi) }
  }
  foreach ($j in $jobs) { $j.Out = $j.Proc.StandardOutput.ReadToEnd(); $j.Proc.WaitForExit(); Check ($j.Proc.ExitCode -eq 0) ("release " + $Tags[$j.Build] + " built"); if ($j.Proc.ExitCode -ne 0) { Write-Host $j.Out } }
  $verB = Read-ArcadeJson (Join-Path $Feeds.B "version.json")
  $paks = @($verB.parts | Where-Object { $_.name -eq "paks" })[0]
  Check (@($paks.chunks).Count -ge 3) ("a part over the limit is cut into pieces (paks: {0} pieces of at most 1 MB)" -f @($paks.chunks).Count)
  Check (@(Get-ChildItem -LiteralPath $Feeds.B -File | Where-Object { $_.Length -gt 1048576 }).Count -eq 0) "no release file is over the limit"
  Check (@($verB.files | Where-Object { $_.path -like "Tokens/*" -or $_.path -like "*Saved/*" }).Count -eq 0) "version.json lists no token file and nothing from Saved"
  $outB = [string]@($jobs | Where-Object { $_.Build -eq "B" })[0].Out
  Check ($outB -match "Tokens: 3 file\(s\)" -and $outB -notmatch "cesium_ion|DUMMY|cabinet\.env") "the release output gives the token count only, no token file name or value"
  Check (@($verB.files | Where-Object { $_.path -eq "GroundTruth/Content/GroundTruthData/Audio/LICENSES.md" }).Count -eq 1) "LICENSES.md is in the bundle"
  Check ((Test-Path (Join-Path $Feeds.B "SHA256SUMS.txt")) -and (Test-Path (Join-Path $Feeds.B "release_notes.md")) -and (Test-Path (Join-Path $Feeds.B "latest.json"))) "SHA256SUMS.txt, release_notes.md and latest.json are written"
  Check (-not (Test-Path (Join-Path $Feeds.E ("TerrainRunARCADE-" + $Tags.E + "-tokens.zip")))) "-NoTokens writes no tokens part"

  Section "pure functions"
  $w = @(@("2026-01-10 03:00", $true, "22:00 EST opens"), @("2026-01-10 02:59", $false, "21:59 EST"), @("2026-01-10 10:59", $true, "05:59 EST"), @("2026-01-10 11:00", $false, "06:00 EST closes"),
         @("2026-07-10 02:00", $true, "22:00 EDT opens"), @("2026-07-10 01:59", $false, "21:59 EDT"), @("2026-07-10 09:59", $true, "05:59 EDT"), @("2026-07-10 10:00", $false, "06:00 EDT closes"),
         @("2026-03-08 06:30", $true, "01:30 EST, the night the clocks go forward"), @("2026-03-08 10:00", $false, "06:00 EDT that morning"), @("2026-11-01 10:30", $true, "05:30 EST, the night they go back"),
         @("2026-11-01 11:00", $false, "06:00 EST that morning"), @("2026-01-10 18:00", $false, "13:00 EST"))
  $bad = @($w | Where-Object { (Test-UpdateWindow -NowUtc (Utc $_[0])) -ne $_[1] })
  Check ($bad.Count -eq 0) ("Test-UpdateWindow: {0} instants in winter, summer and on both clock-change nights{1}" -f $w.Count, $(if ($bad.Count) { " WRONG: " + (($bad | ForEach-Object { $_[2] }) -join ", ") } else { "" }))
  Check ((Test-UpdateWindow -NowUtc (Utc "2026-01-10 10:45") -MinutesLeft 10) -and -not (Test-UpdateWindow -NowUtc (Utc "2026-01-10 10:45") -MinutesLeft 20)) "Test-UpdateWindow -MinutesLeft: 15 minutes before the end"
  Check (Test-UpdateWindow -NowUtc ([DateTime]"2026-01-10T03:30:00")) "a time with no kind is read as UTC"
  Check ((Compare-ArcadeTag "arcade-2026.12.07-10" "arcade-2026.12.07-9") -eq 1 -and (Compare-ArcadeTag "arcade-2026.12.07-1" "arcade-2027.01.01-1") -eq -1 -and (Compare-ArcadeTag "arcade-2026.12.07-1" "arcade-2026.12.07-1") -eq 0 -and (Compare-ArcadeTag "v1.0" "arcade-2026.01.01-1") -eq -1) "tag order: by date, then by number as a number"
  $round = @{ text = "a `"quoted`" back\slash`nline"; n = 12345678901; f = 1.5; yes = $true; none = $null; list = (Get-ArcadeRoots $Feeds.B); deep = @{ empty = @(); one = @("x") } }
  $jf = Join-Path $WorkDir "round.json"; Write-ArcadeJson $jf $round; $back = Read-ArcadeJson $jf; Write-ArcadeJson $jf $back; $again = Read-ArcadeJson $jf
  Check ($again.text -eq $round.text -and $again.n -eq 12345678901 -and $again.f -eq 1.5 -and $again.yes -eq $true -and $null -eq $again.none -and @($again.list).Count -eq @($round.list).Count -and @($again.deep.empty).Count -eq 0 -and $again.deep.one[0] -eq "x") "the JSON writer survives two round trips (arrays stay arrays)"

  $tiny = Join-Path $WorkDir "tinyfeed"; [void][IO.Directory]::CreateDirectory($tiny); $troot = Join-Path $WorkDir "throttle"
  [IO.File]::WriteAllText((Join-Path $tiny "latest.json"), '[{"tag_name":"arcade-2026.02.01-1","draft":false,"prerelease":false,"assets":[]},{"tag_name":"arcade-2026.02.03-1","draft":true,"prerelease":false,"assets":[]},{"tag_name":"arcade-2026.02.02-1","draft":false,"prerelease":true,"assets":[]},{"tag_name":"v9.9","draft":false,"prerelease":false,"assets":[]}]')
  $r1 = Get-LatestRelease -InstallRoot $troot -Feed $tiny -NowUtc (Utc "2026-02-05 04:00")
  Check ($r1.Tag -eq "arcade-2026.02.01-1" -and -not $r1.FromCache) "Get-LatestRelease: newest arcade tag; a draft, a pre-release and a foreign tag are skipped"
  [IO.File]::WriteAllText((Join-Path $tiny "latest.json"), '{"tag_name":"arcade-2026.02.04-1","draft":false,"prerelease":false,"assets":[]}')
  $r2 = Get-LatestRelease -InstallRoot $troot -Feed $tiny -NowUtc (Utc "2026-02-05 04:29")
  $r3 = Get-LatestRelease -InstallRoot $troot -Feed $tiny -NowUtc (Utc "2026-02-05 04:31")
  Check ($r2.Tag -eq "arcade-2026.02.01-1" -and $r2.FromCache -and $r3.Tag -eq "arcade-2026.02.04-1") "it asks at most every 30 minutes (29 min: the remembered answer; 31 min: the new one)"
  Remove-Item -LiteralPath (Join-Path $tiny "latest.json")
  $r4 = Get-LatestRelease -InstallRoot $troot -Feed $tiny -NowUtc (Utc "2026-02-05 06:00")
  Check ($r4 -and $r4.Tag -eq "arcade-2026.02.04-1" -and $r4.FromCache) "a feed that cannot be reached is tolerated: the last known answer, no error"

  $tokTest = Join-Path $WorkDir "toktest.ps1"
  [IO.File]::WriteAllText($tokTest, @'
param($Updater, $Work)
. $Updater
$ok = $true
function Clear-Both { [Environment]::SetEnvironmentVariable("CESIUM_ION_TOKEN", $null, "Process"); [Environment]::SetEnvironmentVariable("GT_SPLAT_ION_TOKEN", $null, "Process") }
$inst = Join-Path $Work "tokinst"; $prof = Join-Path $Work "tokprof"
[void][IO.Directory]::CreateDirectory((Join-Path $inst "Tokens")); [void][IO.Directory]::CreateDirectory($prof)
[IO.File]::WriteAllText((Join-Path $prof "cesium_ion_token"), "PROFILE-ION`r`n"); [IO.File]::WriteAllText((Join-Path $prof "cesium_ion_splat_token"), "PROFILE-SPLAT`r`n")
Clear-Both; $s = Import-ArcadeTokens -InstallRoot $inst -ProfileDir $prof
if ($env:CESIUM_ION_TOKEN -ne "PROFILE-ION" -or $env:GT_SPLAT_ION_TOKEN -ne "PROFILE-SPLAT" -or $s.Count -ne 2) { $ok = $false; "FAIL profile fallback" }
[IO.File]::WriteAllText((Join-Path $inst "Tokens\cesium_ion_token"), " INSTALL-ION `n")
[IO.File]::WriteAllText((Join-Path $inst "Tokens\.env"), "# comment`r`nCESIUM_ION_TOKEN=ENV-ION`r`nexport GT_SPLAT_ION_TOKEN = 'ENV-SPLAT'`r`nOTHER=1`r`n")
Clear-Both; $s = Import-ArcadeTokens -InstallRoot $inst -ProfileDir $prof
if ($env:CESIUM_ION_TOKEN -ne "INSTALL-ION" -or $env:GT_SPLAT_ION_TOKEN -ne "ENV-SPLAT" -or $env:OTHER) { $ok = $false; "FAIL install files, then .env, before the profile" }
Clear-Both; $env:CESIUM_ION_TOKEN = "ALREADY"; $s = Import-ArcadeTokens -InstallRoot $inst -ProfileDir $prof
if ($env:CESIUM_ION_TOKEN -ne "ALREADY" -or $s -contains "CESIUM_ION_TOKEN") { $ok = $false; "FAIL a value already set must win" }
if (($s | Out-String) -match "ION-|SPLAT-|ENV-|PROFILE") { $ok = $false; "FAIL the function returned a value" }
if ($ok) { "TOKENS-OK" }
'@)
  $rt = Run-Child @("-NoProfile", "-ExecutionPolicy", "Bypass", "-File", ('"' + $tokTest + '"'), ('"' + $UpdaterScript + '"'), ('"' + $WorkDir + '"'))
  Check ($rt.Out -match "TOKENS-OK") ("Import-ArcadeTokens: Tokens files, then .env lines, then the profile folder; a set value wins; names only are returned " + ($rt.Out -replace "\s+", " ").Trim())

  Section "download, resume, verify, unpack (functions, on a scratch folder)"
  $scratch = Join-Path $WorkDir "scratch"
  $relB = Get-LatestRelease -Feed $Feeds.B -Force
  $calls = 0; $sawPartial = $false
  do { $d = Download-ReleaseParts -Release $relB -InstallRoot $scratch -SliceSeconds 0.001 -BufferBytes 65536; $calls++; if (@(Get-ChildItem -LiteralPath (Join-Path $d.Dir "dl") -Filter *.partial).Count) { $sawPartial = $true } } while (-not $d.Complete -and $calls -lt 400)
  Check ($d.Complete -and $calls -gt 5 -and $sawPartial) ("a sliced download finishes over {0} calls, continuing .partial files" -f $calls)
  Check (-not (Test-Path (Join-Path $d.Dir ("dl\TerrainRunARCADE-" + $Tags.B + "-symbols.zip")))) "the symbols part is not fetched unless asked for"
  $piece = $paks.chunks[1]; $pieceFile = Join-Path $d.Dir ("dl\" + $piece.file)
  Remove-Item -LiteralPath $pieceFile; $junk = New-Object byte[] ([int]$piece.size); (New-Object Random 7).NextBytes($junk); [IO.File]::WriteAllBytes("$pieceFile.partial", $junk)
  $threw = $false; try { [void](Download-ReleaseParts -Release $relB -InstallRoot $scratch) } catch { $threw = $_.Exception.Message -match "SHA-256" }
  $d = Download-ReleaseParts -Release $relB -InstallRoot $scratch
  Check ($threw -and $d.Complete -and (Get-ArcadeSha256 $pieceFile) -eq $piece.sha256) "a corrupt piece is refused, removed, and fetched again"
  Remove-Item -LiteralPath $pieceFile; $half = [IO.File]::ReadAllBytes((Join-Path $Feeds.B $piece.file)); [IO.File]::WriteAllBytes("$pieceFile.partial", $half[0..499999])
  $d = Download-ReleaseParts -Release $relB -InstallRoot $scratch
  Check ($d.Complete -and (Get-ArcadeSha256 $pieceFile) -eq $piece.sha256) "a half-fetched piece is completed from where it stopped"
  Check (Expand-ArcadeStage -InstallRoot $scratch -Tag $Tags.B) "the parts unpack and every file matches version.json"
  $stage = Join-Path $d.Dir "s"
  Check ((Test-Path (Join-Path $stage "GroundTruth\Content\Paks\GroundTruth-Windows.ucas")) -and -not (Test-Path (Join-Path $stage "GroundTruth\Saved")) -and -not (Test-Path (Join-Path $stage "GroundTruth\Binaries\Win64\TerrainRunARCADE.pdb")) -and (Test-Path (Join-Path $stage "Tokens\cabinet.env"))) "the stage has the joined paks, the Tokens folder with the .env, no Saved and no pdb"
  Remove-Item -LiteralPath (Join-Path $d.Dir "staged.ok"); [IO.File]::AppendAllText((Join-Path $stage "GroundTruth\Config\missions.json"), "x")
  $threw = $false; try { [void](Expand-ArcadeStage -InstallRoot $scratch -Tag $Tags.B) } catch { $threw = $_.Exception.Message -match "does not match" }
  Check $threw "a changed file in the stage is refused"
  [IO.File]::WriteAllText((Join-Path $stage "GroundTruth\Config\missions.json"), '{"build":"B"}')
  $goodUpdater = [IO.File]::ReadAllText((Join-Path $stage "Launcher\arcade_updater_win.ps1"))
  # (a script that is the right size and hash cannot be wrong, so this check is shown on its own: the same bytes, then a broken copy with the manifest check out of the way)
  $verPath = Join-Path $d.Dir "version.json"; $verText = [IO.File]::ReadAllText($verPath)
  $brokenText = "function Broken { `r`n" + $goodUpdater
  [IO.File]::WriteAllText((Join-Path $stage "Launcher\arcade_updater_win.ps1"), $brokenText)
  $brokenFile = Join-Path $stage "Launcher\arcade_updater_win.ps1"
  $entry = @((Read-ArcadeJson $verPath).files | Where-Object { $_.path -eq "Launcher/arcade_updater_win.ps1" })[0]
  [IO.File]::WriteAllText($verPath, $verText.Replace($entry.sha256, (Get-ArcadeSha256 $brokenFile)).Replace(('"size": ' + $entry.size + ', "sha256": "' + (Get-ArcadeSha256 $brokenFile)), ('"size": ' + (Get-Item $brokenFile).Length + ', "sha256": "' + (Get-ArcadeSha256 $brokenFile))))
  $threw = $false; try { [void](Expand-ArcadeStage -InstallRoot $scratch -Tag $Tags.B) } catch { $threw = $_.Exception.Message -match "not a valid script" }
  Check $threw "a release whose launcher script does not parse is refused before any swap"

  Section "the same over HTTP (Tools\arcade_release\feed_http_server.py stands in for the GitHub API and its download redirect)"
  if (-not (Get-Command python -ErrorAction SilentlyContinue)) { Write-Host "  skipped: no python on this PC" }
  else {
    $psi = New-Object Diagnostics.ProcessStartInfo("python", ('-I "{0}" "{1}"' -f (Join-Path $PSScriptRoot "feed_http_server.py"), $Feeds.B)); $psi.UseShellExecute = $false; $psi.CreateNoWindow = $true; $psi.RedirectStandardOutput = $true
    $server = [Diagnostics.Process]::Start($psi)
    try {
      $api = "http://127.0.0.1:" + ($server.StandardOutput.ReadLine() -replace "\D", "")
      $hroot = Join-Path $WorkDir "http"
      $h1 = Get-LatestRelease -InstallRoot $hroot -ApiBase $api -Force
      $h2 = Get-LatestRelease -InstallRoot $hroot -ApiBase $api -MinMinutes 0   # (-Force now skips the ETag on purpose)
      Check ($h1.Tag -eq $Tags.B -and $h1.Source -eq "github" -and -not $h1.FromCache -and $h2.Tag -eq $Tags.B -and $h2.FromCache) "the release list is read from the API; an unchanged list comes back as 304 and the remembered answer is used"
      # An ETag that outlived its release (state.json has etag + latest_source but no usable latest): the 304 must not leave the updater with nothing.
      $stx = Get-ArcadeUpdateState $hroot; $stx.latest = $null; Set-ArcadeUpdateState $hroot $stx
      $nm0 = (Invoke-ArcadeHttpJson ($api + "/stats")).Json.not_modified
      $h2b = Get-LatestRelease -InstallRoot $hroot -ApiBase $api -MinMinutes 0
      Check ($h2b -and $h2b.Tag -eq $Tags.B -and -not $h2b.FromCache -and @($h2b.Assets).Count -gt 0) "a 304 with no cached release is refetched without the ETag (the bug that left an install with 'no release could be read')"
      Check ((Get-Content -LiteralPath (Join-Path $hroot "Updates\updater.log") -Raw) -match "unchanged \(304\) but no cached release: refetching") "...and says so in the updater log"
      $h2c = Get-LatestRelease -InstallRoot $hroot -ApiBase $api -MinMinutes 0
      Check ($h2c.Tag -eq $Tags.B -and $h2c.FromCache) "afterwards the stored ETag works again (304, remembered answer)"
      $stx = Get-ArcadeUpdateState $hroot; $stx.latest = $null; $stx.etag = "W/""stale"""; Set-ArcadeUpdateState $hroot $stx
      $nm1 = (Invoke-ArcadeHttpJson ($api + "/stats")).Json.not_modified
      $h2d = Get-LatestRelease -InstallRoot $hroot -ApiBase $api -Force
      Check ($h2d -and $h2d.Tag -eq $Tags.B -and -not $h2d.FromCache -and (Get-ArcadeUpdateState $hroot).etag -ne 'W/"stale"') "-Force never sends the stored ETag and replaces a stale one"
      $calls = 0
      do { $d = Download-ReleaseParts -Release $h1 -InstallRoot $hroot -SliceSeconds 0.001 -BufferBytes 65536; $calls++ } while (-not $d.Complete -and $calls -lt 600)
      $stats = (Invoke-ArcadeHttpJson ($api + "/stats")).Json
      Check ($d.Complete -and $stats.ranged -gt 5 -and $stats.redirects -gt 5 -and $stats.not_modified -ge 1) ("a download cut {0} times finishes with Range requests through the redirect ({1} ranged, {2} redirects), every SHA-256 right" -f ($calls - 1), $stats.ranged, $stats.redirects)
      Check (Expand-ArcadeStage -InstallRoot $hroot -Tag $Tags.B) "what came over HTTP unpacks and matches version.json"
    } finally { try { $server.Kill() } catch { } }
    [void]$server.WaitForExit(5000)
    $h3 = Get-LatestRelease -InstallRoot $hroot -ApiBase $api -Force
    Check ($h3 -and $h3.Tag -eq $Tags.B -and $h3.FromCache) "with the server gone (offline) the check fails quietly and the last known answer stands"
  }

  Section "a deliberately missing tokens zip is an info line, not a warning (unless the cabinet has no Cesium token)"
  $skipA = Join-Path $WorkDir "skip-a"; $skipB = Join-Path $WorkDir "skip-b"
  [void][IO.Directory]::CreateDirectory((Join-Path $skipA "Tokens")); [IO.File]::WriteAllText((Join-Path $skipA "Tokens\cesium_ion_token"), "DUMMY`n"); [void][IO.Directory]::CreateDirectory($skipB)
  $mA = Get-ArcadeSkippedPartMessage -InstallRoot $skipA -PartName "tokens" -Where "release x"; $mB = Get-ArcadeSkippedPartMessage -InstallRoot $skipB -PartName "tokens" -Where "release x"
  Check ($mA -notmatch "WARNING" -and $mA -match "stays") "tokens zip absent, token installed: a quiet info line"
  Check ($mB -match "WARNING" -and $mB -match "NO Cesium ion token") "tokens zip absent, no token installed: a warning"

  Section "the usage-stats key rides in the tokens part (dummy key, release cut with and without it)"
  $skTok = New-FakeTokens "S"; [IO.File]::WriteAllText((Join-Path $skTok "stats_key"), "DUMMY-STATS-KEY-S`n")
  $skFeed = Join-Path $WorkDir "feed-S"; $skFeedNo = Join-Path $WorkDir "feed-SN"
  $skPkg = New-FakePackage "A"
  $rs = Run-Child @("-NoProfile", "-ExecutionPolicy", "Bypass", "-File", ('"' + $ReleaseScript + '"'), "-IgnoreNextNotes", "-Version", "arcade-2026.01.08-1", "-PackageDir", ('"' + $skPkg + '"'), "-OutDir", ('"' + $skFeed + '"'), "-AllowIncomplete", "-NoLock", "-TokenDir", ('"' + $skTok + '"'))
  Check ($rs.Code -eq 0 -and $rs.Out -match "Tokens: 3 file\(s\)" -and $rs.Out -notmatch "DUMMY|stats_key") "a release cut with a stats_key counts it among the token files and prints no name or value"
  $skInst = Join-Path $WorkDir "inst-stats"
  $ri3 = Run-Child @("-NoProfile", "-ExecutionPolicy", "Bypass", "-File", ('"' + $InstallScript + '"'), "-InstallRoot", ('"' + $skInst + '"'), "-Feed", ('"' + $skFeed + '"'), "-NoShortcut", "-ConfigDir", ('"' + (Join-Path $WorkDir "cfg-stats-empty") + '"'))
  Check ($ri3.Code -eq 0 -and (Test-Path (Join-Path $skInst "Tokens\stats_key")) -and (Get-ArcadeSha256 (Join-Path $skInst "Tokens\stats_key")) -eq (Get-ArcadeSha256 (Join-Path $skTok "stats_key"))) "the install puts Tokens\stats_key (where the game looks first) as the same bytes, past the stage check"
  Check ($ri3.Out -notmatch "DUMMY-STATS") "the installer never shows the key"
  $skTok2 = New-FakeTokens "T"
  $rs2 = Run-Child @("-NoProfile", "-ExecutionPolicy", "Bypass", "-File", ('"' + $ReleaseScript + '"'), "-IgnoreNextNotes", "-Version", "arcade-2026.01.08-2", "-PackageDir", ('"' + $skPkg + '"'), "-OutDir", ('"' + $skFeedNo + '"'), "-AllowIncomplete", "-NoLock", "-TokenDir", ('"' + $skTok2 + '"'))
  Check ($rs2.Code -eq 0 -and $rs2.Out -match "WARNING: no stats_key" -and $rs2.Out -match "Tokens: 2 file\(s\)") "a release cut without a stats_key warns and still succeeds"
  $ri4 = Run-Child @("-NoProfile", "-ExecutionPolicy", "Bypass", "-File", ('"' + $InstallScript + '"'), "-InstallRoot", ('"' + $skInst + '"'), "-Feed", ('"' + $skFeedNo + '"'), "-NoShortcut", "-ConfigDir", ('"' + (Join-Path $WorkDir "cfg-stats-empty") + '"'))
  Check ($ri4.Code -eq 0 -and (Get-ArcadeSha256 (Join-Path $skInst "Tokens\stats_key")) -eq (Get-ArcadeSha256 (Join-Path $skTok "stats_key"))) "updating to a release without a key keeps the key the cabinet has"

  Section "first install (windows\Install-Arcade.ps1 from the feed; shortcuts go to temp folders)"
  $desk = Join-Path $WorkDir "desktop"; $startDir = Join-Path $WorkDir "startup"
  $statsSrc = Join-Path $WorkDir "stats_key_source.txt"; $cfgDir = Join-Path $WorkDir "config_groundtruth"   # a dummy key made here, a temp config folder instead of the real profile
  [IO.File]::WriteAllText($statsSrc, "DUMMY-STATS-KEY-ONE`n")
  $ri = Run-Child @("-NoProfile", "-ExecutionPolicy", "Bypass", "-File", ('"' + $InstallScript + '"'), "-InstallRoot", ('"' + $Inst + '"'), "-Feed", ('"' + $Feeds.A + '"'), "-DesktopDir", ('"' + $desk + '"'), "-Startup", "-StartupDir", ('"' + $startDir + '"'), "-StatsKeyFile", ('"' + $statsSrc + '"'), "-ConfigDir", ('"' + $cfgDir + '"'))
  Check ((Test-Path (Join-Path $cfgDir "stats_key")) -and (Get-ArcadeSha256 (Join-Path $cfgDir "stats_key")) -eq (Get-ArcadeSha256 $statsSrc)) "Install-Arcade.ps1 -StatsKeyFile writes the key file into the config folder as the same bytes"
  Check ($ri.Out -notmatch "DUMMY-STATS-KEY" -and $ri.Out -match "not shown") "the installer output names the key file but never shows the key"
  if ($ri.Code -ne 0) { Write-Host $ri.Out }
  Check ($ri.Code -eq 0 -and (Get-InstalledVersion $Inst).tag -eq $Tags.A) "Install-Arcade.ps1 installs the release"
  Check ((Test-Path (Join-Path $Inst "TerrainRunARCADE.exe")) -and (Test-Path (Join-Path $Inst "GroundTruth\Binaries\Win64\TerrainRunARCADE.exe")) -and (Test-Path (Join-Path $Inst "Launcher\arcade_updater_win.ps1")) -and (Test-Path (Join-Path $Inst "Icon\TerrainRunARCADE.ico")) -and (Test-Path (Join-Path $Inst "Tokens\cesium_ion_token")) -and -not (Test-Path (Join-Path $Inst "Previous"))) "the install has the exes, Launcher, Icon and Tokens"
  $lnk = Join-Path $desk "Terrain Run ARCADE.lnk"
  $sc = $null; if (Test-Path $lnk) { $sc = (New-Object -ComObject WScript.Shell).CreateShortcut($lnk) }
  Check ($sc -and $sc.IconLocation -like ($Inst + "\Icon\TerrainRunARCADE.ico*") -and $sc.WorkingDirectory -eq $Inst -and ($sc.TargetPath -like "*powershell.exe" -or $sc.TargetPath -eq (Join-Path $Inst "TerrainRunARCADE.exe"))) "Desktop shortcut 'Terrain Run ARCADE' with the arcade icon"
  Check (Test-Path (Join-Path $startDir "Terrain Run ARCADE.lnk")) "-Startup adds the same shortcut to the (here: temp) Startup folder"
  $ri2 = Run-Child @("-NoProfile", "-ExecutionPolicy", "Bypass", "-File", ('"' + $InstallScript + '"'), "-InstallRoot", ('"' + $Inst + '"'), "-Feed", ('"' + $Feeds.A + '"'), "-NoShortcut")
  Check ($ri2.Code -eq 0 -and $ri2.Out -match "Already installed") "running the installer again changes nothing"

  # The cabinet's own things, which no update may move.
  $cabinet = @{ "GroundTruth\Saved\SaveGames\arcade_scores.json" = '{"best":4242}'; "GroundTruth\Saved\Logs\cabinet.log" = "log line"; "cesium-request-cache.sqlite" = "tile cache"; "GroundTruth\cesium-request-cache.sqlite-wal" = "tile cache wal"; "notes from the staff.txt" = "hello" }
  foreach ($rel in $cabinet.Keys) { $full = Join-Path $Inst $rel; [void][IO.Directory]::CreateDirectory((Split-Path -Parent $full)); [IO.File]::WriteAllText($full, $cabinet[$rel]) }
  function Test-Kept { foreach ($rel in $cabinet.Keys) { $full = Join-Path $Inst $rel; if (-not (Test-Path -LiteralPath $full) -or [IO.File]::ReadAllText($full) -ne $cabinet[$rel]) { return $false } }; return $true }
  function Read-Token { return ([IO.File]::ReadAllText((Join-Path $Inst "Tokens\cesium_ion_token"))).Trim() }   # a dummy made above
  function Read-GameToken { $f = Join-Path $Inst "GroundTruth\Config\Private\cesium_ion_token.txt"; if (Test-Path -LiteralPath $f) { return ([IO.File]::ReadAllText($f)).Trim() } else { return "" } }   # what the exe reads with no launcher

  # Playing launcher. Every start takes the next line of $script:Plan as the game's arguments.
  $script:FakeBase = Utc "2026-01-10 04:30"; $script:FakeStart = [DateTime]::UtcNow; $script:Plan = @(); $script:Launches = 0
  function New-TestUpdater { param([string]$Feed, [string]$Clock, [int]$HealthSeconds = 8, [bool]$AtStart = $false)
    $script:FakeBase = Utc $Clock; $script:FakeStart = [DateTime]::UtcNow; $script:Launches = 0
    $nu = New-ArcadeUpdater -InstallRoot $Inst -Feed $Feed -NowUtc { $script:FakeBase + ([DateTime]::UtcNow - $script:FakeStart) } -MinIdleSeconds 600 -SliceSeconds 2 -HealthSeconds $HealthSeconds -StableSeconds 2 -UnansweredSeconds 3 -ArmedWaitSeconds 30
    $nu.ApplyAtStart = $AtStart   # off here, so each scene below shows the path it is about; "at the start" has its own scene
    return $nu
  }
  function Run-Fake { param([string]$Line)   # a stand-in game with no launcher around it, to leave a last status behind
    $psi = New-Object Diagnostics.ProcessStartInfo((Join-Path $Inst "TerrainRunARCADE.exe"), $Line); $psi.UseShellExecute = $false; $psi.CreateNoWindow = $true
    $fp = [Diagnostics.Process]::Start($psi); $fp.WaitForExit(); Start-Sleep -Milliseconds 200
  }
  function Play { param($Updater, [string[]]$Plan)
    $script:Plan = $Plan
    return (Invoke-ArcadeGameWithUpdates -Updater $Updater -TickSeconds 0.25 -StartGame {
      $line = $script:Plan[[Math]::Min($script:Launches, $script:Plan.Count - 1)]; $script:Launches++
      $psi = New-Object Diagnostics.ProcessStartInfo((Join-Path $Inst "TerrainRunARCADE.exe"), $line); $psi.UseShellExecute = $false; $psi.CreateNoWindow = $true
      $script:Game = [Diagnostics.Process]::Start($psi); $script:Game
    })
  }
  $IN = "2026-01-10 04:30"; $OUT = "2026-01-10 18:00"   # 23:30 and 13:00 US Eastern
  $bDir = Join-Path $Inst ("Updates\" + $Tags.B)

  Section "it does NOT act (release B is published, A is installed)"
  $u = New-TestUpdater $Feeds.B $OUT
  [void](Play $u @("-GTArcadeStatus -FakeScenario=wall -FakeIdle=700 -FakeLife=4"))
  Check ($u.QuitRequests -eq 0 -and $u.Seen.ContainsKey("outside-window") -and $u.Seen.Count -eq 1 -and -not (Test-Path $bDir) -and (Get-InstalledVersion $Inst).tag -eq $Tags.A) "13:00 Eastern, cabinet idle on the Wall for 700 s: nothing asked, nothing fetched"
  $u = New-TestUpdater $Feeds.B $IN
  [void](Play $u @("-GTArcadeStatus -FakeScenario=session -FakeLife=4"))
  Check ($u.QuitRequests -eq 0 -and $u.Seen.ContainsKey("in-play") -and -not (Test-Path (Join-Path $bDir "dl"))) "23:30 Eastern, a mission being played: nothing asked, nothing fetched"
  $u = New-TestUpdater $Feeds.B $IN
  [void](Play $u @("-GTArcadeStatus -FakeScenario=wall -FakeIdle=30 -FakeLife=7"))
  Check ($u.QuitRequests -eq 0 -and $u.Seen.ContainsKey("waiting-idle") -and (Test-Path (Join-Path $bDir "staged.ok"))) "23:30, on the Wall but touched 30 s ago: fetched and verified, not asked (needs 600 s)"
  $u = New-TestUpdater $Feeds.B "2026-01-10 10:50"
  [void](Play $u @("-GTArcadeStatus -FakeScenario=wall -FakeIdle=700 -FakeLife=4"))
  Check ($u.QuitRequests -eq 0 -and $u.Seen.ContainsKey("window-closing")) "05:50 Eastern, idle: not asked, less than 20 minutes of the window are left"
  $u = New-TestUpdater $Feeds.B $IN
  [void](Play $u @("-GTArcadeStatus -FakeScenario=wall -FakeIdle=700 -FakeDecline=busy -FakeLife=6"))
  Check ($u.QuitRequests -eq 1 -and $u.Seen.ContainsKey("quit-declined") -and $script:Launches -eq 1 -and -not (Test-Path (Get-ArcadeQuitFlagPath $Inst))) "the game says no (somebody touched it meanwhile): no update, one request only, then a 10 minute pause"
  $u = New-TestUpdater $Feeds.B $IN
  [void](Play $u @("-GTArcadeStatus -FakeScenario=wall -FakeIdle=700 -FakeDecline=touched -FakeLife=7"))
  Check ($u.Seen.ContainsKey("quit-armed") -and $u.Seen.ContainsKey("quit-declined") -and $script:Launches -eq 1) "the game agrees, then is touched before it reaches the Wall exit: the request is dropped, the game stays up"
  $u = New-TestUpdater $Feeds.B $IN
  [void](Play $u @("-GTArcadeStatus -FakeScenario=wall -FakeIdle=700 -FakeDeaf -FakeLife=7"))
  Check ($u.QuitRequests -eq 1 -and $u.Seen.ContainsKey("quit-unanswered") -and -not (Test-Path (Get-ArcadeQuitFlagPath $Inst))) "a request nobody reads is taken back after its time"
  Check ((Get-InstalledVersion $Inst).tag -eq $Tags.A -and (Read-Token) -eq "DUMMY-ION-A" -and (Test-Kept)) "after all of that: still version A, nothing moved"
  Check ((Read-GameToken) -eq "DUMMY-ION-A" -and $ri.Out -notmatch "DUMMY-ION" -and $ri.Out -match "Cesium ion token: in place") "the installer also puts the token where the game itself looks (GroundTruth\Config\Private), prints only a state, and the stage check accepted it"
  $syncTok = Sync-ArcadeGameToken -InstallRoot $Inst -ProfileDir (Join-Path $WorkDir "no-such-profile")
  Check ($syncTok -eq "bundled" -and (Read-GameToken) -eq "DUMMY-ION-A") "Sync-ArcadeGameToken returns only a state word and is idempotent"
  Remove-Item -LiteralPath (Join-Path $Inst "GroundTruth\Config\Private") -Recurse -Force
  [void](Sync-ArcadeGameToken -InstallRoot $Inst -ProfileDir (Join-Path $WorkDir "no-such-profile"))
  Check ((Read-GameToken) -eq "DUMMY-ION-A") "a launcher start puts the game's copy back when it is gone (old shortcut, rollback, Config swapped)"
  $noTok = Join-Path $WorkDir "bare-install"; [void][IO.Directory]::CreateDirectory((Join-Path $noTok "GroundTruth\Config"))
  Check ((Sync-ArcadeGameToken -InstallRoot $noTok -ProfileDir (Join-Path $WorkDir "no-such-profile")) -eq "none" -and -not (Test-Path (Join-Path $noTok "GroundTruth\Config\Private"))) "with no token anywhere the state is 'none' and nothing is invented"

  [IO.File]::WriteAllText((Join-Path $Inst "Tokens\stats_key"), "DUMMY-STATS-KEY-TWO`n")   # a key the cabinet has beside the install; no release carries one
  $cfgHash = Get-ArcadeSha256 (Join-Path $cfgDir "stats_key"); $installKeyHash = Get-ArcadeSha256 (Join-Path $Inst "Tokens\stats_key")
  Section "the update: A -> B, asked during the attract loop, the game leaves on the Wall"
  $u = New-TestUpdater $Feeds.B $IN
  [void](Play $u @("-GTArcadeStatus -FakeScenario=attract -FakeIdle=700", "-GTArcadeStatus -FakeScenario=wall -FakeLife=6"))
  $log = [IO.File]::ReadAllText((Join-Path $Inst "Updates\updater.log"))
  $gameLog = [IO.File]::ReadAllText((Join-Path $Inst "GroundTruth\Saved\fake_game.log"))
  $st = Get-ArcadeUpdateState $Inst; $status = Read-ArcadeStatus $Inst
  Check ($script:Launches -eq 2 -and $u.QuitRequests -eq 1) "one request, the game left by itself, the launcher started it again"
  Check ((Get-InstalledVersion $Inst).tag -eq $Tags.B -and $status.fake_build -eq "B" -and $gameLog.TrimEnd() -match "build=B scenario=wall$") "version.json says B and the game that came up is build B"
  Check ($st.phase -eq "idle" -and $log -match "update confirmed: $([regex]::Escape($Tags.B))" -and -not (Test-Path $bDir)) "the new version passed its health check; the download folder is cleaned up"
  Check ((Read-ArcadeJson (Join-Path $Inst "Previous\version.json")).tag -eq $Tags.A -and (Test-Path (Join-Path $Inst "Previous\GroundTruth\Binaries\Win64\TerrainRunARCADE.exe"))) "version A is kept in Previous"
  Check (Test-Kept) "Saved (scores, logs), the tile cache files and a stranger's file are where they were"
  Check ((Read-Token) -eq "DUMMY-ION-B" -and (Test-Path (Join-Path $Inst "Tokens\cabinet.env")) -and ([IO.File]::ReadAllText((Join-Path $Inst "Previous\Tokens\cesium_ion_token"))).Trim() -eq "DUMMY-ION-A") "the Tokens folder is the new release's; the old one went to Previous with the old version"
  Check ((Read-GameToken) -eq "DUMMY-ION-B") "after the update the game's own token copy is the new release's (the swap replaced Config, the sync put it back)"
  Check ($log -notmatch "DUMMY|cesium_ion") "the updater log names no token file and holds no token value"
  Check ((Test-Path (Join-Path $Inst "Tokens\stats_key")) -and (Get-ArcadeSha256 (Join-Path $Inst "Tokens\stats_key")) -eq $installKeyHash -and (Get-ArcadeSha256 (Join-Path $cfgDir "stats_key")) -eq $cfgHash) "the stats key survives the update: Tokens\stats_key is carried into the release's own Tokens folder and the .config key is untouched"

  Section "rollback: release C dies at start"
  $u = New-TestUpdater $Feeds.C $IN
  [void](Play $u @("-GTArcadeStatus -FakeScenario=wall -FakeIdle=700", "-GTArcadeStatus", "-GTArcadeStatus", "-GTArcadeStatus -FakeScenario=wall -FakeIdle=700 -FakeLife=5"))
  $st = Get-ArcadeUpdateState $Inst; $log = [IO.File]::ReadAllText((Join-Path $Inst "Updates\updater.log"))
  Check ($script:Launches -eq 4 -and (Get-InstalledVersion $Inst).tag -eq $Tags.B -and @($st.blocked) -contains $Tags.C) "C was started twice, never came up, B was put back and C is blocked"
  Check ($u.QuitRequests -eq 1 -and $log -match "ROLLED BACK $([regex]::Escape($Tags.C))" -and (Read-Token) -eq "DUMMY-ION-B" -and (Test-Kept) -and (Read-ArcadeStatus $Inst).fake_build -eq "B") "B runs again with its own tokens; C is not offered a second time; Saved untouched"

  Section "rollback: release D starts but never reaches the Wall"
  $u = New-TestUpdater $Feeds.D $IN 5
  [void](Play $u @("-GTArcadeStatus -FakeScenario=wall -FakeIdle=700", "-GTArcadeStatus", "-GTArcadeStatus -FakeScenario=wall -FakeIdle=700 -FakeLife=5"))
  $st = Get-ArcadeUpdateState $Inst
  Check ($script:Launches -eq 3 -and (Get-InstalledVersion $Inst).tag -eq $Tags.B -and @($st.blocked) -contains $Tags.D -and (Get-ArcadeGameProcesses $Inst).Count -eq 0) "D hung in Starting past the deadline: it was stopped, B put back, D blocked"

  Section "a swap that fails half way, and one cut off by a dead process (release E, which carries no tokens)"
  $before = Get-TreeHash $Inst
  $relE = Get-LatestRelease -InstallRoot $Inst -Feed $Feeds.E -Force
  [void](Download-ReleaseParts -Release $relE -InstallRoot $Inst); [void](Expand-ArcadeStage -InstallRoot $Inst -Tag $Tags.E)
  $die = Join-Path $WorkDir "die.ps1"
  [IO.File]::WriteAllText($die, ('param($Updater, $Root, $Tag)', '. $Updater', '$env:ARCADE_UPDATER_TEST_FAIL_AFTER_MOVES = "5"; $env:ARCADE_UPDATER_TEST_FAIL_HARD = "1"', '[void](Apply-Update -InstallRoot $Root -Tag $Tag -GameIsIdle)', 'exit 0') -join "`r`n")
  $rd = Run-Child @("-NoProfile", "-ExecutionPolicy", "Bypass", "-File", ('"' + $die + '"'), ('"' + $UpdaterScript + '"'), ('"' + $Inst + '"'), $Tags.E)
  Check ($rd.Code -eq 97 -and (Test-Path (Join-Path $Inst "Updates\swap.journal.json")) -and (Get-TreeHash $Inst) -ne $before) "a process killed in the middle of the swap leaves a half-moved install and a journal"
  $u = New-TestUpdater $Feeds.E $OUT
  [void](Invoke-ArcadeUpdateBeforeLaunch $u)
  Check ((Get-TreeHash $Inst) -eq $before -and -not (Test-Path (Join-Path $Inst "Updates\swap.journal.json")) -and (Get-InstalledVersion $Inst).tag -eq $Tags.B) "the next start undoes it: the install is byte for byte what it was"
  $env:ARCADE_UPDATER_TEST_FAIL_AFTER_MOVES = "6"
  $threw = $false; try { [void](Apply-Update -InstallRoot $Inst -Tag $Tags.E -GameIsIdle) } catch { $threw = $_.Exception.Message -match "swap undone" }
  $env:ARCADE_UPDATER_TEST_FAIL_AFTER_MOVES = $null
  Check ($threw -and (Get-TreeHash $Inst) -eq $before) "a rename that fails half way is undone at once"
  $threw = $false; try { [void](Apply-Update -InstallRoot $Inst -Tag $Tags.E) } catch { $threw = $true }
  Check $threw "Apply-Update refuses without -GameIsIdle"
  $script:Launches = 0; $script:Plan = @("-GTArcadeStatus -FakeScenario=session"); $running = & { $psi = New-Object Diagnostics.ProcessStartInfo((Join-Path $Inst "TerrainRunARCADE.exe"), $script:Plan[0]); $psi.UseShellExecute = $false; $psi.CreateNoWindow = $true; [Diagnostics.Process]::Start($psi) }
  Start-Sleep -Milliseconds 800
  $threw = $false; try { [void](Apply-Update -InstallRoot $Inst -Tag $Tags.E -GameIsIdle) } catch { $threw = $_.Exception.Message -match "is running" }
  foreach ($p in (Get-ArcadeGameProcesses $Inst)) { Stop-Process -Id $p.Id -Force }; [void]$running.WaitForExit(5000); Start-Sleep -Milliseconds 300
  Check ($threw -and (Get-TreeHash $Inst) -eq $before) "Apply-Update refuses while a game from the install runs, whatever the caller says"

  Section "a staged update at the launcher's start: only when the cabinet was quiet (release E again)"
  $u = New-TestUpdater $Feeds.E $IN 8 $true
  [void](Play $u @("-GTArcadeStatus -FakeScenario=wall -FakeIdle=30 -FakeLife=3"))
  Check ((Get-ArcadeUpdateState $Inst).phase -eq "staged" -and (Get-InstalledVersion $Inst).tag -eq $Tags.B) "E is staged; the game then ends having been touched 33 s ago"
  $r = Invoke-ArcadeUpdateBeforeLaunch $u
  Check (-not $r.Applied -and (Get-InstalledVersion $Inst).tag -eq $Tags.B) "next start, 23:30: not applied, somebody was just there"
  Run-Fake "-GTArcadeStatus -FakeScenario=session -FakeLife=1"
  $r = Invoke-ArcadeUpdateBeforeLaunch $u
  Check (-not $r.Applied -and (Get-InstalledVersion $Inst).tag -eq $Tags.B) "the game went down in the middle of a mission: the restart is not used for the update"
  Run-Fake "-GTArcadeStatus -FakeScenario=wall -FakeIdle=700 -FakeLife=1"
  $r = Invoke-ArcadeUpdateBeforeLaunch (New-TestUpdater $Feeds.E $OUT 8 $true)
  Check (-not $r.Applied -and (Get-InstalledVersion $Inst).tag -eq $Tags.B) "last seen idle for 700 s, but it is 13:00 Eastern: not applied"
  $u = New-TestUpdater $Feeds.E $IN 8 $true
  [void](Play $u @("-GTArcadeStatus -FakeScenario=wall -FakeLife=6"))
  $log = [IO.File]::ReadAllText((Join-Path $Inst "Updates\updater.log"))
  Check ($script:Launches -eq 1 -and $u.QuitRequests -eq 0 -and (Get-InstalledVersion $Inst).tag -eq $Tags.E -and (Read-ArcadeStatus $Inst).fake_build -eq "E" -and $log -match "update confirmed: $([regex]::Escape($Tags.E))") "last seen idle for 700 s and it is 23:30: E is swapped in before the game starts, and passes its health check"
  Check ((Read-Token) -eq "DUMMY-ION-B" -and (Test-Kept)) "E carries no Tokens folder, so the cabinet keeps the tokens it had; Saved untouched"
  Check ((Get-ArcadeSha256 (Join-Path $Inst "Tokens\stats_key")) -eq $installKeyHash -and (Get-ArcadeSha256 (Join-Path $cfgDir "stats_key")) -eq $cfgHash) "the stats key is still there after the next update too"

  Section "command line: -Once, -Status, -Rollback (release G)"
  $cli = @("-NoProfile", "-ExecutionPolicy", "Bypass", "-File", ('"' + $UpdaterScript + '"'))
  $env:ARCADE_UPDATER_FAKE_NOW_UTC = "2026-01-10T18:00:00Z"
  $r = Run-Child ($cli + @("-Once", "-InstallRoot", ('"' + $Inst + '"'), "-Feed", ('"' + $Feeds.G + '"')))
  Check ($r.Code -eq 0 -and $r.Out -match "Outside the update window" -and (Get-InstalledVersion $Inst).tag -eq $Tags.E) "-Once at 13:00 Eastern does nothing"
  $env:ARCADE_UPDATER_FAKE_NOW_UTC = "2026-01-10T04:30:00Z"
  $r = Run-Child ($cli + @("-Once", "-InstallRoot", ('"' + $Inst + '"'), "-Feed", ('"' + $Feeds.G + '"')))
  Check ($r.Code -eq 0 -and (Get-InstalledVersion $Inst).tag -eq $Tags.G -and (Read-Token) -eq "DUMMY-ION-G") ("-Once at 23:30 Eastern, game not running: updated to G (same day, number 2 beats number 1)")
  $env:ARCADE_UPDATER_FAKE_NOW_UTC = $null
  $r = Run-Child ($cli + @("-Status", "-InstallRoot", ('"' + $Inst + '"')))
  Check ($r.Code -eq 0 -and $r.Out -match [regex]::Escape($Tags.G)) "-Status prints the installed version"
  $r = Run-Child ($cli + @("-Rollback", "-InstallRoot", ('"' + $Inst + '"')))
  Check ($r.Code -eq 0 -and (Get-InstalledVersion $Inst).tag -eq $Tags.E -and (Read-Token) -eq "DUMMY-ION-B" -and (Test-Kept) -and @((Get-ArcadeUpdateState $Inst).blocked) -contains $Tags.G) "-Rollback puts E back and blocks G"

  Section "the game accepts the request and is then gone without a last status file (release H)"
  $u = New-TestUpdater $Feeds.H $IN
  [void](Play $u @("-GTArcadeStatus -FakeScenario=attract -FakeIdle=700 -FakeSilentExit", "-GTArcadeStatus -FakeScenario=wall -FakeLife=6"))
  $log = [IO.File]::ReadAllText((Join-Path $Inst "Updates\updater.log"))
  Check ($script:Launches -eq 2 -and $u.QuitRequests -eq 1 -and $log -match "without a last status") "the launcher does not stop at the clean exit: the game is started again"
  Check ((Get-InstalledVersion $Inst).tag -eq $Tags.H -and (Read-ArcadeStatus $Inst).fake_build -eq "H" -and $log -match "update confirmed: $([regex]::Escape($Tags.H))" -and (Test-Kept)) "and the update went in: H runs and passed its health check"

  Section "the game leaves on request and the swap then fails (release I)"
  $before = Get-TreeHash $Inst
  $u = New-TestUpdater $Feeds.I $IN 8 $true   # as in the launcher: a staged update may also go in at a start
  $env:ARCADE_UPDATER_TEST_FAIL_AFTER_MOVES = "6"
  [void](Play $u @("-GTArcadeStatus -FakeScenario=attract -FakeIdle=700", "-GTArcadeStatus -FakeScenario=wall -FakeIdle=700 -FakeLife=6"))
  $env:ARCADE_UPDATER_TEST_FAIL_AFTER_MOVES = $null
  $log = [IO.File]::ReadAllText((Join-Path $Inst "Updates\updater.log"))
  Check ($script:Launches -eq 2 -and (Get-InstalledVersion $Inst).tag -eq $Tags.H -and (Get-TreeHash $Inst) -eq $before -and $log -match "failed and was undone" -and $log -match "before launch: swap undone") "undone, tried once more at the restart, undone again: the game is started again as it was, byte for byte"
  Check ($u.QuitRequests -eq 1 -and $u.Seen.ContainsKey("backoff") -and (Get-ArcadeUpdateState $Inst).phase -eq "staged" -and (Test-Path (Join-Path $Inst ("Updates\" + $Tags.I + "\staged.ok")))) "idle again for 700 s, it is not asked to leave a second time that night; release I stays staged"

  Section "the game's Settings screen: check now, install now, and the state file"
  $reqFile = Join-Path $Inst "GroundTruth\Saved\arcade_update_request.json"; $stateFile = Join-Path $Inst "GroundTruth\Saved\arcade_update_state.json"
  $realNow = { [long][Math]::Floor(([DateTime]::UtcNow - (New-Object DateTime 1970, 1, 1, 0, 0, 0, ([DateTimeKind]::Utc))).TotalSeconds) }
  [void][IO.Directory]::CreateDirectory((Split-Path -Parent $reqFile))
  $u = New-TestUpdater $Feeds.I $OUT 8 $true
  $n1 = & $realNow
  [IO.File]::WriteAllText($reqFile, ('{"action":"check","utc_unix":' + $n1 + '}'))
  [void](Invoke-ArcadeUpdateTick $u)
  $stt = Read-ArcadeJson $stateFile
  Check ((-not (Test-Path $reqFile)) -and $stt -and $stt.currentTag -eq $Tags.H -and $stt.latestTag -eq $Tags.I -and $stt.updateAvailable -eq $true -and [long]$stt.handledRequestUtc -eq $n1 -and $stt.phase -eq "idle" -and -not $stt.error -and $stt.lastCheckedUtc -and $stt.lastUpdatedUtc) "13:00 Eastern: a check request is answered at once (request gone; current H, latest I, update available, last updated and last checked set)"
  Check ($stt -and $stt.notesPath -and (Test-Path -LiteralPath $stt.notesPath) -and ([IO.File]::ReadAllText($stt.notesPath) -match "Terrain Run ARCADE")) "and the newest release's notes are saved and named in the state file"
  [IO.File]::WriteAllText($reqFile, ('{"action":"format","utc_unix":' + ($n1 + 1) + '}'))
  [void](Invoke-ArcadeUpdateTick $u)
  $stt = Read-ArcadeJson $stateFile
  Check ((-not (Test-Path $reqFile)) -and [long]$stt.handledRequestUtc -eq $n1 -and (Get-InstalledVersion $Inst).tag -eq $Tags.H) "a request with another action (or one older than 15 minutes) is dropped and answered with nothing"
  [IO.File]::WriteAllText($reqFile, ('{"action":"install","utc_unix":' + ($n1 + 2) + '}'))
  [void](Invoke-ArcadeUpdateTick $u)
  $stt = Read-ArcadeJson $stateFile
  Check ([long]$stt.handledRequestUtc -eq ($n1 + 2) -and (Get-ArcadeUpdateState $Inst).install_now_unix -gt 0 -and $stt.phase -eq "downloading") "an install request, outside the night window, arms update-now (state: downloading)"
  $r = Invoke-ArcadeUpdateBeforeLaunch $u
  Check ($r.Applied -and (Get-InstalledVersion $Inst).tag -eq $Tags.I -and -not (Get-ArcadeUpdateState $Inst).install_now_unix) "with nobody there, the staged release goes in at the next start although it is 13:00 Eastern, and the flag is spent"
  Check ((Test-Path (Join-Path $Inst "release_notes.md")) -and ([IO.File]::ReadAllText((Join-Path $Inst "release_notes.md")) -match $Tags.I) -and (Get-ArcadeUpdateState $Inst).last_updated_unix -gt 0) "the notes of the installed version sit beside it (release_notes.md) and the update time is kept"
  [void](Invoke-ArcadeUpdateTick $u)
  $stt = Read-ArcadeJson $stateFile
  Check ($stt.currentTag -eq $Tags.I -and $stt.updateAvailable -eq $false -and $stt.lastUpdatedUtc) "and the state file then says current I, nothing newer"

  Section "a reader never keeps the game from replacing its status file"
  $sf = Join-Path $WorkDir "share.json"; [IO.File]::WriteAllText($sf, '{"utc_unix":1}')
  $hold = New-Object IO.FileStream($sf, [IO.FileMode]::Open, [IO.FileAccess]::Read, ([IO.FileShare]"ReadWrite, Delete"))   # the way Read-ArcadeText opens it
  $replaced = $true; try { [IO.File]::WriteAllText("$sf.tmp", '{"utc_unix":2}'); [IO.File]::Delete($sf); [IO.File]::Move("$sf.tmp", $sf) } catch { $replaced = $false }
  $hold.Dispose()
  Check ($replaced -and (Read-ArcadeJson $sf).utc_unix -eq 2) "delete-and-rename (what the game does) goes through while the updater has the file open"
}
finally {
  foreach ($p in (Get-ArcadeGameProcesses $WorkDir)) { try { Stop-Process -Id $p.Id -Force } catch { } }
  $env:ARCADE_UPDATER_TEST_FAIL_AFTER_MOVES = $null; $env:ARCADE_UPDATER_FAKE_NOW_UTC = $null
}
Write-Host ""
Write-Host ("{0} of {1} checks passed{2}" -f ($script:Checks - $script:Fails), $script:Checks, $(if ($script:Fails) { "  ($script:Fails FAILED)" } else { "" }))
if (-not $Keep -and $script:Fails -eq 0) { Start-Sleep -Milliseconds 300; Remove-Item -LiteralPath $WorkDir -Recurse -Force -ErrorAction SilentlyContinue } else { Write-Host ("work folder kept: " + $WorkDir) }
if ($script:Fails) { exit 1 }
exit 0
