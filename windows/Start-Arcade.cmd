@echo off
rem TERRAIN RUN ARCADE: start the arcade game (its own exe, no uploader, fullscreen).
rem A stop-gap that reuses the booth launcher; Scripts\arcade_launch_win.ps1 replaces it once that launcher lands.
set BOOTH_FOLLOWUP=0
set BOOTH_FULLSCREEN=1
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0..\Unreal\GroundTruth\Scripts\booth_launch_win.ps1" -Exe "%~dp0..\Saved\Packaged\TerrainRun-ARCADE\Windows\TerrainRunARCADE.exe"
