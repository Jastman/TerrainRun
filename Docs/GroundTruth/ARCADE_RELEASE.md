# Terrain Run ARCADE: release, install, overnight self-update

The cabinet PC installs the game from a GitHub Release of the public repo `Jastman/TerrainRun` and then keeps itself up to date at night.
Tags are `arcade-<yyyy.mm.dd>-<n>` (for example `arcade-2026.12.07-1`); the updater takes the newest by date, then by number, and skips drafts and pre-releases.

**Plane controls (cabinet and keyboard streams):** Pull back (Down arrow) to climb, push forward (Up arrow) to dive. On the briefing, press C (button 3, Space on P1's keyboard) to reverse pitch for the session. Read the displayed climb direction before launch. Map arrows directly, without an extra inversion. The [panel sheet](panel_stickers/arcade_panel_labels.pdf) shows the default.

| File | What it is |
|---|---|
| `windows\Release-Arcade.ps1` | Cuts the bundle from the packaged game into `Saved\Release\<tag>\`. Uploads nothing. |
| `windows\Install-Arcade.ps1` | First install on a cabinet (also a release asset). |
| `Unreal\GroundTruth\Scripts\arcade_updater_win.ps1` | Every updater function, `-Once`, `-Status`, `-Rollback`. Ships in the bundle as `Launcher\`. |
| `Unreal\GroundTruth\Scripts\arcade_launch_win.ps1` | The launcher. In an installed release it loads the updater beside it and gives it three turns: before each start, every 5 s while the game runs, after it ended. `-NoUpdate` and `-Once` switch that off. |
| `Source\GroundTruth\Arcade\GTArcadeStatus.h`, `GTArcadeStatusSubsystem.*` | The game's side: the status file and the quit request. It reads the flow director's public snapshot; the director has no hook. |
| `Tools\arcade_release\` | `Test-ArcadeUpdater.ps1` (the cycle with a stand-in game), `Test-ArcadeUpdateRealGame.ps1` (the cycle with the real game), `feed_http_server.py` (a local stand-in for the GitHub API), `check_exe_icon.py` (does an exe carry the arcade icon). |

## 1. Cut a release (the lead)

1. `windows\Build-Arcade.ps1`, then check the icon: `python -I Unreal\GroundTruth\Tools\arcade_release\check_exe_icon.py Saved\Packaged\TerrainRun-ARCADE\Windows\TerrainRunARCADE.exe` must say MATCH.
2. `powershell -NoProfile -ExecutionPolicy Bypass -File windows\Release-Arcade.ps1 -Version arcade-<yyyy.mm.dd>-<n>`
   It refuses when the packaged exe is missing or running, and holds the arcade build and run locks while it reads the package.
3. Read `release_notes.md` in the output folder. It is the hand-written `Docs\GroundTruth\release_notes\next.md` when that file exists (see "Release notes" below), else the commit subjects since the last `arcade-*` tag.
4. Publish with the `gh release create ...` line the script prints (it lists every file to upload; `latest.json` stays local).

### Release notes (5 lines)

1. Before cutting, edit `Docs\GroundTruth\release_notes\next.md`: a short "What's new" bullet list in plain English for players and staff (3 to 8 bullets, what they will notice, no code words).
2. Replace every `WRITE ME` line; `Release-Arcade.ps1` refuses to run while one is left, and without `next.md` it falls back to the raw commit subjects.
3. The script wraps your text with the title, build time and install steps into `release_notes.md`, uploads it as an asset, and the `gh release create` line uses it as the release text.
4. A cabinet's updater saves that file as `<install>\release_notes.md` beside the installed version; the game's Settings screen shows it under WHAT'S NEW (the Install part is left out).
5. After publishing, move `next.md` to `release_notes\<tag>.md` and put the template back.

The bundle is the package without `GroundTruth\Saved`, `Engine\Saved` and any tile cache, plus `Launcher\`, `Icon\`, `Tokens\` and `version.json`.
It travels as zip parts whose paths start at the install folder:

| Part | Content | Installed |
|---|---|---|
| `core` | exes, engine files, launcher, icon | always |
| `paks` | cooked content | always |
| `data` | `GroundTruthData` (missions, radar floors, the Wall film, audio with the two music WAVs and `LICENSES.md`), `Config` | always |
| `tokens` | the `Tokens` folder | when the release carries it |
| `symbols` | the `.pdb` files | only with `Install-Arcade.ps1 -Symbols` |

GitHub refuses an asset of 2 GiB or more. A part zip over `-MaxPartBytes` (default 1.9 GiB) is cut into `.001`, `.002` ... pieces and joined again on the cabinet.
The zips are written with .NET `ZipArchive` in create mode (streamed, no 2 GB limit; `Compress-Archive` is not used because it has one) and unpacked with `tar.exe`.
`version.json` lists the tag, the UTC build time, the git commit, every part and piece with size and SHA-256, and every file with size and SHA-256.
`SHA256SUMS.txt` covers the uploaded files. `latest.json` makes the release folder a local feed (`-Feed <folder>`: a USB stick, the tests).

**Tokens.** By Jake's decision the two Cesium ion token files (and any `-EnvFile`) are copied into the `tokens` part as opaque bytes: never read as text,
never listed in `version.json`, never printed. **A public release makes that zip readable by anybody until the tokens are revoked.** To keep them private,
do not upload the `...-tokens.zip` file (the cabinet then keeps the tokens it already has), or cut the release with `-NoTokens`. Restrict the tokens'
scopes in Cesium ion either way.

## 2. Install a cabinet

Download `Install-Arcade.ps1` from the release and run `powershell -NoProfile -ExecutionPolicy Bypass -File Install-Arcade.ps1`
(`-InstallRoot`, default `C:\TerrainRunARCADE`; `-Feed <folder>` for no network; `-Startup` to start at sign-in: a shortcut in the user's Startup folder,
not a scheduled task, so it needs no admin rights and is removed by deleting it). It makes the Desktop shortcut "Terrain Run ARCADE" with the arcade icon.
The launcher's own `-Install` and `-Uninstall` write and remove the same Startup file (Windows does not tell the two spellings of its name apart); use
them when the logon start needs launcher options such as `-Res`.
The PC needs the Visual C++ 2015-2022 x64 runtime; the installer says so when it is missing.

```
<install>\TerrainRunARCADE.exe, Engine\, GroundTruth\{Binaries,Content,Config}    the game (replaced by an update)
<install>\Launcher\, Icon\, Tokens\, version.json                               the bundle's own files (replaced by an update)
<install>\GroundTruth\Saved\        scores, logs, arcade_status.json           NEVER moved
<install>\Updates\                  state.json, updater.log, downloads         the updater's
<install>\Previous\                 the version before the last update         for rollback
```
The tile cache is outside the install (`%LOCALAPPDATA%\TerrainRun\cesium-request-cache.sqlite`); a file of that name inside it is left alone too.

### Desktop and Pixel Streaming controls

With the arcade input profile on (the default), **Button 1 confirms** and **Button 2 backs out**. Either cabinet side works in shared menus. The stick moves the selection; it never confirms it.

The current desktop/streaming defaults are **Left Ctrl / Left Alt** for P1 and **A / S** for P2 (confirm / back). Navigate with the arrow keys on P1 or **R / F / D / G** (up / down / left / right) on P2. Focus the stream so it can forward the keys. `1` and `2` are the physical **START** buttons, not Button 1 or Button 2; **Space** is P1 Button 3.

For the authoritative mapping of a running build, use its startup log: the `GTARCIN` key-map table prints each side's `button 1`, `button 2`, `stick`, `Start`, and `coin` keys directly from the bindings used to read input. The [source map](../../Unreal/GroundTruth/Source/GroundTruth/Arcade/GTArcadeKeyMap.h) lists the expected encoder keys; rows marked `UNVERIFIED` haven't been checked on physical hardware. Press **START + COIN** together on one side for Settings; the staff chords are unchanged.

### First install with the usage-stats key
1. The key is NOT in the public release or the repo. The Mac session sets `STATS_KEY` in Netlify (the insights site, see `INSIGHTS_STATS_HANDOFF.md`); that same value is typed once on each cabinet.
2. At install: `Install-Arcade.ps1 -PromptStatsKey` asks for it with hidden input (nothing is echoed or logged), or `-StatsKeyFile <path>` copies a file that holds it as opaque bytes.
3. Either writes `%USERPROFILE%\.config\groundtruth\stats_key` (`-ConfigDir` for another folder in a test). The game also reads `<install>\Tokens\stats_key` and env `GT_STATS_KEY`.
4. The updater never touches the `.config` file, and an update or rollback keeps `<install>\Tokens\stats_key` when the release brings its own Tokens folder (`Keep-ArcadeStatsKey`; tested).
5. `Release-Arcade.ps1` has no key option: nothing about the key can enter the public bundle.
6. Settings > Updates shows one line from `GroundTruth\Saved\arcade_stats_status.json` (state and last-sent time only, never the key): `STATS: ON`, `STATS: NO KEY`, `STATS: OFF`, or `STATS: OFFLINE (last sent <time>)`.
7. `NO KEY` after an install means the key step was skipped: run the installer again with `-StatsKeyFile` (it only installs something newer, so it just writes the key).
8. To change the key later, replace that one file; no restart of the updater is needed, the game reads it at its next upload.

## 3. "Never mid-play": the contract between the game and the launcher

The game, started with `-GTArcadeStatus`:
- writes `GroundTruth\Saved\arcade_status.json` (one line of JSON) every 10 s and at once on any change: `state` (`Starting`, a flow state `Wall` ... `Recap`,
  or `Exiting`), `on_wall`, `attract`, `session`, `idle_seconds` (since anybody touched a control; it keeps running through the attract flight and is zero
  while a visitor's session lasts), `utc_unix`, `pid`, `quit_poll`, `quit_armed`, `last_quit`;
- looks for `GroundTruth\Saved\arcade_quit.flag` once a second, **only while nobody is playing** (the Wall, or the attract flight the Wall starts by itself),
  deletes it, and answers in the status file. The request is one line: `quit reason=update min_idle=600 utc=<unix seconds>`;
- accepts only if it is unattended, untouched for `max(min_idle, 120 s)`, and the request is under 2 minutes old. Accepted means **armed**: the game leaves
  through its normal exit the next time the flow is **on the Wall**, and says `Exiting` / `last_quit: honoured`. Any touch before that cancels the request
  (`declined-touched`); after 15 minutes it lapses (`declined-timeout`). The game is the judge; nobody kills it.

Why "armed" and not simply "on the Wall and idle for 10 minutes": the logs of this PC show that an idle cabinet is on the Wall for one frame at a time. The first
attract flight starts 290 to 310 s after the Wall is reached, and every later one starts less than a second after the last ended (192 of 192). The literal
rule would never be true overnight, so the request is read during the attract flight as well and honoured only on the Wall.

Whoever reads the status file must open it with every sharing right (`FileShare ReadWrite, Delete`; `Read-ArcadeText` does). A reader that holds it the
ordinary way makes the game's replace fail for as long as it is open (measured). The game tries a failed write again after 0.25 s, and the last file
of an exit for up to a second. The other way round, the game does not answer a flag it cannot open that instant (the rename that put it there can
still hold it): it looks again a second later.

The launcher's side (the updater), every few seconds while the game runs:
1. Outside 22:00 to 06:00 US Eastern (`Eastern Standard Time`, which follows daylight saving): nothing at all.
2. Ask GitHub at most every 30 minutes (unauthenticated, with the ETag; offline is fine).
3. A newer release: download (resumed, every file checked by SHA-256), unpack to `Updates\<tag>\s`, check every file against `version.json`.
   Only while the status says nobody is playing, in slices of about 12 s.
4. When the status is fresh, `session` is false, the flow is on the Wall or in an attract flight, `idle_seconds >= 600` and at least 20 minutes of the window
   are left: write the flag. Then only wait. Unread after 30 s, or declined: take it back and try again in 10 minutes.
5. The game is gone and its last status says `honoured` (or it had accepted and left no last status at all): swap, start the game again, watch it.
   The launcher treats that exit as a restart, not as the staff quitting.

A staged update is also swapped in when the launcher itself starts inside the window, if the game's last status says the cabinet was idle for 10 minutes or is
that old. A game that went down under a player comes straight back unchanged.

A release's `Launcher\` scripts are used from the launcher's own next start (the next sign-in): the running launcher keeps the code it was started with
and watches the new game with it. A release whose launcher scripts do not parse is refused before any swap; a release that fails its checks three times
is not tried again.

### Settings and update now (the game's staff screen)

The staff open Settings with a deliberate hold: **ADMIN A + P1 coin + P2 coin together for 3 s, ADMIN B not pressed** (Arcade/GTArcadeSettings.h; every player control is ignored while ADMIN A is held alone).
It never collides with the staff exit (both admin buttons for 2 s). The old SETTINGS chip, Tab and the pad's Start open nothing while the cabinet profile is on. It opens only on a menu screen
(never in a flight, loading or the attract demo) and closes with button 2 or after 60 s without a touch. The UPDATES section shows APP VERSION (the running release's `version.json` tag, or the local `arcade-build.json` stamp), LAST UPDATED (matching install time or UTC build time), LAST CHECKED,
CHECK FOR UPDATES, INSTALL UPDATE (only when a newer release is known) and the newest release notes (scroll with the stick, left and right). MORE SETTINGS is the booth's volume and control rows.

The game never runs PowerShell. Two files in `GroundTruth\Saved`, answered by the launcher's updater within its tick (2 s):
- `arcade_update_request.json`, game to updater: `{"action":"check"|"install","utc_unix":N}`. The updater deletes it once read (older than 15 min: ignored).
- `arcade_update_state.json`, updater to game, polled about once a second while Settings is open: `currentTag`, `lastUpdatedUtc`, `lastCheckedUtc`, `latestTag`, `updateAvailable`, `notesPath`, `error`,
  `phase` (`idle`, `checking`, `downloading`, `ready`), `installReady`, `handledRequestUtc` (the `utc_unix` of the last request answered), `utc_unix`. No answer within 20 s shows "start the game with the launcher".
- `check` asks the release list at once, at any hour, and saves the newest release's notes (`Updates\notes\<tag>.md`). `install` is the staff's "update now": no night window, no idle time, but only while the game is on a
  menu screen. The updater downloads and verifies in the background (`phase` = `downloading`); when staged it reports `ready` and the GAME leaves by itself (its Settings screen is open, so nobody is flying);
  `Invoke-ArcadeUpdateAfterExit` takes that exit as honoured, swaps the files in and starts the game again. A failure shows on the screen and the flag is dropped. When it applies a release the updater copies the notes to `<install>\release_notes.md`.

### Posting real scores before opening

On the cabinet, start a ranked mission, finish it, and enter your initials on the Debrief. Return to the Wall to save the run and see it on that mission's rotating leaderboard page. Repeat for each mission you want to populate. Empty columns invite players to **BE THE FIRST TO SET A RECORD**; there are no preloaded scores. The cabinet keeps its own scores in `GroundTruth\Saved\GroundTruth\Arcade\scores_arcade.tsv`, and updates leave that file in place.

## 4. The swap and the rollback

The swap is a list of renames on one volume, written to `Updates\swap.journal.json` first: the installed entries go to `Previous\`, the staged ones come in.
A failed rename undoes the ones before it; a power cut is undone at the next start. When that happens after the game left on request, the swap is
tried once more at the restart; if it fails again the game comes back as it was and is not asked to leave again for 6 hours.
`GroundTruth\Saved`, `Updates`, `Previous` and tile cache files are refused
as swap entries whatever a bundle contains. The new release's `Tokens` folder replaces the old one; a release without one keeps the cabinet's.
The exe paths never change.

After a swap the new version is on watch. Healthy = a status newer than the swap, from a live process, in a flow state, for 20 s. If it exits twice before that,
or is still not healthy after 5 minutes, it is stopped, `Previous\` is put back, and that tag is never tried again (`Updates\state.json`, `blocked`).

Staff commands, from `<install>\Launcher`:
`arcade_updater_win.ps1 -Status` | `-Once [-IgnoreWindow] [-Feed <folder>]` (update now; never touches a running game) | `-Rollback`.
A cabinet that is switched off or asleep between 22:00 and 06:00 never updates by itself: close the game and run `-Once -IgnoreWindow`.
A file `<install>\Updates\disabled.txt` switches the overnight update off. Everything the updater does is in `<install>\Updates\updater.log`, with a
line `now: <answer>` whenever its answer changes (`outside-window`, `up-to-date`, `in-play`, `downloading`, `staging`, `waiting-idle`, `window-closing`,
`quit-requested`, `quit-armed`, `quit-declined`, `health-pending` ...): that is where to read why a cabinet did or did not update last night.

## 5. Tests

`powershell -NoProfile -ExecutionPolicy Bypass -File Unreal\GroundTruth\Tools\arcade_release\Test-ArcadeUpdater.ps1` runs the cycle in a temp folder with a
stand-in game exe (79 checks, about 4 minutes): release, install, window, check interval, resume, corrupt download, HTTP with Range through a local server,
no action outside the window or in a session, the update during the attract loop, rollback (dies at start; never reaches the Wall), a swap cut off half way,
a swap that fails after the game left, a game that left without a last status, tokens carried over, the command line. Its stand-in exes carry the game's
name: on a PC several sessions share, run it through `windows\With-ArcadeLock.ps1 -Name run`.

`Test-ArcadeUpdateRealGame.ps1` in the same folder does it with the real thing (36 checks, about 12 minutes; it takes the `run` lock itself): two releases
cut from the current package, a first install into a temp folder, and that install's launcher started the way the shortcut starts it, in a window, with the
second release as a local feed. The test-only settings go in through the environment and the updater writes them into its log: `ARCADE_UPDATER_FEED`,
`ARCADE_UPDATER_FAKE_NOW_UTC` (the clock), `ARCADE_UPDATER_MIN_IDLE` (120 s instead of 600); `-GTIdleAttract=20` brings the attract flight forward.
- 15:00 Eastern, nobody there: the only answer is `outside-window`, the feed is not asked, no request is written.
- 23:30, a scripted visitor flies a mission: the answer is `in-play`, nothing more is fetched or unpacked, and a quit flag laid by hand lies unread
  through the flight and on into the session.
- 01:00, nobody there: verified, asked in the attract flight once 120 s have passed, accepted, the game leaves by itself on the Wall with exit code 0,
  swap, restart, health watch, `-Status` reports the new tag; `GroundTruth\Saved` stays, the old version is in `Previous`.

Seen on 2026-12-07 (package of 17:42, 1280x720 window): 36 of 36; asked 136 s after the launcher started, the game gone 14 s later, swapped within a
second, the new game on the Wall 8 s after that, confirmed healthy 24 s later. It leaves nothing on the PC and deletes its work folder, which holds
copies of the token files.

The game's rules are plain C++ tests: `Source\GroundTruthTests\Test_ArcadeStatus.cpp` (19).
Not covered: a download from GitHub itself (the release list was read from the real API; the asset download ran against the local server only), a
rollback with the real game (stand-in only), full screen, the cabinet's own hardware.

## 6. Render quality (weak cabinet PC)

- Start the game with `-GTRenderQuality=fast|balanced|high` (default `balanced`; live equivalent: console variable `gt.Render.Quality` 0|1|2). Only TerrainRunARCADE.exe reads it; the booth exe renders as before.
- `balanced` (80 %) is the default and was measured (RTX 5070 Laptop, 1080p, Waimea flight: about 8 ms GPU, 5.5 ms render thread, 6 ms game thread against 16.7 ms). `fast` (about 2 ms less GPU) renders at 62 % (TSR upscale), drops Lumen reflections and the water mask shading, and takes the lighter shadow pool: use it when a Fly stays above 16.7 ms. `high` renders at 100 % with more shadow pages and 16x anisotropy (about 2 ms more GPU than balanced: only for a stronger PC).
- Water: Cesium World Terrain's water mask is shaded as sea (waves, tint, foam, sun glitter) on the missions (measured: no frame-time cost), and Free Fly coasts get a sea plane drawn over Google's patchy flat sea (+0.5 ms GPU; seen and tuned over New York only: Rio, Hong Kong, Dubai, Milford Sound and Aurlandsfjord use probed heights, +3.5 m cover bias, `gt.Water.SeaBiasM`, not yet looked at). `-GTNoWater` and `-GTNoSea` (or `gt.Water.Mask 0`, `gt.Water.Sea 0`) switch each off.
- The tier's console variables are one table in `Source\GroundTruth\Arcade\GTArcadeRenderQuality.cpp`; the water assets are built by `Scripts\look_water.py` (editor script, `windows\Run-EditorScript.ps1`).
- `-GTQuality=low|med|high` is the older Cesium terrain tier (tile error, cache) and is unrelated: leave it unset.
