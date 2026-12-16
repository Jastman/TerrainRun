# TERRAIN RUN ARCADE: start the PACKAGED arcade game on the cabinet and keep it running (ARCADE.md feature 13). Based on booth_launch_win.ps1.
#
#   powershell -ExecutionPolicy Bypass -File Scripts\arcade_launch_win.ps1 [-Exe <path\to\TerrainRunARCADE.exe>] [-Res 1920x1080] [-Windowed] [-Once] [game switches ...]
#   ... -CheckOnly             the checks below and nothing else: starts nothing, changes nothing (exit code 1 when a line says FIX)
#   ... -WhatIf                the checks, then the command it WOULD start
#   ... -Install [-WhatIf]     a shortcut to this launcher in this user's Startup folder, so the game starts at logon. With -WhatIf it only says what it would create.
#   ... -Uninstall [-WhatIf]   removes that shortcut
#   (-InstallDir <folder> puts the shortcut somewhere else, for a trial that must not start anything at logon.)
#
# What is different from the booth launcher:
#   - The arcade's own exe: <repo>\Saved\Packaged\TerrainRun-ARCADE\Windows\TerrainRunARCADE.exe (-Exe or ARCADE_EXE overrides). In an installed release
#     (windows\Install-Arcade.ps1 puts this script in <install>\Launcher) it is <install>\TerrainRunARCADE.exe.
#   - Self-update, in an installed release only: arcade_updater_win.ps1 beside this script does the work and keeps the rules (overnight, never while somebody plays; see its
#     header). This launcher starts the game with -GTArcadeStatus and runs it through the updater's loop; a restart for an update is not a crash. -NoUpdate turns it off
#     (-UpdateTickSeconds <s>: how often the updater gets a turn while the game runs, 2 by default: it also answers the game's Settings screen, check now and install now).
#   - Freeze watchdog (with the updater, i.e. in an installed release): the game's status beacon is its heartbeat (every 10 s from the game thread). Every -WatchdogSeconds (15) the
#     launcher looks; a heartbeat stale for -FrozenSeconds (90; 240 while loading; 30 s when the log ends in a fatal error), confirmed twice, or an exit that never finishes, kills THAT install's game processes and the normal
#     restart runs (at most 3 kills an hour, then it leaves the game alone and writes GroundTruth\Saved\watchdog_stopped.txt). Tokens\hang_dump.txt asks for a minidump first.
#     -NightlyRestart HH:mm (05:30; "off" turns it off): one planned orderly restart a night, and one after 4 h of uptime or when the game says restart-needed, only while the cabinet is idle on the Wall. -NoWatchdog turns the whole thing off.
#     Every decision is in <install>\Updates\updater.log (lines starting "watchdog:").
#   - Full screen at the cabinet resolution: the primary monitor's current mode, read from Windows in real pixels. -Res WxH (or ARCADE_RES) overrides it; -Windowed gives a
#     window for a desk (1440x810 unless -Res says otherwise). With a Windows display scale above 100 % the game, which is not DPI aware, renders at the scaled size
#     (1600x1000 on a 3200x2000 panel at 200 %) and Windows stretches it; the launcher says so. Set the cabinet monitor's scale to 100 % for its own pixels.
#   - NO uploader and no QR: this script never starts booth_followup.py, and BOOTH_FOLLOWUP=0 is set for everything it starts.
#   - A watchdog: the launcher waits for the game. Exit code 0 (the staff chord, a quit the game chose itself) ends the launcher too. Any other exit code is a crash or a kill:
#     the game is started again after a back-off (5 s, doubling to 5 minutes, back to 5 s after a run of 10 minutes or more). -Once starts it one time and returns its exit code;
#     -RestartAlways restarts after a clean exit as well; -MaxRestarts <n> stops after n restarts. -unattended is passed so a crash exits instead of waiting behind a dialog box
#     (this package has no crash reporter: without the switch the engine shows "... has crashed and will close" and the process never ends).
#   - Kiosk mode (-GTKiosk; -NoKiosk leaves it out): only the staff chord quits, no development hints, and the game hides its pointer when the trackball rests. In full screen the
#     Windows pointer is parked in the bottom right corner before every start, so no arrow sits over the loading screen.
#   - One at a time: it refuses while a TerrainRunARCADE process, or another copy of this launcher, is running (-AllowMultiple skips both).
#   - Keyboard-mode check: the control panel's encoder (Ultimarc, USB vendor D209; -EncoderVid for another) must show up as a KEYBOARD, because the game reads its MAME keys.
#     It also warns when the Windows Sticky / Filter / Toggle Keys shortcuts are on: a player button that is Shift, pressed five times, opens a Windows dialog over the game.
#     These are warnings only; the game still starts.
#   - Its own log: %LOCALAPPDATA%\TerrainRun\arcade_launch.log (starts, exit codes, restarts, warnings; ARCADE_LAUNCH_LOG names another file).
#
# The packaged build does not carry the Cesium ion token. Exactly as booth_launch_win.ps1: it comes from CESIUM_ION_TOKEN or %USERPROFILE%\.config\groundtruth\cesium_ion_token
# (and the splat token from GT_SPLAT_ION_TOKEN or ...\cesium_ion_splat_token), goes into the environment the game process inherits, and is never printed, logged or written
# anywhere. When it comes from the file it is in this launcher's environment only for the moment of each start. BOOTH_SPLAT=0 disables the finale splat target.
# An installed release may carry its own tokens in <install>\Tokens: there the updater's Import-ArcadeTokens hands them over the same way (the environment still wins).
#
# Anything after the known parameters is passed to the game unchanged (-GTFlowShots, "-GTInputScript=<file>", ...). Quote a game switch whose value has a colon or a space
# ("-ABSLOG=C:\logs\run.log"): PowerShell splits an unquoted one at the colon.
#
# Start from power-on: -Install covers logon. For a cabinet that should come up by itself after a power cut, also turn on automatic sign-in for the cabinet's Windows account
# (netplwiz, or Sysinternals Autologon). This script does not touch Windows accounts, settings, the registry or the task scheduler.
[CmdletBinding(SupportsShouldProcess = $true)]
param(
  [string]$Exe = "",
  [string]$Res = "",
  [switch]$Windowed,
  [switch]$Once,
  [switch]$RestartAlways,
  [int]$MaxRestarts = -1,
  [switch]$NoKiosk,
  [switch]$AllowMultiple,
  [switch]$NoUpdate,
  [switch]$CheckOnly,
  [switch]$Install,
  [switch]$Uninstall,
  [string]$InstallDir = "",
  [string]$EncoderVid = "D209",
  [int]$BackoffSeconds = 5,
  [int]$BackoffMaxSeconds = 300,
  [int]$HealthySeconds = 600,
  [double]$UpdateTickSeconds = 2,
  [double]$WatchdogSeconds = 15,
  [int]$FrozenSeconds = 90,
  [string]$NightlyRestart = "05:30",
  [switch]$NoWatchdog,
  [Parameter(ValueFromRemainingArguments = $true)][string[]]$ExtraArgs = @()
)

