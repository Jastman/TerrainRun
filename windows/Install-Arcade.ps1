<#
  TERRAIN RUN ARCADE: first install on a cabinet PC. Notes: Docs\GroundTruth\ARCADE_RELEASE.md.

      powershell -NoProfile -ExecutionPolicy Bypass -File Install-Arcade.ps1                      (the newest release from github.com/Jastman/TerrainRun)
      powershell -NoProfile -ExecutionPolicy Bypass -File Install-Arcade.ps1 -Feed E:\arcade-2026.12.07-1      (from a release folder, no network)

  Downloads the release, checks every file against its SHA-256, unpacks it to -InstallRoot (default C:\TerrainRunARCADE) and puts a shortcut
  "Terrain Run ARCADE" with the arcade icon on the Desktop. Run it again later and it only installs something newer (-Reinstall forces it).
  Nothing starts with Windows unless -Startup is given: that adds the same shortcut to this user's Startup folder (delete the shortcut to undo it).
  -Symbols also installs the .pdb files (about 0.6 GB, only useful for reading a crash). -Tag installs one named release instead of the newest.
  After this, the cabinet keeps itself up to date overnight through the launcher.

  The usage-stats key is NOT in the public release. Give it once here: -PromptStatsKey asks for it with hidden input, -StatsKeyFile <path> copies a file that holds it (as opaque
  bytes). Either writes %USERPROFILE%\.config\groundtruth\stats_key (-ConfigDir for another folder); the game reads it from there, the updater never touches it. The key is never
  printed, logged or passed on a command line. Without it the cabinet plays normally and Settings shows STATS: NO KEY.
