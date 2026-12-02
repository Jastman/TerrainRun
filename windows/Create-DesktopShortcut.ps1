<#
  Terrain Run: puts a "TERRAIN RUN" icon on the desktop that launches the packaged game (no console window, Cesium token handled by the launcher).

  powershell -ExecutionPolicy Bypass -File windows\Create-DesktopShortcut.ps1 [-Name "TERRAIN RUN"]

  Re-run it if the repo folder moves. The icon is windows\TerrainRun.ico (made by windows\Make-TerrainRunIcon.ps1).
#>
param(
  [string]$Name = "TERRAIN RUN",
  [string]$RepoRoot = (Split-Path -Parent $PSScriptRoot)
)
$ErrorActionPreference = "Stop"
$vbs = Join-Path $RepoRoot "windows\Launch-TerrainRun.vbs"
$ico = Join-Path $RepoRoot "windows\TerrainRun.ico"
if (-not (Test-Path $vbs)) { throw "Missing $vbs" }
if (-not (Test-Path $ico)) { & (Join-Path $RepoRoot "windows\Make-TerrainRunIcon.ps1") }
$desktop = [Environment]::GetFolderPath("Desktop")
$lnk = Join-Path $desktop ($Name + ".lnk")
$shell = New-Object -ComObject WScript.Shell
$s = $shell.CreateShortcut($lnk)
$s.TargetPath = Join-Path $env:SystemRoot "System32\wscript.exe"
$s.Arguments = '"' + $vbs + '"'
$s.WorkingDirectory = $RepoRoot
$s.IconLocation = $ico + ",0"
$s.Description = "TERRAIN RUN: fly real Cesium terrain. F11 or Alt+Enter toggles full screen."
$s.WindowStyle = 1
$s.Save()
Write-Host "Shortcut: $lnk"
