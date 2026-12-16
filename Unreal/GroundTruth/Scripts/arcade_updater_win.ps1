<#
  TERRAIN RUN ARCADE: the cabinet's self-updater (Windows PowerShell 5.1). Contract and layout: Docs/GroundTruth/ARCADE_RELEASE.md.

  Dot-source it to get the functions (nothing runs):      . .\arcade_updater_win.ps1
  One blocking pass (check, download, verify, apply if the game is not running):
      powershell -NoProfile -ExecutionPolicy Bypass -File arcade_updater_win.ps1 -Once -InstallRoot C:\TerrainRunARCADE [-Feed <folder>] [-IgnoreWindow]
  Other switches: -Status (print what is installed), -Rollback (put the previous version back; the game must not be running).

  The rules it keeps:
    - it acts only between 22:00 and 06:00 US Eastern (Test-UpdateWindow), except to undo a half-done swap or a broken update;
    - it never stops a game somebody could be playing: it asks through Saved\arcade_quit.flag and the GAME decides (Arcade/GTArcadeStatus.h);
    - an update is a set of renames on one volume, journaled, so it is either all there or all undone; the previous version stays in Previous\;
    - the cabinet's own data is never moved: GroundTruth\Saved (scores, logs), any cesium-request-cache.sqlite*, Updates\ and Previous\;
    - the Tokens folder is moved as a folder and never opened here, except by Import-ArcadeTokens, which hands the values to the game and prints nothing.

  There is deliberately no param() block: dot-sourcing must not write variables into the launcher's scope. The switches are read from $args at the end.
#>

$script:ArcadeRepo = "Jastman/TerrainRun"
$script:ArcadeUserAgent = "release-updater/1"
$script:ArcadeTagPattern = '^arcade-(\d{4})\.(\d{2})\.(\d{2})-(\d+)$'
$script:ArcadeFakeBase = $null
$script:ArcadeFakeReal = $null
$script:ArcadeEpoch = New-Object DateTime 1970, 1, 1, 0, 0, 0, ([DateTimeKind]::Utc)

# ---------------------------------------------------------------- small helpers

function Get-ArcadeUtcNow {
  # The clock for the update window and the check interval. ARCADE_UPDATER_FAKE_NOW_UTC (tests only) starts it at a chosen instant.
  $fake = $env:ARCADE_UPDATER_FAKE_NOW_UTC
  if ($fake) {
    if ($null -eq $script:ArcadeFakeBase) {
      $script:ArcadeFakeBase = [DateTime]::Parse($fake, [Globalization.CultureInfo]::InvariantCulture, [Globalization.DateTimeStyles]"AssumeUniversal, AdjustToUniversal")
      $script:ArcadeFakeReal = [DateTime]::UtcNow
    }
    return $script:ArcadeFakeBase + ([DateTime]::UtcNow - $script:ArcadeFakeReal)
  }
  return [DateTime]::UtcNow
}

function ConvertTo-ArcadeUtc { param([DateTime]$Time) if ($Time.Kind -eq [DateTimeKind]::Local) { return $Time.ToUniversalTime() }; return [DateTime]::SpecifyKind($Time, [DateTimeKind]::Utc) }   # a time with no kind is taken as UTC
function ConvertTo-ArcadeUnix { param([DateTime]$Time) return [long][Math]::Floor(((ConvertTo-ArcadeUtc $Time) - $script:ArcadeEpoch).TotalSeconds) }
function Get-ArcadeRealUnix { return (ConvertTo-ArcadeUnix ([DateTime]::UtcNow)) }

function ConvertTo-ArcadeHashtable {
  param($InputObject)
  if ($null -eq $InputObject) { return $null }
  if ($InputObject -is [string] -or $InputObject -is [ValueType]) { return $InputObject }
  if ($InputObject -is [Collections.IDictionary]) { $h = @{}; foreach ($k in @($InputObject.Keys)) { $h[[string]$k] = ConvertTo-ArcadeHashtable $InputObject[$k] }; return $h }
  if ($InputObject -is [Collections.IEnumerable]) { $a = @(); foreach ($i in $InputObject) { $a += , (ConvertTo-ArcadeHashtable $i) }; return , $a }
  $h = @{}; foreach ($p in $InputObject.PSObject.Properties) { $h[$p.Name] = ConvertTo-ArcadeHashtable $p.Value }; return $h
}

function Read-ArcadeText {
  # Reads a file another process may be replacing right now (the game's status file) and gives every sharing right while it does. A reader that holds
  # the file the ordinary way makes the game's replace FAIL for as long as it is open (measured 2026-12-07), and the status would go stale. $null: no file.
  param([string]$Path)
  if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { return $null }
  try {
    $fs = New-Object IO.FileStream($Path, [IO.FileMode]::Open, [IO.FileAccess]::Read, ([IO.FileShare]"ReadWrite, Delete"))
    try { return (New-Object IO.StreamReader($fs, [Text.Encoding]::UTF8)).ReadToEnd() } finally { $fs.Dispose() }
  } catch { return $null }
}

function Read-ArcadeJson {
  param([string]$Path)
  $text = Read-ArcadeText $Path
  if (-not $text) { return $null }
  try { return (ConvertTo-ArcadeHashtable ($text | ConvertFrom-Json)) } catch { return $null }
}

function Write-ArcadeText {
  param([string]$Path, [string]$Text)
  # Whole-file replace through a temp file, UTF-8 without a BOM.
  $tmp = "$Path.tmp"
  [IO.File]::WriteAllText($tmp, $Text, (New-Object Text.UTF8Encoding($false)))
  if (Test-Path -LiteralPath $Path) { [IO.File]::Delete($Path) }
  [IO.File]::Move($tmp, $Path)
}

function ConvertTo-ArcadeJsonText {
  <# A small JSON writer for hashtables, arrays, strings, numbers and booleans. ConvertTo-Json of Windows PowerShell 5.1 is not used: it writes an array
     that came out of a function as {"value":[...],"Count":n}, and files written that way would not read back. ASCII only; -Pretty puts every top-level key
     and every element of a top-level array on its own line. #>
  param($Value, [switch]$Pretty)
  if ($null -eq $Value) { return "null" }
  if ($Value -is [bool]) { if ($Value) { return "true" } else { return "false" } }
  if ($Value -is [string] -or $Value -is [char]) {
    $sb = New-Object Text.StringBuilder
    [void]$sb.Append('"')
    foreach ($c in ([string]$Value).ToCharArray()) {
      $n = [int]$c
      if ($n -eq 34) { [void]$sb.Append('\"') } elseif ($n -eq 92) { [void]$sb.Append('\\') }
      elseif ($n -eq 10) { [void]$sb.Append('\n') } elseif ($n -eq 13) { [void]$sb.Append('\r') } elseif ($n -eq 9) { [void]$sb.Append('\t') }
      elseif ($n -lt 32 -or $n -gt 126) { [void]$sb.Append(('\u{0:x4}' -f $n)) } else { [void]$sb.Append($c) }
    }
    [void]$sb.Append('"')
    return $sb.ToString()
  }
  if ($Value -is [double] -or $Value -is [single]) { return ([double]$Value).ToString("R", [Globalization.CultureInfo]::InvariantCulture) }
  if ($Value -is [ValueType]) { return ([IConvertible]$Value).ToString([Globalization.CultureInfo]::InvariantCulture) }
  if ($Value -is [Collections.IDictionary]) {
    $keys = @($Value.Keys)
    if ($Value -isnot [Collections.Specialized.OrderedDictionary]) { $keys = @($keys | Sort-Object) }
    $items = @()
    foreach ($k in $keys) {
      $v = $Value[$k]
      if ($Pretty -and $null -ne $v -and $v -isnot [string] -and $v -isnot [Collections.IDictionary] -and $v -is [Collections.IEnumerable]) {
        $rows = @(); foreach ($e in $v) { $rows += ("    " + (ConvertTo-ArcadeJsonText $e)) }
        if ($rows.Count -eq 0) { $text = "[]" } else { $text = "[`n" + ($rows -join ",`n") + "`n  ]" }
      } else { $text = ConvertTo-ArcadeJsonText $v }
      $items += ((ConvertTo-ArcadeJsonText ([string]$k)) + ": " + $text)
    }
    if ($Pretty) { return "{`n  " + ($items -join ",`n  ") + "`n}`n" }
    return "{" + ($items -join ", ") + "}"
  }
  if ($Value -is [Collections.IEnumerable]) { $items = @(); foreach ($e in $Value) { $items += (ConvertTo-ArcadeJsonText $e) }; return "[" + ($items -join ", ") + "]" }
  $h = [ordered]@{}; foreach ($p in $Value.PSObject.Properties) { $h[$p.Name] = $p.Value }
  return (ConvertTo-ArcadeJsonText $h -Pretty:$Pretty)
}
function Write-ArcadeJson { param([string]$Path, $Value) Write-ArcadeText $Path (ConvertTo-ArcadeJsonText $Value -Pretty) }

function Write-ArcadeUpdateLog {
  param([string]$InstallRoot, [string]$Message)
  try {
    $dir = Join-Path $InstallRoot "Updates"
    if (-not (Test-Path -LiteralPath $dir)) { [void][IO.Directory]::CreateDirectory($dir) }
    $log = Join-Path $dir "updater.log"
    if ((Test-Path -LiteralPath $log) -and (Get-Item -LiteralPath $log).Length -gt 1MB) { Move-Item -LiteralPath $log -Destination "$log.1" -Force }
    [IO.File]::AppendAllText($log, ("{0} {1}`r`n" -f [DateTime]::UtcNow.ToString("yyyy-MM-ddTHH:mm:ssZ"), $Message))
  } catch { }
  if ($env:ARCADE_UPDATER_ECHO) { Write-Host ("[updater] " + $Message) }
}

function Get-ArcadeUpdateState {
  param([string]$InstallRoot)
  $st = Read-ArcadeJson (Join-Path $InstallRoot "Updates\state.json")
  if ($null -eq $st) { $st = @{} }
  if (-not $st.ContainsKey("phase")) { $st.phase = "idle" }
  if (-not $st.ContainsKey("blocked") -or $null -eq $st.blocked) { $st.blocked = @() }
  return $st
}
function Set-ArcadeUpdateState {
  param([string]$InstallRoot, $State)
  $dir = Join-Path $InstallRoot "Updates"
  if (-not (Test-Path -LiteralPath $dir)) { [void][IO.Directory]::CreateDirectory($dir) }
  $State.blocked = @($State.blocked | Where-Object { $_ })
  Write-ArcadeJson (Join-Path $dir "state.json") $State
}

function Compare-ArcadeTag {
  # -1, 0, 1 for arcade-YYYY.MM.DD-N tags; a tag that does not fit the pattern is older than one that does.
  param([string]$A, [string]$B)
  $ma = [regex]::Match([string]$A, $script:ArcadeTagPattern); $mb = [regex]::Match([string]$B, $script:ArcadeTagPattern)
  if (-not $ma.Success -and -not $mb.Success) { return [Math]::Sign([string]::CompareOrdinal([string]$A, [string]$B)) }
  if (-not $ma.Success) { return -1 }
  if (-not $mb.Success) { return 1 }
  for ($i = 1; $i -le 4; $i++) { $d = [long]$ma.Groups[$i].Value - [long]$mb.Groups[$i].Value; if ($d -ne 0) { return [Math]::Sign($d) } }
  return 0
}

function Get-ArcadeSha256 { param([string]$Path) return (Get-FileHash -LiteralPath $Path -Algorithm SHA256 -ErrorAction Stop).Hash.ToLowerInvariant() }

