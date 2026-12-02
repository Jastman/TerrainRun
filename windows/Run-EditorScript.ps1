<#
  Terrain Run (Windows): run an editor Python script (world_build_map.py, look_osm.py, ...) in the full Unreal editor and wait for it.
  Written 2026-11-29 for the Glass Canyon work; the Mac equivalents are `UnrealEditor GroundTruth.uproject -ExecutePythonScript="<script> <args>"` typed by hand.

  powershell -ExecutionPolicy Bypass -File windows\Run-EditorScript.ps1 -Script Unreal\GroundTruth\Scripts\world_build_map.py `
      -ScriptArgs "--mission real_lantern_manhattan --variant osm --replace-assets --quit"

  - Refuses to start while an UnrealEditor, UnrealBuildTool, cl.exe, link.exe or ShaderCompileWorker process exists (one editor at a time, and never during a build),
    unless -Force. Refuses below 25 GiB free.
  - The script path is handed to Unreal as an 8.3 short path, because the repo path may contain spaces (OneDrive) and -ExecutePythonScript splits on spaces.
  - The Cesium ion token (CESIUM_ION_TOKEN or %USERPROFILE%\.config\groundtruth\cesium_ion_token) goes into the environment of the editor process only;
    it is never printed, logged or written.
  - The log is Saved\Logs\sync\editor-script-<stamp>.log (repo root). The tail shows the GT-WORLD / GTLOOK lines and any errors.
#>
[CmdletBinding()]
param(
  [Parameter(Mandatory = $true)][string]$Script,
  [string]$ScriptArgs = "",
  [string]$RepoRoot = "",
  [string]$UERoot = "",
  [int]$TimeoutMinutes = 120,
  [switch]$Force,
  [switch]$Cmd,       # run UnrealEditor-Cmd.exe (console build, no editor window)
  [string]$ExtraArgs = "",  # extra editor arguments
  [switch]$Commandlet,      # run as -run=PythonScript (a commandlet). Does NOT work for world_build_map.py (a commandlet has no LevelEditor / StaticMeshEditor subsystems); fine for scripts that only touch assets.
  [switch]$NoStylus         # the editor hangs at startup on this PC inside the Wintab tablet driver (Wintab32.dll / ISD_Tablet.dll, loaded by the EditorNoCommandlet module StylusInputWintab,
                            # 2026-11-29). Disabling plugins does NOT avoid it (tried on the command line and in a temporary .uproject: default plugins such as SkeletalMeshModelingTools and Dataflow
                            # pull ModelingToolsEditorMode and StylusInput back in). -RenderOffScreen does: with the null application StylusInputWintab returns before it touches the driver
                            # (engine source StylusInputWintabModule.cpp, log line "Null Application (headless) detected"), so this switch adds -RenderOffScreen. Nothing in the project changes.
)
$ErrorActionPreference = "Stop"
# $PSScriptRoot is empty when the script is started from some wrapped shells (WINDOWS_FIXES.md item 6): fall back to the invocation path, or pass -RepoRoot.
if (-not $RepoRoot) {
  $Here = if ($PSScriptRoot) { $PSScriptRoot } else { Split-Path -Parent $MyInvocation.MyCommand.Path }
  $RepoRoot = Split-Path -Parent $Here
}
$MinFreeGiB = 25
function Say($m) { Write-Host ("[{0}] {1}" -f (Get-Date -Format "HH:mm:ss"), $m) }
function Fail($m) { Write-Host "REFUSING: $m" -ForegroundColor Red; exit 2 }

function Find-UE {
  if ($UERoot -and (Test-Path "$UERoot\Engine\Build\Build.version")) { return $UERoot }
  if ($env:UE_ROOT -and (Test-Path "$env:UE_ROOT\Engine\Build\Build.version")) { return $env:UE_ROOT }
  $def = "C:\Program Files\Epic Games\UE_5.8"
  if (Test-Path "$def\Engine\Build\Build.version") { return $def }
  Fail "Unreal Engine 5.8 not found (pass -UERoot or set UE_ROOT)."
}

$Proj = Join-Path $RepoRoot "Unreal\GroundTruth\GroundTruth.uproject"
if (-not (Test-Path $Proj)) { Fail "No GroundTruth.uproject under $RepoRoot" }
$ScriptFull = if ([System.IO.Path]::IsPathRooted($Script)) { $Script } else { Join-Path $RepoRoot $Script }
if (-not (Test-Path $ScriptFull)) { Fail "No such script: $ScriptFull" }
$UE = Find-UE
$Editor = Join-Path $UE ("Engine\Binaries\Win64\" + $(if ($Cmd) { "UnrealEditor-Cmd.exe" } else { "UnrealEditor.exe" }))
if (-not (Test-Path $Editor)) { Fail "No UnrealEditor.exe at $Editor" }

if (-not $Force) {
  $busy = Get-Process -Name UnrealEditor, "UnrealEditor-Cmd", UnrealBuildTool, cl, link, ShaderCompileWorker -ErrorAction SilentlyContinue
  if ($busy) { Fail ("an Unreal editor or a build is running ({0}); wait for it (or -Force)." -f (($busy | Select-Object -ExpandProperty Name -Unique) -join ", ")) }
}
$drive = (Get-Item $RepoRoot).PSDrive
if ($drive -and $drive.Free -and ($drive.Free / 1GB) -lt $MinFreeGiB) { Fail ("only {0:N0} GiB free on {1}: (need {2})" -f ($drive.Free / 1GB), $drive.Name, $MinFreeGiB) }

$fso = New-Object -ComObject Scripting.FileSystemObject
# Only the DIRECTORY is shortened: the 8.3 alias of the file (WOEFCB~1.PY) has an upper-case .PY that the Python plugin does not recognise as a script (it runs the path as a statement).
$ShortScript = Join-Path $fso.GetFolder((Split-Path -Parent $ScriptFull)).ShortPath (Split-Path -Leaf $ScriptFull)
$Stamp = Get-Date -Format "yyyyMMdd-HHmmss"
$LogDir = Join-Path $RepoRoot "Saved\Logs\sync"
New-Item -ItemType Directory -Force $LogDir | Out-Null
$Log = Join-Path $LogDir "editor-script-$Stamp.log"

if (-not $env:CESIUM_ION_TOKEN) {
  $TokenFile = Join-Path $env:USERPROFILE ".config\groundtruth\cesium_ion_token"
  if (Test-Path $TokenFile) { $env:CESIUM_ION_TOKEN = ((Get-Content -Raw $TokenFile) -replace '\s', '') }
}
if (-not $env:CESIUM_ION_TOKEN) { Write-Warning "No Cesium ion token found; the editor cannot stream ion tilesets (a map build does not need them)." }

$py = if ($ScriptArgs) { "$ShortScript $ScriptArgs" } else { $ShortScript }
if ($Commandlet) {
  # The commandlet takes -Script as ONE path (arguments after it are run as a Python statement and fail); world_build_map.py reads its options from GT_WORLD_ARGS when argv is empty.
  if ($ScriptArgs) { $env:GT_WORLD_ARGS = $ScriptArgs }
  $py = $ShortScript
}
if ($NoStylus -and $ExtraArgs -notmatch '(?i)-RenderOffScreen') {
  $ExtraArgs = ("-RenderOffScreen " + $ExtraArgs).Trim()
  Say "-NoStylus: adding -RenderOffScreen (the null application skips the Wintab tablet driver that hangs the editor on this PC)"
}
$runArg = if ($Commandlet) { "-run=PythonScript -Script=`"$py`"" } else { "-ExecutePythonScript=`"$py`"" }
$argLine = "`"$Proj`" $runArg -unattended -nosplash -NoSound -nop4 -log -abslog=`"$Log`""
if ($ExtraArgs) { $argLine += " $ExtraArgs" }
Say "editor: $Editor"
Say "script: $py"
Say "log:    $Log"
$p = Start-Process -FilePath $Editor -ArgumentList $argLine -PassThru
$finished = $p.WaitForExit($TimeoutMinutes * 60 * 1000)
if (-not $finished) {
  Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
  Say "TIMEOUT after $TimeoutMinutes minutes: stopped the editor."
  exit 3
}
Say ("editor exited with code {0}" -f $p.ExitCode)
if (Test-Path $Log) {
  Write-Host "---- log lines (GT-WORLD / GTLOOK / errors; token-looking lines are dropped) ----"
  Select-String -Path $Log -Pattern "GT-WORLD|GTLOOK|Error:|Python.*Error|Traceback|RESULT" | Where-Object { $_.Line -notmatch "(?i)token|access_token|authorization" } |
    Select-Object -Last 60 | ForEach-Object { $_.Line.Substring(0, [Math]::Min(300, $_.Line.Length)) }
}
exit $p.ExitCode
