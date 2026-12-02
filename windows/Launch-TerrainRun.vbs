' Terrain Run: what the desktop icon runs. Starts the packaged game through Unreal\GroundTruth\Scripts\booth_launch_win.ps1 (which reads the Cesium ion token
' into the game's environment only) with no console window. Windowed at 1440x810 so it fits a laptop screen; press F11 or Alt+Enter in the game for borderless full screen.
' Environment you set yourself wins: BOOTH_RES=WxH, BOOTH_FULLSCREEN=1, BOOTH_FOLLOWUP=0 (turns the flight uploader off).
Option Explicit
Dim sh, fso, here, root, env, cmd
Set sh = CreateObject("WScript.Shell")
Set fso = CreateObject("Scripting.FileSystemObject")
here = fso.GetParentFolderName(WScript.ScriptFullName)
root = fso.GetParentFolderName(here)
Set env = sh.Environment("Process")
If env("BOOTH_RES") = "" Then env("BOOTH_RES") = "1440x810"
' The flight uploader (so the Recap QR / flight code resolves on the website) is left ON: the launcher starts it when Python, the booth key and the script are all
' there, and says why in its own warnings when they are not (Setup-TerrainRun.ps1 reports them). Set BOOTH_FOLLOWUP=0 to turn it off.
Dim exe
exe = root & "\Saved\Packaged\GroundTruth-Win\Windows\GroundTruth.exe"
If Not fso.FileExists(exe) Then
  MsgBox "The packaged game is not built yet:" & vbCrLf & exe & vbCrLf & vbCrLf & "Run windows\Update-And-Build.ps1 -Package first.", vbExclamation, "TERRAIN RUN"
  WScript.Quit 1
End If
cmd = "powershell.exe -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File """ & root & "\Unreal\GroundTruth\Scripts\booth_launch_win.ps1"" -Exe """ & exe & """"
sh.Run cmd, 0, False
