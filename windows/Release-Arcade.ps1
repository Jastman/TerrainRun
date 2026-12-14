<#
  TERRAIN RUN ARCADE: build the release bundle from the packaged game. Notes: Docs\GroundTruth\ARCADE_RELEASE.md.

      powershell -NoProfile -ExecutionPolicy Bypass -File windows\Release-Arcade.ps1 -Version arcade-2026.12.07-1

  Reads Saved\Packaged\TerrainRun-ARCADE\Windows (made by windows\Build-Arcade.ps1; refused when TerrainRunARCADE.exe is missing or running) and writes
  Saved\Release\<tag>\ : the bundle as zip parts, version.json, SHA256SUMS.txt, release_notes.md, latest.json, and the two scripts a cabinet needs first
  (Install-Arcade.ps1, arcade_updater_win.ps1). It uploads nothing: the last lines print the gh command for whoever publishes.

  The bundle is the package without GroundTruth\Saved, Engine\Saved and any tile cache, plus Launcher\ (the launcher and the updater), Icon\ and Tokens\.
  Parts (each a zip whose paths start at the install folder):
      core     the exes, the engine files, the launcher, the icon
      paks     the cooked content (GroundTruth\Content\Paks)
      data     GroundTruthData (missions, radar floors, the Wall film, audio with the music and LICENSES.md) and Config
      symbols  the .pdb files. Optional and not installed by default; it travels with the release so a crash can be read later
      tokens   the Tokens folder. Optional: leave its zip out of the upload and the cabinet keeps the tokens it has
  GitHub refuses a release asset of 2 GiB or more, so a part zip over -MaxPartBytes is cut into .001, .002 ... pieces; the updater joins them again.

  TOKENS. By Jake's decision the two Cesium ion token files are copied into the bundle (from %USERPROFILE%\.config\groundtruth, or -TokenDir), and any
  -EnvFile is copied beside them. They are copied as opaque bytes: this script never reads them as text, never hashes them one by one and never prints
  their names or contents; version.json lists no file of the tokens part. A PUBLIC release makes that zip readable by anybody. -NoTokens leaves it out.
#>
param(
  [Parameter(Mandatory = $true)][string]$Version,
  [string]$RepoRoot = "",
  [string]$PackageDir = "",
  [string]$OutDir = "",
  [string]$TokenDir = "",
  [string[]]$EnvFile = @(),
  [switch]$NoTokens,
  [switch]$NoSymbols,
  [switch]$IgnoreNextNotes,   # test harnesses: do not read the hand-written next.md
  [long]$MaxPartBytes = 2040109465,
  [switch]$AllowIncomplete,
  [switch]$Force,
  [switch]$NoLock,
  [int]$LockWaitMinutes = 30
)
$ErrorActionPreference = "Stop"
$sw = [Diagnostics.Stopwatch]::StartNew()

