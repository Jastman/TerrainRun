<#
  Terrain Run (Windows): one-time machine check. Run from inside the cloned repo.
  UNVERIFIED: written on a Mac and never run on Windows.

  powershell -ExecutionPolicy Bypass -File windows\Setup-TerrainRun.ps1 [-PromptToken]

  Checks (and reports; it installs nothing and changes no system setting): git + git-lfs, Unreal 5.8.x, Visual Studio C++ workload,
  Windows long paths, free disk, that the LFS files are real files (not pointers), and the Cesium ion token.
  -Offline skips the git / git-lfs checks (a folder copied from a thumbstick, built with Update-And-Build.ps1 -Offline).
  -PromptToken asks for your Cesium ion token (hidden input) and saves it to %USERPROFILE%\.config\groundtruth\cesium_ion_token.
  -PromptBoothKey asks for the booth key (hidden input) and saves it to %USERPROFILE%\.config\groundtruth\booth_key. The flight uploader needs it: without it a flight
  never reaches the website and its QR / flight code says "not found". The check also reports Python 3 and ffmpeg, which the uploader needs.
  The token and the booth key are never printed or placed in the repo.
#>
param([string]$RepoRoot = (Split-Path -Parent $PSScriptRoot), [switch]$PromptToken, [switch]$PromptBoothKey, [switch]$Offline)
$problems = 0
function Ok($m)   { Write-Host "  OK    $m" -ForegroundColor Green }
function Bad($m)  { Write-Host "  FIX   $m" -ForegroundColor Yellow; $script:problems++ }

Write-Host "Terrain Run setup check for $RepoRoot"

