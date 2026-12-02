# QR "flight code not found" (2026-11-28)

Cause: the QR (`terrainrun.netlify.app/f/<code>`, `GTQrCode.h`) is fine. Flights only reach the site through `Tools/followup/booth_followup.py`, and `Scripts/booth_launch_mac.sh` never started it. Live `/api/flight` returned 404 for EX34K9 and GP8Q4P; their rows are in the sandbox `flights.tsv`/`leaderboard.tsv`.

Changed (uncommitted, script-only, no UE rebuild):
- `Scripts/booth_launch_mac.sh`: starts the uploader in the background (one copy, without the ion token in its environment), log `~/Library/Logs/TerrainRun/booth_followup.log`. `BOOTH_FOLLOWUP=0` skips it.
- `booth_followup.py`: durable queue (`~/Library/Application Support/TerrainRun/pending.json` + `recordings/`), 60 s retry, single-instance lock, records on any `-> Fly` (flow now goes Launch -> Fly), and `--backfill all|codes`.
- Docs: Site/README.md (Booth side), QR_FLOW_TEST.md bugs 3 and 7.

Tested against a local Python mock of /api/flight that serves the real Site/: replayed the real log lines, uploads OK, outage then retry OK, backfill of a crashed flight OK, page /f/ex34k9 shows the flight and plays the video.
Not done (needs Jake's yes): any live write (backfill the existing codes, or a real packaged run that uploads).

## Update (later 2026-11-28)
- Live: EX34K9 and GP8Q4P backfilled (Jake: yes). Real packaged Mac run via booth_launch_mac.sh: DZ6R8J uploaded with video automatically; /f/dz6r8j, API and video all live.
- Windows: booth_followup.py is now cross-platform (msvcrt lock, %LOCALAPPDATA%\TerrainRun queue, gdigrab capture, log reopened per read so UE can rotate it, board derived from <Saved>/Logs, BOM/CRLF safe, score-only when ffmpeg missing, --logfile). booth_launch_win.ps1 starts it hidden without the ion token. Tested on Mac with a simulated Windows layout; never run on Windows. Windows PC needs Python 3, ffmpeg, booth key file. Reaches Windows only via a mirror publish (needs Jake's yes). Nothing committed.