function Get-ArcadeLongPath {
  # The full path with every 8.3 short name (JAKE~1.STE) written out: a process reports its exe that way, and the two must compare equal.
  param([string]$Path)
  $full = [IO.Path]::GetFullPath($Path)
  if ($full.IndexOf("~") -lt 0) { return $full }
  $root = [IO.Path]::GetPathRoot($full); $out = $root
  foreach ($seg in @($full.Substring($root.Length).Split("\") | Where-Object { $_ })) {
    $hit = $null
    try { $hit = @([IO.Directory]::GetFileSystemEntries($out, $seg))[0] } catch { }
    if ($hit) { $out = $hit } else { $out = Join-Path $out $seg }
  }
  return $out
}

function Get-ArcadeGameProcesses {
  # Every process whose exe lives in this install (the game, its bootstrap exe, a crash reporter).
  param([string]$InstallRoot)
  $prefix = (Get-ArcadeLongPath $InstallRoot).TrimEnd("\") + "\"
  $found = @()
  foreach ($p in @(Get-Process -ErrorAction SilentlyContinue)) {
    $path = $null
    try { $path = $p.Path; if ($path -and $path.IndexOf("~") -ge 0) { $path = Get-ArcadeLongPath $path } } catch { }
    if ($path -and $path.StartsWith($prefix, [StringComparison]::OrdinalIgnoreCase)) { $found += $p }
  }
  return , $found
}

function Read-ArcadeStatus {
  # The game's status beacon (GroundTruth\Saved\arcade_status.json), with its age against the real clock. $null when there is none.
  param([string]$InstallRoot)
  $path = Join-Path $InstallRoot "GroundTruth\Saved\arcade_status.json"
  $s = Read-ArcadeJson $path
  if ($null -eq $s) { Start-Sleep -Milliseconds 120; $s = Read-ArcadeJson $path }   # the game replaces the file: it can be missing for an instant
  if ($null -eq $s -or -not $s.ContainsKey("utc_unix")) { return $null }
  $s.age_seconds = (Get-ArcadeRealUnix) - [long]$s.utc_unix
  $alive = $false
  if ($s.pid) { $alive = $null -ne (Get-Process -Id ([int]$s.pid) -ErrorAction SilentlyContinue) }
  $s.pid_alive = $alive
  return $s
}

function Get-ArcadeQuitFlagPath { param([string]$InstallRoot) return (Join-Path $InstallRoot "GroundTruth\Saved\arcade_quit.flag") }
function Remove-ArcadeQuitFlag { param([string]$InstallRoot) $f = Get-ArcadeQuitFlagPath $InstallRoot; if (Test-Path -LiteralPath $f) { try { [IO.File]::Delete($f) } catch { } } }

function Import-ArcadeTokens {
  <# Gives the game its Cesium ion tokens: sets CESIUM_ION_TOKEN and GT_SPLAT_ION_TOKEN in THIS process (the game it starts inherits them) when they are
     not set already. Looks in <install>\Tokens (the two token files, then KEY=VALUE lines of any .env there), then in the user's .config\groundtruth.
     Returns the NAMES it set. It never prints, logs or returns a value. #>
  param([string]$InstallRoot = "", [string]$ProfileDir = (Join-Path $env:USERPROFILE ".config\groundtruth"))
  $files = [ordered]@{ "CESIUM_ION_TOKEN" = "cesium_ion_token"; "GT_SPLAT_ION_TOKEN" = "cesium_ion_splat_token" }
  $set = @()
  $dirs = @()
  if ($InstallRoot) { $dirs += (Join-Path $InstallRoot "Tokens") }
  if ($ProfileDir) { $dirs += $ProfileDir }
  foreach ($dir in $dirs) {
    if (-not (Test-Path -LiteralPath $dir -PathType Container)) { continue }
    foreach ($name in $files.Keys) {
      if ([Environment]::GetEnvironmentVariable($name, "Process")) { continue }
      $f = Join-Path $dir $files[$name]
      if (Test-Path -LiteralPath $f -PathType Leaf) {
        $v = ([IO.File]::ReadAllText($f)) -replace '\s', ''
        if ($v) { [Environment]::SetEnvironmentVariable($name, $v, "Process"); $set += $name }
        $v = $null
      }
    }
    foreach ($envFile in @(Get-ChildItem -LiteralPath $dir -Force -File -ErrorAction SilentlyContinue | Where-Object { $_.Name -like "*.env" -or $_.Name -like ".env*" } | Sort-Object Name)) {
      foreach ($line in [IO.File]::ReadAllLines($envFile.FullName)) {
        $m = [regex]::Match($line, '^\s*(?:export\s+)?([A-Za-z_][A-Za-z0-9_]*)\s*=\s*(.*?)\s*$')
        if (-not $m.Success) { continue }
        $name = $m.Groups[1].Value
        if (-not $files.Contains($name) -or [Environment]::GetEnvironmentVariable($name, "Process")) { continue }
        $v = $m.Groups[2].Value
        if ($v.Length -ge 2 -and (($v[0] -eq '"' -and $v[$v.Length - 1] -eq '"') -or ($v[0] -eq "'" -and $v[$v.Length - 1] -eq "'"))) { $v = $v.Substring(1, $v.Length - 2) }
        if ($v) { [Environment]::SetEnvironmentVariable($name, $v, "Process"); $set += $name }
        $v = $null
      }
    }
  }
  return , $set
}

function Sync-ArcadeGameToken {
  <# The game itself reads the Cesium ion token from <install>\GroundTruth\Config\Private\cesium_ion_token.txt when CESIUM_ION_TOKEN is not set, so an exe started without the
     launcher (Start-Arcade.cmd, a double click, an old shortcut) still streams. This puts it there from <install>\Tokens\cesium_ion_token, else (only when the game has none yet)
     from the user's .config\groundtruth. The value is only ever moved: written whitespace-free, never printed, logged or returned. A swap replaces GroundTruth\Config, so this runs
     after every swap and at every launcher start. Returns a NON-SECRET state: "bundled" (copied or already current from Tokens), "profile", "kept" (an existing file, no source) or "none". #>
  param([Parameter(Mandatory = $true)][string]$InstallRoot, [string]$ProfileDir = (Join-Path $env:USERPROFILE ".config\groundtruth"))
  $cfg = Join-Path $InstallRoot "GroundTruth\Config"
  if (-not (Test-Path -LiteralPath (Join-Path $InstallRoot "GroundTruth") -PathType Container)) { return "none" }
  $dst = Join-Path $cfg "Private\cesium_ion_token.txt"
  $have = (Test-Path -LiteralPath $dst -PathType Leaf) -and ((Get-Item -LiteralPath $dst -Force).Length -gt 0)
  $state = "none"; $value = $null
  try {
    $b = Join-Path $InstallRoot "Tokens\cesium_ion_token"
    if (Test-Path -LiteralPath $b -PathType Leaf) { $value = ([IO.File]::ReadAllText($b)) -replace '[\s﻿]', ''; if ($value) { $state = "bundled" } }
    if (-not $value -and -not $have -and $ProfileDir) {
      $f = Join-Path $ProfileDir "cesium_ion_token"
      if (Test-Path -LiteralPath $f -PathType Leaf) { $value = ([IO.File]::ReadAllText($f)) -replace '[\s﻿]', ''; if ($value) { $state = "profile" } }
    }
    if ($value) {
      $cur = $null
      if ($have) { $cur = ([IO.File]::ReadAllText($dst)) -replace '[\s﻿]', '' }
      if ($cur -cne $value) {
        [void][IO.Directory]::CreateDirectory((Split-Path -Parent $dst))
        [IO.File]::WriteAllText($dst, $value + "`n", (New-Object Text.UTF8Encoding($false)))
      }
    } elseif ($have) { $state = "kept" }
  } catch { Write-ArcadeUpdateLog $InstallRoot "could not place the Cesium ion token for the game itself ($($_.Exception.GetType().Name))"; $state = "failed" }
  $value = $null; $cur = $null
  return $state
}

# ---------------------------------------------------------------- the window

function Test-UpdateWindow {
  <# True between 22:00 and 06:00 US Eastern ("Eastern Standard Time" is the Windows zone id; it follows daylight saving). -NowUtc injects the clock.
     -MinutesLeft asks for at least that much of the window to remain. #>
  param([DateTime]$NowUtc = (Get-ArcadeUtcNow), [int]$StartHour = 22, [int]$EndHour = 6, [string]$TimeZoneId = "Eastern Standard Time", [int]$MinutesLeft = 0)
  $zone = [TimeZoneInfo]::FindSystemTimeZoneById($TimeZoneId)
  $local = [TimeZoneInfo]::ConvertTimeFromUtc((ConvertTo-ArcadeUtc $NowUtc), $zone)
  $h = $local.TimeOfDay.TotalHours
  if ($StartHour -gt $EndHour) { $in = ($h -ge $StartHour) -or ($h -lt $EndHour) } else { $in = ($h -ge $StartHour) -and ($h -lt $EndHour) }
  if (-not $in) { return $false }
  if ($MinutesLeft -le 0) { return $true }
  $left = $EndHour - $h
  if ($left -le 0) { $left += 24 }
  return (($left * 60.0) -ge $MinutesLeft)
}

# ---------------------------------------------------------------- what is installed, what is published

function Get-InstalledVersion {
  # The parsed version.json of an install (keys: tag, built_utc, commit, parts, roots, files ...), or $null.
  param([Parameter(Mandatory = $true)][string]$InstallRoot)
  $v = Read-ArcadeJson (Join-Path $InstallRoot "version.json")
  if ($null -eq $v -or -not $v.tag) { return $null }
  return $v
}

function New-ArcadeHttpRequest {
  param([string]$Url, [string]$Accept, [int]$TimeoutMs)
  [Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12
  $req = [Net.HttpWebRequest]::Create($Url)
  $req.UserAgent = $script:ArcadeUserAgent; $req.Accept = $Accept; $req.Timeout = $TimeoutMs; $req.ReadWriteTimeout = $TimeoutMs; $req.AllowAutoRedirect = $true
  try { if ($req.Proxy) { $req.Proxy.Credentials = [Net.CredentialCache]::DefaultCredentials } } catch { }   # an office proxy that wants the signed-in user
  return $req
}

function Invoke-ArcadeHttpJson {
  # GET a JSON document. Returns @{ Status; Json; ETag }; Status 304 when the ETag still matches. Throws on any other failure.
  param([string]$Url, [string]$ETag = "")
  $req = New-ArcadeHttpRequest $Url "application/vnd.github+json" 15000
  if ($ETag) { $req.Headers["If-None-Match"] = $ETag }
  $resp = $null
  try {
    try { $resp = $req.GetResponse() }
    catch {
      $ex = $_.Exception
      while ($ex -and $ex -isnot [Net.WebException]) { $ex = $ex.InnerException }
      if (-not $ex) { throw }
      $r = $ex.Response
      if ($r -and [int]$r.StatusCode -eq 304) { $r.Close(); return @{ Status = 304; Json = $null; ETag = $ETag } }
      $code = 0; if ($r) { $code = [int]$r.StatusCode; $r.Close() }
      throw ("HTTP {0} from {1}: {2}" -f $code, $Url, $ex.Message)
    }
    $reader = New-Object IO.StreamReader($resp.GetResponseStream(), [Text.Encoding]::UTF8)
    $text = $reader.ReadToEnd(); $reader.Dispose()
    return @{ Status = [int]$resp.StatusCode; Json = (ConvertFrom-Json $text); ETag = [string]$resp.Headers["ETag"] }
  } finally { if ($resp) { $resp.Close() } }
}

function Get-LatestRelease {
  <# The newest published arcade release: @{ Tag; Published; Assets = @(@{ Name; Size; Url }); Source; FromCache }, or $null when none is known.
     From the public GitHub API (no sign-in; drafts and pre-releases are skipped), or from a LOCAL FEED: a folder with latest.json (one GitHub-shaped
     release object, or an array of them) whose browser_download_url values are file names in that folder. With -InstallRoot it asks at most every
     -MinMinutes (the answer is kept in Updates\state.json, with the ETag, so an unchanged list costs no API quota) and it survives being offline:
     a failed check returns the last known answer. -Tag picks one release instead of the newest. #>
  param([string]$InstallRoot = "", [string]$Feed = "", [string]$Repo = $script:ArcadeRepo, [string]$ApiBase = "https://api.github.com",
        [DateTime]$NowUtc = (Get-ArcadeUtcNow), [int]$MinMinutes = 30, [string]$Tag = "", [switch]$Force)
  $st = $null
  if ($InstallRoot) { $st = Get-ArcadeUpdateState $InstallRoot }
  $sourceId = $(if ($Feed) { "feed:" + $Feed } else { "github:" + $ApiBase + "/" + $Repo }) + "|" + $Tag
  $now = ConvertTo-ArcadeUnix $NowUtc
  $cached = $null
  if ($st -and $st.latest -and $st.latest_source -eq $sourceId) { $cached = $st.latest; $cached.FromCache = $true }
  if ($st -and -not $Force -and $st.latest_source -eq $sourceId -and $st.last_check_unix -and $now -ge [long]$st.last_check_unix -and ($now - [long]$st.last_check_unix) -lt ($MinMinutes * 60)) { return $cached }

  $list = $null; $etag = ""; $failed = ""
  try {
    if ($Feed) {
      $path = Join-Path $Feed "latest.json"
      if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { throw "no latest.json in the feed folder $Feed" }
      $list = @((ConvertFrom-Json ([IO.File]::ReadAllText($path))) | ForEach-Object { $_ })   # 5.1 hands a top-level array over as one object: unroll it
    } else {
      $old = ""; if ($st -and -not $Force -and $st.latest_source -eq $sourceId -and $st.etag) { $old = [string]$st.etag }
      $url = "{0}/repos/{1}/releases?per_page=30" -f $ApiBase.TrimEnd("/"), $Repo
      $r = Invoke-ArcadeHttpJson $url $old
      if ($r.Status -eq 304 -and ($null -eq $cached -or @($cached.Assets).Count -eq 0)) {
        # "unchanged" is useless without an answer to be unchanged from (the ETag outlived its release): ask again without it.
        Write-ArcadeUpdateLog $InstallRoot "release list unchanged (304) but no cached release: refetching without the ETag"
        $r = Invoke-ArcadeHttpJson $url ""
      }
      $etag = $r.ETag
      if ($r.Status -ne 304) { $list = @($r.Json | ForEach-Object { $_ }) }
    }
  } catch { $failed = $_.Exception.Message }

  $best = $null
  if ($null -ne $list) {
    foreach ($rel in $list) {
      if ($null -eq $rel -or $rel.draft -or $rel.prerelease -or [string]$rel.tag_name -notmatch $script:ArcadeTagPattern) { continue }
      if ($Tag) { if ([string]$rel.tag_name -ne $Tag) { continue } }
      elseif ($best -and (Compare-ArcadeTag ([string]$rel.tag_name) $best.Tag) -le 0) { continue }
      $assets = @()
      foreach ($a in @($rel.assets)) {
        $url = [string]$a.browser_download_url
        if ($Feed -and $url -notmatch '^[A-Za-z][A-Za-z0-9+.-]*://' -and -not [IO.Path]::IsPathRooted($url)) { $url = Join-Path $Feed $url }
        $assets += , @{ Name = [string]$a.name; Size = [long]$a.size; Url = $url }
      }
      $best = @{ Tag = [string]$rel.tag_name; Published = [string]$rel.published_at; Assets = $assets; Source = $(if ($Feed) { "feed" } else { "github" }); FromCache = $false }
    }
  }
  if ($st) {
    $st.last_check_unix = $now
    $st.last_check_error = $failed   # "" after a good check; the Settings screen shows a problem from it
    if ($failed) { Write-ArcadeUpdateLog $InstallRoot ("release check failed (will ask again in $MinMinutes min): " + $failed) }
    elseif ($null -ne $list) { $st.latest = $best; $st.latest_source = $sourceId; $st.etag = $(if ($best) { $etag } else { "" }) }   # an ETag only goes with an answer
    Set-ArcadeUpdateState $InstallRoot $st
  }
  if ($failed -or $null -eq $list) { return $cached }
  return $best
}

# ---------------------------------------------------------------- download

function Copy-ArcadeSource {
  <# One file from a URL or a local path to $Destination, through "$Destination.partial", continuing a partial file (HTTP Range, or a seek), and
     accepted only when its size and SHA-256 are right. Returns "done", or "partial" when -StopAtUtc passed first. Throws on a wrong hash (the bad
     file is removed, so the next call starts it again). #>
  param([string]$Source, [string]$Destination, [long]$ExpectedSize = -1, [string]$ExpectedSha256 = "", [DateTime]$StopAtUtc = [DateTime]::MaxValue, [int]$BufferBytes = 1048576)
  if (Test-Path -LiteralPath $Destination -PathType Leaf) {
    if ($ExpectedSize -lt 0 -or (Get-Item -LiteralPath $Destination).Length -eq $ExpectedSize) { return "done" }
    [IO.File]::Delete($Destination)
  }
  $partial = "$Destination.partial"
  $have = 0L
  if (Test-Path -LiteralPath $partial -PathType Leaf) {
    $have = (Get-Item -LiteralPath $partial).Length
    if ($ExpectedSize -lt 0 -or $have -gt $ExpectedSize) { [IO.File]::Delete($partial); $have = 0L }
  }
  if ($ExpectedSize -lt 0 -or $have -lt $ExpectedSize) {
    $in = $null; $out = $null; $resp = $null
    try {
      if ($Source -match '^https?://') {
        $req = New-ArcadeHttpRequest $Source "application/octet-stream" 30000
        if ($have -gt 0) { $req.AddRange([long]$have) }
        $resp = $req.GetResponse()
        if ($have -gt 0 -and [int]$resp.StatusCode -ne 206) { $have = 0L }   # the server sent the whole file again
        $in = $resp.GetResponseStream()
      } else {
        $in = New-Object IO.FileStream($Source, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite)
        if ($have -gt 0) { [void]$in.Seek($have, [IO.SeekOrigin]::Begin) }
      }
      $mode = [IO.FileMode]::Create; if ($have -gt 0) { $mode = [IO.FileMode]::Append }
      $out = New-Object IO.FileStream($partial, $mode, [IO.FileAccess]::Write, [IO.FileShare]::None)
      $buf = New-Object byte[] $BufferBytes
      while ($true) {
        $n = $in.Read($buf, 0, $buf.Length)
        if ($n -le 0) { break }
        $out.Write($buf, 0, $n); $have += $n
        if ([DateTime]::UtcNow -ge $StopAtUtc -and ($ExpectedSize -lt 0 -or $have -lt $ExpectedSize)) { return "partial" }
      }
    } finally {
      if ($out) { $out.Dispose() }
      if ($in) { $in.Dispose() }
      if ($resp) { $resp.Close() }
    }
  }
  if ($ExpectedSize -ge 0 -and (Get-Item -LiteralPath $partial).Length -ne $ExpectedSize) {
    $got = (Get-Item -LiteralPath $partial).Length
    if ($got -gt $ExpectedSize) { [IO.File]::Delete($partial) }
    throw ("{0}: {1} bytes arrived, {2} expected" -f (Split-Path -Leaf $Destination), $got, $ExpectedSize)
  }
  if ($ExpectedSha256 -and (Get-ArcadeSha256 $partial) -ne $ExpectedSha256.ToLowerInvariant()) {
    [IO.File]::Delete($partial)
    throw ("{0}: the SHA-256 is wrong; the file was removed and will be fetched again" -f (Split-Path -Leaf $Destination))
  }
  [IO.File]::Move($partial, $Destination)
  return "done"
}

function Get-ArcadeWantedParts {
  # The parts of a version.json this install takes: every required part, every optional part marked default, and the optional ones asked for by name.
  param($Version, [string[]]$Optional = @())
  $want = @()
  foreach ($p in @($Version.parts)) { if (-not $p.optional -or $p.default -or ($Optional -contains [string]$p.name)) { $want += , $p } }
  return , $want
}

function Get-ArcadeSkippedPartMessage {
  # A default optional part with no asset: for "tokens" that is a deliberate hold-back, so only a cabinet with no Cesium token installed gets a warning.
  param([string]$InstallRoot, [string]$PartName, [string]$Where)
  if ($PartName -eq "tokens" -and ((Test-Path -LiteralPath (Join-Path $InstallRoot "Tokens\cesium_ion_token") -PathType Leaf) -or (Test-Path -LiteralPath (Join-Path $InstallRoot "GroundTruth\Config\Private\cesium_ion_token.txt") -PathType Leaf))) {
    return ("{0}: no tokens zip in this release; the Cesium token already installed stays (info)" -f $Where)
  }
  return ("WARNING {0}: the default part '{1}' is not in the release and nothing was skipped in its place{2}" -f $Where, $PartName, $(if ($PartName -eq "tokens") { ": this cabinet has NO Cesium ion token, terrain will not stream" } else { "" }))
}

function Download-ReleaseParts {
  <# Fetches a release into <install>\Updates\<tag>\ (version.json, then the parts in dl\). Resumes what is half there, checks every file's size and
     SHA-256 against version.json, and returns @{ Complete; Tag; Dir; Version; BytesTotal; BytesDone }. With -SliceSeconds it stops after about that
     long and returns Complete = $false; call it again to go on. An optional part the release does not carry (tokens held back) is skipped. #>
  param([Parameter(Mandatory = $true)]$Release, [Parameter(Mandatory = $true)][string]$InstallRoot, [string[]]$Optional = @(), [double]$SliceSeconds = 0, [int]$BufferBytes = 1048576)
  $dir = Join-Path $InstallRoot ("Updates\" + $Release.Tag)
  $dl = Join-Path $dir "dl"
  [void][IO.Directory]::CreateDirectory($dl)
  $stopAt = [DateTime]::MaxValue
  if ($SliceSeconds -gt 0) { $stopAt = [DateTime]::UtcNow.AddSeconds($SliceSeconds) }
  $assets = @{}
  foreach ($a in @($Release.Assets)) { $assets[[string]$a.Name] = $a }
  Save-ArcadeReleaseNotes -InstallRoot $InstallRoot -Release $Release   # a few KB; never fails the download

  $vpath = Join-Path $dir "version.json"
  if (-not (Test-Path -LiteralPath $vpath -PathType Leaf)) {
    if (-not $assets.ContainsKey("version.json")) { throw "release $($Release.Tag) has no version.json asset" }
    [void](Copy-ArcadeSource -Source $assets["version.json"].Url -Destination $vpath)
  }
  $ver = Read-ArcadeJson $vpath
  if ($null -eq $ver -or [string]$ver.tag -ne [string]$Release.Tag -or [int]$ver.schema -ne 1) { [IO.File]::Delete($vpath); throw "release $($Release.Tag): version.json is unreadable or names another release" }

  $todo = @(); $total = 0L; $done = 0L
  foreach ($p in (Get-ArcadeWantedParts $ver $Optional)) {
    $files = @($p.chunks)
    if ($files.Count -eq 0 -or $null -eq $files[0]) { $files = @(@{ file = $p.file; size = $p.size; sha256 = $p.sha256 }) }
    $whole = Join-Path $dl ([string]$p.file)
    $joined = (Test-Path -LiteralPath $whole -PathType Leaf) -and ((Get-Item -LiteralPath $whole).Length -eq [long]$p.size)
    $missing = @($files | Where-Object { -not $assets.ContainsKey([string]$_.file) })
    if ($missing.Count -gt 0 -and -not $joined) {
      if ($p.optional) { if ($p.default) { Write-ArcadeUpdateLog $InstallRoot (Get-ArcadeSkippedPartMessage -InstallRoot $InstallRoot -PartName ([string]$p.name) -Where ("release " + $Release.Tag)) }; continue }
      throw "release $($Release.Tag): the asset $($missing[0].file) of the required part '$($p.name)' is not in the release"
    }
    foreach ($f in $files) {
      $total += [long]$f.size
      $dest = Join-Path $dl ([string]$f.file)
      if ($joined -or ((Test-Path -LiteralPath $dest -PathType Leaf) -and (Get-Item -LiteralPath $dest).Length -eq [long]$f.size)) { $done += [long]$f.size; continue }
      $todo += , @{ Url = $assets[[string]$f.file].Url; Dest = $dest; Size = [long]$f.size; Sha = [string]$f.sha256 }
    }
  }
  if ($todo.Count -gt 0) {
    $drive = New-Object IO.DriveInfo ([IO.Path]::GetPathRoot([IO.Path]::GetFullPath($InstallRoot)))
    $need = ($total - $done) + [long]$ver.payload_bytes + 1GB
    if ($drive.AvailableFreeSpace -lt $need) { throw ("not enough free space on {0} for {1}: {2:N0} MB free, {3:N0} MB needed" -f $drive.Name, $Release.Tag, ($drive.AvailableFreeSpace / 1MB), ($need / 1MB)) }
  }
  $complete = $true; $first = $true
  foreach ($t in $todo) {
    if (-not $first -and [DateTime]::UtcNow -ge $stopAt) { $complete = $false; break }   # every call moves at least one file forward
    $first = $false
    $r = Copy-ArcadeSource -Source $t.Url -Destination $t.Dest -ExpectedSize $t.Size -ExpectedSha256 $t.Sha -StopAtUtc $stopAt -BufferBytes $BufferBytes
    if ($r -ne "done") { $complete = $false; break }
    $done += $t.Size
  }
  return @{ Complete = $complete; Tag = [string]$Release.Tag; Dir = $dir; Version = $ver; BytesTotal = $total; BytesDone = $done }
}

# ---------------------------------------------------------------- stage and verify

function Get-ArcadeRoots {
  # The entries one swap renames: every top-level entry of a payload folder, and for GroundTruth its children (GroundTruth itself stays: Saved lives in it).
  param([string]$Dir)
  $out = @()
  if (Test-Path -LiteralPath $Dir -PathType Container) {
    foreach ($e in @(Get-ChildItem -LiteralPath $Dir -Force)) {
      if ($e.PSIsContainer -and $e.Name -ieq "GroundTruth") { foreach ($c in @(Get-ChildItem -LiteralPath $e.FullName -Force)) { $out += ("GroundTruth/" + $c.Name) } }
      else { $out += $e.Name }
    }
  }
  return , $out
}

function Test-ArcadeRootAllowed {
  # A swap never touches the cabinet's own data, whatever a bundle says.
  param([string]$Root)
  if ($Root -notmatch '^(GroundTruth/)?[^/\\:*?"<>|]+$') { return $false }
  if ($Root -match '^(?i)(Updates|Previous|GroundTruth|GroundTruth/Saved)$') { return $false }
  if ($Root -match '(?i)cesium-request-cache\.sqlite') { return $false }
  return $true
}

function Expand-ArcadeStage {
  <# Unpacks the downloaded parts of <tag> into Updates\<tag>\s and checks every file against version.json (size and SHA-256; nothing extra allowed).
     Returns $true when the stage is ready and verified. With -OneStep it does one part (or the final check) per call and returns $false until then.
     A release without a Tokens folder gets a copy of the installed one, so the tokens carry over. #>
  param([Parameter(Mandatory = $true)][string]$InstallRoot, [Parameter(Mandatory = $true)][string]$Tag, [string[]]$Optional = @(), [switch]$OneStep)
  $dir = Join-Path $InstallRoot ("Updates\" + $Tag)
  $dl = Join-Path $dir "dl"; $stage = Join-Path $dir "s"
  if (Test-Path -LiteralPath (Join-Path $dir "staged.ok")) { return $true }
  $ver = Read-ArcadeJson (Join-Path $dir "version.json")
  if ($null -eq $ver) { throw "stage ${Tag}: version.json is missing" }
  [void][IO.Directory]::CreateDirectory($stage)
  $parts = @()
  foreach ($p in (Get-ArcadeWantedParts $ver $Optional)) {
    $whole = Join-Path $dl ([string]$p.file)
    $chunks = @($p.chunks | Where-Object { $null -ne $_ })
    $have = (Test-Path -LiteralPath $whole -PathType Leaf) -or ($chunks.Count -gt 0 -and (Test-Path -LiteralPath (Join-Path $dl ([string]$chunks[0].file)) -PathType Leaf))
    if (-not $have) { if ($p.optional) { if ($p.default) { Write-ArcadeUpdateLog $InstallRoot (Get-ArcadeSkippedPartMessage -InstallRoot $InstallRoot -PartName ([string]$p.name) -Where ("stage " + $Tag)) }; continue }; throw "stage ${Tag}: the part '$($p.name)' was not downloaded" }
    $parts += , $p
    $mark = Join-Path $dir ("x." + $p.name)
    if (Test-Path -LiteralPath $mark) { continue }
    if (-not (Test-Path -LiteralPath $whole -PathType Leaf)) {
      # A part over GitHub's asset limit travels as .001, .002 ...: put it back together and check the whole.
      $tmp = "$whole.join"
      $out = New-Object IO.FileStream($tmp, [IO.FileMode]::Create, [IO.FileAccess]::Write, [IO.FileShare]::None)
      try { foreach ($c in $chunks) { $in = [IO.File]::OpenRead((Join-Path $dl ([string]$c.file))); try { $in.CopyTo($out, 1048576) } finally { $in.Dispose() } } } finally { $out.Dispose() }
      if ((Get-ArcadeSha256 $tmp) -ne ([string]$p.sha256).ToLowerInvariant()) { [IO.File]::Delete($tmp); foreach ($c in $chunks) { [IO.File]::Delete((Join-Path $dl ([string]$c.file))) }; throw "stage ${Tag}: the joined part '$($p.name)' has the wrong SHA-256; its pieces were removed" }
      [IO.File]::Move($tmp, $whole)
      foreach ($c in $chunks) { [IO.File]::Delete((Join-Path $dl ([string]$c.file))) }
    }
    $tar = Join-Path $env:SystemRoot "System32\tar.exe"
    if (Test-Path -LiteralPath $tar) {
      $psi = New-Object Diagnostics.ProcessStartInfo($tar, ('-xf "{0}" -C "{1}"' -f $whole, $stage))
      $psi.UseShellExecute = $false; $psi.CreateNoWindow = $true
      $tp = [Diagnostics.Process]::Start($psi); $tp.WaitForExit()
      if ($tp.ExitCode -ne 0) { throw "stage ${Tag}: tar could not unpack the part '$($p.name)' (exit $($tp.ExitCode))" }
    } else {
      Add-Type -AssemblyName System.IO.Compression.FileSystem
      [IO.Compression.ZipFile]::ExtractToDirectory($whole, $stage)
    }
    [IO.File]::WriteAllText($mark, "")
    if ($OneStep) { return $false }
  }
  # The last step: tokens carry-over, version.json, then the check of everything against the manifest.
  $stageTokens = Join-Path $stage "Tokens"; $liveTokens = Join-Path $InstallRoot "Tokens"
  if (-not (Test-Path -LiteralPath $stageTokens) -and (Test-Path -LiteralPath $liveTokens -PathType Container)) { Copy-Item -LiteralPath $liveTokens -Destination $stageTokens -Recurse -Force -ErrorAction Stop }
  Copy-Item -LiteralPath (Join-Path $dir "version.json") -Destination (Join-Path $stage "version.json") -Force -ErrorAction Stop
  $names = @{}; foreach ($p in $parts) { $names[[string]$p.name] = $true }
  $expected = @{}
  foreach ($f in @($ver.files)) {
    if (-not $names.ContainsKey([string]$f.part)) { continue }
    $rel = ([string]$f.path).Replace("/", "\")
    $expected[$rel.ToLowerInvariant()] = $true
    $full = Join-Path $stage $rel
    if (-not (Test-Path -LiteralPath $full -PathType Leaf)) { throw "stage ${Tag}: $($f.path) is missing after unpacking" }
    if ((Get-Item -LiteralPath $full).Length -ne [long]$f.size -or (Get-ArcadeSha256 $full) -ne ([string]$f.sha256).ToLowerInvariant()) { throw "stage ${Tag}: $($f.path) does not match version.json" }
  }
  $prefix = $stage.TrimEnd("\") + "\"
  foreach ($file in @(Get-ChildItem -LiteralPath $stage -Recurse -Force -File)) {
    $rel = $file.FullName.Substring($prefix.Length)
    if ($rel -ieq "version.json" -or $rel -like "Tokens\*") { continue }
    if (-not $expected.ContainsKey($rel.ToLowerInvariant())) { throw "stage ${Tag}: an unpacked file is not in version.json ($rel)" }
  }
  foreach ($r in (Get-ArcadeRoots $stage)) { if (-not (Test-ArcadeRootAllowed $r)) { throw "stage ${Tag}: the bundle carries '$r', which belongs to the cabinet" } }
  # The launcher scripts of a release are used from the launcher's NEXT start on. One that does not even parse would leave the cabinet dark then: refuse it now.
  foreach ($ps in @(Get-ChildItem -LiteralPath (Join-Path $stage "Launcher") -Filter *.ps1 -File -ErrorAction SilentlyContinue)) {
    $parseErrors = $null
    [void][Management.Automation.Language.Parser]::ParseFile($ps.FullName, [ref]$null, [ref]$parseErrors)
    if ($parseErrors -and $parseErrors.Count -gt 0) { throw "stage ${Tag}: Launcher\$($ps.Name) is not a valid script ($($parseErrors[0].Message))" }
  }
  [IO.File]::WriteAllText((Join-Path $dir "staged.ok"), "")
  return $true
}

# ---------------------------------------------------------------- the swap

function Move-ArcadeEntry {
  param([string]$From, [string]$To)
  $parent = Split-Path -Parent $To
  if (-not (Test-Path -LiteralPath $parent)) { [void][IO.Directory]::CreateDirectory($parent) }
  for ($try = 1; ; $try++) {
    try { [IO.Directory]::Move($From, $To); return }   # a rename: files and folders alike, and never across volumes
    catch { if ($try -ge 8) { throw }; Start-Sleep -Milliseconds 750 }   # a scanner can hold a file for a moment just after the game closed
  }
}

function Undo-ArcadeSwap {
  # Puts back every rename of an unfinished swap, newest first. Safe to run twice. Returns the journal it undid, or $null when there was none.
  param([Parameter(Mandatory = $true)][string]$InstallRoot)
  $jpath = Join-Path $InstallRoot "Updates\swap.journal.json"
  $j = Read-ArcadeJson $jpath
  if ($null -eq $j) { if (Test-Path -LiteralPath $jpath) { [IO.File]::Delete($jpath) }; return $null }
  $moves = @($j.moves)
  for ($i = $moves.Count - 1; $i -ge 0; $i--) {
    $m = $moves[$i]
    if ((Test-Path -LiteralPath $m.to) -and -not (Test-Path -LiteralPath $m.from)) { Move-ArcadeEntry $m.to $m.from }
  }
  [IO.File]::Delete($jpath)
  return $j
}

function Invoke-ArcadeSwap {
  <# The atomic part. Renames the installed payload entries into $BackupDir and the entries of $SourceDir into the install, all on one volume, with the
     plan written to Updates\swap.journal.json first. Any failure undoes every rename made so far; a crash is undone by Undo-ArcadeSwap at the next start. #>
  param([string]$InstallRoot, [string]$SourceDir, [string]$BackupDir, [string[]]$OldRoots = @(), [string]$Kind = "update", [string]$Tag = "")
  $new = Get-ArcadeRoots $SourceDir
  if ($new.Count -eq 0) { throw "swap: nothing to install in $SourceDir" }
  $all = @(@($OldRoots) + @($new) | Where-Object { $_ } | Sort-Object -Unique)
  foreach ($r in $all) { if (-not (Test-ArcadeRootAllowed $r)) { throw "swap: refusing to move '$r'" } }
  $moves = @()
  foreach ($r in $all) { $live = Join-Path $InstallRoot $r.Replace("/", "\"); if (Test-Path -LiteralPath $live) { $moves += , @{ from = $live; to = (Join-Path $BackupDir $r.Replace("/", "\")) } } }
  foreach ($r in $new) { $moves += , @{ from = (Join-Path $SourceDir $r.Replace("/", "\")); to = (Join-Path $InstallRoot $r.Replace("/", "\")) } }
  [Environment]::CurrentDirectory = [IO.Path]::GetPathRoot([IO.Path]::GetFullPath($InstallRoot))   # this process must not sit inside a folder it is about to rename
  Write-ArcadeJson (Join-Path $InstallRoot "Updates\swap.journal.json") @{ kind = $Kind; tag = $Tag; started_unix = (Get-ArcadeRealUnix); moves = $moves }
  try {
    $n = 0
    foreach ($m in $moves) {
      if ($env:ARCADE_UPDATER_TEST_FAIL_AFTER_MOVES -and $n -ge [int]$env:ARCADE_UPDATER_TEST_FAIL_AFTER_MOVES) {
        if ($env:ARCADE_UPDATER_TEST_FAIL_HARD) { [Environment]::Exit(97) }   # tests: die like a power cut, journal left behind
        throw "test: failure injected after $n renames"
      }
      Move-ArcadeEntry $m.from $m.to
      $n++
    }
  } catch {
    $why = $_.Exception.Message
    [void](Undo-ArcadeSwap $InstallRoot)
    throw "swap undone, the install is as it was: $why"
  }
  [IO.File]::Delete((Join-Path $InstallRoot "Updates\swap.journal.json"))
}

function Keep-ArcadeStatsKey {
  <# The cabinet's usage-stats key (Tokens\stats_key, entered at install) is in no release. A swap that brings a Tokens folder of its own, or a rollback, must not lose it: copy
     the live file as opaque bytes into <TreeDir>\Tokens unless that tree carries one itself. Never reads, prints or logs the content; returns $true when it copied. The key in the
     user's .config\groundtruth is outside the install and is never touched by the updater at all. #>
  param([Parameter(Mandatory = $true)][string]$InstallRoot, [Parameter(Mandatory = $true)][string]$TreeDir)
  $src = Join-Path $InstallRoot "Tokens\stats_key"
  if (-not (Test-Path -LiteralPath $src -PathType Leaf) -or -not (Test-Path -LiteralPath $TreeDir -PathType Container)) { return $false }
  $dstDir = Join-Path $TreeDir "Tokens"; $dst = Join-Path $dstDir "stats_key"
  if (Test-Path -LiteralPath $dst -PathType Leaf) { return $false }
  [void][IO.Directory]::CreateDirectory($dstDir)
  Copy-Item -LiteralPath $src -Destination $dst -Force -ErrorAction Stop
  return $true
}

function Apply-Update {
  <# Swaps the staged, verified release <tag> in. Only for a caller that KNOWS nobody is playing: it insists on -GameIsIdle and still refuses while any
     process from this install runs. The old version goes to Previous\ (one step back is kept); GroundTruth\Saved, the tile cache, Updates\ stay put;
     the release's Tokens folder replaces the old one. Afterwards the state is "applied": Test-Rollback watches the first start. #>
  param([Parameter(Mandatory = $true)][string]$InstallRoot, [Parameter(Mandatory = $true)][string]$Tag, [switch]$GameIsIdle, [int]$HealthSeconds = 300)
  if (-not $GameIsIdle) { throw "Apply-Update: the caller must state that the game is idle (-GameIsIdle)" }
  $running = Get-ArcadeGameProcesses $InstallRoot
  if ($running.Count -gt 0) { throw "Apply-Update: a process from this install is running (pid $($running[0].Id)); nothing was changed" }
  $dir = Join-Path $InstallRoot ("Updates\" + $Tag)
  if (-not (Test-Path -LiteralPath (Join-Path $dir "staged.ok"))) { throw "Apply-Update: $Tag is not staged and verified" }
  $old = Get-InstalledVersion $InstallRoot
  $oldRoots = @(); $oldTag = ""
  if ($old) { $oldRoots = @($old.roots | Where-Object { $_ -and (Test-ArcadeRootAllowed ([string]$_)) }); $oldTag = [string]$old.tag }
  $previous = Join-Path $InstallRoot "Previous"
  if (Test-Path -LiteralPath $previous) { Remove-Item -LiteralPath $previous -Recurse -Force -ErrorAction Stop }
  [void](Keep-ArcadeStatsKey -InstallRoot $InstallRoot -TreeDir (Join-Path $dir "s"))   # the cabinet's stats key survives a release that brings its own Tokens folder
  Invoke-ArcadeSwap -InstallRoot $InstallRoot -SourceDir (Join-Path $dir "s") -BackupDir $previous -OldRoots $oldRoots -Kind "update" -Tag $Tag
  $st = Get-ArcadeUpdateState $InstallRoot
  $now = Get-ArcadeRealUnix
  $st.last_updated_unix = $now; $st.last_updated_tag = $Tag   # the Settings screen's LAST UPDATED
  if ($oldTag) { $st.phase = "applied"; $st.tag = $Tag; $st.previous_tag = $oldTag; $st.applied_unix = $now; $st.health_deadline_unix = $now + $HealthSeconds; $st.launch_failures = 0; $st.healthy_first_unix = 0 }
  else { $st.phase = "idle"; $st.tag = "" }
  Set-ArcadeUpdateState $InstallRoot $st
  try { $notesFile = Join-Path $InstallRoot ("Updates\notes\" + $Tag + ".md"); if (Test-Path -LiteralPath $notesFile) { Copy-Item -LiteralPath $notesFile -Destination (Join-Path $InstallRoot "release_notes.md") -Force } } catch { }   # the notes of the installed version, beside it
  $tokState = Sync-ArcadeGameToken -InstallRoot $InstallRoot   # the swap replaced GroundTruth\Config: put the game's own copy of the ion token back
  Write-ArcadeUpdateLog $InstallRoot ("Cesium ion token for the game: {0}" -f $tokState)
  if ($oldTag) { Write-ArcadeUpdateLog $InstallRoot ("applied {0} (was {1}); the previous version is kept in Previous" -f $Tag, $oldTag) } else { Write-ArcadeUpdateLog $InstallRoot ("installed {0}" -f $Tag) }
  if (-not $oldTag) { Remove-Item -LiteralPath $dir -Recurse -Force -ErrorAction SilentlyContinue }
  return $true
}

function Invoke-ArcadeRollback {
  # Puts Previous\ back (the same journaled swap, the other way) and never offers the failed tag again. Returns $true when the old version is back.
  param([Parameter(Mandatory = $true)][string]$InstallRoot, [string]$Reason = "asked for")
  $previous = Join-Path $InstallRoot "Previous"
  $st = Get-ArcadeUpdateState $InstallRoot
  if ((Get-ArcadeRoots $previous).Count -eq 0) { Write-ArcadeUpdateLog $InstallRoot "rollback wanted ($Reason) but there is no previous version to go back to"; $st.phase = "idle"; Set-ArcadeUpdateState $InstallRoot $st; return $false }
  foreach ($p in (Get-ArcadeGameProcesses $InstallRoot)) { try { Stop-Process -Id $p.Id -Force -ErrorAction Stop; [void]$p.WaitForExit(15000) } catch { } }
  $bad = Get-InstalledVersion $InstallRoot
  $badTag = ""; $badRoots = @()
  if ($bad) { $badTag = [string]$bad.tag; $badRoots = @($bad.roots | Where-Object { $_ -and (Test-ArcadeRootAllowed ([string]$_)) }) }
  $reject = Join-Path $InstallRoot "Updates\rejected"
  if (Test-Path -LiteralPath $reject) { Remove-Item -LiteralPath $reject -Recurse -Force -ErrorAction Stop }
  [void](Keep-ArcadeStatsKey -InstallRoot $InstallRoot -TreeDir $previous)
  Invoke-ArcadeSwap -InstallRoot $InstallRoot -SourceDir $previous -BackupDir $reject -OldRoots $badRoots -Kind "rollback" -Tag $badTag
  Remove-Item -LiteralPath $previous -Recurse -Force -ErrorAction SilentlyContinue
  Remove-Item -LiteralPath $reject -Recurse -Force -ErrorAction SilentlyContinue
  if ($badTag) { Remove-Item -LiteralPath (Join-Path $InstallRoot ("Updates\" + $badTag)) -Recurse -Force -ErrorAction SilentlyContinue }
  $st = Get-ArcadeUpdateState $InstallRoot
  if ($badTag -and @($st.blocked) -notcontains $badTag) { $st.blocked = @($st.blocked) + $badTag }
  $st.phase = "idle"; $st.tag = ""; $st.relaunch_owed = 1
  Set-ArcadeUpdateState $InstallRoot $st
  $back = Get-InstalledVersion $InstallRoot
  Write-ArcadeUpdateLog $InstallRoot ("ROLLED BACK {0} ({1}); running {2} again; {0} will not be tried again" -f $badTag, $Reason, $(if ($back) { $back.tag } else { "?" }))
  return $true
}

function Test-Rollback {
  <# After an update: has the new exe reached a healthy state? Healthy = a status file newer than the swap, from a live process, in a real flow state
     (the Wall or beyond, not "Starting"), and still so -StableSeconds later. Returns "none" (no update is on watch), "pending", "healthy", or
     "rolled-back": when the new version exits before that -MaxLaunchFailures times (-GameExited reports one exit), or is still not healthy at the
     deadline, the game from this install is stopped and Previous\ is put back. That is the one case where the updater stops a game: a just-updated
     one that never came up. #>
  param([Parameter(Mandatory = $true)][string]$InstallRoot, [int]$StableSeconds = 20, [int]$MaxLaunchFailures = 2, [switch]$GameExited)
  $st = Get-ArcadeUpdateState $InstallRoot
  if ($st.phase -ne "applied") { return "none" }
  $now = Get-ArcadeRealUnix
  $s = Read-ArcadeStatus $InstallRoot
  # "In a flow state" is said the other way round (anything but the two names the beacon itself uses), so a later release that adds a screen is still healthy on it.
  $good = $s -and -not $GameExited -and ([long]$s.utc_unix -gt [long]$st.applied_unix) -and ($s.age_seconds -le 45) -and $s.pid_alive -and [string]$s.state -and (@("Starting", "Exiting") -notcontains [string]$s.state)
  if ($good) {
    if (-not $st.healthy_first_unix) { $st.healthy_first_unix = $now; Set-ArcadeUpdateState $InstallRoot $st; return "pending" }
    if (($now - [long]$st.healthy_first_unix) -lt $StableSeconds) { return "pending" }
    $tag = [string]$st.tag
    $st.phase = "idle"; $st.tag = ""; Set-ArcadeUpdateState $InstallRoot $st
    Remove-Item -LiteralPath (Join-Path $InstallRoot ("Updates\" + $tag)) -Recurse -Force -ErrorAction SilentlyContinue
    Write-ArcadeUpdateLog $InstallRoot ("update confirmed: {0} is running and healthy (state {1})" -f $tag, $s.state)
    return "healthy"
  }
  if ($st.healthy_first_unix) { $st.healthy_first_unix = 0; Set-ArcadeUpdateState $InstallRoot $st }
  if ($GameExited) {
    $st.launch_failures = [int]$st.launch_failures + 1; Set-ArcadeUpdateState $InstallRoot $st
    if ([int]$st.launch_failures -lt $MaxLaunchFailures) { Write-ArcadeUpdateLog $InstallRoot ("{0} exited before it was healthy (time {1} of {2})" -f $st.tag, $st.launch_failures, $MaxLaunchFailures); return "pending" }
    if (Invoke-ArcadeRollback $InstallRoot ("it exited {0} times before reaching the Wall" -f $st.launch_failures)) { return "rolled-back" }
    return "none"
  }
  if ($now -ge [long]$st.health_deadline_unix) {
    if (Invoke-ArcadeRollback $InstallRoot "it did not reach a healthy state in time") { return "rolled-back" }
    return "none"
  }
  return "pending"
}

# ---------------------------------------------------------------- the launcher's side of "never mid-play"

function New-ArcadeUpdater {
  <# The settings one launcher run uses. Tests may override through the environment (each override is written to the log):
     ARCADE_UPDATER_FEED (a local feed folder), ARCADE_UPDATER_FAKE_NOW_UTC, ARCADE_UPDATER_MIN_IDLE (seconds), ARCADE_UPDATER_CHECK_MINUTES. #>
  param([Parameter(Mandatory = $true)][string]$InstallRoot, [string]$Feed = "", [string]$Repo = $script:ArcadeRepo, [string]$ApiBase = "https://api.github.com", [scriptblock]$NowUtc = $null,
        [int]$MinIdleSeconds = 600, [int]$CheckMinutes = 30, [double]$SliceSeconds = 12, [int]$HealthSeconds = 300, [int]$StableSeconds = 20,
        [int]$MarginMinutes = 20, [int]$DeclineBackoffMinutes = 10, [int]$UnansweredSeconds = 30, [int]$ArmedWaitSeconds = 960, [string[]]$Optional = @(), [int]$BufferBytes = 1048576)
  $u = @{ InstallRoot = (Get-ArcadeLongPath $InstallRoot); Feed = $Feed; Repo = $Repo; ApiBase = $ApiBase; NowUtc = $NowUtc; MinIdleSeconds = $MinIdleSeconds; CheckMinutes = $CheckMinutes
          SliceSeconds = $SliceSeconds; HealthSeconds = $HealthSeconds; StableSeconds = $StableSeconds; MarginMinutes = $MarginMinutes; DeclineBackoffMinutes = $DeclineBackoffMinutes
          UnansweredSeconds = $UnansweredSeconds; ArmedWaitSeconds = $ArmedWaitSeconds; Optional = $Optional; BufferBytes = $BufferBytes
          ApplyAtStart = $true; LastResult = ""; Seen = @{}; QuitRequests = 0; FlagGoneSeen = $false; BackoffUntilUnix = 0L
          HandledRequestUnix = 0L; LastStateKey = ""; LastStateUnix = 0L; LastError = ""; StickyError = "" }
  $over = @()
  if ($env:ARCADE_UPDATER_FEED) { $u.Feed = $env:ARCADE_UPDATER_FEED; $over += "feed=" + $u.Feed }
  if ($env:ARCADE_UPDATER_MIN_IDLE) { $u.MinIdleSeconds = [int]$env:ARCADE_UPDATER_MIN_IDLE; $over += "min idle=" + $u.MinIdleSeconds + " s" }
  if ($env:ARCADE_UPDATER_CHECK_MINUTES) { $u.CheckMinutes = [int]$env:ARCADE_UPDATER_CHECK_MINUTES; $over += "check every " + $u.CheckMinutes + " min" }
  if ($env:ARCADE_UPDATER_FAKE_NOW_UTC) { $over += "clock starts at " + $env:ARCADE_UPDATER_FAKE_NOW_UTC }
  if ($over.Count -gt 0) { Write-ArcadeUpdateLog $u.InstallRoot ("TEST OVERRIDES in force: " + ($over -join "; ")) }
  return $u
}

function Get-ArcadeUpdaterNow { param($Updater) if ($Updater.NowUtc) { return [DateTime](& $Updater.NowUtc) }; return (Get-ArcadeUtcNow) }

function Get-ArcadeWantedRelease {
  # The release this install should move to now: newer than what is installed and not blocked. $null when there is none.
  param($Updater, [switch]$Force)
  $root = $Updater.InstallRoot
  $rel = Get-LatestRelease -InstallRoot $root -Feed $Updater.Feed -Repo $Updater.Repo -ApiBase $Updater.ApiBase -NowUtc (Get-ArcadeUpdaterNow $Updater) -MinMinutes $Updater.CheckMinutes -Force:$Force
  if ($null -eq $rel) { return $null }
  $inst = Get-InstalledVersion $root
  if ($inst -and (Compare-ArcadeTag $rel.Tag ([string]$inst.tag)) -le 0) { return $null }
  if (@((Get-ArcadeUpdateState $root).blocked) -contains $rel.Tag) { return $null }
  return $rel
}

function Write-ArcadeQuitFlag {
  # "quit reason=update min_idle=<s> utc=<now>": the request the game reads once a second while nobody is playing. Written whole (temp file, rename).
  param([string]$InstallRoot, [int]$MinIdleSeconds)
  $flag = Get-ArcadeQuitFlagPath $InstallRoot
  $tmp = "$flag.tmp"
  [IO.File]::WriteAllText($tmp, ("quit reason=update min_idle={0} utc={1}`n" -f $MinIdleSeconds, (Get-ArcadeRealUnix)), (New-Object Text.ASCIIEncoding))
  if (Test-Path -LiteralPath $flag) { [IO.File]::Delete($flag) }
  [IO.File]::Move($tmp, $flag)
}

# ---------------------------------------------------------------- the Settings screen: check now, install now, the state file
# The game cannot run PowerShell, so its Settings screen talks to this file through two files in <install>\GroundTruth\Saved (Docs/GroundTruth/ARCADE_RELEASE.md, "Settings and update now"):
#   arcade_update_request.json  game -> here   {"action":"check"|"install","utc_unix":N}     read and deleted by the next tick (every UpdateTickSeconds, 2 s by default)
#   arcade_update_state.json    here -> game   {currentTag,lastUpdatedUtc,lastCheckedUtc,latestTag,updateAvailable,notesPath,error,phase,installReady,handledRequestUtc,utc_unix}
# "check" asks the release list now (any hour). "install" is the staff's explicit "update now": it ignores the night window and the idle time, but only works while the game is on a
# menu screen (the Settings screen cannot be opened anywhere else), downloads and verifies in the background, and when everything is staged the GAME leaves by itself and
# Invoke-ArcadeUpdateAfterExit swaps the files in and starts it again. Nothing here ever stops a game.

function Get-ArcadeSavedFile { param([string]$InstallRoot, [string]$Name) return (Join-Path $InstallRoot ("GroundTruth\Saved\" + $Name)) }
function ConvertTo-ArcadeIsoUtc { param([long]$Unix) if ($Unix -le 0) { return "" }; return $script:ArcadeEpoch.AddSeconds($Unix).ToString("yyyy-MM-ddTHH:mm:ssZ") }

function Save-ArcadeReleaseNotes {
  # The release's release_notes.md asset (a few KB) kept as Updates\notes\<tag>.md, so the Settings screen can show what is new before the update and Apply-Update can put it beside the install.
  param([string]$InstallRoot, $Release)
  try {
    $a = @($Release.Assets | Where-Object { $_.Name -eq "release_notes.md" }) | Select-Object -First 1
    if ($null -eq $a) { return }
    $dir = Join-Path $InstallRoot "Updates\notes"
    [void][IO.Directory]::CreateDirectory($dir)
    $size = -1L; if ([long]$a.Size -gt 0) { $size = [long]$a.Size }
    [void](Copy-ArcadeSource -Source $a.Url -Destination (Join-Path $dir ($Release.Tag + ".md")) -ExpectedSize $size)
  } catch { Write-ArcadeUpdateLog $InstallRoot ("release notes of {0} not saved: {1}" -f $Release.Tag, $_.Exception.Message) }
}

function Test-ArcadeInstallNow {
  # True while a staff "install" request is fresh (30 min): the night window, the idle time and the backoff do not apply to it.
  param($State)
  $u = 0L; try { $u = [long]$State.install_now_unix } catch { }
  $age = (Get-ArcadeRealUnix) - $u
  return ($u -gt 0 -and $age -ge 0 -and $age -lt 1800)
}
function Clear-ArcadeInstallNow { param([string]$InstallRoot) $s = Get-ArcadeUpdateState $InstallRoot; if ($s.install_now_unix) { $s.install_now_unix = 0; Set-ArcadeUpdateState $InstallRoot $s } }

function Read-ArcadeUpdateRequest {
  # @{ Action; Unix } for a fresh, well-formed request (the file is removed), $null otherwise. A file another process holds open is left for the next tick.
  param([string]$InstallRoot)
  $path = Get-ArcadeSavedFile $InstallRoot "arcade_update_request.json"
  $text = Read-ArcadeText $path
  if ($null -eq $text) { return $null }
  try { [IO.File]::Delete($path) } catch { }
  try {
    $req = ConvertTo-ArcadeHashtable ($text | ConvertFrom-Json)
    $action = [string]$req.action; $unix = [long]$req.utc_unix
    if (($action -ne "check" -and $action -ne "install") -or $unix -le 0) { return $null }
    if ([Math]::Abs((Get-ArcadeRealUnix) - $unix) -gt 900) { Write-ArcadeUpdateLog $InstallRoot "an update request older than 15 minutes was ignored"; return $null }
    return @{ Action = $action; Unix = $unix }
  } catch { return $null }
}

function Write-ArcadeUpdateStateFile {
  <# Writes Saved\arcade_update_state.json for the game's Settings screen. Whole-file replace; skipped when nothing but the clock changed (it is still refreshed every 30 s). Never throws.
     -Phase: idle, checking, downloading or ready (the update is staged and the game may leave). #>
  param($Updater, [string]$Phase = "idle", [string]$ErrorText = "", [switch]$InstallReady)
  try {
    $root = $Updater.InstallRoot
    $st = Get-ArcadeUpdateState $root
    $inst = Get-InstalledVersion $root
    $cur = ""; if ($inst) { $cur = [string]$inst.tag }
    $updated = ""
    if ($inst) {
      if ($st.last_updated_unix -and [string]$st.last_updated_tag -eq $cur) { $updated = ConvertTo-ArcadeIsoUtc ([long]$st.last_updated_unix) }
      if (-not $updated) { $vf = Join-Path $root "version.json"; if (Test-Path -LiteralPath $vf) { $updated = (Get-Item -LiteralPath $vf).LastWriteTimeUtc.ToString("yyyy-MM-ddTHH:mm:ssZ") } }
    }
    $checked = ""; if ($st.last_check_unix) { $checked = ConvertTo-ArcadeIsoUtc ([long]$st.last_check_unix) }
    $latest = ""; if ($st.latest -and $st.latest.Tag) { $latest = [string]$st.latest.Tag }
    $available = [bool]($latest -and (-not $cur -or (Compare-ArcadeTag $latest $cur) -gt 0) -and (@($st.blocked) -notcontains $latest))
    $notes = ""
    $newNotes = Join-Path $root ("Updates\notes\" + $latest + ".md")
    if ($available -and (Test-Path -LiteralPath $newNotes)) { $notes = $newNotes }
    elseif (Test-Path -LiteralPath (Join-Path $root "release_notes.md")) { $notes = Join-Path $root "release_notes.md" }
    if (-not $ErrorText -and $st.last_check_error) { $ErrorText = "COULD NOT REACH THE UPDATE SERVER" }
    $now = Get-ArcadeRealUnix
    $obj = [ordered]@{ schema = 1; currentTag = $cur; lastUpdatedUtc = $updated; lastCheckedUtc = $checked; latestTag = $latest; updateAvailable = $available; notesPath = $notes
                       error = $ErrorText; phase = $Phase; installReady = [bool]$InstallReady; handledRequestUtc = [long]$Updater.HandledRequestUnix }
    $key = ConvertTo-ArcadeJsonText $obj
    if ($key -eq $Updater.LastStateKey -and ($now - [long]$Updater.LastStateUnix) -lt 30) { return }
    $obj["utc_unix"] = $now
    $path = Get-ArcadeSavedFile $root "arcade_update_state.json"
    [void][IO.Directory]::CreateDirectory((Split-Path -Parent $path))
    Write-ArcadeJson $path $obj
    $Updater.LastStateKey = $key; $Updater.LastStateUnix = $now
  } catch { }
}

function Invoke-ArcadeSettingsRequest {
  # The game's request, if there is one: "check" runs the release check now; "install" arms the update-now flag (the next ticks download, verify and stage). Returns "check", "install" or "".
  param($Updater)
  $root = $Updater.InstallRoot
  $req = Read-ArcadeUpdateRequest $root
  if ($null -eq $req) { return "" }
  $err = ""
  if ($req.Action -eq "check") {
    Write-ArcadeUpdateStateFile $Updater "checking"
    try {
      $rel = Get-LatestRelease -InstallRoot $root -Feed $Updater.Feed -Repo $Updater.Repo -ApiBase $Updater.ApiBase -NowUtc (Get-ArcadeUpdaterNow $Updater) -MinMinutes $Updater.CheckMinutes -Force
      if ($rel) { $inst = Get-InstalledVersion $root; if (-not $inst -or (Compare-ArcadeTag $rel.Tag ([string]$inst.tag)) -gt 0) { Save-ArcadeReleaseNotes $root $rel } }
    } catch { $err = $_.Exception.Message }
    $known = (Get-ArcadeUpdateState $root).latest
    Write-ArcadeUpdateLog $root ("check now (asked from the game's Settings screen): latest known {0}{1}" -f $(if ($known) { $known.Tag } else { "none" }), $(if ($err) { ", failed: " + $err } else { "" }))
    $Updater.HandledRequestUnix = $req.Unix
    Write-ArcadeUpdateStateFile $Updater "idle" $err
    return "check"
  }
  # install now
  $Updater.HandledRequestUnix = $req.Unix
  $rel = Get-ArcadeWantedRelease $Updater -Force
  if ($null -eq $rel) { Write-ArcadeUpdateLog $root "update now asked for, but there is no newer release"; Write-ArcadeUpdateStateFile $Updater "idle" "NO NEWER VERSION IS KNOWN"; return "install" }
  $st = Get-ArcadeUpdateState $root
  $st.install_now_unix = Get-ArcadeRealUnix
  Set-ArcadeUpdateState $root $st
  $Updater.BackoffUntilUnix = 0L
  Save-ArcadeReleaseNotes $root $rel
  Write-ArcadeUpdateLog $root ("update now asked for from the game's Settings screen: {0}" -f $rel.Tag)
  Write-ArcadeUpdateStateFile $Updater "downloading"
  return "install"
}

function Invoke-ArcadeUpdateTickCore {
  param($Updater, $GameProcess)
  $root = $Updater.InstallRoot
  if (Test-Path -LiteralPath (Join-Path $root "Updates\disabled.txt")) { return "disabled" }
  $st = Get-ArcadeUpdateState $root
  $real = Get-ArcadeRealUnix
  $running = $GameProcess -and -not $GameProcess.HasExited
  $installNow = Test-ArcadeInstallNow $st   # the staff pressed INSTALL UPDATE in the game's Settings screen

  if ($st.phase -eq "applied") { return ("health-" + (Test-Rollback -InstallRoot $root -StableSeconds $Updater.StableSeconds)) }

  if ($st.phase -eq "quit-requested") {
    # A request is out. The game answers through its status file; this side only waits, and takes the flag back if nobody read it.
    $s = Read-ArcadeStatus $root
    $flag = Get-ArcadeQuitFlagPath $root
    $elapsed = $real - [long]$st.requested_unix
    if (-not $running) { return "quit-game-exited" }
    if (Test-Path -LiteralPath $flag) {
      if ($elapsed -lt $Updater.UnansweredSeconds) { return "quit-requested" }
      Remove-ArcadeQuitFlag $root
      $st.phase = "staged"; Set-ArcadeUpdateState $root $st; $Updater.BackoffUntilUnix = $real + 60 * $Updater.DeclineBackoffMinutes
      Write-ArcadeUpdateLog $root "the game did not read the quit request (somebody is playing, or it runs without -GTArcadeStatus): taken back"
      return "quit-unanswered"
    }
    if (-not $Updater.FlagGoneSeen) { $Updater.FlagGoneSeen = $true; return "quit-read" }   # the answer is judged one tick after the flag went, so the status is the new one
    if ($s -and $s.state -eq "Exiting") { return "quit-exiting" }
    if ($s -and $s.quit_armed -and $elapsed -lt $Updater.ArmedWaitSeconds) { return "quit-armed" }
    $st.phase = "staged"; Set-ArcadeUpdateState $root $st; $Updater.BackoffUntilUnix = $real + 60 * $Updater.DeclineBackoffMinutes
    Write-ArcadeUpdateLog $root ("the game declined the quit request ({0}): trying again in {1} min" -f $(if ($s) { $s.last_quit } else { "no status" }), $Updater.DeclineBackoffMinutes)
    return "quit-declined"
  }

  if (-not $installNow -and -not (Test-UpdateWindow -NowUtc (Get-ArcadeUpdaterNow $Updater))) { return "outside-window" }
  if (-not $installNow -and $real -lt $Updater.BackoffUntilUnix) { return "backoff" }
  $rel = Get-ArcadeWantedRelease $Updater
  if ($null -eq $rel) { if ($installNow) { Clear-ArcadeInstallNow $root }; return "up-to-date" }

  # Nothing below runs while a visitor is on the cabinet: no download beside their tiles, no unpacking beside their frame rate.
  $s = Read-ArcadeStatus $root
  $unattended = $s -and $s.age_seconds -le 45 -and $s.pid_alive -and -not $s.session -and ($s.on_wall -or $s.attract)
  $menu = $s -and $s.age_seconds -le 45 -and $s.pid_alive -and -not $s.loading -and (@("Wall", "Choose", "Brief", "Debrief", "Recap") -contains [string]$s.state)   # where the Settings screen can be open
  if ($running -and -not $unattended -and -not ($installNow -and $menu)) { return "in-play" }

  $d = Download-ReleaseParts -Release $rel -InstallRoot $root -Optional $Updater.Optional -SliceSeconds $Updater.SliceSeconds -BufferBytes $Updater.BufferBytes
  if (-not $d.Complete) { return "downloading" }
  $ready = $false
  try { $ready = Expand-ArcadeStage -InstallRoot $root -Tag $rel.Tag -Optional $Updater.Optional -OneStep }
  catch {
    # A release that cannot be unpacked or does not match its own version.json: fetch it afresh, and after three tries leave it alone for good.
    $why = $_.Exception.Message
    $st = Get-ArcadeUpdateState $root
    if ($st.stage_failed_tag -ne $rel.Tag) { $st.stage_failed_tag = $rel.Tag; $st.stage_failures = 0 }
    $st.stage_failures = [int]$st.stage_failures + 1
    Remove-Item -LiteralPath (Join-Path $root ("Updates\" + $rel.Tag)) -Recurse -Force -ErrorAction SilentlyContinue
    if ([int]$st.stage_failures -ge 3) { $st.blocked = @($st.blocked) + $rel.Tag; $st.stage_failures = 0; Write-ArcadeUpdateLog $root ("{0} failed its check three times and will not be tried again" -f $rel.Tag) }
    if ($st.phase -eq "staged") { $st.phase = "idle"; $st.tag = "" }
    Set-ArcadeUpdateState $root $st
    throw $why
  }
  if (-not $ready) { return "staging" }
  if ($st.phase -ne "staged" -or $st.tag -ne $rel.Tag) {
    $st = Get-ArcadeUpdateState $root; $st.phase = "staged"; $st.tag = $rel.Tag; Set-ArcadeUpdateState $root $st
    Write-ArcadeUpdateLog $root ("{0} is downloaded, unpacked and verified; waiting for the cabinet to be idle" -f $rel.Tag)
  }
  if (-not $running) { return "staged" }
  if ($installNow) { return "install-ready" }   # staged and verified: the game (its Settings screen is open) leaves by itself, Invoke-ArcadeUpdateAfterExit swaps and restarts
  if (-not (Test-UpdateWindow -NowUtc (Get-ArcadeUpdaterNow $Updater) -MinutesLeft $Updater.MarginMinutes)) { return "window-closing" }
  if ([double]$s.idle_seconds -lt $Updater.MinIdleSeconds) { return "waiting-idle" }
  Write-ArcadeQuitFlag $root $Updater.MinIdleSeconds
  $st.phase = "quit-requested"; $st.requested_unix = $real; Set-ArcadeUpdateState $root $st
  $Updater.FlagGoneSeen = $false; $Updater.QuitRequests++
  Write-ArcadeUpdateLog $root ("asked the game to leave for {0}: state {1}, attract {2}, untouched for {3:N0} s" -f $rel.Tag, $s.state, [bool]$s.attract, [double]$s.idle_seconds)
  return "quit-requested"
}

function Invoke-ArcadeUpdateTick {
  <# Call every few seconds while the game runs (-GameProcess: what the launcher started). Does one bounded piece of work and returns a short word for
     what happened. It never throws and never stops a running game except a just-updated one that fails its health check. #>
  param([Parameter(Mandatory = $true)]$Updater, $GameProcess = $null)
  $r = "error"
  $Updater.LastError = ""
  try { if ((Invoke-ArcadeSettingsRequest $Updater) -ne "") { $Updater.StickyError = "" }; $r = Invoke-ArcadeUpdateTickCore $Updater $GameProcess }
  catch {
    $Updater.LastError = $_.Exception.Message
    try { if (Test-ArcadeInstallNow (Get-ArcadeUpdateState $Updater.InstallRoot)) { $Updater.StickyError = "UPDATE FAILED: " + $_.Exception.Message; Clear-ArcadeInstallNow $Updater.InstallRoot } } catch { }
    $Updater.BackoffUntilUnix = (Get-ArcadeRealUnix) + 60 * $Updater.DeclineBackoffMinutes
    if ($Updater.LastResult -ne "error") { Write-ArcadeUpdateLog $Updater.InstallRoot ("update step failed, trying again in {0} min: {1}" -f $Updater.DeclineBackoffMinutes, $_.Exception.Message) }
  }
  try {
    $phase = "idle"; $ready = $false
    if (Test-ArcadeInstallNow (Get-ArcadeUpdateState $Updater.InstallRoot)) { if ($r -eq "install-ready") { $phase = "ready"; $ready = $true } else { $phase = "downloading" } }
    Write-ArcadeUpdateStateFile $Updater $phase $Updater.StickyError -InstallReady:$ready   # the Settings screen reads this about once a second
  } catch { }
  $Updater.Seen[$r] = 1 + [int]$Updater.Seen[$r]   # what happened how often, for whoever wants to look
  if ($r -ne $Updater.LastResult) {
    # Every CHANGE of the answer goes into the log (a few lines a night), so "why did it not update last night" can be read off the cabinet afterwards.
    if ($r -ne "error") { try { Write-ArcadeUpdateLog $Updater.InstallRoot ("now: " + $r) } catch { } }
    $Updater.LastResult = $r
  }
  return $r
}

function Invoke-ArcadeUpdateBeforeLaunch {
  <# Call before every start of the game. Undoes a swap a crash left half done, forgets a request nobody answered, and swaps a staged update in when
     that cannot be in anybody's way: inside the window, the game not running, and the cabinet quiet. Quiet = the game's last status says nobody was
     playing and nobody had touched it for the idle time, or that status is itself older than the idle time (or there is none). So a game that crashed
     under a player comes straight back as it was, and the update waits. Returns @{ Applied; Tag }. Never throws. #>
  param([Parameter(Mandatory = $true)]$Updater)
  $root = $Updater.InstallRoot
  $out = @{ Applied = $false; Tag = "" }
  try {
    $j = Undo-ArcadeSwap $root
    if ($j) { Write-ArcadeUpdateLog $root ("an unfinished {0} of {1} was found and undone" -f $j.kind, $j.tag) }
    Remove-ArcadeQuitFlag $root
    $st = Get-ArcadeUpdateState $root
    if ($j -and $j.kind -eq "rollback") { [void](Invoke-ArcadeRollback $root "finishing an interrupted rollback"); $st = Get-ArcadeUpdateState $root }
    if ($st.phase -eq "quit-requested") { $st.phase = "staged"; Set-ArcadeUpdateState $root $st }
    if ($st.phase -eq "applied") { $st.health_deadline_unix = (Get-ArcadeRealUnix) + $Updater.HealthSeconds; $st.healthy_first_unix = 0; Set-ArcadeUpdateState $root $st }
    if ($st.relaunch_owed) { $st.relaunch_owed = 0; Set-ArcadeUpdateState $root $st }
    $last = Read-ArcadeStatus $root
    $quiet = (-not $last) -or ($last.age_seconds -ge $Updater.MinIdleSeconds) -or (-not $last.session -and [double]$last.idle_seconds -ge $Updater.MinIdleSeconds)
    $nowFlag = Test-ArcadeInstallNow $st; if ($nowFlag) { $quiet = $true }   # a staff "update now" is staged and the game is not running: nobody can be playing
    if ($Updater.ApplyAtStart -and $quiet -and $st.phase -eq "staged" -and $st.tag -and -not (Test-Path -LiteralPath (Join-Path $root "Updates\disabled.txt")) -and ($nowFlag -or (Test-UpdateWindow -NowUtc (Get-ArcadeUpdaterNow $Updater)))) {
      $inst = Get-InstalledVersion $root
      $wanted = (-not $inst -or (Compare-ArcadeTag ([string]$st.tag) ([string]$inst.tag)) -gt 0) -and (@($st.blocked) -notcontains [string]$st.tag)
      if ($wanted -and (Test-Path -LiteralPath (Join-Path $root ("Updates\" + $st.tag + "\staged.ok"))) -and (Get-ArcadeGameProcesses $root).Count -eq 0) {
        [void](Apply-Update -InstallRoot $root -Tag ([string]$st.tag) -GameIsIdle -HealthSeconds $Updater.HealthSeconds)
        $out.Applied = $true; $out.Tag = [string]$st.tag
        if ($nowFlag) { Clear-ArcadeInstallNow $root }
      } elseif (-not $wanted) { $st.phase = "idle"; $st.tag = ""; Set-ArcadeUpdateState $root $st }
    }
  } catch { Write-ArcadeUpdateLog $root ("before launch: " + $_.Exception.Message) }
  return $out
}

function Invoke-ArcadeUpdateAfterExit {
  <# Call when the game process has ended. Returns @{ Relaunch; Applied; RolledBack; Tag }: Relaunch is $true when the game left because THIS updater
     asked (its last status says "honoured"), or when a just-updated game went down; then start the game again. Otherwise the launcher's own rule
     for an exit applies. An update is applied here, with the game gone, if the window is still open. Never throws. #>
  param([Parameter(Mandatory = $true)]$Updater)
  $root = $Updater.InstallRoot
  $out = @{ Relaunch = $false; Applied = $false; RolledBack = $false; Tag = "" }
  try {
    for ($i = 0; $i -lt 30 -and (Get-ArcadeGameProcesses $root).Count -gt 0; $i++) { Start-Sleep -Seconds 1 }
    Remove-ArcadeQuitFlag $root
    $st = Get-ArcadeUpdateState $root
    if ($st.phase -eq "applied") {
      $r = Test-Rollback -InstallRoot $root -StableSeconds $Updater.StableSeconds -GameExited
      $out.Relaunch = $true; $out.RolledBack = ($r -eq "rolled-back"); $out.Tag = [string]$st.tag
      return $out
    }
    if ($st.relaunch_owed) { $st.relaunch_owed = 0; Set-ArcadeUpdateState $root $st; $out.Relaunch = $true; $out.RolledBack = $true; return $out }
    $s = Read-ArcadeStatus $root
    $honoured = $s -and $s.state -eq "Exiting" -and $s.last_quit -eq "honoured" -and $s.age_seconds -le 180
    $installNow = Test-ArcadeInstallNow $st
    if (-not $honoured -and $installNow -and $st.phase -eq "staged") { $honoured = $true; Write-ArcadeUpdateLog $root "the game left for the update the staff asked for in its Settings screen" }
    if (-not $honoured -and $st.phase -eq "quit-requested" -and $s -and $s.quit_armed -and $s.state -ne "Exiting" -and $s.age_seconds -le 180) {
      # The game had accepted the request (nobody there, nobody had touched it) and is gone without a last status: that last file did not get written,
      # or the game went down during the attract flight. Either way nobody was playing and it is owed a restart, so this counts as leaving on request.
      $honoured = $true
      Write-ArcadeUpdateLog $root "the game is gone after accepting the quit request, without a last status: taken as leaving on request"
    }
    if (-not $honoured) {
      if ($st.phase -eq "quit-requested") { $st.phase = "staged"; Set-ArcadeUpdateState $root $st; Write-ArcadeUpdateLog $root "the game ended for another reason while a quit request was out: no update now" }
      return $out
    }
    $out.Relaunch = $true   # the game left because we asked: it is owed a restart whatever happens next
    $tag = [string]$st.tag
    $inst = Get-InstalledVersion $root
    $ok = $tag -and (Test-Path -LiteralPath (Join-Path $root ("Updates\" + $tag + "\staged.ok"))) -and (-not $inst -or (Compare-ArcadeTag $tag ([string]$inst.tag)) -gt 0) -and (@($st.blocked) -notcontains $tag)
    if ($ok -and -not $installNow -and -not (Test-UpdateWindow -NowUtc (Get-ArcadeUpdaterNow $Updater))) { $ok = $false; Write-ArcadeUpdateLog $root "the game left on request but the window has closed: no update tonight" }
    if ($installNow) { Clear-ArcadeInstallNow $root; $st = Get-ArcadeUpdateState $root }
    if ($ok) {
      try {
        [void](Apply-Update -InstallRoot $root -Tag $tag -GameIsIdle -HealthSeconds $Updater.HealthSeconds)
        $out.Applied = $true; $out.Tag = $tag
      } catch {
        # The swap did not go through (something else held a file) and was undone: the game starts again as it was. One try a night is enough,
        # otherwise an idle cabinet would leave and come back every quarter of an hour until the morning.
        $st = Get-ArcadeUpdateState $root; $st.phase = "staged"; Set-ArcadeUpdateState $root $st
        $Updater.BackoffUntilUnix = (Get-ArcadeRealUnix) + 6 * 3600
        Write-ArcadeUpdateLog $root ("the swap to {0} failed and was undone; the game starts again unchanged, the next try is in 6 hours: {1}" -f $tag, $_.Exception.Message)
      }
    } else { $st.phase = $(if ($tag) { "staged" } else { "idle" }); Set-ArcadeUpdateState $root $st }
  } catch {
    Write-ArcadeUpdateLog $root ("after exit: " + $_.Exception.Message)
    try { $st = Get-ArcadeUpdateState $root; if ($st.phase -eq "quit-requested") { $st.phase = "staged"; Set-ArcadeUpdateState $root $st } } catch { }
  }
  return $out
}

# ---------------------------------------------------------------- the freeze watchdog (2026-12-15)
# The game's status beacon (GTArcadeStatusSubsystem) is written from the game thread's core ticker every 10 s, so its age IS a heartbeat: a game thread that stops, for any
# reason (a hung decoder or driver, a deadlock, a shutdown that never finishes), stops it. The launcher looks every WatchdogSeconds; a heartbeat that stays stale for
# FrozenSeconds (twice in a row) while the process exists, or an "Exiting" status that is followed by no exit for ExitHangSeconds, gets THAT install's processes killed and the
# launcher's normal restart path runs (a hung exit after a quit request is still "honoured", so the update that was waiting is applied). At most MaxKills per KillWindowMinutes,
# then it leaves the game alone and says so. Optional: Tokens\hang_dump.txt asks for a minidump before the kill; a nightly planned restart on the quiet Wall.
# Every decision goes to Updates\updater.log.

function Get-ArcadeGameProcessList {
  # Get-ArcadeGameProcesses returns its array wrapped (a leading comma): this flattens it to a plain array of Process objects.
  param([string]$InstallRoot)
  $list = @()
  foreach ($i in @(Get-ArcadeGameProcesses $InstallRoot)) { foreach ($p in @($i)) { if ($p -is [Diagnostics.Process]) { $list += $p } } }
  return , $list
}

function Get-ArcadeFreezeVerdict {
  <# Pure. $Status is Read-ArcadeStatus output (or $null); $GamePids the pids of the install's processes; $Responding $false when a window of the game is "not responding".
     Returns: "ok", "crashed-hung" (stale heartbeat AND the log ends in a fatal error), "starting" (no beacon from this run yet, inside the grace), "no-beacon" (none after the grace: never a reason to kill by itself), "frozen", "exit-hung",
     "no-beacon-hung" (no beacon and the window not responding for long). #>
  param($Status, [double]$ProcessAgeSeconds, [int[]]$GamePids = @(), $Responding = $null, [int]$FrozenSeconds = 90, [int]$LoadingFrozenSeconds = 240, [int]$ExitHangSeconds = 90, [int]$StartGraceSeconds = 240,
        [string]$CrashLine = "", [int]$CrashSeconds = 30)
  $mine = $false
  if ($Status -and $Status.ContainsKey("pid") -and $Status.pid) { $mine = ($GamePids.Count -eq 0) -or ($GamePids -contains [int]$Status.pid) }
  if ($mine -and $Status.ContainsKey("age_seconds")) {
    $age = [double]$Status.age_seconds
    if ([string]$Status.state -eq "Exiting") { if ($age -gt $ExitHangSeconds) { return "exit-hung" }; return "ok" }
    # A fatal error whose handler never lets the process go (seen 2026-12-14: FName table overflow, the handler itself allocates names): the log ends in the assertion and the heartbeat stops.
    if ($CrashLine -and $age -gt $CrashSeconds) { return "crashed-hung" }
    $limit = if ($Status.loading) { $LoadingFrozenSeconds } else { $FrozenSeconds }
    if ($age -gt $limit) { return "frozen" }
    return "ok"
  }
  if ($ProcessAgeSeconds -lt $StartGraceSeconds) { return "starting" }
  if ($Responding -eq $false -and $ProcessAgeSeconds -gt ($StartGraceSeconds + $FrozenSeconds)) { return "no-beacon-hung" }
  return "no-beacon"
}

function Test-ArcadeKillAllowed {
  <# Pure. $Kills = the UTC unix times of earlier kills. True while fewer than $Max of them lie within the last $WindowMinutes. #>
  param([long[]]$Kills = @(), [long]$NowUnix, [int]$Max = 3, [int]$WindowMinutes = 60)
  $recent = @($Kills | Where-Object { $NowUnix - $_ -lt 60 * $WindowMinutes })
  return ($recent.Count -lt $Max)
}

function Test-ArcadeNightlyRestartDue {
  <# Pure. The planned restart: local time inside [At, At + WindowMinutes), not yet done on this local date, and the cabinet quiet right now (a fresh status of a live process:
     on the Wall or in the attract flight, no visitor session, not loading, untouched for MinIdleSeconds). $At "off" or "" turns it off. #>
  param($Status, [DateTime]$LocalNow, [string]$At = "05:30", [string]$LastDate = "", [int]$MinIdleSeconds = 600, [int]$WindowMinutes = 60)
  if (-not $At -or $At -ieq "off") { return $false }
  $t = [TimeSpan]::Zero
  if (-not [TimeSpan]::TryParse($At, [ref]$t)) { return $false }
  if ($LastDate -eq $LocalNow.ToString("yyyy-MM-dd")) { return $false }
  $since = $LocalNow.TimeOfDay - $t
  if ($since -lt [TimeSpan]::Zero -or $since.TotalMinutes -ge $WindowMinutes) { return $false }
  if (-not $Status -or -not $Status.ContainsKey("age_seconds") -or [double]$Status.age_seconds -gt 45 -or -not $Status.pid_alive) { return $false }
  if ($Status.session -or $Status.loading -or -not ($Status.on_wall -or $Status.attract)) { return $false }
  if ([double]$Status.idle_seconds -lt $MinIdleSeconds) { return $false }
  return $true
}

function Get-ArcadeCrashLine {
  <# The fatal-error line a game log ends in ("appError called: Assertion failed: ..." / "Fatal error: ..."), or "". Only when the log has not been written for IdleSeconds (a game still
     logging has not crashed), so a normal "Assertion failed" ensure in a running game is never taken for one. Token-shaped values removed. #>
  param([string]$InstallRoot, [int]$IdleSeconds = 20)
  $log = Join-Path $InstallRoot "GroundTruth\Saved\Logs\GroundTruth.log"
  try {
    if (-not (Test-Path -LiteralPath $log -PathType Leaf)) { return "" }
    if (((Get-Date) - (Get-Item -LiteralPath $log).LastWriteTime).TotalSeconds -lt $IdleSeconds) { return "" }
    $hit = @(Get-ArcadeLogTail $InstallRoot 60 | Where-Object { $_ -match 'appError called|Fatal error|Assertion failed|Unhandled Exception|FName overflow' }) | Select-Object -First 1
    if ($hit) { return ([string]$hit).Trim() }
  } catch { }
  return ""
}

function Get-ArcadeStatusFlag {
  # True when the status carries the named flag under either spelling (restart-needed / restart_needed) or as its state. The game side writes it when the engine's name table is filling up.
  param($Status, [string]$Name = "restart-needed")
  if (-not $Status) { return $false }
  foreach ($k in @($Name, $Name.Replace("-", "_"))) { if ($Status.ContainsKey($k) -and $Status[$k]) { return $true } }
  return ([string]$Status.state -ieq $Name)
}

function Test-ArcadeRestartNeededExit {
  # The game left by itself after writing a final status "Exiting" with restart_needed true (its engine name table was filling up): it is owed a restart, this is neither a crash nor
  # the staff quitting. Only a status from the last 3 minutes counts, so an old file never restarts a game somebody closed.
  param([string]$InstallRoot)
  try {
    $s = Read-ArcadeStatus $InstallRoot
    if (-not $s) { return $false }
    return ([string]$s.state -ieq "Exiting") -and ([double]$s.age_seconds -le 180) -and (Get-ArcadeStatusFlag $s "restart-needed")
  } catch { return $false }
}

function Get-ArcadePlannedRestartReason {
  <# Pure. "" or why a planned (orderly, only-while-idle) restart is due now: "restart-needed" (the game asks), "nightly 05:30", or "uptime 4.3 h" (a slow leak must never reach a crash).
     All need a fresh status of a live process, no visitor session, not loading, and the cabinet on the Wall or in the attract flight untouched for MinIdleSeconds. #>
  param($Status, [DateTime]$LocalNow, [double]$UptimeSeconds = 0, [string]$At = "05:30", [string]$LastDate = "", [int]$MinIdleSeconds = 600, [double]$MaxUptimeHours = 4)
  if (-not $Status -or -not $Status.ContainsKey("age_seconds") -or [double]$Status.age_seconds -gt 45 -or -not $Status.pid_alive) { return "" }
  if ($Status.session -or $Status.loading -or -not ($Status.on_wall -or $Status.attract)) { return "" }
  if ([double]$Status.idle_seconds -lt $MinIdleSeconds) { return "" }
  if (Get-ArcadeStatusFlag $Status "restart-needed") { return "restart-needed" }
  if (Test-ArcadeNightlyRestartDue -Status $Status -LocalNow $LocalNow -At $At -LastDate $LastDate -MinIdleSeconds $MinIdleSeconds) { return ("nightly " + $At) }
  if ($MaxUptimeHours -gt 0 -and $UptimeSeconds -gt 3600 * $MaxUptimeHours) { return ("uptime {0:N1} h" -f ($UptimeSeconds / 3600)) }
  return ""
}

function Write-ArcadeCrashNote {
  # After the game process has gone: if its log ends in a fatal error, say so in updater.log ("game crashed: <the line>"). Never throws.
  param([string]$InstallRoot, $ExitCode = $null)
  try {
    $line = Get-ArcadeCrashLine $InstallRoot 0
    if ($line) { Write-ArcadeUpdateLog $InstallRoot ("game crashed (exit code {0}): {1}" -f $ExitCode, $line) }
    elseif ($null -ne $ExitCode -and [int]$ExitCode -ne 0) { Write-ArcadeUpdateLog $InstallRoot ("game ended with exit code {0}; its log shows no fatal error" -f $ExitCode) }
  } catch { }
}

function Get-ArcadeLogTail {
  # The last lines of the game log with anything token-shaped removed (the game does not log its tokens; this is belt and braces for URLs).
  param([string]$InstallRoot, [int]$Lines = 12)
  $log = Join-Path $InstallRoot "GroundTruth\Saved\Logs\GroundTruth.log"
  if (-not (Test-Path -LiteralPath $log -PathType Leaf)) { return @("(no game log)") }
  try {
    $fs = [IO.File]::Open($log, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite)
    try {
      $n = [Math]::Min($fs.Length, 24576); [void]$fs.Seek(-$n, [IO.SeekOrigin]::End)
      $buf = New-Object byte[] $n; [void]$fs.Read($buf, 0, $n)
    } finally { $fs.Dispose() }
    $text = [Text.Encoding]::UTF8.GetString($buf)
    $all = @($text -split "`r?`n" | Where-Object { $_ })
    $tail = @($all | Select-Object -Last $Lines)
    return @($tail | ForEach-Object { ($_ -replace '(?i)(access_token|token|authorization|bearer)([=:\s]+)[^&\s"]+', '$1$2REDACTED') })
  } catch { return @("(game log not readable: " + $_.Exception.Message + ")") }
}

function Save-ArcadeHangDump {
  <# Optional (Tokens\hang_dump.txt exists): a full minidump of the frozen game through comsvcs.dll (no extra tool). Skipped under MinFreeGB free on the drive; only the newest $Keep
     dumps stay (GroundTruth\Saved\Hangs\, which no update touches). Never throws; returns the file name or "". #>
  param([string]$InstallRoot, [int]$ProcessId, [int]$Keep = 2, [double]$MinFreeGB = 15, [int]$TimeoutSeconds = 90)
  try {
    $dir = Join-Path $InstallRoot "GroundTruth\Saved\Hangs"
    [void][IO.Directory]::CreateDirectory($dir)
    $free = ([IO.DriveInfo]([IO.Path]::GetPathRoot((Get-ArcadeLongPath $InstallRoot)))).AvailableFreeSpace / 1GB
    if ($free -lt $MinFreeGB) { Write-ArcadeUpdateLog $InstallRoot ("watchdog: no dump, only {0:N1} GiB free" -f $free); return "" }
    $old = @(Get-ChildItem -LiteralPath $dir -Filter "hang-*.dmp" -File -ErrorAction SilentlyContinue | Sort-Object LastWriteTime -Descending)
    if ($old.Count -ge $Keep) { $old | Select-Object -Skip ($Keep - 1) | Remove-Item -Force -ErrorAction SilentlyContinue }
    $file = Join-Path $dir ("hang-{0}-{1}.dmp" -f (Get-Date -Format "yyyyMMdd-HHmmss"), $ProcessId)
    $p = Start-Process -FilePath (Join-Path $env:SystemRoot "System32\rundll32.exe") -ArgumentList ("{0}, MiniDump {1} `"{2}`" full" -f (Join-Path $env:SystemRoot "System32\comsvcs.dll"), $ProcessId, $file) -PassThru -WindowStyle Hidden
    if (-not $p.WaitForExit($TimeoutSeconds * 1000)) { try { $p.Kill() } catch { } }
    if (Test-Path -LiteralPath $file -PathType Leaf) { return (Split-Path -Leaf $file) }
  } catch { Write-ArcadeUpdateLog $InstallRoot ("watchdog: the dump failed: " + $_.Exception.Message) }
  return ""
}

function Stop-ArcadeFrozenGame {
  <# Records what is known (status, window state, last log lines, a dump if asked), then kills ONLY the processes whose exe lives in this install. Returns the pids killed. #>
  param([string]$InstallRoot, [string]$Verdict, $Status = $null, $Responding = $null)
  $procs = Get-ArcadeGameProcessList $InstallRoot
  $sum = if ($Status) { "state {0}, heartbeat {1:N0} s old, session {2}, loading {3}, idle {4:N0} s, status pid {5}" -f $Status.state, $Status.age_seconds, [bool]$Status.session, [bool]$Status.loading, [double]$Status.idle_seconds, $Status.pid } else { "no status file" }
  Write-ArcadeUpdateLog $InstallRoot ("watchdog: game frozen ({0}): {1}; window responding: {2}; processes: {3}" -f $Verdict, $sum, $(if ($null -eq $Responding) { "?" } else { $Responding }), (($procs | ForEach-Object { "{0} ({1})" -f $_.Id, $_.ProcessName }) -join ", "))
  $crash = Get-ArcadeCrashLine $InstallRoot 0
  if ($crash) { Write-ArcadeUpdateLog $InstallRoot ("watchdog: game crashed: " + $crash) }
  foreach ($l in @(Get-ArcadeLogTail $InstallRoot)) { Write-ArcadeUpdateLog $InstallRoot ("watchdog: log| " + $l) }
  if ((Test-Path -LiteralPath (Join-Path $InstallRoot "Tokens\hang_dump.txt") -PathType Leaf) -and $procs.Count -gt 0) {
    $gamePid = if ($Status -and $Status.pid) { [int]$Status.pid } else { $procs[0].Id }
    $d = Save-ArcadeHangDump -InstallRoot $InstallRoot -ProcessId $gamePid
    if ($d) { Write-ArcadeUpdateLog $InstallRoot ("watchdog: dump saved as GroundTruth\Saved\Hangs\" + $d) }
  }
  $killed = @()
  foreach ($p in $procs) { try { $p.Kill(); $killed += $p.Id } catch { } }
  Write-ArcadeUpdateLog $InstallRoot ("watchdog: killed pid(s) " + ($killed -join ", ") + "; the launcher starts the game again")
  return , $killed
}

function New-ArcadeWatchdog {
  param([Parameter(Mandatory = $true)][string]$InstallRoot, [int]$FrozenSeconds = 90, [int]$LoadingFrozenSeconds = 240, [int]$ExitHangSeconds = 90, [int]$StartGraceSeconds = 240,
        [int]$Confirmations = 2, [int]$MaxKills = 3, [int]$KillWindowMinutes = 60, [string]$NightlyAt = "05:30", [int]$NightlyMinIdleSeconds = 600, [int]$NightlyGiveUpSeconds = 900, [double]$MaxUptimeHours = 4, [int]$PlannedRetrySeconds = 1800)
  return @{ InstallRoot = (Get-ArcadeLongPath $InstallRoot); FrozenSeconds = $FrozenSeconds; LoadingFrozenSeconds = $LoadingFrozenSeconds; ExitHangSeconds = $ExitHangSeconds; StartGraceSeconds = $StartGraceSeconds
            Confirmations = $Confirmations; MaxKills = $MaxKills; KillWindowMinutes = $KillWindowMinutes; NightlyAt = $NightlyAt; NightlyMinIdleSeconds = $NightlyMinIdleSeconds; NightlyGiveUpSeconds = $NightlyGiveUpSeconds
            MaxUptimeHours = $MaxUptimeHours; PlannedRetrySeconds = $PlannedRetrySeconds; NextPlannedUnix = 0L
            Kills = @(); StaleCount = 0; LastVerdict = ""; NightlyDate = ""; NightlyRequestedUnix = 0L; LimitLogged = $false; NowLocal = $null; KillAction = $null }
}

function Invoke-ArcadeWatchdogTick {
  <# One look (the launcher calls it every ~15 s while the game runs). Returns a short word: ok, starting, no-beacon, stale-1.., killed-frozen, killed-exit-hung, kill-limit,
     nightly-requested, nightly-given-up. Never throws, never touches a process other than the install's. #>
  param([Parameter(Mandatory = $true)]$Wd, $GameProcess = $null)
  $root = $Wd.InstallRoot
  try {
    $now = Get-ArcadeRealUnix
    $s = Read-ArcadeStatus $root
    $procs = Get-ArcadeGameProcessList $root
    $age = 99999.0
    if ($GameProcess) { try { $age = ((Get-Date) - $GameProcess.StartTime).TotalSeconds } catch { } }
    $resp = $null
    foreach ($p in $procs) { try { if ($p.MainWindowHandle -ne 0) { $resp = [bool]$p.Responding; break } } catch { } }
    $crashLine = ""
    if (-not $s -or [double]$s.age_seconds -gt 30) { $crashLine = Get-ArcadeCrashLine $root }   # the log is only looked at when the heartbeat is already late
    $v = Get-ArcadeFreezeVerdict -Status $s -CrashLine $crashLine -ProcessAgeSeconds $age -GamePids @($procs | ForEach-Object { $_.Id }) -Responding $resp -FrozenSeconds $Wd.FrozenSeconds -LoadingFrozenSeconds $Wd.LoadingFrozenSeconds -ExitHangSeconds $Wd.ExitHangSeconds -StartGraceSeconds $Wd.StartGraceSeconds
    if ($v -ne $Wd.LastVerdict) {
      if ($v -ne "ok" -and $v -ne "starting") { Write-ArcadeUpdateLog $root ("watchdog: heartbeat verdict {0}" -f $v) }
      elseif ($Wd.LastVerdict -and $Wd.LastVerdict -ne "starting") { Write-ArcadeUpdateLog $root "watchdog: heartbeat is back (ok)" }
      $Wd.LastVerdict = $v
    }
    if ($v -eq "frozen" -or $v -eq "exit-hung" -or $v -eq "no-beacon-hung" -or $v -eq "crashed-hung") {
      $Wd.StaleCount++
      if ($Wd.StaleCount -lt $Wd.Confirmations) { return ("stale-" + $Wd.StaleCount) }
      if (-not (Test-ArcadeKillAllowed -Kills @($Wd.Kills) -NowUnix $now -Max $Wd.MaxKills -WindowMinutes $Wd.KillWindowMinutes)) {
        if (-not $Wd.LimitLogged) {
          $Wd.LimitLogged = $true
          Write-ArcadeUpdateLog $root ("watchdog: the game is frozen ({0}) but {1} kills in the last {2} min is the limit: leaving it alone. Staff: restart it by hand." -f $v, $Wd.MaxKills, $Wd.KillWindowMinutes)
          try { [IO.File]::WriteAllText((Join-Path $root "GroundTruth\Saved\watchdog_stopped.txt"), ("The watchdog stopped restarting a frozen game after {0} kills in {1} min (see Updates\updater.log). Restart the cabinet by hand.`r`n" -f $Wd.MaxKills, $Wd.KillWindowMinutes)) } catch { }
        }
        return "kill-limit"
      }
      $Wd.Kills = @(@($Wd.Kills) + $now); $Wd.StaleCount = 0; $Wd.LimitLogged = $false
      Remove-Item -LiteralPath (Join-Path $root "GroundTruth\Saved\watchdog_stopped.txt") -Force -ErrorAction SilentlyContinue
      if ($Wd.KillAction) { [void](& $Wd.KillAction $root $v $s $resp) } else { [void](Stop-ArcadeFrozenGame -InstallRoot $root -Verdict $v -Status $s -Responding $resp) }
      return ("killed-" + $v)
    }
    $Wd.StaleCount = 0
    if ($v -ne "ok") { return $v }

    # The planned restart: through the same orderly quit request the update uses (the GAME decides; a touch cancels it). Not while an update is in flight.
    $st = Get-ArcadeUpdateState $root
    $busy = (@("quit-requested", "applied") -contains [string]$st.phase)
    $local = if ($Wd.NowLocal) { [DateTime](& $Wd.NowLocal) } else { Get-Date }
    if ($Wd.NightlyRequestedUnix -gt 0) {
      if ($now - $Wd.NightlyRequestedUnix -gt $Wd.NightlyGiveUpSeconds) {
        Remove-ArcadeQuitFlag $root; $Wd.NightlyRequestedUnix = 0; $Wd.NextPlannedUnix = $now + $Wd.PlannedRetrySeconds
        Write-ArcadeUpdateLog $root ("watchdog: the planned restart was not taken (somebody is about): request withdrawn, the next try is in {0} min (a nightly one not before tomorrow)" -f [int]($Wd.PlannedRetrySeconds / 60))
        return "nightly-given-up"
      }
      return "ok"
    }
    $up = 0.0
    if ($GameProcess) { try { $up = ((Get-Date) - $GameProcess.StartTime).TotalSeconds } catch { } }
    if ($Wd.UptimeOverrideSeconds) { $up = [double]$Wd.UptimeOverrideSeconds }
    $why = ""
    if (-not $busy -and $now -ge $Wd.NextPlannedUnix) { $why = Get-ArcadePlannedRestartReason -Status $s -LocalNow $local -UptimeSeconds $up -At $Wd.NightlyAt -LastDate $Wd.NightlyDate -MinIdleSeconds $Wd.NightlyMinIdleSeconds -MaxUptimeHours $Wd.MaxUptimeHours }
    if ($why) {
      Write-ArcadeQuitFlag $root $Wd.NightlyMinIdleSeconds
      if ($why -like "nightly*") { $Wd.NightlyDate = $local.ToString("yyyy-MM-dd") }
      $Wd.NightlyRequestedUnix = $now
      Write-ArcadeUpdateLog $root ("watchdog: planned restart requested ({0}) at {1}: state {2}, attract {3}, untouched for {4:N0} s, uptime {5:N1} h" -f $why, $local.ToString("HH:mm"), $s.state, [bool]$s.attract, [double]$s.idle_seconds, ($up / 3600))
      return "nightly-requested"
    }
    return "ok"
  } catch { try { Write-ArcadeUpdateLog $root ("watchdog: " + $_.Exception.Message) } catch { }; return "error" }
}

function Invoke-ArcadeGameWithUpdates {
  <# The whole loop for a launcher: -StartGame is a script block that starts the game (with -GTArcadeStatus) and returns its Process. This runs it,
     ticks the updater while it runs, and starts it again after an update or a rollback. It returns the last Process when the game ended for any
     other reason (the staff quit, a crash): what happens then is the launcher's business. #>
  param([Parameter(Mandatory = $true)]$Updater, [Parameter(Mandatory = $true)][scriptblock]$StartGame, [double]$TickSeconds = 5)
  while ($true) {
    [void](Invoke-ArcadeUpdateBeforeLaunch $Updater)
    $proc = @(& $StartGame) | Where-Object { $_ -is [Diagnostics.Process] } | Select-Object -Last 1
    if (-not $proc) { return $null }
    while (-not $proc.WaitForExit([int]($TickSeconds * 1000))) { [void](Invoke-ArcadeUpdateTick $Updater -GameProcess $proc) }
    $after = Invoke-ArcadeUpdateAfterExit $Updater
    if (-not $after.Relaunch) { return $proc }
    $now = Get-InstalledVersion $Updater.InstallRoot
    Write-ArcadeUpdateLog $Updater.InstallRoot ("starting the game again; installed version: {0}" -f $(if ($now) { $now.tag } else { "?" }))
  }
}

# ---------------------------------------------------------------- blocking entry points (first install, -Once)

function Install-ArcadeRelease {
  <# Check, download, unpack, verify and swap in one blocking call: the first install (an empty or new folder) and "update now" for the staff.
     It refuses while a process from the install runs. Returns the installed tag, or "" when there was nothing newer. #>
  param([Parameter(Mandatory = $true)][string]$InstallRoot, [string]$Feed = "", [string]$Repo = $script:ArcadeRepo, [string]$Tag = "", [string[]]$Optional = @(), [switch]$Reinstall, [string]$ApiBase = "https://api.github.com")
  [void][IO.Directory]::CreateDirectory((Join-Path $InstallRoot "Updates"))
  $root = Get-ArcadeLongPath $InstallRoot
  $j = Undo-ArcadeSwap $root
  if ($j) { Write-ArcadeUpdateLog $root ("an unfinished {0} of {1} was found and undone" -f $j.kind, $j.tag) }
  $rel = Get-LatestRelease -InstallRoot $root -Feed $Feed -Repo $Repo -ApiBase $ApiBase -Tag $Tag -Force
  if ($null -eq $rel -or $rel.FromCache) { throw "no arcade release could be read from $(if ($Feed) { $Feed } else { 'github.com/' + $Repo })" }
  $inst = Get-InstalledVersion $root
  if ($inst -and -not $Reinstall -and (Compare-ArcadeTag $rel.Tag ([string]$inst.tag)) -le 0) { return "" }
  if ((Get-ArcadeGameProcesses $root).Count -gt 0) { throw "the game from $root is running: close it first" }
  $d = Download-ReleaseParts -Release $rel -InstallRoot $root -Optional $Optional
  if (-not $d.Complete) { throw "the download of $($rel.Tag) did not finish" }
  if ($Reinstall) { foreach ($m in @("staged.ok")) { $f = Join-Path $d.Dir $m; if (Test-Path -LiteralPath $f) { [IO.File]::Delete($f) } } }
  [void](Expand-ArcadeStage -InstallRoot $root -Tag $rel.Tag -Optional $Optional)
  [void](Apply-Update -InstallRoot $root -Tag $rel.Tag -GameIsIdle)
  return $rel.Tag
}

function Invoke-ArcadeUpdaterCli {
  param([switch]$Once, [switch]$Status, [switch]$Rollback, [string]$InstallRoot = "", [string]$Feed = "", [switch]$IgnoreWindow)
  if (-not ($Once -or $Status -or $Rollback)) { Write-Host "arcade_updater_win.ps1: give -Once, -Status or -Rollback (see the top of the file), or dot-source it for the functions."; exit 1 }
  if (-not $InstallRoot) { $InstallRoot = Split-Path -Parent $PSScriptRoot }   # installed layout: <install>\Launcher\arcade_updater_win.ps1
  $InstallRoot = Get-ArcadeLongPath $InstallRoot
  $env:ARCADE_UPDATER_ECHO = "1"
  try {
    if ($Status) {
      $v = Get-InstalledVersion $InstallRoot; $st = Get-ArcadeUpdateState $InstallRoot
      Write-Host ("installed: {0}   updater phase: {1} {2}   blocked: {3}   in the update window now: {4}" -f $(if ($v) { $v.tag } else { "nothing" }), $st.phase, $st.tag, (@($st.blocked) -join ","), (Test-UpdateWindow))
      exit 0
    }
    if ($Rollback) {
      if ((Get-ArcadeGameProcesses $InstallRoot).Count -gt 0) { throw "the game is running: close it first" }
      if (Invoke-ArcadeRollback $InstallRoot "asked for by the staff") { exit 0 } else { exit 3 }
    }
    if (-not $IgnoreWindow -and -not (Test-UpdateWindow)) { Write-Host "Outside the update window (22:00 to 06:00 US Eastern): nothing done. -IgnoreWindow updates now."; exit 0 }
    if ((Get-ArcadeGameProcesses $InstallRoot).Count -gt 0) { Write-Host "The game is running: -Once never touches a running game. The launcher updates it overnight."; exit 2 }
    $tag = Install-ArcadeRelease -InstallRoot $InstallRoot -Feed $Feed
    if ($tag) { Write-Host "Updated to $tag." } else { Write-Host ("Up to date: " + (Get-InstalledVersion $InstallRoot).tag) }
    exit 0
  } catch { Write-Host ("FAILED: " + $_.Exception.Message); exit 3 }
}

if ($args.Count -gt 0) { Invoke-ArcadeUpdaterCli @args }
