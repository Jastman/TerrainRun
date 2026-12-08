<#
.SYNOPSIS
  Turns the cabinet's usage statistics into a public-friendly Markdown summary and a CSV.
.DESCRIPTION
  Reads stats_arcade.json and stats_arcade_daily.tsv from the arcade's Saved\GroundTruth\Arcade folder and writes arcade_stats_<date>.md and arcade_stats_<date>.csv to -OutDir.
  Default source: the packaged game on this PC; -Install <path> reads an installed cabinet instead (its folder, e.g. C:\TerrainRunARCADE).
  -Since yyyy-mm-dd adds a "since" section from the daily history (hours, km, tiles, sessions on and after that date), for a quarterly post.
  The files hold counts only: no names, initials or scores.
#>
param(
  [string]$Since = "",
  [string]$Install = "",
  [string]$OutDir = "",
  [string]$RepoRoot = ""
)
$ErrorActionPreference = "Stop"
if (-not $RepoRoot) { $RepoRoot = Split-Path -Parent $PSScriptRoot }
if ($Since -and $Since -notmatch '^\d{4}-\d{2}-\d{2}$') { throw "-Since must look like 2026-09-01" }

if ($Install) { $dir = Join-Path $Install "GroundTruth\Saved\GroundTruth\Arcade" }
else { $dir = "C:\TerrainRun-Arcade\Saved\Packaged\TerrainRun-ARCADE\Windows\GroundTruth\Saved\GroundTruth\Arcade" }
$jsonPath = Join-Path $dir "stats_arcade.json"
$tsvPath = Join-Path $dir "stats_arcade_daily.tsv"
if (-not (Test-Path -LiteralPath $jsonPath)) { throw "no stats file at $jsonPath (the cabinet has not flown yet, or the path is wrong)" }
if (-not $OutDir) { $OutDir = Join-Path $RepoRoot "Saved\ArcadeStats" }
New-Item -ItemType Directory -Force $OutDir | Out-Null

try { $s = Get-Content -LiteralPath $jsonPath -Raw | ConvertFrom-Json } catch { throw "stats_arcade.json is not readable: $($_.Exception.Message)" }
function N($v) { if ($null -eq $v) { return 0.0 } return [double]$v }
function Top($obj) {
  if ($null -eq $obj) { return @() }
  @($obj.PSObject.Properties | Sort-Object -Property @{Expression = { [double]$_.Value }; Descending = $true }, Name)
}
function Fmt($v, $d = 0) { return ([double]$v).ToString("N$d", [Globalization.CultureInfo]::InvariantCulture) }
function HourText([int]$h) { $t = if ($h % 12 -eq 0) { 12 } else { $h % 12 }; return "$t " + $(if ($h -lt 12) { "AM" } else { "PM" }) }

$hours = (N $s.flightSeconds) / 3600.0
$km = N $s.km
$laps = $km / 40075.0
$places = Top $s.location
$planes = Top $s.aircraft
$hrs = Top $s.hour

$date = Get-Date -Format "yyyy-MM-dd"
$md = New-Object System.Collections.Generic.List[string]
$md.Add("# Terrain Run ARCADE: fun facts ($date)")
$md.Add("")
$md.Add("Since the cabinet went live, visitors have:")
$md.Add("")
$md.Add("- played **$(Fmt $s.sessions) sessions** and **$(Fmt $s.flights) flights**")
$md.Add("- flown for **$(Fmt $hours 1) hours**, covering **$(Fmt $km) km**" + $(if ($laps -ge 0.01) { ", the equivalent of **$(Fmt $laps 2) times around the Earth**" } else { "" }))
$md.Add("- watched **$(Fmt $s.tiles) 3D tiles** stream onto the screen")
$md.Add("- flown through **$(Fmt $s.gates) gates**, crashed **$(Fmt $s.crashes) times**, and earned **$(Fmt $s.aceRuns) ACE runs** and **$(Fmt $s.unlocks) ANTIPODE unlocks**")
if ((N $s.topMach) -gt 0) { $md.Add("- reached a top speed of **Mach $(Fmt $s.topMach 1)**") }
if ($places.Count -gt 0) { $md.Add("- most popular place to fly: **$($places[0].Name)** ($(Fmt $places[0].Value) flights)") }
if ($planes.Count -gt 0) { $md.Add("- most popular aircraft: **$($planes[0].Name)** ($(Fmt $planes[0].Value) flights)") }
if ($hrs.Count -gt 0) { $md.Add("- busiest hour of the day: **$(HourText ([int]$hrs[0].Name))**") }

