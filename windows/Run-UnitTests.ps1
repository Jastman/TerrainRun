<#
  Terrain Run (Windows): builds and runs the plain-C++ unit tests (Unreal\GroundTruth\Source\GroundTruthTests), the Windows twin of run_tests.sh.
  No Unreal, no editor, no game, no UBT: just MSVC (the Visual Studio you already need for the game). It does not touch the packaged game or any running process.

  powershell -ExecutionPolicy Bypass -File windows\Run-UnitTests.ps1 [-Filter <part of a test name>] [-Exclude Test_RealMissions,...] [-Optimize Od|O1|O2]

  Output stays OUTSIDE the repo (OneDrive would sync it): %LOCALAPPDATA%\TerrainRun\unit_tests. Compiles Flight, Radar and Scoring plus every Test_*.cpp with
  /std:c++20 /O2 and runs the result. The tests find their data (Config\missions.json ...) from __FILE__, so the sources are passed with forward slashes.
  UNVERIFIED on other machines: written on this PC. The Mac script uses clang -Werror; this one does not use /WX, so a warning here is not a failure.
#>
param(
  [string]$RepoRoot = (Split-Path -Parent $PSScriptRoot),
  [string]$Filter = '',
  [string[]]$Exclude = @(),
  [ValidateSet('Od', 'O1', 'O2')][string]$Optimize = 'O2',
  [int]$Jobs = 4   # parallel compiler processes (a gentle default so a game or a build running at the same time is not starved)
)
$ErrorActionPreference = 'Stop'
$vsw = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path $vsw)) { throw 'Visual Studio is not installed (vswhere missing).' }
$vs = & $vsw -products * -latest -property installationPath
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
if (-not (Test-Path $vcvars)) { throw "No vcvars64.bat under $vs (install the 'Game development with C++' workload)." }

$fwd = { param($p) $p.Replace('\', '/') }
$src = & $fwd (Join-Path $RepoRoot 'Unreal\GroundTruth\Source\GroundTruth')
$here = & $fwd (Join-Path $RepoRoot 'Unreal\GroundTruth\Source\GroundTruthTests')
$build = Join-Path $env:LOCALAPPDATA 'TerrainRun\unit_tests'
New-Item -ItemType Directory -Force $build | Out-Null

$files = @()
foreach ($dir in @("$src/Flight", "$src/Radar", "$src/Scoring", $here)) {
  $files += Get-ChildItem -Path ($dir.Replace('/', '\')) -Filter *.cpp -File | ForEach-Object { & $fwd $_.FullName }
}
$files = $files | Where-Object { $f = $_; -not ($Exclude | Where-Object { $f -like "*$_*" }) }
$rsp = Join-Path $build 'sources.rsp'
$files | ForEach-Object { '"' + $_ + '"' } | Set-Content -Encoding ascii $rsp
Write-Host "Compiling $($files.Count) files with MSVC (/$Optimize, $Jobs jobs) into $build ..."

$obj = (Join-Path $build 'obj').Replace('\', '/') + '/'
New-Item -ItemType Directory -Force (Join-Path $build 'obj') | Out-Null
$exe = Join-Path $build 'gt_tests.exe'
Remove-Item $exe -ErrorAction SilentlyContinue
$log = Join-Path $build 'compile.log'
$clArgs = "/nologo /std:c++20 /$Optimize /EHsc /MP$Jobs /W3 /utf-8 /FC /I`"$src`" /I`"$here`" /Fo`"$obj`" /Fe`"$exe`" @`"$rsp`""
$sw = [Diagnostics.Stopwatch]::StartNew()
cmd /c "`"$vcvars`" >nul && cl $clArgs > `"$log`" 2>&1"
$compileExit = $LASTEXITCODE
Write-Host ("compile finished in {0:N0} s (exit {1}); log: {2}" -f $sw.Elapsed.TotalSeconds, $compileExit, $log)
if ($compileExit -ne 0 -or -not (Test-Path $exe)) {
  Write-Host 'First errors:' -ForegroundColor Yellow
  Select-String -Path $log -Pattern 'error C\d+|fatal error|error LNK' | Select-Object -First 15 | ForEach-Object { $_.Line.Trim() }
  exit 1
}
Write-Host 'Running ...'
# The tests build their data root from __FILE__ up to its last '/' plus "/../..". MSVC writes __FILE__ with backslashes, so that falls back to "." and the data is found
# only when the working directory is two levels below Unreal\GroundTruth: they must run from Source\GroundTruthTests.
# cmd's "cd /d" sets the real working directory of the test process (PowerShell's Push-Location did not reach it reliably from a nested PowerShell).
$testDir = Join-Path $RepoRoot 'Unreal\GroundTruth\Source\GroundTruthTests'
$filterArg = if ($Filter) { " `"$Filter`"" } else { '' }
cmd /c "cd /d `"$testDir`" && `"$exe`"$filterArg"
exit $LASTEXITCODE
