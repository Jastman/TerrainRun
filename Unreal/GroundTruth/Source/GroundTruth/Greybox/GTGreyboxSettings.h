#pragma once

#include "CoreMinimal.h"

#include "Flight/GTAircraft.h"

/**
 * Console variables of the Gate 1 greybox (all read at the moment a mission is loaded or a run starts; set them on the command
 * line with -ExecCmds="gt.Aircraft HALCYON" or in the console):
 *   gt.Aircraft              LANTERN, PETREL (default) or HALCYON (MOTH, the spare, has no mission yet)
 *   gt.Mission               a mission_id from Config/missions.json; overrides gt.Aircraft (the mission decides the aircraft)
 *   gt.Greybox.Assist        1 (default) height assist on, 0 off (forces gt.Flight.Assist Off)
 *   gt.Flight.Crash          1 (default) the hull hitting the ground or a canyon wall is a CRASH that ends the run (Debrief shows CRASHED); 0 the old bounce; -GTNoCrash
 *   gt.Flight.PullUp         0 (default) 1 = a LIGHT pull-up in the last moments before a predicted terrain impact; -GTPullUp
 *   gt.Flight.Assist         Auto (default: each aircraft's own; PETREL Off since 2026-11-10, LANTERN and HALCYON Hug), Guard, Hug or Off; also -GTAssist=<mode>.
 *                            Guard: the pilot flies the height and a ground guard acts only under the assist minimum; Hug: the full terrain hug.
 *                            Read when a run starts (a restart picks up a change made in the console).
 *   gt.Flight.Gates          1 (default) fly the mission's optional gates (score only; missing them never fails a run), 0 none; -GTNoGates
 *   gt.Flight.GateRings      1 (default) draw a ring at each gate, 0 hide the rings (the gates still score); -GTNoGateRings
 *   gt.Flight.Markers        0 (default) hide the map's baked greybox markers in play (route dots, start sphere, goal/relay cylinders, radar cone); 1 shows them (test aid); -GTMarkers
 *   gt.Greybox.WallAssist    0 (default; [Gemini GEM-FLIGHT] off so Waimea slalom & corridors never fight pilot steering), 1 = soft corridor wall assist on
 *   gt.Input.InvertPitch     -1 (default: the player setting, which defaults to inverted: stick up pitches down), 0 = force stick up climbs, 1 = force pull back climbs (fixed-wing gamepad stick Y only)
 *   gt.Greybox.ReadyTimeout  seconds before an idle Ready screen launches by itself (0 = wait for a button)
 *   gt.Greybox.EndedTimeout  seconds before a finished run restarts by itself (0 = wait for a button)
 *   gt.Greybox.SnapGeoreferenceKm  move the level's georeference origin to the mission anchor when it is farther than this (default 20)
 *   gt.Greybox.Hud           1 (default) draw the HUD, 0 hide it
 *   gt.Flow.Enabled          1 (default) run the booth loop (Wall, Choose, Drop, Brief, Fly, Scan, Debrief, Recap); 0 = the bare Gate 1 greybox
 *   gt.Flow.Finished         comma list of FINISHED aircraft offered on Choose (default PETREL; with one the Choose screen is skipped)
 *   gt.Flow.WallAutoSeconds  seconds before the Wall starts a flight by itself (0 = wait for a button; for soak tests)
 *   gt.Flow.Overlay          1 (default) draw the developer flow overlay until the real UI (WS6) is wired; 0 hides it
 *   gt.Flow.OverlayDebug     1 = draw the developer overlay even while the real UI is attached (debugging; default 0)
 *   gt.Flow.Shots            1 (or -GTFlowShots) writes a screenshot per flow state into Saved/GroundTruth/FlowShots/<stamp>/ with a manifest.json
 *   gt.Flow.Autopilot        1 (or -GTFlowAutopilot) presses the buttons and flies the run with a scripted pilot, so the loop walks by itself
 *   gt.Flow.Quit             1 (or -GTFlowQuit) quits when the first session returns to the Wall (after the last picture)
 *   gt.Flow.AutopilotHug / gt.Flow.AutopilotSpeed   the scripted pilot's height above ground (m) and speed as a fraction of cruise (20 and 1.5)
 *   gt.Booth.Kiosk          0 (default, development) or 1 (booth): kiosk mode: neither the gamepad nor Esc exits; only the staff chord (hold gamepad Back and Start, or Ctrl+Shift+Q, for 2 s).
 *                            Also set by -GTKiosk or by DefaultGame.ini [/Script/GroundTruth.GTBooth] bKiosk=True; -GTNoKiosk forces development mode.
 *   gt.Flow.ClickThrough     1 (or -GTFlowClickThrough) the autopilot walks the loop by activating the UI's pointer targets (the mouse path) instead of pressing buttons
 *   gt.Flow.FloorInFlight    1 (or -GTFloorInFlight) keeps the translucent radar-floor mesh visible while flying; default 0 (Brief only, Y toggles it)
 *   gt.Greybox.StartHidden   1 (default) lower the start height if the mission would start the aircraft above the radar floor
 *   gt.Greybox.PreferSynthetic  1 = fly the synthetic mission even when missions.json has a real one for the aircraft (default 0)
 */
struct FGTGreyboxSettings
{
	FString Aircraft;
	FString MissionId;
	bool bAssist = true;
	EGTAssistMode AssistMode = EGTAssistMode::Auto;
	/** Crashes (gt.Flight.Crash, default on) and the light pull-up (gt.Flight.PullUp, default off): FGTMissionSpec::bCrashOnImpact and bLightPullUp. */
	bool bCrash = true;
	bool bPullUp = false;
	/** Boost energy overrides (gt.Flight.BoostSeconds, gt.Flight.BoostRefillSeconds); 0 = the aircraft spec. */
	float BoostSeconds = 0.0f;
	float BoostRefillSeconds = 0.0f;
	bool bGates = true;
	bool bGateRings = true;
	/** gt.Flight.Markers (default off): the map's baked greybox markers (route spheres, start sphere, goal/relay cylinders, radar cone). Test aid only. */
	bool bMarkers = false;
	// [Gemini GEM-FLIGHT] Default wall assist off so corridor lane-keeping never fights Waimea slalom steering.
	bool bWallAssist = false;
	float ReadyTimeoutSeconds = 0.0f;
	float EndedTimeoutSeconds = 0.0f;
	float SnapGeoreferenceKm = 20.0f;
	bool bHud = true;
	bool bFlowEnabled = true;
	FString FinishedAircraft;
	float FlowWallAutoSeconds = 0.0f;
	bool bFlowOverlay = true;
	bool bPreferSynthetic = false;
	bool bStartHidden = true;
	bool bOverlayDebug = false;
	bool bFlowShots = false;
	bool bFlowAutopilot = false;
	bool bFlowQuit = false;
	/** -GTFlowVisits=<n>: with the autopilot, walk n visits (the finished aircraft in turn, one each) before -GTFlowQuit quits. Default 1. */
	int32 FlowVisits = 1;
	bool bKiosk = false;
	bool bClickThrough = false;
	bool bFloorInFlight = false;
	bool bRadarRules = true;   // gt.Flow.RadarRules: false (2026-11-19 freeze) = the run gets no radar floor, so nobody is seen, locked or scored on exposure
	float AutopilotHugM = 20.0f;
	float AutopilotSpeed = 1.5f;
};

FGTGreyboxSettings GTGreyboxReadSettings();
/** Reads gt.Input.InvertPitch: -1 (default) the player setting (inverted unless changed), else forced. true: stick up pitches down, pull back climbs. */
bool GTInputInvertPitch();
