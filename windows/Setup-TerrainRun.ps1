<#
  Terrain Run (Windows): one-time machine check. Run from inside the cloned repo.
  UNVERIFIED: written on a Mac and never run on Windows.

  powershell -ExecutionPolicy Bypass -File windows\Setup-TerrainRun.ps1 [-PromptToken]

  Checks (and reports; it installs nothing and changes no system setting): git + git-lfs, Unreal 5.8.x, Visual Studio C++ workload,
  Windows long paths, free disk, that the LFS files are real files (not pointers), and the Cesium ion token.
  -PromptToken asks for your Cesium ion token (hidden input) and saves it to %USERPROFILE%\.config\groundtruth\cesium_ion_token.
  The token is never printed or placed in the repo.
#>
param([string]$RepoRoot = (Split-Path -Parent $PSScriptRoot), [switch]$PromptToken)
$problems = 0
function Ok($m)   { Write-Host "  OK    $m" -ForegroundColor Green }
function Bad($m)  { Write-Host "  FIX   $m" -ForegroundColor Yellow; $script:problems++ }

Write-Host "Terrain Run setup check for $RepoRoot"

# git + lfs
if (Get-Command git -ErrorAction SilentlyContinue) { Ok (git --version) } else { Bad "Install Git:  winget install Git.Git" }
if ((Get-Command git -ErrorAction SilentlyContinue) -and (git lfs version 2>$null)) {
  Ok (git lfs version); git -C $RepoRoot lfs install --local | Out-Null; git -C $RepoRoot config core.longpaths true
} else { Bad "Install Git LFS:  winget install GitHub.GitLFS   then  git lfs install" }

# Unreal 5.8.x
$ue = $null
foreach ($c in @($env:UE_ROOT, "C:\Program Files\Epic Games\UE_5.8")) { if ($c -and (Test-Path "$c\Engine\Build\Build.version")) { $ue = $c; break } }
if ($ue) {
  $v = Get-Content "$ue\Engine\Build\Build.version" -Raw | ConvertFrom-Json
  if ($v.MajorVersion -eq 5 -and $v.MinorVersion -eq 8) { Ok "Unreal $($v.MajorVersion).$($v.MinorVersion).$($v.PatchVersion) at $ue$(if ($v.PatchVersion -ne 3) { '  (project used 5.8.3)' })" }
  else { Bad "Found Unreal $($v.MajorVersion).$($v.MinorVersion); need 5.8.x (5.8.3 preferred)" }
} else { Bad "Install Unreal Engine 5.8.3 from the Epic Games Launcher (or set UE_ROOT)" }

# Visual Studio C++ game workload
$vsw = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
if (Test-Path $vsw) {
  $vs = & $vsw -products * -requires Microsoft.VisualStudio.Workload.NativeGame -latest -property installationPath
  if ($vs) { Ok "Visual Studio with 'Game development with C++' at $vs" }
  else { Bad "Visual Studio is installed without the 'Game development with C++' workload (add it in the VS Installer; also the .NET SDK component and the latest Windows 11 SDK; follow Epic's UE 5.8 'Setting Up Visual Studio' page for exact versions)" }
} else { Bad "Install Visual Studio 2022 (Community is fine) with 'Game development with C++'" }

# Long paths (changing it needs admin, so we only report)
$lp = (Get-ItemProperty "HKLM:\SYSTEM\CurrentControlSet\Control\FileSystem" -ErrorAction SilentlyContinue).LongPathsEnabled
if ($lp -eq 1) { Ok "Windows long paths enabled" }
else { Bad "Enable long paths (admin PowerShell):  Set-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control\FileSystem' LongPathsEnabled 1   then reboot. Keep the clone near the drive root (C:\TerrainRun)." }
if ($RepoRoot.Length -gt 40) { Bad "Clone path is long ($($RepoRoot.Length) chars). Prefer C:\TerrainRun." }

# Disk
$free = [math]::Floor((Get-PSDrive -Name ($RepoRoot.Substring(0,1))).Free / 1GB)
if ($free -ge 25) { Ok "$free GiB free" } else { Bad "$free GiB free; need 25 GiB or more (first build adds several GB, packaging more)" }

# LFS files are real?
$probe = Join-Path $RepoRoot "Unreal\GroundTruth\Plugins\CesiumForUnreal\Source\ThirdParty\lib\Windows-AMD64-Release\s2.lib"
if (Test-Path $probe) {
  if ((Get-Item $probe).Length -gt 1MB) { Ok "Cesium Windows libraries present (LFS pulled)" } else { Bad "LFS files are still pointers. Run:  git lfs pull" }
} else { Bad "Cesium Windows libraries missing. Run:  git lfs pull   (and check you cloned the whole repo)" }

# Token
$tokDir = Join-Path $env:USERPROFILE ".config\groundtruth"; $tokFile = Join-Path $tokDir "cesium_ion_token"; $splatFile = Join-Path $tokDir "cesium_ion_splat_token"
if ($PromptToken) {
  $sec = Read-Host "Paste your Cesium ion token (hidden)" -AsSecureString
  $plain = [Runtime.InteropServices.Marshal]::PtrToStringAuto([Runtime.InteropServices.Marshal]::SecureStringToBSTR($sec)).Trim()
  # The splat scenes read a second file (or GT_SPLAT_ION_TOKEN). One scoped token covers both, so write it to both.
  if ($plain) { New-Item -ItemType Directory -Force $tokDir | Out-Null; Set-Content -NoNewline -Path $tokFile -Value $plain; Set-Content -NoNewline -Path $splatFile -Value $plain; $plain = $null }
}
if ($env:CESIUM_ION_TOKEN -or (Test-Path $tokFile)) { Ok "Cesium ion token found (not shown)" }
else { Bad "No Cesium ion token. Ask Jake for the read-only Terrain Run token, then run this script with -PromptToken (or set CESIUM_ION_TOKEN)." }
if ($env:GT_SPLAT_ION_TOKEN -or (Test-Path $splatFile)) { Ok "Splat token found (not shown)" }
else { Bad "No splat token file. Re-run with -PromptToken (it writes both token files from the one token), or set GT_SPLAT_ION_TOKEN." }

Write-Host ""
if ($problems -eq 0) { Write-Host "All good. Build with:  powershell -ExecutionPolicy Bypass -File windows\Update-And-Build.ps1 -Launch" -ForegroundColor Green }
else { Write-Host "$problems item(s) to fix above, then re-run this script." -ForegroundColor Yellow }
