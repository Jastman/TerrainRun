<#
 Builds and runs the offline renderer for PETREL's engine sound (old PropLegacy and new Prop) with the game's own FSynth, and writes the WAVs and a report.
   powershell -ExecutionPolicy Bypass -File Unreal\GroundTruth\Tools\audio_audition\Build-Audition.ps1 [-OutDir <folder>]
 Default OutDir is Docs\GroundTruth\audio_audition (kept out of git). Needs the same MSVC the unit tests use.
#>
param([string]$OutDir = "")
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$repo = (Resolve-Path (Join-Path $here '..\..\..\..')).Path
if (-not $OutDir) { $OutDir = Join-Path $repo 'Docs\GroundTruth\audio_audition' }
New-Item -ItemType Directory -Force $OutDir | Out-Null
$vcvars = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$vcvars = Join-Path $vcvars 'VC\Auxiliary\Build\vcvars64.bat'
$build = Join-Path $env:LOCALAPPDATA 'TerrainRun\audio_audition'
New-Item -ItemType Directory -Force $build | Out-Null
$src = Join-Path $repo 'Unreal\GroundTruth\Source\GroundTruth'
$exe = Join-Path $build 'render_audition.exe'
cmd /c "`"$vcvars`" >nul && cl /nologo /std:c++20 /O2 /EHsc /utf-8 /I`"$here`" /I`"$src`" /Fo`"$build\\`" /Fe`"$exe`" `"$here\render_audition.cpp`" `"$src\Audio\GTFlightSynth.cpp`""
if (-not (Test-Path $exe)) { throw 'compile failed' }
& $exe $OutDir | Tee-Object -FilePath (Join-Path $OutDir 'report.txt')