# git + lfs
if ($Offline) { Ok "git checks skipped (-Offline: folder copy)" }
elseif (Get-Command git -ErrorAction SilentlyContinue) { Ok (git --version) } else { Bad "Install Git:  winget install Git.Git" }
if ($Offline) { }
elseif ((Get-Command git -ErrorAction SilentlyContinue) -and (git lfs version 2>$null)) {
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

# [Gemini GEM-R2] Read a secret reliably in PowerShell 5.1: Ctrl+V at Read-Host -AsSecureString can insert a single 0x16 (SYN) control char
# instead of pasting, so empty or control-char-only input falls back to Get-Clipboard, and length >= 8 printable ASCII is enforced before writing.
function Read-HiddenSecret([string]$Label) {
  Write-Host "  Tip: Copy the $Label to your clipboard first, then press Enter (or right-click paste; Ctrl+V in PS 5.1 can insert a broken control char)." -ForegroundColor Cyan
  $sec = Read-Host "Paste the $Label (hidden) or press Enter to use clipboard" -AsSecureString
  $bstr = [Runtime.InteropServices.Marshal]::SecureStringToBSTR($sec)
  try { $raw = [Runtime.InteropServices.Marshal]::PtrToStringAuto($bstr) }
  finally { [Runtime.InteropServices.Marshal]::ZeroFreeBSTR($bstr) }
  $plain = if ($raw) { $raw.Trim() } else { "" }
  if (-not $plain -or $plain -match '^[\x00-\x1F\x7F]+$') {
    try {
      $clip = Get-Clipboard -Raw -ErrorAction Stop
      if ($clip) {
        $plain = $clip.Trim()
        Write-Host "  Read $Label from clipboard (hidden)." -ForegroundColor Cyan
      }
    } catch { }
  }
  $raw = $null
  if ($plain.Length -lt 8 -or $plain -match '[^\x21-\x7E]') {
    Bad "Refusing to save $Label (got $($plain.Length) char(s), need >= 8 printable ASCII chars with no control characters; existing file untouched)."
    $plain = $null
    return $null
  }
  return $plain
}

# Token
$tokDir = Join-Path $env:USERPROFILE ".config\groundtruth"; $tokFile = Join-Path $tokDir "cesium_ion_token"; $splatFile = Join-Path $tokDir "cesium_ion_splat_token"
if ($PromptToken) {
  $plain = Read-HiddenSecret "Cesium ion token"
  # The splat scenes read a second file (or GT_SPLAT_ION_TOKEN). One scoped token covers both, so write it to both.
  if ($plain) {
    New-Item -ItemType Directory -Force $tokDir | Out-Null
    $utf8NoBom = New-Object System.Text.UTF8Encoding($false)
    [System.IO.File]::WriteAllText($tokFile, $plain, $utf8NoBom)
    [System.IO.File]::WriteAllText($splatFile, $plain, $utf8NoBom)
    Ok "Saved Cesium ion token ($($plain.Length) chars, not shown)"
    $plain = $null
  }
}
if ($env:CESIUM_ION_TOKEN -or ((Test-Path $tokFile) -and (Get-Item $tokFile).Length -ge 8)) { Ok "Cesium ion token found (not shown)" }
else { Bad "No valid Cesium ion token. Ask Jake for the read-only Terrain Run token, then run this script with -PromptToken (or set CESIUM_ION_TOKEN)." }
if ($env:GT_SPLAT_ION_TOKEN -or ((Test-Path $splatFile) -and (Get-Item $splatFile).Length -ge 8)) { Ok "Splat token found (not shown)" }
else { Bad "No valid splat token file. Re-run with -PromptToken (it writes both token files from the one token), or set GT_SPLAT_ION_TOKEN." }

function Test-BoothKey([string]$CandidateKey) {
  if (-not $CandidateKey -or $CandidateKey.Length -lt 8) { return "INVALID" }
  try {
    [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
    $resp = Invoke-WebRequest -Uri "https://terrainrun.netlify.app/api/track?stats=1" -UseBasicParsing -TimeoutSec 10 -Headers @{
      Authorization = "Bearer $CandidateKey"
      "User-Agent"  = "terrainrun-booth"
    }
    if ($resp.StatusCode -eq 200) { return "OK" }
    return "HTTP:$($resp.StatusCode)"
  }
  catch {
    $webResp = $_.Exception.Response
    if ($webResp) {
      try {
        $code = [int]$webResp.StatusCode
        if ($code -eq 401) { return "401" }
        return "HTTP:$code"
      } catch {}
    }
    return "NET:$($_.Exception.Message)"
  }
}

$py = $null
if (Get-Command py -ErrorAction SilentlyContinue) { $py = "py" }
else { $c = Get-Command python -ErrorAction SilentlyContinue | Where-Object { $_.Source -notlike "*WindowsApps*" } | Select-Object -First 1; if ($c) { $py = $c.Source } }
# A shell or shortcut started before the install has an older PATH: also look in the standard per-user folders the winget installs use.
if (-not $py) {
  $pl = Join-Path $env:LOCALAPPDATA "Programs\Python\Launcher\py.exe"
  if (Test-Path $pl) { $py = $pl }
  else { $pe = Get-ChildItem (Join-Path $env:LOCALAPPDATA "Programs\Python\Python3*\python.exe") -ErrorAction SilentlyContinue | Select-Object -First 1; if ($pe) { $py = $pe.FullName } }
}

# Flight uploader: the Recap QR and flight code only work when Tools\followup\booth_followup.py has uploaded the flight (it is started by the launcher). It needs Python 3,
# the booth key, and ffmpeg for the video (without ffmpeg a flight uploads its score only).
$keyFile = Join-Path $tokDir "booth_key"
$keyVerified = $false
if ($PromptBoothKey) {
  for ($tryNum = 1; $tryNum -le 3; $tryNum++) {
    $plain = Read-HiddenSecret "booth key (attempt $tryNum of 3)"
    if (-not $plain) { continue }
    $probe = Test-BoothKey $plain
    if ($probe -eq "OK" -or $probe -like "NET:*") {
      New-Item -ItemType Directory -Force $tokDir | Out-Null
      $utf8NoBom = New-Object System.Text.UTF8Encoding($false)
      [System.IO.File]::WriteAllText($keyFile, $plain, $utf8NoBom)
      $plain = $null
      if ($probe -eq "OK") {
        $keyVerified = $true
        Ok "Booth key verified live with terrainrun.netlify.app (HTTP 200) and saved"
      } else {
        Ok "Saved booth key ($($probe)); offline/network blocked live verify"
      }
      break
    }
    $plain = $null
    if ($probe -eq "401") {
      Write-Host "  WARN  Server rejected that key (HTTP 401 unauthorized). Copy the exact BOOTH_KEY value from Netlify (Site settings -> Environment variables) and try again." -ForegroundColor Red
    } else {
      Write-Host "  WARN  Live key check returned $probe." -ForegroundColor Yellow
    }
  }
}
$activeBoothKey = if ($env:BOOTH_KEY) { $env:BOOTH_KEY.Trim() } elseif (Test-Path $keyFile) { (Get-Content $keyFile -Raw).Trim() } else { "" }
if ($activeBoothKey -and $activeBoothKey.Length -ge 8) {
  if (-not $keyVerified) {
    $live = Test-BoothKey $activeBoothKey
    if ($live -eq "OK") {
      $keyVerified = $true
      Ok "Booth key verified live with terrainrun.netlify.app (HTTP 200)"
    } elseif ($live -eq "401") {
      Bad "Booth key rejected by terrainrun.netlify.app (HTTP 401 unauthorized) — Recap QR / flight lookup will fail until updated with -Offline -PromptBoothKey"
    } elseif ($live -like "NET:*") {
      Ok "Booth key found (not shown; offline during live check)"
    } else {
      Bad "Booth key check returned $live — verify BOOTH_KEY and re-run with -PromptBoothKey"
    }
  }
  if ($keyVerified -and $PromptBoothKey -and $py) {
    $followupScript = Join-Path $RepoRoot "Unreal\GroundTruth\Tools\followup\booth_followup.py"
    if (Test-Path $followupScript) {
      Write-Host "  Backfilling existing flights to terrainrun.netlify.app..." -ForegroundColor Cyan
      & $py $followupScript --backfill all
    }
  }
}
elseif (Test-Path $keyFile) { Bad "Booth key file is invalid ($((Get-Item $keyFile).Length) byte(s); likely a broken Ctrl+V paste). Re-run with -PromptBoothKey (copy key first, then press Enter)." }
else { Bad "No booth key: flights will NOT upload and the flight code / Recap QR will say not found. Run this script with -PromptBoothKey (key from the password manager)." }
$activeBoothKey = $null
$ffOk = [bool](Get-Command ffmpeg -ErrorAction SilentlyContinue)
if (-not $ffOk) { $ffOk = [bool](Get-ChildItem (Join-Path $env:LOCALAPPDATA "Microsoft\WinGet\Packages\Gyan.FFmpeg*\*\bin\ffmpeg.exe") -ErrorAction SilentlyContinue | Select-Object -First 1) }
if ($py) { Ok "Python 3 found ($py)" } else { Bad "No Python 3 (the Windows Store stub does not count):  winget install Python.Python.3.12   then open a new PowerShell." }
if ($ffOk) { Ok "ffmpeg found (flights upload with video)" } else { Bad "No ffmpeg (flights upload score only, no video):  winget install Gyan.FFmpeg   then open a new PowerShell." }

Write-Host ""
if ($problems -eq 0) { Write-Host "All good. Build with:  powershell -ExecutionPolicy Bypass -File windows\Update-And-Build.ps1 -Launch" -ForegroundColor Green }
else { Write-Host "$problems item(s) to fix above, then re-run this script." -ForegroundColor Yellow }