$GameName = "TerrainRunARCADE"
$ThisScript = $MyInvocation.MyCommand.Path
$Here = Split-Path -Parent $ThisScript
# In the repository the script is at <RepoRoot>\Unreal\GroundTruth\Scripts and the packaged exe under <RepoRoot>\Saved\Packaged\...
$RepoRoot = [System.IO.Path]::GetFullPath((Join-Path $Here "..\..\.."))
# In an installed release it is at <install>\Launcher, beside the updater, with the game at <install>\TerrainRunARCADE.exe and <install>\version.json.
$InstallRoot = [System.IO.Path]::GetFullPath((Join-Path $Here ".."))
$InstalledExe = Join-Path $InstallRoot "$GameName.exe"
$ExeGiven = [bool]$Exe
if (-not $Exe -and $env:ARCADE_EXE) { $Exe = $env:ARCADE_EXE; $ExeGiven = $true }
$Installed = (-not $ExeGiven) -and (Test-Path -LiteralPath $InstalledExe -PathType Leaf)
if (-not $Exe) { $Exe = if ($Installed) { $InstalledExe } else { Join-Path $RepoRoot "Saved\Packaged\TerrainRun-ARCADE\Windows\$GameName.exe" } }
if (Test-Path -LiteralPath $Exe) { $Exe = (Resolve-Path -LiteralPath $Exe).Path }
if (-not $Res -and $env:ARCADE_RES) { $Res = $env:ARCADE_RES }
$ExtraArgs = @($ExtraArgs | Where-Object { $_ })
# A dry run (-CheckOnly, -WhatIf) starts nothing and writes nothing, not even the launcher's own log.
$DryRun = [bool]$CheckOnly -or [bool]$WhatIfPreference
$LogFile = if ($env:ARCADE_LAUNCH_LOG) { $env:ARCADE_LAUNCH_LOG } else { Join-Path $env:LOCALAPPDATA "TerrainRun\arcade_launch.log" }
$LogDir = Split-Path -Parent $LogFile
$FixCount = 0

function Write-Launch {
  param([string]$Text, [string]$Level = "")
  if ($Level -eq "WARN" -or $Level -eq "FIX") { Write-Warning $Text } else { Write-Host $Text }
  if ($Level -eq "FIX") { $script:FixCount++ }
  if ($script:DryRun) { return }
  try {
    if (-not (Test-Path -LiteralPath $script:LogDir)) { New-Item -ItemType Directory -Path $script:LogDir -Force | Out-Null }
    $Tag = if ($Level) { "$Level " } else { "" }
    Add-Content -LiteralPath $script:LogFile -Value ("{0} {1}{2}" -f (Get-Date -Format "yyyy-MM-dd HH:mm:ss"), $Tag, $Text) -Encoding UTF8
  } catch { }
}

