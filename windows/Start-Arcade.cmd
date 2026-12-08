@echo off
rem TERRAIN RUN ARCADE: start the arcade game from this checkout (its own exe, full screen, restarts after a crash, no uploader).
rem Desk use: -NoKiosk keeps the Windows pointer and hints. Quit with the staff chord (both admin buttons, 2 s). Add -Windowed for a window. The cabinet itself uses Scripts\arcade_launch_win.ps1 directly (see its header).
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0..\Unreal\GroundTruth\Scripts\arcade_launch_win.ps1" -NoKiosk %*
