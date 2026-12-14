<#
  TERRAIN RUN ARCADE: import the Free Fly place music. Drop one file per place, named <place_id>.<mp3|wav|flac|ogg|m4a>, into
      Unreal\GroundTruth\Content\GroundTruthData\Audio\music\freefly_incoming\
  fill freefly_incoming\licences.csv (the first run writes a template), then run:
      powershell -NoProfile -ExecutionPolicy Bypass -File windows\Import-FreeFlyMusic.ps1

  Per file: two-pass loudnorm to -16 LUFS with a -1.5 dB true-peak limit, silence trimmed at both ends, stereo 44.1 kHz Ogg Vorbis (-q 6), written to music\freefly\<id>.ogg.
  The track being replaced is kept once in music\freefly_cc0\. A track with no licences.csv row is refused (nothing unlicensed ships). Places with no file keep their current track and are listed.
  The licence rows of imported tracks are appended to Audio\LICENSES.md. The game blends the last 4 s of a track into its start at run time, so the file only needs a loopable ending:
  this script warns when the last 3 s are much louder or quieter than the first 3 s, or when a track is not 60 to 180 s.
  Place ids come from Arcade\GTArcadeFreeFlyMusic.h. Nothing is downloaded and the game is not touched. Test with: -In <dummy folder> -OutRoot <temp folder> -LicensesMd <temp file>.
#>
param(
  [string]$Root = "C:\TerrainRun-Arcade",
  [string]$In = "",
  [string]$OutRoot = "",
  [string]$Licences = "",
  [string]$LicensesMd = "",
  [int]$QualityQ = 6,
  [switch]$DryRun
)
$ErrorActionPreference = "Continue"   # ffmpeg writes progress to stderr; failures are checked by exit code and by the output files
$audio = Join-Path $Root "Unreal\GroundTruth\Content\GroundTruthData\Audio"
if (-not $In) { $In = Join-Path $audio "music\freefly_incoming" }
if (-not $OutRoot) { $OutRoot = Join-Path $audio "music" }
if (-not $Licences) { $Licences = Join-Path $In "licences.csv" }
if (-not $LicensesMd) { $LicensesMd = Join-Path $audio "LICENSES.md" }
$header = Join-Path $Root "Unreal\GroundTruth\Source\GroundTruth\Arcade\GTArcadeFreeFlyMusic.h"
$exts = @(".mp3", ".wav", ".flac", ".ogg", ".m4a")

foreach ($t in @("ffmpeg", "ffprobe")) { if (-not (Get-Command $t -ErrorAction SilentlyContinue)) { throw "$t is not on PATH" } }
$ids = @([regex]::Matches((Get-Content -LiteralPath $header -Raw), '\{"([a-z_]+)",\s*"music/freefly/') | ForEach-Object { $_.Groups[1].Value })
if ($ids.Count -lt 1) { throw "no place ids found in $header" }

New-Item -ItemType Directory -Force -Path $In | Out-Null
if (-not (Test-Path -LiteralPath $Licences)) {
  $rows = @("id,title,author_or_generation_id,source,url,licence_terms,date") + ($ids | ForEach-Object { "$_,,,,,," })
  Set-Content -LiteralPath $Licences -Value $rows -Encoding UTF8
  Write-Host "Wrote a licences.csv template: $Licences (fill one row per track; quote fields that contain commas)."
}
$lic = @{}
foreach ($r in @(Import-Csv -LiteralPath $Licences)) { if ($r.id) { $lic[$r.id.Trim()] = $r } }

$files = @{}
foreach ($f in Get-ChildItem -LiteralPath $In -File) {
  if ($exts -notcontains $f.Extension.ToLowerInvariant()) { continue }
  $id = [IO.Path]::GetFileNameWithoutExtension($f.Name).ToLowerInvariant()
  if ($ids -notcontains $id) { Write-Host "SKIP $($f.Name): '$id' is not a Free Fly place id"; continue }
  if ($files.ContainsKey($id)) { throw "two files for $id ($($files[$id].Name) and $($f.Name))" }
  $files[$id] = $f
}