# TLS for the game's HTTP (libcurl/OpenSSL). The engine already trusts the Windows ROOT store; a network that inspects HTTPS can still fail with libcurl error 60 (api.cesium.com).
# Two optional, default-absent switches in <install>\Tokens: extra_ca\*.pem (extra trusted roots: copied into one bundle, the engine's own files are never touched; see windows\Export-TlsInterceptCa.ps1)
# and tls_mode.txt containing "insecure" (peer verification off for the game's HTTP: only for a single-purpose cabinet whose network cannot be fixed). Returns the game switches; the state goes to the launch log.
function Get-TlsArgs {
  $Out = @(); $Dir = Join-Path $script:InstallRoot "Tokens"; $Mode = "verify"; $Count = 0
  try {
    $ModeFile = Join-Path $Dir "tls_mode.txt"
    if (Test-Path -LiteralPath $ModeFile -PathType Leaf) { if ((Get-Content -LiteralPath $ModeFile -Raw -ErrorAction Stop).Trim() -ieq "insecure") { $Mode = "insecure" } }
    $Pems = @(Get-ChildItem -LiteralPath (Join-Path $Dir "extra_ca") -Filter *.pem -File -ErrorAction SilentlyContinue | Sort-Object Name)
    if ($Pems.Count -gt 0) {
      $Text = ""
      foreach ($P in $Pems) {
        $T = Get-Content -LiteralPath $P.FullName -Raw -ErrorAction Stop
        $N = ([regex]::Matches($T, '-----BEGIN CERTIFICATE-----')).Count
        if ($N -gt 0) { $Count += $N; $Text += $T.TrimEnd() + "`n" }
      }
      if ($Count -gt 0) {
        $BundleDir = Join-Path $script:InstallRoot "GroundTruth\Saved\Tls"
        New-Item -ItemType Directory -Path $BundleDir -Force | Out-Null
        $Bundle = Join-Path $BundleDir "extra_cacert.pem"
        [System.IO.File]::WriteAllText($Bundle, ($Text -replace "`r`n", "`n"), (New-Object System.Text.UTF8Encoding($false)))
        # The engine loads this file in addition to the Windows store (non-shipping builds read SSL:OverrideCertificateBundlePath).
        $Out += ("-ini:Engine:[SSL]:OverrideCertificateBundlePath=" + $Bundle.Replace('\', '/'))
      }
    }
    if ($Mode -eq "insecure") { $Out += "-ini:Engine:[/Script/Engine.NetworkSettings]:n.VerifyPeer=False" }
  } catch { Write-Launch "TLS setup problem (continuing with defaults): $($_.Exception.Message)" "WARN"; return @() }
  Write-Launch ("TLS mode: peer verification {0}; extra trusted CAs from Tokens\extra_ca: {1} (plus the Windows root store)." -f $(if ($Mode -eq "insecure") { "OFF" } else { "on" }), $Count)
  return $Out
}

# Game switches as one command line: a token with a space is quoted whole ("-Key=a b"; the engine moves the quote behind the = itself).
function Join-GameArgs {
  param([string[]]$Tokens)
  $Out = @()
  foreach ($T in $Tokens) {
    if (-not $T) { continue }
    if ($T -match '\s' -and $T -notmatch '"') { $Out += ('"' + $T + '"') } else { $Out += $T }
  }
  return ($Out -join " ")
}

function Get-GameProcess {
  $Names = @($script:GameName, ($script:GameName + "-Win64-*"))
  $ExeBase = [System.IO.Path]::GetFileNameWithoutExtension($script:Exe)
  if ($ExeBase -and $ExeBase -ne $script:GameName) { $Names += $ExeBase }
  return @(Get-Process -Name $Names -ErrorAction SilentlyContinue)
}

# The primary display's current mode in real pixels. EnumDisplaySettings is not scaled by the Windows display scale (System.Windows.Forms.Screen is, for a script).
function Get-PrimaryMode {
  try {
    if (-not ("GTArcadeDisplay" -as [type])) {
      Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
public static class GTArcadeDisplay {
  [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
  public struct DEVMODE {
    [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string dmDeviceName;
    public ushort dmSpecVersion; public ushort dmDriverVersion; public ushort dmSize; public ushort dmDriverExtra;
    public uint dmFields;
    public int dmPositionX; public int dmPositionY; public uint dmDisplayOrientation; public uint dmDisplayFixedOutput;
    public short dmColor; public short dmDuplex; public short dmYResolution; public short dmTTOption; public short dmCollate;
    [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string dmFormName;
    public ushort dmLogPixels;
    public uint dmBitsPerPel; public uint dmPelsWidth; public uint dmPelsHeight; public uint dmDisplayFlags; public uint dmDisplayFrequency;
    public uint dmICMMethod; public uint dmICMIntent; public uint dmMediaType; public uint dmDitherType;
    public uint dmReserved1; public uint dmReserved2; public uint dmPanningWidth; public uint dmPanningHeight;
  }
  [DllImport("user32.dll", CharSet = CharSet.Unicode)]
  public static extern bool EnumDisplaySettingsW(string deviceName, int modeNum, ref DEVMODE devMode);
  [DllImport("user32.dll")]
  public static extern bool SetCursorPos(int x, int y);
  public static int[] PrimaryMode() {
    DEVMODE dm = new DEVMODE();
    dm.dmSize = (ushort)Marshal.SizeOf(typeof(DEVMODE));
    if (!EnumDisplaySettingsW(null, -1, ref dm)) { return null; }
    return new int[] { (int)dm.dmPelsWidth, (int)dm.dmPelsHeight, (int)dm.dmDisplayFrequency };
  }
}
"@
    }
    $M = [GTArcadeDisplay]::PrimaryMode()
    if ($M -and $M[0] -ge 640 -and $M[1] -ge 480) { return @{ W = $M[0]; H = $M[1]; Hz = $M[2]; Source = "the primary monitor's current mode" } }
  } catch { }
  try {
    $V = Get-CimInstance Win32_VideoController -ErrorAction Stop | Where-Object { $_.CurrentHorizontalResolution -ge 640 -and $_.CurrentVerticalResolution -ge 480 } | Select-Object -First 1
    if ($V) { return @{ W = [int]$V.CurrentHorizontalResolution; H = [int]$V.CurrentVerticalResolution; Hz = [int]$V.CurrentRefreshRate; Source = "the first video controller's current mode" } }
  } catch { }
  return $null
}

function Get-TokenState {
  param([string]$EnvName, [string]$FileName)
  if ([Environment]::GetEnvironmentVariable($EnvName)) { return "set in the environment" }
  if ($script:Installed -and (Get-Command Import-ArcadeTokens -ErrorAction SilentlyContinue)) {
    # An installed release's own Tokens folder: looked at, never opened here.
    $Dir = Join-Path $script:InstallRoot "Tokens"
    $B = Join-Path $Dir $FileName
    if ((Test-Path -LiteralPath $B -PathType Leaf) -and (Get-Item -LiteralPath $B -Force).Length -gt 0) { return "bundled with this install" }
    if (@(Get-ChildItem -LiteralPath $Dir -Force -File -ErrorAction SilentlyContinue | Where-Object { $_.Name -like "*.env" -or $_.Name -like ".env*" }).Count -gt 0) { return "an .env file in this install's Tokens folder (not opened by this check)" }
  }
  $F = Join-Path $env:USERPROFILE (".config\groundtruth\" + $FileName)
  if ((Test-Path -LiteralPath $F) -and (Get-Item -LiteralPath $F).Length -gt 0) { return "file present" }
  return "missing"
}

# The cabinet's encoder must be in Keyboard mode. Looks at device names and classes only.
function Test-KeyboardMode {
  $Vid = ($script:EncoderVid -replace '[^0-9A-Fa-f]', '').ToUpper()
  if (-not $Vid) { return }
  $Dev = $null
  try { $Dev = @(Get-PnpDevice -PresentOnly -ErrorAction Stop) } catch { $Dev = $null }
  if ($null -eq $Dev) {
    Write-Launch "Control panel: could not list the connected devices, so the encoder's mode was not checked." "NOTE"
    return
  }
  $Encoder = @($Dev | Where-Object { $_.InstanceId -like ("*VID_" + $Vid + "*") })
  $XInput = @($Dev | Where-Object { $_.InstanceId -like "*VID_045E&PID_028E*" -or $_.Class -eq "XnaComposite" -or $_.Class -eq "XboxComposite" })
  if (@($Encoder | Where-Object { $_.Class -eq "Keyboard" }).Count -gt 0) {
    Write-Launch ("Control panel: the encoder (USB vendor {0}) is connected as a keyboard. Keyboard mode: OK." -f $Vid) "OK"
  } elseif ($Encoder.Count -gt 0) {
    $Names = (@($Encoder | ForEach-Object { $_.FriendlyName } | Where-Object { $_ } | Select-Object -Unique) -join ", ")
    Write-Launch ("Control panel: the encoder (USB vendor {0}) is connected but NOT as a keyboard ({1}). Switch it to Keyboard mode: the game reads its keys, not a gamepad." -f $Vid, $Names) "FIX"
  } elseif ($XInput.Count -gt 0) {
    Write-Launch ("Control panel: no encoder with USB vendor {0} found, but an XInput controller is connected. If that is the control panel, it is in XInput mode: switch it to Keyboard mode." -f $Vid) "WARN"
  } else {
    Write-Launch ("Control panel: no encoder with USB vendor {0} found (not plugged in, or this is a development PC)." -f $Vid) "NOTE"
  }
}

# Windows opens a dialog over the game when Shift is pressed five times, right Shift is held for 8 s or Num Lock for 5 s, unless these shortcuts are turned off. Reads three values; changes nothing.
function Test-KeyboardShortcuts {
  $Shortcuts = @(
    @{ Key = "StickyKeys"; Name = "Sticky Keys (Shift five times)" },
    @{ Key = "Keyboard Response"; Name = "Filter Keys (right Shift held for 8 seconds)" },
    @{ Key = "ToggleKeys"; Name = "Toggle Keys (Num Lock held for 5 seconds)" }
  )
  $On = @()
  foreach ($S in $Shortcuts) {
    try {
      $Flags = (Get-ItemProperty -Path ("HKCU:\Control Panel\Accessibility\" + $S.Key) -Name Flags -ErrorAction Stop).Flags
      if (([int]$Flags) -band 4) { $On += $S.Name }
    } catch { }
  }
  if ($On.Count -gt 0) {
    Write-Launch ("Windows keyboard shortcuts that can open a dialog over the game are ON: {0}. Turn them off in Settings > Accessibility > Keyboard." -f ($On -join "; ")) "WARN"
  } else {
    Write-Launch "Windows Sticky / Filter / Toggle Keys shortcuts: off." "OK"
  }
}

# ----------------------------------------------------------------------------------------------------------------------
# -Install / -Uninstall: the logon shortcut. Nothing else is installed.
# ----------------------------------------------------------------------------------------------------------------------
$LinkDir = if ($InstallDir) { $InstallDir } else { [Environment]::GetFolderPath("Startup") }
# (An account with no Startup folder gives an empty path: then there is nothing to install into, and nothing to look at.)
$LinkPath = if ($LinkDir) { Join-Path $LinkDir "TERRAIN RUN ARCADE.lnk" } else { "" }
if (($Install -or $Uninstall) -and -not $LinkDir) { Write-Error "Refusing: this Windows account has no Startup folder (-InstallDir <folder> names another place for the shortcut)."; exit 2 }
if ($Uninstall) {
  if (Test-Path -LiteralPath $LinkPath) {
    if ($PSCmdlet.ShouldProcess($LinkPath, "Remove the logon shortcut")) {
      Remove-Item -LiteralPath $LinkPath -Force
      Write-Launch "Removed the shortcut $LinkPath"
    }
  } else {
    Write-Host "No shortcut to remove ($LinkPath)."
  }
  exit 0
}
if ($Install) {
  $PsExe = Join-Path $env:SystemRoot "System32\WindowsPowerShell\v1.0\powershell.exe"
  $LinkTokens = @("-NoProfile", "-ExecutionPolicy", "Bypass", "-WindowStyle", "Hidden", "-File", ('"' + $ThisScript + '"'))
  if ($ExeGiven) { $LinkTokens += @("-Exe", ('"' + $Exe + '"')) }
  if ($Res) { $LinkTokens += @("-Res", $Res) }
  if ($Windowed) { $LinkTokens += "-Windowed" }
  if ($NoKiosk) { $LinkTokens += "-NoKiosk" }
  if ($RestartAlways) { $LinkTokens += "-RestartAlways" }
  if ($NoUpdate) { $LinkTokens += "-NoUpdate" }
  if ($EncoderVid -ne "D209") { $LinkTokens += @("-EncoderVid", $EncoderVid) }
  foreach ($T in $ExtraArgs) { if ($T -match '[\s:]' -and $T -notmatch '"') { $LinkTokens += ('"' + $T + '"') } else { $LinkTokens += $T } }
  $LinkArgs = $LinkTokens -join " "
  if ($InstallDir) { Write-Host "Shortcut in a folder of your choice (NOT the Startup folder: nothing will start at logon):" } else { Write-Host "Logon shortcut (this Windows account only):" }
  Write-Host "  file:      $LinkPath"
  Write-Host "  runs:      $PsExe"
  Write-Host "  arguments: $LinkArgs"
  if (-not $InstallDir) { Write-Host "  It starts this launcher hidden at every logon; the launcher starts the game full screen and restarts it after a crash." }
  if (-not (Test-Path -LiteralPath $Exe)) { Write-Warning "The game is not there yet: $Exe (build it first; the shortcut itself does not need it)." }
  if (-not (Test-Path -LiteralPath $LinkDir)) { Write-Error "Refusing: no folder $LinkDir"; exit 2 }
  if ($PSCmdlet.ShouldProcess($LinkPath, "Create the logon shortcut")) {
    $Shell = New-Object -ComObject WScript.Shell
    $Link = $Shell.CreateShortcut($LinkPath)
    $Link.TargetPath = $PsExe
    $Link.Arguments = $LinkArgs
    $Link.WorkingDirectory = if ($Installed) { $InstallRoot } else { $RepoRoot }
    $Link.WindowStyle = 7
    $Link.Description = "TERRAIN RUN ARCADE"
    if (Test-Path -LiteralPath $Exe) { $Link.IconLocation = "$Exe,0" }
    $Link.Save()
    Write-Launch "Created the shortcut $LinkPath"
    $RemoveHint = if ($InstallDir) { " -InstallDir `"$InstallDir`"" } else { "" }
    Write-Host "Remove it with: powershell -ExecutionPolicy Bypass -File `"$ThisScript`" -Uninstall$RemoveHint"
  } else {
    Write-Host "Nothing was created."
  }
  if (-not $InstallDir) { Write-Host "For a start from power-on, also turn on automatic sign-in for this Windows account (netplwiz or Sysinternals Autologon). This script does not do that." }
  exit 0
}

# ----------------------------------------------------------------------------------------------------------------------
# The checks
# ----------------------------------------------------------------------------------------------------------------------
if (-not $DryRun) {
  try { if ((Test-Path -LiteralPath $LogFile) -and (Get-Item -LiteralPath $LogFile).Length -gt 1MB) { Move-Item -LiteralPath $LogFile -Destination ($LogFile + ".1") -Force } } catch { }
}
Write-Launch "TERRAIN RUN ARCADE launcher: $Exe"
if (-not (Test-Path -LiteralPath $Exe)) {
  Write-Launch "No $GameName.exe at $Exe (windows\Build-Arcade.ps1 builds it; -Exe names another one)." "FIX"
  if (-not $DryRun) { Write-Error "Refusing: no $GameName.exe at $Exe"; exit 2 }
}

# One at a time: the game, and the launcher that watches it.
$Mutex = $null
$HoldsMutex = $false
$Running = Get-GameProcess
if ($Running.Count -gt 0 -and -not $AllowMultiple) {
  Write-Launch ("{0} is already running (PID: {1}). Pass -AllowMultiple to start another instance." -f $GameName, (($Running | Select-Object -ExpandProperty Id) -join ", ")) "WARN"
  if (-not $DryRun) { exit 0 }
}
if (-not $DryRun -and -not $AllowMultiple) {
  try {
    $Mutex = New-Object System.Threading.Mutex($false, "Local\TerrainRunARCADE-launcher")
    try { $HoldsMutex = $Mutex.WaitOne(0) } catch [System.Threading.AbandonedMutexException] { $HoldsMutex = $true }
  } catch { $Mutex = $null; $HoldsMutex = $true }   # no mutex on this system: the process check above is the guard
  if (-not $HoldsMutex) {
    Write-Launch "Another arcade launcher is already watching the game. Pass -AllowMultiple to start one anyway." "WARN"
    exit 0
  }
}

# The screen.
$Mode = if ($Windowed) { "-windowed" } else { "-fullscreen" }
$W = 0; $H = 0
$Detected = Get-PrimaryMode
if ($Res) {
  if ($Res -notmatch '^\s*(\d{3,5})\s*[xX]\s*(\d{3,5})\s*$') { Write-Error "Refusing: -Res must look like 1920x1080 (got '$Res')"; exit 2 }
  $W = [int]$Matches[1]; $H = [int]$Matches[2]
  Write-Launch ("Screen: {0}x{1} {2} (asked for with -Res or ARCADE_RES)." -f $W, $H, $Mode.TrimStart("-")) "OK"
  if ($Detected -and -not $Windowed -and ($Detected.W -ne $W -or $Detected.H -ne $H)) {
    Write-Launch ("Screen: the primary monitor is at {0}x{1}; full screen at {2}x{3} will change its mode or scale the picture." -f $Detected.W, $Detected.H, $W, $H) "WARN"
  }
} elseif ($Windowed) {
  $W = 1440; $H = 810
  Write-Launch "Screen: 1440x810 windowed." "OK"
} elseif ($Detected) {
  $W = $Detected.W; $H = $Detected.H
  Write-Launch ("Screen: {0}x{1} at {2} Hz, full screen ({3})." -f $W, $H, $Detected.Hz, $Detected.Source) "OK"
} else {
  $W = 1920; $H = 1080
  Write-Launch "Screen: could not read the monitor's mode; using 1920x1080 full screen. Pass -Res WxH to set it." "WARN"
}
# The Windows display scale. This game build is not DPI aware (as the booth's), so on a scaled display it is shown a smaller screen and Windows stretches its picture. Reads one value.
if (-not $Windowed) {
  $Scale = 1.0
  try { $Dpi = [int](Get-ItemProperty -Path "HKCU:\Control Panel\Desktop\WindowMetrics" -Name AppliedDPI -ErrorAction Stop).AppliedDPI; if ($Dpi -ge 96) { $Scale = $Dpi / 96.0 } } catch { }
  if ($Scale -gt 1.01) {
    Write-Launch ("Screen: the Windows display scale is {0} %. The game is not DPI aware: in full screen it renders about {1}x{2} and Windows stretches that to the monitor. For the monitor's own pixels set the scale to 100 % (Settings > System > Display)." -f [int][Math]::Round($Scale * 100), [int][Math]::Round($W / $Scale), [int][Math]::Round($H / $Scale)) "NOTE"
  }
}

# Self-update: only in an installed release, and only through the updater script beside this launcher (dot-sourcing it defines functions and runs nothing).
$UpdaterScript = Join-Path $Here "arcade_updater_win.ps1"
$Updater = $null
$UseUpdater = $false
if ($Installed) {
  $UpdaterLoaded = $false
  $InstalledTag = ""
  if (Test-Path -LiteralPath $UpdaterScript -PathType Leaf) {
    try { . $UpdaterScript; $UpdaterLoaded = [bool](Get-Command Invoke-ArcadeGameWithUpdates -ErrorAction SilentlyContinue) }
    catch { Write-Launch ("Could not load the updater ({0}): {1}" -f $UpdaterScript, $_.Exception.Message) "WARN" }
  }
  if ($UpdaterLoaded) { try { $Version = Get-InstalledVersion $InstallRoot; if ($Version) { $InstalledTag = [string]$Version.tag } } catch { } }
  if (-not $UpdaterLoaded) { Write-Launch "Self-update: off (no usable arcade_updater_win.ps1 beside this launcher)." "NOTE" }
  elseif (-not $InstalledTag) { Write-Launch "Self-update: off ($InstallRoot has no version.json, so it is not an installed release)." "NOTE" }
  elseif ($NoUpdate) { Write-Launch "Installed release $InstalledTag. Self-update: off (-NoUpdate)." "NOTE" }
  elseif ($Once) { Write-Launch "Installed release $InstalledTag. Self-update: off for this single start (-Once)." "NOTE" }
  else {
    $UseUpdater = $true
    if (-not $DryRun) {
      try { $Updater = New-ArcadeUpdater -InstallRoot $InstallRoot } catch { $UseUpdater = $false; Write-Launch ("Self-update: off, the updater did not start: {0}" -f $_.Exception.Message) "WARN" }
    }
    if ($UseUpdater) { Write-Launch ("Installed release {0}. Self-update: on (its log: {1})." -f $InstalledTag, (Join-Path $InstallRoot "Updates\updater.log")) "OK" }
  }
}

# The tokens: where they would come from, never their contents.
$IonState = Get-TokenState "CESIUM_ION_TOKEN" "cesium_ion_token"
if ($IonState -eq "missing") { Write-Launch "No Cesium ion token found; terrain will not stream." "FIX" } else { Write-Launch "Cesium ion token: $IonState." "OK" }
$SplatState = Get-TokenState "GT_SPLAT_ION_TOKEN" "cesium_ion_splat_token"
if ($SplatState -eq "missing" -and $env:BOOTH_SPLAT -ne "0") { Write-Launch "No splat ion token found; the finale target shows placeholder boxes." "WARN" }

Test-KeyboardMode
Test-KeyboardShortcuts
if ($DryRun) {
  if ($LinkPath -and (Test-Path -LiteralPath $LinkPath)) { Write-Host "Logon shortcut: installed ($LinkPath)." } else { Write-Host "Logon shortcut: not installed (-Install creates it)." }
}

# The game's command line. No uploader: nothing here starts one, and BOOTH_FOLLOWUP=0 says so to anything this process starts.
$env:BOOTH_FOLLOWUP = "0"
$SplatArgs = if ($env:BOOTH_SPLAT -eq "0") { @("-GTNoSplatTarget") } else { @() }
$KioskArgs = if ($NoKiosk) { @() } else { @("-GTKiosk") }
# -GTArcadeStatus: the game writes the status file the updater reads and takes its request to leave (only while nobody plays). Passed only when the updater runs.
$StatusArgs = if ($UseUpdater) { @("-GTArcadeStatus") } else { @() }
# 60 FPS cap as at the booth (menu heat-soak, tearing on a 60 Hz monitor). -unattended: a crash exits instead of waiting behind a dialog box, so the watchdog can restart it.
$TlsArgs = @(Get-TlsArgs)
$ArgLine = Join-GameArgs (@($ExtraArgs) + $TlsArgs + $SplatArgs + $KioskArgs + $StatusArgs + @("-unattended", $Mode, "-ResX=$W", "-ResY=$H", '-ExecCmds="t.MaxFPS 60"'))
$Policy = if ($Once) { "once, no restart" } elseif ($RestartAlways) { "restart after every exit" } else { "restart after a crash (exit code other than 0)" }
if ($UseUpdater) { $Policy += "; a restart the updater asks for comes at once" }

if ($DryRun) {
  Write-Host ""
  Write-Host "Would start: `"$Exe`" $ArgLine"
  Write-Host "Watchdog:    $Policy; back-off $BackoffSeconds s doubling to $BackoffMaxSeconds s"
  Write-Host "Launcher log: $LogFile"
  Write-Host "Nothing was started or changed."
  if ($FixCount -gt 0) { exit 1 }
  exit 0
}

function Start-Game {
  $Psi = New-Object System.Diagnostics.ProcessStartInfo
  $Psi.FileName = $script:Exe
  $Psi.Arguments = $script:ArgLine
  $Psi.UseShellExecute = $false
  # Token handling as booth_launch_win.ps1: the environment variable wins, otherwise the file, whitespace removed. The game inherits this process's environment; a value read
  # from the file is taken out of it again as soon as the game has started. Never printed, logged or written.
  $SetIon = $false
  $SetSplat = $false
  $SetByInstall = @()
  try {
    # An installed release: its own Tokens folder comes first, through the updater's function (it returns the NAMES it set, never a value).
    if ($script:Installed -and (Get-Command Sync-ArcadeGameToken -ErrorAction SilentlyContinue)) {
      # Also leave a copy where the game itself looks (GroundTruth\Config\Private), so an exe started without this launcher still streams. State only, never the value.
      try { $GameTok = Sync-ArcadeGameToken -InstallRoot $script:InstallRoot; Write-Launch "Cesium ion token for the game's own lookup (Config\Private): $GameTok." } catch { }
    }
    if ($script:Installed -and (Get-Command Import-ArcadeTokens -ErrorAction SilentlyContinue)) {
      try { $Names = Import-ArcadeTokens -InstallRoot $script:InstallRoot; $SetByInstall = @($Names | ForEach-Object { $_ } | Where-Object { $_ -eq "CESIUM_ION_TOKEN" -or $_ -eq "GT_SPLAT_ION_TOKEN" }) } catch { $SetByInstall = @() }
    }
    if (-not $env:CESIUM_ION_TOKEN) {
      $TokenFile = Join-Path $env:USERPROFILE ".config\groundtruth\cesium_ion_token"
      if (Test-Path $TokenFile) { $env:CESIUM_ION_TOKEN = ((Get-Content -Raw $TokenFile) -replace '\s', ''); $SetIon = $true }
    }
    if (-not $env:GT_SPLAT_ION_TOKEN) {
      $SplatTokenFile = Join-Path $env:USERPROFILE ".config\groundtruth\cesium_ion_splat_token"
      if (Test-Path $SplatTokenFile) { $env:GT_SPLAT_ION_TOKEN = ((Get-Content -Raw $SplatTokenFile) -replace '\s', ''); $SetSplat = $true }
    }
    return [System.Diagnostics.Process]::Start($Psi)
  } finally {
    if ($SetIon) { Remove-Item Env:CESIUM_ION_TOKEN -ErrorAction SilentlyContinue }
    if ($SetSplat) { Remove-Item Env:GT_SPLAT_ION_TOKEN -ErrorAction SilentlyContinue }
    foreach ($Name in $SetByInstall) { Remove-Item ("Env:" + $Name) -ErrorAction SilentlyContinue }
  }
}

# One start: park the pointer, start the game, say so. Returns the Process, or nothing when the start failed.
function Start-GameWatched {
  # Full screen: park the Windows pointer in the bottom right corner (the game shows its own pointer only where the trackball is used).
  if (-not $script:Windowed -and ("GTArcadeDisplay" -as [type])) { try { [void][GTArcadeDisplay]::SetCursorPos($script:W - 1, $script:H - 1) } catch { } }
  $P = $null
  try { $P = Start-Game } catch { Write-Launch ("Could not start the game: {0}" -f $_.Exception.Message) "WARN" }
  if ($P) { Write-Launch ("Started {0} (PID {1})." -f $script:GameName, $P.Id) }
  return $P
}

# ----------------------------------------------------------------------------------------------------------------------
# Start, wait, restart after a crash
# ----------------------------------------------------------------------------------------------------------------------
Write-Launch "Game switches: $ArgLine"
Write-Launch "Watchdog: $Policy."
$Watchdog = $null
if ($Updater -and -not $NoWatchdog -and (Get-Command Invoke-ArcadeWatchdogTick -ErrorAction SilentlyContinue)) {
  try { $Watchdog = New-ArcadeWatchdog -InstallRoot $InstallRoot -FrozenSeconds $FrozenSeconds -NightlyAt $NightlyRestart } catch { $Watchdog = $null }
}
Write-Launch ("Freeze watchdog: {0}." -f $(if ($Watchdog) { "on (looks every $WatchdogSeconds s, frozen after $FrozenSeconds s of no heartbeat, nightly restart " + $(if ($NightlyRestart -and $NightlyRestart -ine "off") { "at $NightlyRestart" } else { "off" }) + ")" } else { "off (no updater, or -NoWatchdog)" }))
$Delay = [Math]::Max(1, $BackoffSeconds)
$Restarts = 0
$QuickUpdateRestarts = 0
$Code = 0
try {
  while ($true) {
    # The updater's three calls (before a start, every few seconds while the game runs, after it ended) never stop a game somebody could be playing: see arcade_updater_win.ps1.
    if ($Updater) { try { $Before = Invoke-ArcadeUpdateBeforeLaunch $Updater; if ($Before -and $Before.Applied) { Write-Launch ("Update applied before this start: {0}." -f $Before.Tag) } } catch { } }
    $Started = Get-Date
    $After = $null
    $Proc = Start-GameWatched
    if ($Proc) {
      if ($Updater) {
        $WdNext = (Get-Date).AddSeconds([Math]::Max(5, $WatchdogSeconds))
        while (-not $Proc.WaitForExit([int]([Math]::Max(0.1, $UpdateTickSeconds) * 1000))) {
          try { [void](Invoke-ArcadeUpdateTick $Updater -GameProcess $Proc) } catch { }
          if ($Watchdog -and (Get-Date) -ge $WdNext) {
            $WdNext = (Get-Date).AddSeconds([Math]::Max(5, $WatchdogSeconds))
            $WdWord = "error"; try { $WdWord = Invoke-ArcadeWatchdogTick $Watchdog $Proc } catch { }
            if ($WdWord -like "killed-*" -or $WdWord -eq "kill-limit" -or $WdWord -like "nightly-*") { Write-Launch ("Watchdog: {0}." -f $WdWord) "WARN" }
          }
        }
      }
      $Proc.WaitForExit()
      $Code = $Proc.ExitCode
      $Proc.Dispose()
      if ($Updater -and (Get-Command Write-ArcadeCrashNote -ErrorAction SilentlyContinue)) { try { Write-ArcadeCrashNote $InstallRoot $Code } catch { } }   # "game crashed: <the fatal line>" in Updates\updater.log
      # The package's small starter exe waits for the real game and hands its exit code on. Should it ever return first, give the game itself a moment to go.
      if (-not $AllowMultiple) { for ($I = 0; $I -lt 15 -and (Get-GameProcess).Count -gt 0; $I++) { Start-Sleep -Seconds 2 } }
      if ($Updater) { try { $After = Invoke-ArcadeUpdateAfterExit $Updater } catch { $After = $null } }
      if ($Updater -and -not ($After -and $After.Relaunch) -and (Get-Command Test-ArcadeRestartNeededExit -ErrorAction SilentlyContinue) -and (Test-ArcadeRestartNeededExit $InstallRoot)) {
        $After = @{ Relaunch = $true; Applied = $false; RolledBack = $false; Tag = "" }
        Write-Launch "The game asked for a restart (restart_needed in its last status): starting it again."
        try { Write-ArcadeUpdateLog $InstallRoot "the game left on its own with restart_needed (engine name table large): starting it again" } catch { }
      }
    } else {
      $Code = -1
    }
    $Ran = [int]((Get-Date) - $Started).TotalSeconds
    Write-Launch ("{0} ended after {1} s with exit code {2}." -f $GameName, $Ran, $Code)
    if ($After -and $After.Relaunch) {
      # The game left because the updater asked, or a just-updated game went down: the updater says start it again. That is not a crash and not the staff quitting. Five such
      # restarts in a row after runs of under 10 s fall through to the watchdog's own rules, so nothing can spin.
      if ($Ran -ge 10) { $QuickUpdateRestarts = 0 } else { $QuickUpdateRestarts++ }
      if ($QuickUpdateRestarts -le 5) {
        $What = if ($After.RolledBack) { "the last update was taken back" } elseif ($After.Applied) { "update applied: " + $After.Tag } else { "no update this time" }
        Write-Launch ("Restarting for the updater ({0})." -f $What)
        Start-Sleep -Seconds 1
        continue
      }
    }
    if ($Once) { break }
    if ($Code -eq 0 -and -not $RestartAlways) { Write-Launch "A clean exit: the launcher stops too."; break }
    if ($MaxRestarts -ge 0 -and $Restarts -ge $MaxRestarts) { Write-Launch "Restart limit reached ($MaxRestarts): the launcher stops." "WARN"; break }
    if ($Ran -ge $HealthySeconds) { $Delay = [Math]::Max(1, $BackoffSeconds) }
    $Restarts++
    $Why = if ($Code -eq 0) { "restarting after a clean exit" } else { "the game crashed or was killed" }
    Write-Launch ("{0}: restart {1} in {2} s." -f $Why, $Restarts, $Delay) "WARN"
    Start-Sleep -Seconds $Delay
    $Delay = [Math]::Min($Delay * 2, [Math]::Max(1, $BackoffMaxSeconds))
  }
} finally {
  if ($Mutex) { if ($HoldsMutex) { try { $Mutex.ReleaseMutex() } catch { } }; $Mutex.Dispose() }
}
exit $Code
