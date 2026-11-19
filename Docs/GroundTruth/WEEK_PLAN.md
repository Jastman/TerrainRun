# TERRAIN RUN: Nov 12 to Nov 20 plan (end-to-end booth demo)

Written Thu 2026-11-12. Derived from PLAN.md section 3 (milestones) and section 8 (decisions). Freeze is Fri Nov 20 because Jake is away the week of Nov 23. Rules: CLAUDE.md (one task per session, max 2 concurrent, Sonnet/medium by default, Opus/high only where listed).

## Budget
- Extra usage $438 of $1,000 (43%) on Nov 12; about $562 left. Resets Mon Nov 30, 7:00 PM EST.
- Jake is away Sat 11/21 to Sat 11/28 (no steering, no approvals): everything that needs his yes must land by Fri 11/20; only the unattended soak script runs while he is gone. Only about 8 working days of spend remain before then.
- Target: <= $50 per working day (about $400 through Nov 20), $160 reserve for fixes and Nov 29 to 30. Run `/budget` at the start of each day. If a day goes over $65, cut scope from the cut line below, not quality of the hero loop.
- Early demo: Jake wants a recordable end-to-end loop for his team on Fri 11/13 (screen recording of the editor-launched game via `Scripts/play_petrel.sh`; packaging a standalone build is a stretch only with >= 40 GiB free and his yes).
- One Opus/high session is budgeted (look and feel pass, Tue). Everything else Sonnet/medium; Haiku via agents for logs, QA scripts, screenshots, attribution.

## Day by day
| Day | Goal | Sessions (max 2) | Jake needed |
|---|---|---|---|
| Thu 11/12 | FX legibility fixed; plan agreed | A: `gt-fx-fix` (Sonnet) streaks, M/S size, softer crash flash, debris. B: none (editor busy) | 15 min pad re-fly of `Scripts/play_petrel.sh` (warning early enough? 1.2 m hull forgiving? enough turn?). Say yes/no to P2. Approve softer flash look. Answer: booth terrain is Waimea or Milford? |
| Fri 11/13 | EARLY RECORDABLE LOOP for the team; Gate 2: go/no-go on splat | A: P2 (Sonnet, started Nov 12 as `gt-p2`; priority: title, HUD declutter, radar legibility, then the rest): HUD declutter, radar legibility in world, Brief preview, top-down minimap, TERRAIN RUN title on Wall. B: sound pack (Sonnet, no UE build): generate and license-log SFX and music stems (rotor/prop, radar ping, lock tone, crash, UI) with ElevenLabs sound-effects tool; import after P2 lands | Splat go/no-go (needs a booth-legal capture tiled in ion; if not there, NO-GO, authored compound stays the core). Yes/no on ion uploads (decision k) |
| Sat 11/14 | Land P2; sound wired | A: sound integration into Flight/Flow (Sonnet). B: follow-up backend B1 to B3 (Sonnet, no UE build) if not already done | optional: confirm the hosting answer (decision p) |
| Sun 11/15 | Rest day, no sessions | none | Re-fly P2 build for 15 min if you want; list only the 3 worst things |
| Mon 11/16 | P3 and flow: Drop scene, Choose (skipped with one aircraft), Brief; LANTERN keep-or-swap decision | A: P3 Drop + Choose + Brief polish (Sonnet). B: acquisition sequence (the "found it, lock, exposed" beat) after A's UI lands, or backend B3 | LANTERN keep or swap to MOTH. If no time to decide, ship PETREL only |
| Tue 11/17 | Full loop: Wall, Drop, Brief, Fly, Scan (05C), Debrief, Recap (06B) with auto-reset; AAA pass | A: full-loop wiring + 05C + 06B cards from capability log (Sonnet). B (afternoon, after A): look pass (Opus, high, capped at 70 turns): lighting, haze, floor hologram, one reference shot at fixed camera. Perf measured with vector layers on | Fly the full loop once end to end |
| Wed 11/18 | Playtest 2: 8+ strangers; first-60-second success rate | A: QA smoke script and frame-time CSV (Haiku via agent). B: morning fix list from Tuesday (Sonnet) | Recruit 8+ players, run it for an hour with notes. This is the day that matters most; protect it |
| Thu 11/19 | Debrief, QR, lead capture; capability log truthful; soak build tagged | A: QR plus landing page plus email copy wired to the log (Sonnet). B: Windows build and quality tier check if a Windows machine is named (decision n), else skip and say so | Hosting, consent and copy approvals (decision p); yes to tag the build; name the booth machine |
| Fri 11/20 | FREEZE: tagged soak build, cheat sheet, rollback steps | A: attribution/provenance sweep and claims check (Haiku), cheat sheet and rollback doc (Sonnet). B: blocker fixes only | Yes to backup commit and tag; create the read-only booth ion token (decision o); start soak |
| Sat 11/21 to Sat 11/28 | 8 h+ unattended soak with watchdog; Jake away, no sessions | none (script only) | nothing; review the soak log after he is back |

## Look requests from Jake (Nov 12, Waimea run)
- Sky looks washed out: want a blue sky with clouds (sky atmosphere, sun, volumetric or layered clouds, haze tuned, not white-out).
- Terrain looks very low resolution: check Cesium tileset Maximum Screen Space Error and quality tier, imagery source and zoom level, and whether World Terrain detail is being capped at distance. Measure frame time after any change.
- Owner: one look session (Opus, high, capped at 70 turns, per CLAUDE.md since it is look/shader work), started as soon as `gt-fx-fix` finishes so only 2 sessions run. Target: a before/after frame pair reviewed through `shot-reviewer` for Fri 11/13's recording, otherwise Tue 11/17.

## Cut line (drop in this order if behind)
1. LANTERN and HALCYON (ship PETREL only; Choose screen auto-skips).
2. Splat card (authored compound stays the core target; recon viewer or pre-rendered clip as fallback).
3. Vector layers on the Fly view (keep on Drop/Brief).
4. Top-down minimap, then acquisition sequence polish.
5. Never cut: Wall, Fly with radar margin and lock, crash/debrief, auto-reset, attribution, truthful capability cards, soak.

## Standing gates
- Before every build: `pgrep -fl 'UnrealEditor|UnrealBuildTool|dotnet'` empty (ignore macOS UnrealEditorServices) and `df -h /` >= 25 GiB (tell Jake below 20; it was 28 on Nov 12).
- Each day ends with a `/handoff`; each session ends at about 150 turns or 300k context.
- Nothing is claimed as a visual result until a `shot-reviewer` verdict or Jake's eyes confirm it.
- ~100 uncommitted files: ask Jake for a backup commit decision (suggest Fri Nov 13 or at the latest Thu Nov 19).

## Open decisions to close this week (PLAN.md section 8)
- Now: P2 go (line 385), booth terrain pick (f), softer flash.
- Fri 11/13: splat go/no-go; ion uploads (k); vector data source (j).
- Mon 11/16: LANTERN keep or swap.
- By Thu 11/19: hosting and consent (p), booth machine and specs (n), Google tile grading question (q, can stay unanswered if no dusk look).
- Fri 11/20: booth read-only ion token (o).