if ($places.Count -gt 1) {
  $md.Add(""); $md.Add("## Places"); $md.Add("")
  $md.Add("| Place | Flights |"); $md.Add("|---|---:|")
  foreach ($p in ($places | Select-Object -First 10)) { $md.Add("| $($p.Name) | $(Fmt $p.Value) |") }
}
if ($planes.Count -gt 1) {
  $md.Add(""); $md.Add("## Aircraft"); $md.Add("")
  $md.Add("| Aircraft | Flights |"); $md.Add("|---|---:|")
  foreach ($p in $planes) { $md.Add("| $($p.Name) | $(Fmt $p.Value) |") }
}

$sinceRows = @()
if ($Since -and (Test-Path -LiteralPath $tsvPath)) {
  $sinceRows = @(Import-Csv -LiteralPath $tsvPath -Delimiter "`t" | Where-Object { $_.date -ge $Since })
  $secs = 0.0; $k = 0.0; $t = 0.0; $ses = 0.0
  foreach ($r in $sinceRows) { $secs += [double]$r.flight_seconds; $k += [double]$r.km; $t += [double]$r.tiles; $ses += [double]$r.sessions }
  $md.Add(""); $md.Add("## Since $Since"); $md.Add("")
  $md.Add("- **$(Fmt $ses) sessions**, **$(Fmt ($secs / 3600.0) 1) hours** in the air, **$(Fmt $k) km** ($(Fmt ($k / 40075.0) 2) times around the Earth), **$(Fmt $t) 3D tiles**")
} elseif ($Since) {
  $md.Add(""); $md.Add("(No daily history file, so no figures for the period since $Since.)")
}
$md.Add("")
$md.Add("_3D tiles counted: each Cesium tile that newly appeared on screen during a flight; a tile that leaves the view and returns counts again. Counts only: no names or scores are kept._")

$mdPath = Join-Path $OutDir "arcade_stats_$date.md"
$csvPath = Join-Path $OutDir "arcade_stats_$date.csv"
Set-Content -LiteralPath $mdPath -Value $md -Encoding UTF8

$csv = New-Object System.Collections.Generic.List[string]
$csv.Add("category,key,value")
foreach ($pair in @(@("flight_hours", (Fmt $hours 2)), @("km", (Fmt $km 1)), @("earth_laps", (Fmt $laps 3)), @("tiles", [string][int64](N $s.tiles)), @("sessions", [string][int64](N $s.sessions)),
    @("flights", [string][int64](N $s.flights)), @("gates", [string][int64](N $s.gates)), @("crashes", [string][int64](N $s.crashes)), @("ace_runs", [string][int64](N $s.aceRuns)),
    @("antipode_unlocks", [string][int64](N $s.unlocks)), @("top_mach", (Fmt $s.topMach 2)))) {
  $csv.Add("total,$($pair[0]),$($pair[1] -replace ',', '')")
}
foreach ($g in @(@("location", $places), @("aircraft", $planes), @("hour_of_day", $hrs), @("mode", (Top $s.mode)))) {
  foreach ($p in $g[1]) { $csv.Add(("{0},`"{1}`",{2}" -f $g[0], ($p.Name -replace '"', '""'), [int64]$p.Value)) }
}
if ($Since) { foreach ($r in $sinceRows) { $csv.Add("daily,$($r.date),$($r.flight_seconds) s / $($r.km) km / $($r.tiles) tiles / $($r.sessions) sessions") } }
Set-Content -LiteralPath $csvPath -Value $csv -Encoding UTF8

Write-Host "Read $jsonPath"
Write-Host "Wrote $mdPath"
Write-Host "Wrote $csvPath"