#>
param(
  [string]$InstallRoot = "C:\TerrainRunARCADE",
  [string]$Feed = "",
  [string]$Tag = "",
  [switch]$Symbols,
  [switch]$Startup,
  [switch]$NoShortcut,
  [switch]$Reinstall,
  [string]$DesktopDir = "",
  [string]$StartupDir = "",
  [switch]$PromptStatsKey,
  [string]$StatsKeyFile = "",
  [string]$ConfigDir = ""
)
$ErrorActionPreference = "Stop"
$Repo = "Jastman/TerrainRun"
$InstallRoot = [IO.Path]::GetFullPath($InstallRoot).TrimEnd("\")
if ($InstallRoot.Length -gt 80) { throw "the install folder path is too long ($($InstallRoot.Length) characters): pick one of 80 or fewer, the game has long file names" }

# The updater script holds every function this needs. Take the one beside the release being installed; fetch it from the release as a last resort.
$candidates = @()
if ($Feed) { $Feed = [IO.Path]::GetFullPath($Feed); $candidates += (Join-Path $Feed "arcade_updater_win.ps1") }
$candidates += (Join-Path $PSScriptRoot "arcade_updater_win.ps1")
$candidates += (Join-Path $PSScriptRoot "..\Unreal\GroundTruth\Scripts\arcade_updater_win.ps1")
$updater = $candidates | Where-Object { Test-Path -LiteralPath $_ -PathType Leaf } | Select-Object -First 1
if (-not $updater) {
  if ($Feed) { throw "no arcade_updater_win.ps1 in $Feed" }
  Write-Host "Fetching the updater script from the newest release of github.com/$Repo ..."
  [Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12
  $wc = New-Object Net.WebClient
  $wc.Headers["User-Agent"] = "release-updater/1"
  $releases = @((ConvertFrom-Json ($wc.DownloadString("https://api.github.com/repos/$Repo/releases?per_page=30"))) | ForEach-Object { $_ })
  $pick = $null; $pickKey = ""
  foreach ($r in $releases) {
    $m = [regex]::Match([string]$r.tag_name, '^arcade-(\d{4})\.(\d{2})\.(\d{2})-(\d+)$')
    if ($r.draft -or $r.prerelease -or -not $m.Success) { continue }
    $key = $m.Groups[1].Value + $m.Groups[2].Value + $m.Groups[3].Value + $m.Groups[4].Value.PadLeft(9, "0")   # sorts like the date and the number
    if ($Tag) { if ($r.tag_name -eq $Tag) { $pick = $r } } elseif (-not $pick -or [string]::CompareOrdinal($key, $pickKey) -gt 0) { $pick = $r; $pickKey = $key }
  }
  if (-not $pick) { throw "no arcade release was found on github.com/$Repo" }
  $asset = @($pick.assets | Where-Object { $_.name -eq "arcade_updater_win.ps1" }) | Select-Object -First 1
  if (-not $asset) { throw "release $($pick.tag_name) carries no arcade_updater_win.ps1" }
  $tmp = Join-Path ([IO.Path]::GetTempPath()) ("TerrainRunARCADE-install-" + $PID)
  [void][IO.Directory]::CreateDirectory($tmp)
  $updater = Join-Path $tmp "arcade_updater_win.ps1"
  $wc.Headers["User-Agent"] = "release-updater/1"
  $wc.DownloadFile([string]$asset.browser_download_url, $updater)
  if (-not $Tag) { $Tag = [string]$pick.tag_name }
}
. $updater

$optional = @(); if ($Symbols) { $optional += "symbols" }
$before = Get-InstalledVersion $InstallRoot
Write-Host ("Installing Terrain Run ARCADE to {0} from {1} ..." -f $InstallRoot, $(if ($Feed) { $Feed } else { "github.com/" + $Repo }))
$env:ARCADE_UPDATER_ECHO = "1"
$tagDone = Install-ArcadeRelease -InstallRoot $InstallRoot -Feed $Feed -Repo $Repo -Tag $Tag -Optional $optional -Reinstall:$Reinstall
$now = Get-InstalledVersion $InstallRoot
if (-not $now) { throw "the install did not complete: no version.json in $InstallRoot" }
if ($tagDone) { Write-Host ("Installed {0}{1}." -f $now.tag, $(if ($before) { " (was " + $before.tag + ")" } else { "" })) } else { Write-Host ("Already installed: {0}. Nothing newer was found (-Reinstall installs it again)." -f $now.tag) }

# The Cesium ion token: the release's Tokens part carries it; the game also reads GroundTruth\Config\Private\cesium_ion_token.txt when started without the launcher. Only states are printed.
$tokState = if ($ConfigDir) { Sync-ArcadeGameToken -InstallRoot $InstallRoot -ProfileDir $ConfigDir } else { Sync-ArcadeGameToken -InstallRoot $InstallRoot }
$tokBundled = Join-Path $InstallRoot "Tokens\cesium_ion_token"
$tokBytes = if (Test-Path -LiteralPath $tokBundled -PathType Leaf) { (Get-Item -LiteralPath $tokBundled).Length } else { 0 }
if ($tokState -eq "bundled" -or $tokState -eq "profile" -or $tokState -eq "kept") { Write-Host ("Cesium ion token: in place for the game ({0}, {1} bytes in Tokens)." -f $tokState, $tokBytes) }
else { Write-Host "WARNING: no Cesium ion token was installed (the release's tokens part is missing or empty). Terrain will NOT stream: only ocean, no obstacles. Copy the token file cesium_ion_token into $InstallRoot\Tokens and run this script again with -Reinstall, or run windows\Setup-TerrainRun.ps1 -PromptToken." -ForegroundColor Yellow }

function New-ArcadeShortcut {
  param([string]$Dir)
  [void][IO.Directory]::CreateDirectory($Dir)
  $lnk = Join-Path $Dir "Terrain Run ARCADE.lnk"
  $launcher = Join-Path $InstallRoot "Launcher\arcade_launch_win.ps1"
  $shell = New-Object -ComObject WScript.Shell
  $s = $shell.CreateShortcut($lnk)
  if (Test-Path -LiteralPath $launcher -PathType Leaf) {
    $s.TargetPath = Join-Path $env:SystemRoot "System32\WindowsPowerShell\v1.0\powershell.exe"
    $s.Arguments = '-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File "' + $launcher + '"'
    $s.WindowStyle = 7
  } else {
    Write-Host "NOTE: this release has no launcher script: the shortcut starts the game directly, and the game will not update itself."
    $s.TargetPath = Join-Path $InstallRoot "TerrainRunARCADE.exe"
  }
  $s.WorkingDirectory = $InstallRoot
  $icon = Join-Path $InstallRoot "Icon\TerrainRunARCADE.ico"
  if (Test-Path -LiteralPath $icon -PathType Leaf) { $s.IconLocation = $icon + ",0" } else { $s.IconLocation = (Join-Path $InstallRoot "TerrainRunARCADE.exe") + ",0" }
  $s.Description = "Terrain Run ARCADE"
  $s.Save()
  return $lnk
}
if (-not $NoShortcut) {
  if (-not $DesktopDir) { $DesktopDir = [Environment]::GetFolderPath("Desktop") }
  Write-Host ("Shortcut: " + (New-ArcadeShortcut $DesktopDir))
}
if ($Startup) {
  if (-not $StartupDir) { $StartupDir = [Environment]::GetFolderPath("Startup") }
  Write-Host ("Starts when this user signs in: " + (New-ArcadeShortcut $StartupDir) + "  (delete that shortcut to stop it)")
}

# The usage-stats key: kept outside the install and outside the release (see the header). Never echoed.
if ($PromptStatsKey -or $StatsKeyFile) {
  if (-not $ConfigDir) { $ConfigDir = Join-Path $env:USERPROFILE ".config\groundtruth" }
  $keyTarget = Join-Path $ConfigDir "stats_key"
  [void][IO.Directory]::CreateDirectory($ConfigDir)
  if ($StatsKeyFile) {
    if (-not (Test-Path -LiteralPath $StatsKeyFile -PathType Leaf)) { throw "-StatsKeyFile: no such file" }
    [IO.File]::WriteAllBytes($keyTarget, [IO.File]::ReadAllBytes($StatsKeyFile))
  } else {
    $secure = Read-Host -Prompt "Usage-stats key (hidden)" -AsSecureString
    $bstr = [Runtime.InteropServices.Marshal]::SecureStringToBSTR($secure)
    try { $plain = [Runtime.InteropServices.Marshal]::PtrToStringBSTR($bstr) } finally { [Runtime.InteropServices.Marshal]::ZeroFreeBSTR($bstr) }
    if (-not $plain -or -not $plain.Trim()) { throw "no key entered; nothing written" }
    [IO.File]::WriteAllText($keyTarget, $plain.Trim() + "`n")
    $plain = $null
  }
  Write-Host ("Usage-stats key saved to " + $keyTarget + " (not shown).")
}

$vc = $null
try { $vc = Get-ItemProperty -LiteralPath "HKLM:\SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\x64" -ErrorAction Stop } catch { }
if (-not $vc -or $vc.Installed -ne 1) { Write-Host "NOTE: the Microsoft Visual C++ 2015-2022 x64 runtime was not found. Install it once (https://aka.ms/vs/17/release/vc_redist.x64.exe) or the game will not start." }
Write-Host "Done. Start the game with the 'Terrain Run ARCADE' shortcut. Updates arrive by themselves between 22:00 and 06:00 US Eastern while nobody is playing."