if ($Version -notmatch '^arcade-\d{4}\.\d{2}\.\d{2}-\d+$') { throw "-Version must look like arcade-2026.12.07-1 (arcade-<yyyy.mm.dd>-<n>)" }
if (-not $RepoRoot) { $RepoRoot = Split-Path -Parent $PSScriptRoot }
$RepoRoot = [IO.Path]::GetFullPath($RepoRoot)
$Project = Join-Path $RepoRoot "Unreal\GroundTruth"
if (-not $PackageDir) { $PackageDir = Join-Path $RepoRoot "Saved\Packaged\TerrainRun-ARCADE\Windows" }
if (-not $OutDir) { $OutDir = Join-Path $RepoRoot ("Saved\Release\" + $Version) }
if (-not $TokenDir) { $TokenDir = Join-Path $env:USERPROFILE ".config\groundtruth" }
$PackageDir = [IO.Path]::GetFullPath($PackageDir).TrimEnd("\")
$OutDir = [IO.Path]::GetFullPath($OutDir).TrimEnd("\")
$UpdaterScript = Join-Path $Project "Scripts\arcade_updater_win.ps1"
$InstallScript = Join-Path $RepoRoot "windows\Install-Arcade.ps1"
# Hand-written release notes: Docs\GroundTruth\release_notes\next.md, when it exists, IS the "What's new" of this release (plain English for players and staff), used instead of the commit
# subjects. HTML comments in it (the how-to) are dropped. Checked first, so a forgotten template costs no time.
$NextNotesFile = Join-Path $RepoRoot "Docs\GroundTruth\release_notes\next.md"
$NextNotes = ""
if (-not $IgnoreNextNotes -and (Test-Path -LiteralPath $NextNotesFile -PathType Leaf)) {
  $NextNotes = ([IO.File]::ReadAllText($NextNotesFile) -replace '(?s)<!--.*?-->', '').Trim()
  if ($NextNotes -match 'WRITE ME' -or $NextNotes -notmatch '(?m)^\s*[-*]\s+\S') { throw "Docs\GroundTruth\release_notes\next.md is still the template (or has no bullet): write the What's new list, or delete the file to use the commit subjects." }
}
. $UpdaterScript
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem

function Say { param([string]$Text) Write-Host ("[{0}] {1}" -f (Get-Date -Format "HH:mm:ss"), $Text) }

function Invoke-GitText {
  # git through the Process class: its stderr never becomes a PowerShell error. Returns @{ Code; Out }.
  param([string]$Arguments)
  try {
    $psi = New-Object Diagnostics.ProcessStartInfo("git", ('-C "{0}" {1}' -f $RepoRoot, $Arguments))
    $psi.UseShellExecute = $false; $psi.CreateNoWindow = $true; $psi.RedirectStandardOutput = $true; $psi.RedirectStandardError = $true
    $p = [Diagnostics.Process]::Start($psi)
    $errTask = $p.StandardError.ReadToEndAsync()
    $out = $p.StandardOutput.ReadToEnd()
    $p.WaitForExit(); [void]$errTask.Result
    return @{ Code = $p.ExitCode; Out = $out.Trim() }
  } catch { return @{ Code = -1; Out = "" } }
}

$locks = @()
try {
  if (-not $NoLock) {
    # The build replaces the package under these two locks; holding them means no build and no game run changes a file while it is read.
    foreach ($name in @("build", "run")) {
      $m = New-Object Threading.Mutex($false, "Global\TerrainRunARCADE-$name")
      Say "waiting for the arcade '$name' lock ..."
      $held = $false
      try { $held = $m.WaitOne([TimeSpan]::FromMinutes($LockWaitMinutes)) } catch [Threading.AbandonedMutexException] { $held = $true }
      if (-not $held) { $m.Dispose(); throw "could not get the '$name' lock in $LockWaitMinutes minutes" }
      $locks += $m
    }
  }

  # ------------------------------------------------------------ the package
  if (-not (Test-Path -LiteralPath (Join-Path $PackageDir "TerrainRunARCADE.exe") -PathType Leaf)) { throw "no TerrainRunARCADE.exe in $PackageDir : run windows\Build-Arcade.ps1 first" }
  $running = Get-ArcadeGameProcesses $PackageDir
  if ($running.Count -gt 0) { throw "the packaged game is running (pid $($running[0].Id)): close it, a release is never cut from a running game" }
  if (Test-Path -LiteralPath $OutDir) {
    $existing = @(Get-ChildItem -LiteralPath $OutDir -Force)
    if ($existing.Count -gt 0) {
      if (-not $Force) { throw "$OutDir already exists: pick the next -Version number, or pass -Force to build it again" }
      if (-not (Test-Path -LiteralPath (Join-Path $OutDir "version.json"))) { throw "$OutDir is not empty and is not a release folder: not touching it" }
      Remove-Item -LiteralPath $OutDir -Recurse -Force
    }
  }
  [void][IO.Directory]::CreateDirectory($OutDir)

  Say "reading $PackageDir ..."
  $prefix = $PackageDir + "\"
  $items = New-Object Collections.Generic.List[object]
  $packageBytes = 0L; $skippedBytes = 0L; $skipped = 0
  foreach ($f in @(Get-ChildItem -LiteralPath $PackageDir -Recurse -Force -File)) {
    $rel = $f.FullName.Substring($prefix.Length).Replace("\", "/")
    $packageBytes += $f.Length
    if ($rel -match '^(?i)(GroundTruth|Engine)/Saved/' -or $rel -match '(?i)cesium-request-cache\.sqlite') { $skipped++; $skippedBytes += $f.Length; continue }
    if ($rel -match '^(?i)(Tokens|Launcher|Icon|Updates|Previous)/' -or $rel -ieq "version.json") { throw "the package has '$rel': that name belongs to the bundle" }
    $part = "core"
    if ($rel -match '(?i)\.pdb$') { $part = "symbols" }
    elseif ($rel -match '^(?i)GroundTruth/Content/Paks/') { $part = "paks" }
    elseif ($rel -match '^(?i)GroundTruth/(Content|Config)/') { $part = "data" }
    if ($part -eq "symbols" -and $NoSymbols) { $skipped++; $skippedBytes += $f.Length; continue }
    $items.Add(@{ Rel = $rel; Src = $f.FullName; Part = $part; Size = [long]$f.Length; Sha256 = ""; Listed = $true })
  }

  # ------------------------------------------------------------ what the bundle adds
  function Add-Extra { param([string]$Source, [string]$Rel, [string]$Part, [bool]$Listed = $true)
    $items.Add(@{ Rel = $Rel; Src = $Source; Part = $Part; Size = [long](Get-Item -LiteralPath $Source).Length; Sha256 = ""; Listed = $Listed }) }
  $missing = @()
  $launcher = Join-Path $Project "Scripts\arcade_launch_win.ps1"
  if (Test-Path -LiteralPath $launcher -PathType Leaf) { Add-Extra $launcher "Launcher/arcade_launch_win.ps1" "core" } else { $missing += "the launcher (Unreal\GroundTruth\Scripts\arcade_launch_win.ps1)" }
  Add-Extra $UpdaterScript "Launcher/arcade_updater_win.ps1" "core"
  $ico = Join-Path $Project "Build\Windows\Application.ico"
  $png = Join-Path $Project "Tools\arcade_icon\terrain_run_arcade_1024.png"
  if (Test-Path -LiteralPath $ico -PathType Leaf) { Add-Extra $ico "Icon/TerrainRunARCADE.ico" "core" } else { $missing += "the icon (Build\Windows\Application.ico)" }
  if (Test-Path -LiteralPath $png -PathType Leaf) { Add-Extra $png "Icon/terrain_run_arcade_1024.png" "core" } else { $missing += "the icon picture (Tools\arcade_icon\terrain_run_arcade_1024.png)" }
  $rels = @{}; foreach ($it in $items) { $rels[$it.Rel.ToLowerInvariant()] = $true }
  if (-not $rels.ContainsKey("groundtruth/content/groundtruthdata/audio/licenses.md")) { $missing += "the music licence notes (Content\GroundTruthData\Audio\LICENSES.md)" }
  $music = @($items | Where-Object { $_.Rel -match '^(?i)GroundTruth/Content/GroundTruthData/Audio/music/.+\.wav$' })
  if ($music.Count -lt 2) { $missing += "the two music WAVs (Content\GroundTruthData\Audio\music)" }
  if ($missing.Count -gt 0) {
    if (-not $AllowIncomplete) { throw ("the bundle would be incomplete, missing: " + ($missing -join "; ") + ". (-AllowIncomplete builds it anyway.)") }
    foreach ($m in $missing) { Say "WARNING: missing $m" }
  }

  $tokenFiles = 0; $tokenBytes = 0L
  if (-not $NoTokens) {
    # Opaque copies. Only existence and byte length are looked at; nothing about these files is printed except the two totals below.
    $names = @("cesium_ion_token", "cesium_ion_splat_token")
    $have = @($names | Where-Object { Test-Path -LiteralPath (Join-Path $TokenDir $_) -PathType Leaf })
    if ($have.Count -ne $names.Count) { throw ("{0} of the {1} token files are missing in {2}. Jake runs windows\Setup-TerrainRun.ps1 -PromptToken himself, or pass -NoTokens." -f ($names.Count - $have.Count), $names.Count, $TokenDir) }
    foreach ($n in $names) { Add-Extra (Join-Path $TokenDir $n) ("Tokens/" + $n) "tokens" $false }
    # The usage-stats key rides in the same part (Jake's decision: public, anybody could post fake stats). Opaque copy; absent = warn, the cabinet keeps the key it has.
    $statsKey = Join-Path $TokenDir "stats_key"
    if (Test-Path -LiteralPath $statsKey -PathType Leaf) { Add-Extra $statsKey "Tokens/stats_key" "tokens" $false } else { Say ("WARNING: no stats_key in {0}: this release carries no usage-stats key (a cabinet keeps the one it has)." -f $TokenDir) }
    foreach ($e in $EnvFile) {
      if (-not (Test-Path -LiteralPath $e -PathType Leaf)) { throw "-EnvFile: a given file does not exist" }
      $leaf = Split-Path -Leaf $e
      if ($leaf -notlike "*.env" -and $leaf -notlike ".env*") { $leaf += ".env" }
      if ($rels.ContainsKey(("tokens/" + $leaf).ToLowerInvariant())) { throw "-EnvFile: two files would get the same name in Tokens" }
      $rels[("tokens/" + $leaf).ToLowerInvariant()] = $true
      Add-Extra ([IO.Path]::GetFullPath($e)) ("Tokens/" + $leaf) "tokens" $false
    }
    foreach ($it in @($items | Where-Object { $_.Part -eq "tokens" })) { $tokenFiles++; $tokenBytes += $it.Size }
  } elseif ($EnvFile.Count -gt 0) { throw "-EnvFile and -NoTokens do not go together" }

  # ------------------------------------------------------------ hash, zip, cut
  Say ("hashing {0} files ..." -f @($items | Where-Object { $_.Listed }).Count)
  foreach ($it in $items) { if ($it.Listed) { $it.Sha256 = Get-ArcadeSha256 $it.Src } }

  $stored = @(".mp4", ".png", ".jpg", ".jpeg", ".webm", ".ogg", ".bk2", ".zip", ".gz", ".7z")
  $partDefs = @(
    @{ name = "core"; optional = $false; default = $true },
    @{ name = "paks"; optional = $false; default = $true },
    @{ name = "data"; optional = $false; default = $true },
    @{ name = "symbols"; optional = $true; default = $false },
    @{ name = "tokens"; optional = $true; default = $true })
  $parts = @(); $assetFiles = @()
  foreach ($def in $partDefs) {
    $mine = @($items | Where-Object { $_.Part -eq $def.name } | Sort-Object { $_.Rel })
    if ($mine.Count -eq 0) { continue }
    $zipName = "TerrainRunARCADE-{0}-{1}.zip" -f $Version, $def.name
    $zipPath = Join-Path $OutDir $zipName
    $bytes = 0L; foreach ($it in $mine) { $bytes += $it.Size }
    Say ("writing {0} ({1} files, {2:N1} MB) ..." -f $zipName, $mine.Count, ($bytes / 1MB))
    $fs = New-Object IO.FileStream($zipPath, [IO.FileMode]::Create, [IO.FileAccess]::ReadWrite, [IO.FileShare]::None)
    $zip = New-Object IO.Compression.ZipArchive($fs, [IO.Compression.ZipArchiveMode]::Create, $false)
    try {
      foreach ($it in $mine) {
        $level = [IO.Compression.CompressionLevel]::Optimal
        if ($stored -contains [IO.Path]::GetExtension($it.Rel).ToLowerInvariant()) { $level = [IO.Compression.CompressionLevel]::NoCompression }
        $entry = $zip.CreateEntry($it.Rel, $level)
        $entry.LastWriteTime = [DateTimeOffset](Get-Item -LiteralPath $it.Src).LastWriteTime
        $in = New-Object IO.FileStream($it.Src, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::Read)
        $out = $entry.Open()
        try { $in.CopyTo($out, 1048576) } finally { $out.Dispose(); $in.Dispose() }
      }
    } finally { $zip.Dispose(); $fs.Dispose() }
    $zipSize = (Get-Item -LiteralPath $zipPath).Length
    $zipSha = Get-ArcadeSha256 $zipPath
    $chunks = @()
    if ($zipSize -gt $MaxPartBytes) {
      $in = [IO.File]::OpenRead($zipPath)
      try {
        $buf = New-Object byte[] 1048576
        $n = 0
        while ($in.Position -lt $zipSize) {
          $n++
          $chunkName = "{0}.{1:d3}" -f $zipName, $n
          $out = New-Object IO.FileStream((Join-Path $OutDir $chunkName), [IO.FileMode]::Create, [IO.FileAccess]::Write, [IO.FileShare]::None)
          $left = $MaxPartBytes
          try { while ($left -gt 0) { $got = $in.Read($buf, 0, [int][Math]::Min([long]$buf.Length, $left)); if ($got -le 0) { break }; $out.Write($buf, 0, $got); $left -= $got } } finally { $out.Dispose() }
          $chunks += , ([ordered]@{ file = $chunkName; size = [long](Get-Item -LiteralPath (Join-Path $OutDir $chunkName)).Length; sha256 = (Get-ArcadeSha256 (Join-Path $OutDir $chunkName)) })
          $assetFiles += $chunkName
        }
      } finally { $in.Dispose() }
      [IO.File]::Delete($zipPath)
    } else { $assetFiles += $zipName }
    $parts += , ([ordered]@{ name = $def.name; optional = $def.optional; default = $def.default; file = $zipName; size = [long]$zipSize; sha256 = $zipSha; files = $mine.Count; bytes = [long]$bytes; chunks = $chunks })
  }

  # ------------------------------------------------------------ version.json, sums, feed, notes
  $head = Invoke-GitText "rev-parse HEAD"
  $branch = Invoke-GitText "rev-parse --abbrev-ref HEAD"
  $dirty = Invoke-GitText "status --porcelain --untracked-files=no"
  $commit = ""; if ($head.Code -eq 0) { $commit = $head.Out }
  $roots = @{}
  foreach ($it in $items) {
    $seg = $it.Rel.Split("/")
    if ($seg[0] -ieq "GroundTruth" -and $seg.Count -gt 1) { $roots["GroundTruth/" + $seg[1]] = $true } else { $roots[$seg[0]] = $true }
  }
  $roots["version.json"] = $true
  $payload = 0L; foreach ($p in $parts) { if ($p.default) { $payload += $p.bytes } }
  $fileRows = @()
  foreach ($it in @($items | Where-Object { $_.Listed } | Sort-Object { $_.Rel })) { $fileRows += , ([ordered]@{ path = $it.Rel; size = $it.Size; sha256 = $it.Sha256; part = $it.Part }) }
  $built = [DateTime]::UtcNow.ToString("yyyy-MM-ddTHH:mm:ssZ")
  $manifest = [ordered]@{
    schema = 1; product = "TerrainRunARCADE"; tag = $Version; built_utc = $built
    commit = $commit; branch = $(if ($branch.Code -eq 0) { $branch.Out } else { "" }); dirty = [bool]($dirty.Code -eq 0 -and $dirty.Out)
    exe = "TerrainRunARCADE.exe"; game_exe = "GroundTruth/Binaries/Win64/TerrainRunARCADE.exe"; launcher = "Launcher/arcade_launch_win.ps1"
    package_bytes = [long]$packageBytes; payload_bytes = [long]$payload
    roots = @($roots.Keys | Sort-Object); parts = $parts; files = $fileRows
  }
  Write-ArcadeJson (Join-Path $OutDir "version.json") $manifest
  $assetFiles += "version.json"
  if (Test-Path -LiteralPath $InstallScript -PathType Leaf) { Copy-Item -LiteralPath $InstallScript -Destination (Join-Path $OutDir "Install-Arcade.ps1"); $assetFiles += "Install-Arcade.ps1" }
  Copy-Item -LiteralPath $UpdaterScript -Destination (Join-Path $OutDir "arcade_updater_win.ps1"); $assetFiles += "arcade_updater_win.ps1"

  # Release notes: the commit subjects since the last arcade tag (or since the branch left main).
  $last = Invoke-GitText "describe --tags --abbrev=0 --match arcade-*"
  $range = "-30"
  if ($last.Code -eq 0 -and $last.Out) { $range = $last.Out + "..HEAD" }
  else { $base = Invoke-GitText "merge-base main HEAD"; if ($base.Code -eq 0 -and $base.Out -and $base.Out -ne $commit) { $range = $base.Out + "..HEAD" } }
  $log = Invoke-GitText ("log --no-merges --pretty=format:%s " + $range)
  $subjects = @()
  if ($log.Code -eq 0 -and $log.Out) { $subjects = @($log.Out -split "`r?`n" | ForEach-Object { $_.Trim() } | Where-Object { $_ -and $_ -notmatch '(?i)itsec|token' }) }
  $notes = @("# Terrain Run ARCADE $Version", "", ("Built {0} UTC{1}." -f $built.Replace("T", " ").TrimEnd("Z"), $(if ($commit) { " from commit " + $commit.Substring(0, 7) } else { "" })), "")
  if ($NextNotes) { $notes += @($NextNotes -split "\r?\n"); $notes += "" }   # the hand-written list (Docs\GroundTruth\release_notes\next.md)
  else {
    $notes += @("## Changes", "")
    if ($subjects.Count -gt 0) { foreach ($s in $subjects) { $notes += ("- " + $s) } } else { $notes += "- (no commit subjects found for this range: write the list by hand)" }
  }
  $notes += @("", "## Install", "", 'On the cabinet PC download `Install-Arcade.ps1` from this release and run it in PowerShell:', "",
              "    powershell -NoProfile -ExecutionPolicy Bypass -File Install-Arcade.ps1", "",
              "A cabinet that is already installed updates itself overnight (22:00 to 06:00 US Eastern, only while nobody is playing).", "")
  [IO.File]::WriteAllText((Join-Path $OutDir "release_notes.md"), ($notes -join "`r`n"), (New-Object Text.UTF8Encoding($false)))
  $assetFiles += "release_notes.md"   # also an asset: a cabinet's updater saves it beside the installed version and shows it in the game's Settings screen

  $sums = @(); $assetBytes = 0L; $feedAssets = @()
  foreach ($a in $assetFiles) {
    $full = Join-Path $OutDir $a
    $len = [long](Get-Item -LiteralPath $full).Length
    $sums += ("{0}  {1}" -f (Get-ArcadeSha256 $full), $a)
    $assetBytes += $len
    $feedAssets += , ([ordered]@{ name = $a; size = $len; browser_download_url = $a })
  }
  [IO.File]::WriteAllText((Join-Path $OutDir "SHA256SUMS.txt"), (($sums -join "`n") + "`n"), (New-Object Text.ASCIIEncoding))
  $assetFiles += "SHA256SUMS.txt"
  # latest.json makes this folder a local feed (Install-Arcade.ps1 -Feed <folder>, a USB stick, the tests). It is not uploaded.
  Write-ArcadeJson (Join-Path $OutDir "latest.json") ([ordered]@{ tag_name = $Version; name = "Terrain Run ARCADE $Version"; draft = $false; prerelease = $false; published_at = $built; assets = $feedAssets })

  # ------------------------------------------------------------ the summary
  Write-Host ""
  Write-Host ("RELEASE {0}  ->  {1}" -f $Version, $OutDir)
  Write-Host ("  package: {0:N0} bytes ({1:N2} GiB); left out (Saved, tile cache{2}): {3} files, {4:N1} MB" -f $packageBytes, ($packageBytes / 1GB), $(if ($NoSymbols) { ", symbols" } else { "" }), $skipped, ($skippedBytes / 1MB))
  foreach ($p in $parts) {
    $cut = ""; if (@($p.chunks).Count -gt 0) { $cut = "  in {0} pieces" -f @($p.chunks).Count }
    $kind = "required"; if ($p.optional -and $p.default) { $kind = "optional" } elseif ($p.optional) { $kind = "optional, not installed by default" }
    Write-Host ("  {0,-8} {1,5} files  {2,9:N1} MB  ->  {3,8:N1} MB zip{4}  ({5})" -f $p.name, $p.files, ($p.bytes / 1MB), ($p.size / 1MB), $cut, $kind)
  }
  if (-not $NoTokens) { Write-Host ("  Tokens: {0} file(s), {1} bytes, copied unread into the tokens part." -f $tokenFiles, $tokenBytes) } else { Write-Host "  Tokens: none (-NoTokens). A cabinet keeps the tokens it already has." }
  Write-Host ("  music: {0} WAV file(s) and LICENSES.md are in the data part." -f $music.Count)
  Write-Host ("  commit {0}{1}; upload size {2:N1} MB in {3} files; largest asset {4:N1} MB (limit {5:N1} MB); took {6:N0} s" -f $(if ($commit) { $commit.Substring(0, 7) } else { "unknown" }), $(if ($manifest.dirty) { " + uncommitted changes" } else { "" }),
      ($assetBytes / 1MB), $assetFiles.Count, ((@($assetFiles | ForEach-Object { (Get-Item -LiteralPath (Join-Path $OutDir $_)).Length }) | Measure-Object -Maximum).Maximum / 1MB), ($MaxPartBytes / 1MB), $sw.Elapsed.TotalSeconds)
  if ($manifest.dirty) { Write-Host "  NOTE: the working tree has uncommitted changes; version.json says dirty = true." }
  if (-not $NoTokens) { Write-Host "  NOTE: the tokens zip in a PUBLIC release can be read by anybody. Leave that one file out of the upload to keep the tokens private." }
  Write-Host ""
  Write-Host "To publish (not run by this script):"
  Write-Host ("  cd `"{0}`"" -f $OutDir)
  Write-Host ("  gh release create {0} --repo Jastman/TerrainRun --title `"Terrain Run ARCADE {0}`" --notes-file release_notes.md {1}" -f $Version, (($assetFiles | ForEach-Object { '"' + $_ + '"' }) -join " "))
}
finally {
  foreach ($m in $locks) { try { $m.ReleaseMutex() } catch { }; $m.Dispose() }
}