$outDir = Join-Path $OutRoot "freefly"; $keepDir = Join-Path $OutRoot "freefly_cc0"
if (-not $DryRun) { New-Item -ItemType Directory -Force -Path $outDir, $keepDir | Out-Null }
$done = @(); $missing = @(); $refused = @(); $mdRows = @()
function Mean([string]$Path, [double]$Ss, [double]$T) {
  $o = & ffmpeg -hide_banner -ss $Ss -t $T -i $Path -af volumedetect -f null - 2>&1 | Out-String
  if ($o -match 'mean_volume:\s*(-?[\d.]+) dB') { return [double]$Matches[1] } else { return -91.0 }
}
foreach ($id in $ids) {
  if (-not $files.ContainsKey($id)) { $missing += $id; continue }
  $src = $files[$id].FullName
  $row = $lic[$id]
  if (-not $row -or -not $row.source -or -not $row.licence_terms -or -not $row.url) { $refused += "$id (no complete row in licences.csv: source, url, licence_terms)"; continue }
  $dur = [double](& ffprobe -v error -show_entries format=duration -of csv=p=0 $src)
  if ($dur -lt 60 -or $dur -gt 180) { Write-Host ("WARN {0}: {1:N0} s (wanted 60 to 180 s)" -f $id, $dur) }
  $trim = "silenceremove=start_periods=1:start_threshold=-55dB:start_silence=0.05,areverse,silenceremove=start_periods=1:start_threshold=-55dB:start_silence=0.05,areverse"
  $pass1 = & ffmpeg -hide_banner -i $src -af "$trim,loudnorm=I=-16:TP=-1.5:LRA=11:print_format=json" -f null - 2>&1 | Out-String
  if ($pass1 -notmatch '(?s)(\{[^{}]*"input_i"[^{}]*\})') { $refused += "$id (could not read the file with ffmpeg)"; continue }
  $j = $Matches[1] | ConvertFrom-Json
  $af = "$trim,loudnorm=I=-16:TP=-1.5:LRA=11:measured_I=$($j.input_i):measured_TP=$($j.input_tp):measured_LRA=$($j.input_lra):measured_thresh=$($j.input_thresh):offset=$($j.target_offset):linear=true,aresample=44100"
  $dst = Join-Path $outDir "$id.ogg"
  $tmp = Join-Path $outDir "$id.importing.ogg"
  if ($DryRun) { Write-Host "DRY $id <- $($files[$id].Name)"; $done += $id; continue }
  & ffmpeg -y -hide_banner -loglevel error -i $src -af $af -ac 2 -ar 44100 -c:a libvorbis -q:a $QualityQ $tmp
  if ($LASTEXITCODE -ne 0 -or -not (Test-Path $tmp)) { $refused += "$id (encode failed)"; continue }
  $ol = & ffmpeg -hide_banner -i $tmp -af "ebur128=peak=true" -f null - 2>&1 | Out-String
  $I = [regex]::Matches($ol, 'I:\s+(-?[\d.]+) LUFS') | Select-Object -Last 1; $P = [regex]::Matches($ol, 'Peak:\s+(-?[\d.]+) dBFS') | Select-Object -Last 1
  $newDur = [double](& ffprobe -v error -show_entries format=duration -of csv=p=0 $tmp)
  $head = Mean $tmp 0 3; $tail = Mean $tmp ([Math]::Max(0, $newDur - 3)) 3
  if ([Math]::Abs($head - $tail) -gt 6) { Write-Host ("WARN {0}: the last 3 s ({1:N1} dB) and the first 3 s ({2:N1} dB) differ by more than 6 dB: it may not loop cleanly (the game blends the seam over 4 s)" -f $id, $tail, $head) }
  if ($P -and [double]$P.Groups[1].Value -gt -1.0) { Write-Host "WARN ${id}: peak $($P.Groups[1].Value) dBFS" }
  if ((Test-Path $dst) -and -not (Test-Path (Join-Path $keepDir "$id.ogg"))) { Copy-Item -LiteralPath $dst -Destination (Join-Path $keepDir "$id.ogg") }
  Move-Item -LiteralPath $tmp -Destination $dst -Force
  $kb = [int]((Get-Item $dst).Length / 1024)
  Write-Host ("OK   {0}: {1:N0} s, {2} LUFS, peak {3} dBFS, {4} KB" -f $id, $newDur, $I.Groups[1].Value, $P.Groups[1].Value, $kb)
  $done += $id
  $cells = @($row.source, $row.title, $row.author_or_generation_id, $row.url, $row.licence_terms) | ForEach-Object { ([string]$_) -replace '\|', '/' }
  $mdRows += ('| music/freefly/{0}.ogg ({1} KB) | {2}: "{3}" by {4}, {5}; imported {6} | {7} | OK (replaces the CC0 track; the CC0 row above no longer applies) |' -f $id, $kb, $cells[0], $cells[1], $cells[2], $cells[3], (Get-Date -Format 'yyyy-MM-dd'), $cells[4])
}
if ($mdRows.Count -gt 0 -and -not $DryRun) {
  $block = "`n`n## Free Fly place music, imported $(Get-Date -Format 'yyyy-MM-dd')`n`n| File | Source | Licence | Status |`n|---|---|---|---|`n" + ($mdRows -join "`n") + "`n"
  Add-Content -LiteralPath $LicensesMd -Value $block -Encoding UTF8
}
Write-Host ""
Write-Host ("Imported: {0}" -f ($(if ($done.Count) { $done -join ", " } else { "none" })))
if ($refused.Count) { Write-Host "NOT imported:"; $refused | ForEach-Object { Write-Host "  $_" } }
if ($missing.Count) { Write-Host ("No file yet (the current track stays): {0}" -f ($missing -join ", ")) }
if ($refused.Count) { exit 2 }
