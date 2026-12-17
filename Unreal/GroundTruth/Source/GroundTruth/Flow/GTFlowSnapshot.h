#pragma once

// GTFlowSnapshot: everything the UI (WS6, gt-ui) needs to draw any screen of the booth loop, as one plain struct.
// Written by WS5 (gt-flow). The flow director (AGTFlowDirector, Flow/GTFlowDirector.h) rebuilds one snapshot every frame
// and exposes it through IGTFlowSnapshotSource; the UI only READS it. Plain C++ (std types, no Unreal headers), so it is
// tested without the editor. Strings are UTF-8.
//
// Conventions the UI must keep:
//  - HiddenMarginM: POSITIVE MEANS HIDDEN (floor minus aircraft). Never show the other sign. "HIDDEN +31 m", "SEEN -12 m".
//  - East and North are metres in the mission's local frame (the flight core's frame, see GREYBOX.md); the UI can map them to
//    a mini-map with MapBounds. Heights are absolute ellipsoidal metres.
//  - Everything about the aircraft and the radar is fictional and illustrative; FooterText says so and must stay on screen.
//  - A capability card is shown ONLY if its entry has bRendered true. bTechnologyPreview entries say "technology preview".
//  - Fields a state does not use hold defaults; check State first.

#include <cstdint>
#include <string>
#include <vector>

#include "Arcade/GTArcadeModes.h"
#include "Flight/GTAircraft.h"
#include "Flight/GTCorridor.h"
#include "Flow/GTAcqFeedback.h"
#include "Flow/GTAcquisition.h"
#include "Flow/GTPlayerSettings.h"
#include "Arcade/GTArcadeSettings.h"
#include "Radar/GTCoverageRaster.h"
#include "Scoring/GTRunSummary.h"
#include "Scoring/GTScoreFeed.h"

/** Booth loop, in order. Storyboard v8 timings in seconds: Wall 5, Choose 7, Drop 8, Brief 12, Launch about 5 (takeoff beat + 3-2-1, added 2026-11-18), Fly 47, Acquire about 9.5 (TARGET ACQUISITION SEQUENCE, Docs/GroundTruth/ACQUISITION.md), Scan 8, Debrief 20, Recap 15. */
enum class EGTFlowState : uint8_t { Wall, Choose, Drop, Brief, Launch, Fly, Acquire, Scan, Debrief, Recap };

inline const char* GTFlowStateName(EGTFlowState S)
{
	switch (S)
	{
	case EGTFlowState::Wall: return "Wall";
	case EGTFlowState::Choose: return "Choose";
	case EGTFlowState::Drop: return "Drop";
	case EGTFlowState::Brief: return "Brief";
	case EGTFlowState::Launch: return "Launch";
	case EGTFlowState::Fly: return "Fly";
	case EGTFlowState::Acquire: return "Acquire";
	case EGTFlowState::Scan: return "Scan";
	case EGTFlowState::Debrief: return "Debrief";
	case EGTFlowState::Recap: return "Recap";
	}
	return "?";
}

/** Brief lens (X cycles): Exposure colours structures cyan (hidden) or red (seen), Category by what they are, Off plain. */
enum class EGTLens : uint8_t { Exposure, Category, Off };

inline const char* GTLensName(EGTLens L)
{
	switch (L)
	{
	case EGTLens::Exposure: return "Exposure";
	case EGTLens::Category: return "Category";
	case EGTLens::Off: return "Off";
	}
	return "?";
}

enum class EGTStructureCategory : uint8_t { Comms, Power, Storage, Shelter };

inline const char* GTStructureCategoryName(EGTStructureCategory C)
{
	switch (C)
	{
	case EGTStructureCategory::Comms: return "Comms";
	case EGTStructureCategory::Power: return "Power";
	case EGTStructureCategory::Storage: return "Storage";
	case EGTStructureCategory::Shelter: return "Shelter";
	}
	return "?";
}

/** One card on Choose your aircraft. Only FINISHED aircraft are listed (with one finished the state is skipped). No easy or hard
 *  labels: the bars say how it handles, not how good the pilot must be. */
struct FGTAircraftChoice
{
	EGTAircraftId Id = EGTAircraftId::Petrel;
	std::string Name;            // "PETREL"
	std::string ClassText;       // "SURVEY WING / 7 KG"
	std::string Description;     // one plain sentence
	std::string HandlingText;    // "Banks to turn. Never hovers."
	std::string TerrainText;     // "Fjord coast" (the longer terrain description; a sub-line)
	std::string PlaceName;       // visitor-facing place name from the mission's display_name ("Hells Canyon, Snake River"); empty when unknown
	std::string MissionName;
	std::string MissionId;       // mission that this card flies; empty if none is available
	bool bFinished = false;
	bool bSelected = false;
	bool bIsDefault = false;     // the one that starts after the auto-pick time
	bool bHoversAndStrafes = false;
	/** Plain-language bars, 0..1, greybox values: Control (how nimble) and Speed. */
	float ControlBar = 0.0f;
	float SpeedBar = 0.0f;
	double MissionLengthM = 0.0;
	double ParSeconds = 0.0;
	/** Readiness chips. bVectorLayersReady is false until vector layers exist (none yet); never claim them otherwise. */
	bool bTerrainReady = false;
	bool bVectorLayersReady = false;
	bool bFacilitiesReady = false;
	bool bRelayReady = false;
};

struct FGTMapPoint
{
	double EastM = 0.0;
	double NorthM = 0.0;
};

/** One structure at the relay compound (a placeholder compound for now; the authored one comes later with the same fields). */
struct FGTStructureInfo
{
	std::string Name;
	EGTStructureCategory Category = EGTStructureCategory::Shelter;
	double HeightM = 0.0;
	double EastM = 0.0;
	double NorthM = 0.0;
	/** Floor minus the structure's roof height at its position: POSITIVE = the radar cannot see it. */
	double HiddenMarginM = 0.0;
	bool bFloorKnown = false;
	bool bSeen = false;          // true when the roof is above the floor (known floor only)
	std::string Note;            // e.g. "Solar + battery"
};

/** One component of the picked structure (the relay mast's dish, antenna array, solar panel, battery cabinet). PLACEHOLDER data in the same
 *  shape a facilities tileset's per-feature metadata would take; the scan cycles through these and the 3D model highlights each. */
struct FGTComponentInfo
{
	std::string Name;
	std::string Role;       // what it does
	std::string Spec;       // fictional rating or size, for example "1.2 kW"
	double HeightM = 0.0;   // centre height above the ground under the structure
};

struct FGTMissionBrief
{
	bool bValid = false;
	std::string MissionId;
	/** VISITOR-FACING mission name (from the mission's display_name, else its terrain type trimmed, for example "Fjord head"). Show this. */
	std::string DisplayName;
	/** The long developer label from missions.json ("PETREL: Milford Sound head (real terrain, radar revision 2)"): logs only, never on a visitor screen. */
	std::string DeveloperName;
	/** Same as DisplayName (kept so screens that read MissionName show the visitor name). */
	std::string MissionName;
	std::string Label;           // truthful-labelling line from the mission data
	std::string Attribution;     // data credit that must stay on screen with real terrain (empty for synthetic missions)
	std::string ObjectiveText;   // "Reach the relay and scan the site."
	/** Route claims MEASURED from the baked mission (GTRouteClaims: bends, crest, drop, exposed stretches, gates), each only above its data threshold;
	 *  empty when nothing is measured. The only route claims a visitor screen may make; never hand-typed. */
	std::vector<std::string> RouteClaims;
	std::string AircraftName;
	bool bSynthetic = true;
	double RouteLengthM = 0.0;
	double ParSeconds = 0.0;
	double RadarMaxRangeM = 0.0;
	bool bHasRadar = false;
	FGTMapPoint Radar;
	FGTMapPoint Relay;
	FGTMapPoint Start;
	FGTMapPoint Goal;
	/** Mini-map and brief map extent (the mission's raster in local metres). */
	double MapMinEastM = 0.0, MapMaxEastM = 0.0, MapMinNorthM = 0.0, MapMaxNorthM = 0.0;
	/** Geodetic origin of the core frame the map metres are in (the mission's WorldFrame); lets the map fetch real imagery for the extent. */
	bool bHasGeoFrame = false;
	double FrameLatDeg = 0.0, FrameLonDeg = 0.0, FrameHeightM = 0.0;
	std::vector<FGTMapPoint> Route;
	/** Gate centres in flight order (empty when gates are off); the Brief map numbers them 1..N. */
	std::vector<FGTMapPoint> Gates;
	int CheckpointsTotal = 0;
	/** Coarse picture of the ILLUSTRATIVE radar floor for the HUD map (built once in BuildBrief; empty without a floor). */
	FGTCoverageRaster Coverage;
	std::vector<FGTStructureInfo> Structures;
	/** Brief toggles: Y shows or hides the radar floor, X cycles the lens. */
	bool bRadarFloorVisible = true;
	EGTLens Lens = EGTLens::Exposure;
	/** Seconds until the Brief auto-launches. */
	/** ARCADE: the Brief shows the Easy / Normal / Hard pips (0, 1, 2 = GTArcade::EDifficulty) when bShowDifficulty. */
	bool bShowDifficulty = false;
	int DifficultyLevel = 1;
	double AutoLaunchSecondsRemaining = 0.0;
};

/**
 * Wall proximity for the Fly HUD, from the project's OWN corridor data (centreline and wall profiles baked by the radar-floor generator; never Google geometry).
 * bCorridor is false for a mission without a corridor block: draw nothing then. Clearances and seconds are only meaningful where the matching bLeftWall /
 * bRightWall is true (a wall that stands below the aircraft does not block and has no clearance). LEFT and RIGHT are as seen travelling along the centreline.
 */
struct FGTWallLive
{
	bool bCorridor = false;
	bool bAssistOn = false;
	/** The assist's share of the stick this tick, 0 to 1 (0 = the pilot's own stick; show nothing unless it is above about 0.05). */
	double AssistAuthority = 0.0;
	bool bLeftWall = false;
	bool bRightWall = false;
	double LeftClearanceM = 0.0;
	double RightClearanceM = 0.0;
	/** Clearance as seconds of travel at the current speed (the cue thresholds are in these: warning 2.4, alert 1.2, near miss 0.5). */
	double LeftSeconds = 0.0;
	double RightSeconds = 0.0;
	EGTWallCue LeftCue = EGTWallCue::None;
	EGTWallCue RightCue = EGTWallCue::None;
	EGTWallCue Cue = EGTWallCue::None;          // the worse of the two
	/** The side to draw the cue on: -1 left, +1 right, 0 none. */
	int CueSide = 0;
	double WidthM = 0.0;
	int NearMisses = 0;
	int WallContacts = 0;
	/** Display only: the close-and-hidden term (see GTCloseHiddenConstants). It does not change the ranking. */
	double CloseHiddenSeconds = 0.0;
	int ClosePoints = 0;
	double MinClearanceM = 0.0;
};

/** Live flight numbers for the Fly HUD (valid in Fly, and frozen in Scan). */
struct FGTLiveFlight
{
	double ClockSeconds = 0.0;
	/** False while the clock is stopped (the Scan). */
	bool bClockRunning = false;
	double ParSeconds = 0.0;
	/** TERRAIN RUN ARCADE, a longer mission with a countdown clock (FGTMissionSpec::ClockSeconds): bHasClock false = the booth (nothing below is drawn). ClockRemainingSeconds counts down to 0;
	 *  CheckpointsTotal / CheckpointsPassed are the pips; LastCheckpointBonusSeconds and LastCheckpointAgeSeconds (-1 = none yet) drive the "+N S" flash. */
	bool bHasClock = false;
	double ClockRemainingSeconds = 0.0;
	int CheckpointsTotal = 0;
	int CheckpointsPassed = 0;
	double LastCheckpointBonusSeconds = 0.0;
	double LastCheckpointAgeSeconds = -1.0;
	double SpeedMps = 0.0;
	/** 0..1 across the aircraft's speed range (fixed wing: slow 0, cruise about 0.5, boost 1; 2026-11-10, gt-input): for a speed readout or cue. */
	double SpeedFraction = 0.0;
	/** Boost energy (2026-11-28, Flight/GTBoost.h): bar 0..1, locked = emptied and refilling (no boost until full), active = boosting now. */
	bool bBoostEnabled = false;
	double BoostEnergy = 1.0;
	bool bBoostLocked = false;
	bool bBoostActive = false;
	double AltitudeM = 0.0;
	bool bAglKnown = false;
	double AglM = 0.0;
	bool bFloorKnown = false;
	bool bSeen = false;
	/** POSITIVE = HIDDEN. */
	double HiddenMarginM = 0.0;
	double ExposureSeconds = 0.0;
	double LockTimerSeconds = 0.0;
	double LockSeconds = 3.0;
	double LockFraction = 0.0;
	double DistanceToGoalM = 0.0;
	int ContactCount = 0;
	bool bAssistOn = true;
	/** "Guard", "Hug" or "Off": the height assist of this run (2026-11-09; PETREL Guard by default). */
	std::string AssistMode;
	/** Optional gates (2026-11-09): bGates false = the mission has none, draw nothing. GatesPassed of GatesTotal, GatesMissed, the current streak
	 *  and the multiplier the next pass earns. LastGateEvent: +1 the last gate was passed, -1 missed, 0 none yet; LastGateEventAgeSeconds is how
	 *  long ago (for a short flash), LastGatePoints what it paid, bLastGateBullseye a pass within a quarter of the radius. NextGateDistanceM: the
	 *  straight-line distance to the next open gate (0 when none is open). */
	bool bGates = false;
	int GatesTotal = 0;
	int GatesPassed = 0;
	int GatesMissed = 0;
	int GateStreak = 0;
	double GateMultiplier = 1.0;
	int LastGateEvent = 0;
	double LastGateEventAgeSeconds = 0.0;
	int LastGatePoints = 0;
	bool bLastGateBullseye = false;
	double NextGateDistanceM = 0.0;
	/** The live score (2026-12-02, Jake: nothing on screen showed the points, where they came from, or what was lost). ScorePoints is what the run has BANKED so
	 *  far, the part of the final score that is known in flight: gates (line) plus close-and-hidden minus the exposure penalty, floored at zero, exactly as
	 *  GTScoreRun adds them. The relay, time and hidden bonuses are added at the finish. LastGateMultiplier is the multiplier the last pass earned. bCloseHiddenNow
	 *  with CloseHiddenMultiplier: close-and-hidden is paying right now. ScorePops: the short-lived gate and combo events (Scoring/GTScoreFeed.h), newest first. */
	int ScorePoints = 0;
	int ScoreLinePoints = 0;
	int ScoreClosePoints = 0;
	int ScoreExposurePenalty = 0;
	double LastGateMultiplier = 1.0;
	bool bCloseHiddenNow = false;
	double CloseHiddenMultiplier = 1.0;
	/** ARCADE terrain skim (Arcade/GTArcadeSkim.h): the gate-points multiplier from low flying, and whether the "SKIM x2.4" chip shows (only while skimming). */
	double SkimMultiplier = 1.0;
	bool bSkimActive = false;
	/** ARCADE power-ups (Arcade/GTArcadePowerUps.h): the DOUBLE seconds left (0: none) and the last pickup's kind (-1: none, else EKind) while its toast shows. */
	double PowerUpDoubleSeconds = 0.0;
	double PowerUpWideSeconds = 0.0;
	int PowerUpToastKind = -1;
	std::vector<FGTScorePop> ScorePops;
	/** Next-gate edge marker (2026-11-19): where the next open gate's centre falls on the screen, as -1..1 from the screen centre (+Y up; a gate behind
	 *  the camera gets X = +-2). bNextGateMarker is true when the centre is near or past the frame edge, so the ring itself is cropped or not in view. */
	bool bNextGateMarker = false;
	double NextGateNdcX = 0.0;
	double NextGateNdcY = 0.0;
	/** Per-gate state for the pips (2026-11-10): one entry per gate in route order, 0 open, 1 passed, 2 missed (GTCue::kGateOpen, kGatePassed, kGateMissed);
	 *  empty without gates. NextGateIndex: the first open gate, -1 when none is open. */
	std::vector<uint8_t> GateStates;
	int NextGateIndex = -1;
	/** Radar warning help (2026-11-10, filled only while seen): bCoverAhead / CoverAheadM = holding the altitude and heading, the floor rises above the
	 *  aircraft (it would be hidden) within CoverAheadM metres, looked up on the baked floor (never invented beyond the raster). MinAglM = the height above
	 *  ground the ground guard keeps (0 when unknown): the "descend n m" advice is only offered while it leaves the aircraft above it. */
	bool bCoverAhead = false;
	double CoverAheadM = 0.0;
	double MinAglM = 0.0;
	/** Terrain-proximity warning (2026-11-10, FGTFlightRun::GetImpactWarning): the line along the velocity vector meets the terrain or a wall within the
	 *  warning time. ImpactSeconds is the time to it, ImpactIntensity 0..1 the strength of the screen-edge pulse; bImpactWall = a canyon wall, not the ground.
	 *  bCrashed: the run just ended in a crash (the Fly screen shows CRASHED for the beat before the Debrief). */
	bool bImpactWarning = false;
	double ImpactSeconds = 0.0;
	double ImpactIntensity = 0.0;
	bool bImpactWall = false;
	bool bCrashed = false;
	FGTMapPoint Position;
	double HeadingDegrees = 0.0;   // clockwise from north
	// [Gemini GEM-UI] Ace Combat HUD telemetry: attitude, load factor, vertical speed, and velocity-vector flight path marker (0..1 screen coords).
	double PitchDegrees = 0.0;
	double RollDegrees = 0.0;
	double LoadFactorG = 1.0;
	double VerticalSpeedMps = 0.0;
	float FpmNdcX = 0.5f;
	float FpmNdcY = 0.5f;
	bool bFpmValid = false;
	bool bFirstPerson = false;
	/** First-person HUD (2026-11-30): the true horizon as the active camera sees it, in design pixels (1920 x 1080, y down). HorizonX/Y is the
	 *  horizon point straight ahead (may be off screen), HorizonDirX/Y the unit direction along it to the right, PitchPxPerDeg the design pixels
	 *  per degree of elevation near it. Set whenever a gate projection runs (every gate mission); bHorizonValid false otherwise. */
	bool bHorizonValid = false;
	float HorizonX = 960.0f;
	float HorizonY = 540.0f;
	float HorizonDirX = 1.0f;
	float HorizonDirY = 0.0f;
	float PitchPxPerDeg = 0.0f;
	FGTWallLive Wall;
	/** Three short prompts, always visible, for this aircraft ("Steer", "Speed", "Hug terrain"). */
	std::vector<std::string> Prompts;
};

/** 05C Relay scan (core version: the placeholder or authored compound, no splats). */
struct FGTScanState
{
	/** 0..1 over the 8 s. */
	double Progress = 0.0;
	int StructuresRead = 0;
	int StructuresTotal = 0;
	bool bPicked = false;        // the mast has been picked and its card can show
	int PickedIndex = -1;        // index into the brief's Structures
	double CameraDistanceM = 0.0;
	std::string Stage;           // "Approach", "Arc", "Close"
	/** Components of the picked structure, and which one is highlighted now (-1 before the pick). The director fills both. */
	std::vector<FGTComponentInfo> Components;
	int ComponentIndex = -1;
	double ObjectiveClockSeconds = 0.0;
};

/** 03 The drop: one altitude readout per stage and live counters. */
/** One pin on the Choose globe (Docs/GroundTruth/GLOBE_PICKER.md). Locked pins (candidate or unfinished mission) show name and lock and cannot be picked. */
struct FGTGlobePin
{
	std::string Label;         // visitor-facing: pin_label, else the mission's display name
	std::string AircraftName;  // "PETREL"
	std::string MissionId;
	/** Index into FGTFlowSnapshot::Aircraft for an unlocked pin (the ChooseCard target index); -1 for a locked pin. */
	int AircraftIndex = -1;
	bool bLocked = false;
	/** Screen position 0..1 (origin top left) from the globe camera; valid only when bVisible. */
	float X = 0.5f, Y = 0.5f;
	/** On the near side of the globe and inside the picture this frame. */
	bool bVisible = false;
	float Facing = 0.0f;       // 0 at the limb, up to about 0.7 at the centre
};

/** Choose-screen globe: pins and the live camera altitude (real: Pawn camera height above the ellipsoid, metres). */
/** How many rows of the Choose location list show at once (the UI draws this many; the director scrolls the window to match). */
inline constexpr int kChooseStripRows = 6;

struct FGTGlobeState
{
	std::vector<FGTGlobePin> Pins;
	double AltitudeM = 0.0;
	/** Choose only: the highlighted row of the location list (index into Pins; -1 when not on Choose). The globe turns to it and its pin pulses. */
	int CursorPin = -1;
	/** Choose only: the first row of the location list the strip draws (the director keeps it between frames so the window only scrolls when the cursor would leave it); -1 = let the UI work it out. */
	int StripFirst = -1;
	/** Seconds since the visitor pressed confirm on a LOCKED row (the row shakes for a moment); -1 when not shaking. */
	double LockedShakeAgeSeconds = -1.0;
};

struct FGTDropState
{
	bool bCanSkip = false;
	/** Camera altitude above the start point, metres. */
	double AltitudeM = 0.0;
	/** "Orbit", "Region" or "Arrival". */
	std::string Stage;
	double Progress = 0.0;
	/** Tiles currently loaded (a proxy: visible tile components of the streaming tilesets; 0 when not measured). */
	int TilesLoaded = 0;
	/** Vector features drawn: always 0 until a vector layer exists. */
	int VectorFeatures = 0;
};

struct FGTTrackPoint
{
	double TimeSeconds = 0.0;
	double EastM = 0.0;
	double NorthM = 0.0;
	double AltitudeM = 0.0;
	bool bSeen = false;
};

struct FGTSeenSegment
{
	double StartSeconds = 0.0;
	double EndSeconds = 0.0;
};

/** Results for the Debrief (and the Recap header). */
struct FGTDebriefData
{
	bool bValid = false;
	EGTRunOutcome Outcome = EGTRunOutcome::None;
	double FlightSeconds = 0.0;
	double ParSeconds = 0.0;
	double ExposureSeconds = 0.0;
	double HiddenSeconds = 0.0;
	bool bHasClosestCall = false;
	/** Smallest HiddenMarginM while hidden: how close the radar came to seeing you. */
	double ClosestCallM = 0.0;
	double ClosestCallTimeSeconds = 0.0;
	int SeenSegmentCount = 0;
	int Contacts = 0;
	/** Corridor figures (the project's own corridor data); bCorridor false = the mission has none and the rest is zero. */
	bool bCorridor = false;
	int WallContacts = 0;
	int NearMisses = 0;
	double CloseHiddenSeconds = 0.0;
	double BestCloseStreakSeconds = 0.0;
	int ClosePoints = 0;
	double MinWallClearanceM = 0.0;
	double DistanceFlownM = 0.0;
	/** Score lines (2026-11-09, Scoring/GTScoring.h; SKILL_CONTENT.md 6.7), valid when bScore. Points and the grade come from GTScoreRun; the
	 *  grade is measured against MaxPoints, the most this mission can pay. A run that did not complete scores 0 (bScore stays true). Line:
	 *  GatesPassed of GatesTotal (bGates false = the mission has no gates: no line), GateBestStreak, GatePrecision 0..1. Close and hidden:
	 *  ScoreCloseHiddenSeconds near a wall or under the ceiling while hidden (every mission; not the corridor-only CloseHiddenSeconds above). */
	bool bScore = false;
	int ScorePoints = 0;
	int ScoreMaxPoints = 0;
	std::string ScoreGrade;
	int CompletionPoints = 0;
	int LinePoints = 0;
	int CloseHiddenPoints = 0;
	int TimePoints = 0;
	int HiddenBonusPoints = 0;
	int ExposurePenaltyPoints = 0;
	bool bGates = false;
	int GatesTotal = 0;
	int GatesPassed = 0;
	int GateBestStreak = 0;
	double GatePrecision = 0.0;
	double ScoreCloseHiddenSeconds = 0.0;
	/** TARGET ACQUISITION (ACQUISITION.md): the run reached the relay and the visitor tried the sequence. AcquisitionLine is the one wording the Debrief,
	 *  the Recap and the log use: "TARGET DATA ACQUIRED" on a full success, "RELAY REACHED, DATA NOT ACQUIRED" otherwise; empty when not attempted. */
	bool bAcquisitionAttempted = false;
	bool bAcquisitionSuccess = false;
	int AcquisitionPoints = 0;
	int AcquisitionEntered = 0;
	std::string AcquisitionLine;
	/** Crash (2026-11-10): the run ended in a crash (Outcome Crashed); the point of impact in the mission frame, the height above ground there, wall or terrain.
	 *  A crash scores a partial result (gates, close and hidden), no relay award; the Debrief offers "Fly again" (bFlyAgain) instead of the initials. */
	bool bCrashed = false;
	bool bCrashWall = false;
	double CrashEastM = 0.0;
	double CrashNorthM = 0.0;
	double CrashAltitudeM = 0.0;
	double CrashAglM = 0.0;
	/** Rank per aircraft comes from the leaderboard (WS10); until then bRankKnown is false and nothing may be shown as a rank. */
	bool bRankKnown = false;
	int Rank = 0;
	/** ARCADE: the rank on THIS WEEK's board of the mission (Rank is the all-time one). Shown with it when bRankKnown. */
	int RankWeek = 0;
	/** Track downsampled for the top-down map (at most 400 points), coloured cyan hidden and red seen by bSeen. */
	std::vector<FGTTrackPoint> Track;
	std::vector<FGTSeenSegment> SeenSegments;
	int FacilitiesHidden = 0;
	int FacilitiesSeen = 0;
	/** Replay controls for the person next to the pilot. */
	double ReplayTimeSeconds = 0.0;
	int ReplayRate = 1;            // 1, 2 or 4
	bool bReplayPlaying = true;
	/** Initials entry: stick up and down sets the letter at the cursor, left and right move it. */
	char Initials[4] = {'A', 'A', 'A', 0};
	int InitialsCursor = 0;
	// [Gemini GEM-UI] Seconds remaining before Debrief auto-advances to Recap (extended on initials/scrub input).
	double RemainingSeconds = 0.0;
};

/** One line of the capability log as the recap, the QR page and the email may use it. Cards appear ONLY where bRendered. */
struct FGTCapabilityEntry
{
	std::string Id;              // "tiles", "vector", "splats", "styling"
	std::string Name;            // "Streaming 3D Tiles"
	std::string Sentence;        // one plain sentence of what Cesium was doing
	std::string Detail;          // numbers from the log, e.g. "312 tiles streamed", empty if none
	bool bRendered = false;
	bool bTechnologyPreview = false;
	/** First and last time it was observed rendering, on the SESSION clock (seconds since the visitor started; real recorded times). */
	double FirstSeenSeconds = 0.0;
	double LastSeenSeconds = 0.0;
	/** The same window on the FLIGHT clock (0 = launch; clipped to the flight), valid when bSeenInFlight: it was rendering during the flight. */
	bool bSeenInFlight = false;
	double FlightFirstSeconds = 0.0;
	double FlightLastSeconds = 0.0;
};

/** The loading screen fades out over this long once the world is ready, and the MISSION START banner holds this long at the start of Fly (real seconds). */
constexpr double GTLoadRevealSeconds = 1.0;
constexpr double GTMissionStartBannerSeconds = 1.8;

/** The world load gate (Flow/GTLoadGate.h) as the UI sees it. While bActive the loading screen covers the picture; bRevealing counts the fade-out. */
struct FGTLoadingState
{
	bool bActive = false;           // the loading screen is up (opaque)
	bool bLaunch = false;           // app start (true) or a mission (false): the headline and the steps differ
	double Progress = 0.0;          // 0..1, eased, monotonic, below 1 until the world is ready
	int Stage = 0;                  // 0 preparing, 1 streaming, 2 settling, 3 ready (EGTLoadStage)
	double ElapsedSeconds = 0.0;    // real seconds since the gate began (drives the animation clock)
	double RevealSeconds = -1.0;    // seconds since the gate became ready; negative while still loading. The overlay fades out over GTLoadRevealSeconds.
	bool bTimedOut = false;
	std::string MissionName;        // the mission being loaded (empty at app start)
	std::string MissionId;          // its id, to pick the mission's loading still (empty at app start)
	bool bClipSkip = false;         // ARCADE loading cutscene: any button was pressed since this load began (Arcade/GTArcadeLoadingClip.h); the clip, if any, ends
};

/** The pre-flight beat and the 3-2-1 (Launch state). Phase 0 = takeoff beat, 1 = countdown. All times are seconds in the Launch state. */
struct FGTLaunchState
{
	int Phase = 0;
	double PreflightSeconds = 0.0;  // length of the takeoff beat
	double CountSeconds = 0.0;      // length of the countdown
	int Count = 3;                  // 3, 2, 1 while counting (0 in the beat)
	double CountPhase = 0.0;        // 0..1 within the current count digit (for the pulse)
	double Readiness = 0.0;         // 0..1 progress of the pre-flight checks
	bool bIntro = false;            // ARCADE ghost intro (Arcade/GTArcadeCamera.h): the camera is on the ghost aircraft; the pre-flight and the countdown wait
	double IntroAlpha = 0.0;        // 0..1 how much of the SCORE TO BEAT card is up
	int IntroScore = -1;            // the best stored score for the mission and aircraft; -1 = none stored (the card then reads "GHOST TO BEAT")
};

/** ARCADE mode cards (Jake, 2026-12-07; Arcade/GTArcadeModes.h): Choose opens on three big cards, Single Player / Versus Battle / Free Fly, before the mission list. A stage of
 *  the Choose state: bActive is true only while the cards are up. Focus is each card's eased 0..1 highlight (it only drives the border, glow and dimming; the layout never moves); a
 *  locked card shakes for ShakeAgeSeconds. */
struct FGTModeSelectState
{
	bool bActive = false;
	int Index = 0;
	float Focus[3] = {1.0f, 0.0f, 0.0f};
	double ShakeAgeSeconds = -1.0;
	/** The card can be entered now: built (the mode table), or opened for a preview (Versus Battle under -GTArcadeVersusPreview). False = COMING SOON, it only shakes. */
	bool bAvailable[3] = {true, false, false};
};

/** ARCADE: one player's place in the session. Versus Battle has two, both on the mission's aircraft; every other mode has one. The 2-player flight reads its aircraft from here. */
struct FGTPlayerSlot
{
	bool bActive = false;
	EGTAircraftId Aircraft = EGTAircraftId::Petrel;
};

/** ARCADE: the mode the visitor confirmed on the mode cards and who is playing (Flow/GTFlowController.h fills it every frame; Single Player with one pilot outside the arcade). */
struct FGTArcadeSession
{
	EGTPlayMode PlayMode = EGTPlayMode::SinglePlayer;
	int NumPlayers = 1;
	bool bVersus = false;      // Versus Battle: NumPlayers is 2
	bool bFreeFly = false;     // Free Fly: no mission, no score, no Debrief
	FGTPlayerSlot Players[2];
};

/** ARCADE Free Fly (Arcade/GTArcadeFreeFly.h): the two stages of Choose that follow the FREE FLY card (the globe with the preset places, then the aircraft select) and the flight's
 *  return countdown. The roster's names, bars and art keys are not copied here: the screen reads GTArcade::RosterEntry(i); only what changes at run time is in the snapshot. */
inline constexpr int kGTMaxRosterTiles = 8;   // == GTArcade::kMaxRoster (checked where the snapshot is filled)
inline constexpr int kGTMaxFreeFlyPins = 24;  // >= GTArcade::kLocationCount (checked where the director fills the pins)
struct FGTFreeFlyState
{
	bool bGlobeActive = false;        // the globe stage is up
	bool bAircraftActive = false;     // the aircraft select is up
	double StageSeconds = 0.0;        // seconds since the stage on screen opened (its entrance animation)
	int LocationIndex = 0;            // the highlighted place (GTArcade::Location); the chosen one once the aircraft select is up
	int LocationCount = 0;
	bool bBallSpinning = false;       // the trackball is turning the globe now (the list follows it)
	int RosterIndex = 0;              // the highlighted aircraft tile; the chosen one once the flight loads
	int RosterCount = 0;
	float RosterFocus[kGTMaxRosterTiles] = {};      // each tile's eased 0..1 highlight (border, glow and dimming only: the layout never moves)
	bool bRosterLocked[kGTMaxRosterTiles] = {};     // LOCKED now: silhouette art and a padlock; confirm only shakes it
	double LockedShakeAgeSeconds = -1.0;            // seconds since a confirm on a locked tile; -1 = not shaking
	/** In a free flight, seconds until it returns to the Wall by itself (nobody at the controls, or its time limit), only inside the last GTArcade::kFreeFlyWarnSeconds; else -1. */
	double ReturnSecondsRemaining = -1.0;
	/** The aircraft crashed into the real terrain or a building: the flight offers RESTART (confirm) and EXIT (back). */
	bool bCrashMenu = false;
	/** The globe stage: each place's pin on screen, 0..1 from the top left, through the camera that renders the frame (the director fills them, Flow/GTFlowDirectorFreeFly.cpp).
	 *  X and Y are valid only where bPinVisible; PinFacing is 0 at the limb and about 0.7 at the centre of the globe. */
	float PinX[kGTMaxFreeFlyPins] = {};
	float PinY[kGTMaxFreeFlyPins] = {};
	float PinFacing[kGTMaxFreeFlyPins] = {};
	bool bPinVisible[kGTMaxFreeFlyPins] = {};
};

/** ARCADE unlock (Arcade/GTArcadeUnlocks.h): the session's locked aircraft, for the result screen's one line and the locked row. */
struct FGTUnlockState
{
	bool bUnlocked = false;        // this session has earned the locked aircraft
	bool bJustUnlocked = false;    // the result on screen is the run that earned it
	std::string AircraftName;      // "ANTIPODE"; empty when the build offers no locked aircraft
	int CardIndex = -1;            // the locked aircraft's card in FGTFlowSnapshot::Aircraft (its stats stay readable while it is classified); -1 = none
};

/** ARCADE usage statistics (Arcade/GTArcadeStats.h): the FUN FACTS card the Wall shows now (fixed layout: Big over Label). */
struct FGTFunFactState
{
	bool bShow = false;
	std::string Big;
	std::string Label;
};

struct FGTFlowSnapshot
{
	EGTFlowState State = EGTFlowState::Wall;
	/** Seconds in this state and its limit (the state ends by itself at the limit; 0 limit = waits for a button, Wall only). */
	double StateSeconds = 0.0;
	double StateLimitSeconds = 0.0;
	double StateSecondsRemaining = 0.0;
	/** Increments on every state change so the UI can start an entrance animation once. */
	uint32_t StateSerial = 0;

	// Wall
	/** Seconds into the attract loop (loops every 5 s of the storyboard timeline). */
	double AttractSeconds = 0.0;

	// Choose
	std::vector<FGTAircraftChoice> Aircraft;
	int SelectedIndex = 0;
	/** Seconds until the default aircraft starts by itself (counts down from 6), or negative when someone has chosen. */
	double AutoPickSecondsRemaining = -1.0;
	/** Seconds until Choose moves on by itself, whoever has touched what (untouched, touched or browsing); negative while a LOCKED row is highlighted (no timed start). */
	double ChooseStartSecondsRemaining = -1.0;
	/** The length of the current countdown window, so the bar drains from full to empty (it refills each time the visitor moves the list). */
	double ChooseStartTotalSeconds = 6.0;

	// Debrief and Recap (post-mission walk-away, 2026-12-02): seconds until the booth returns to the Wall because nobody touched the screen, present only inside the last
	// PostMissionWarnSeconds (the screens then show a minimal timer and a draining bar); negative = nothing to show.
	double PostMissionReturnSecondsRemaining = -1.0;
	double PostMissionWarnSeconds = 30.0;

	FGTMissionBrief Mission;
	FGTLiveFlight Live;
	/** ARCADE Versus split screen: pilot 2's HUD numbers (the same fill as Live, its own run); bRivalLive only while two views are on screen. */
	FGTLiveFlight RivalLive;
	bool bRivalLive = false;
	FGTDropState Drop;
	FGTLoadingState Loading;
	FGTLaunchState Launch;
	FGTGlobeState Globe;
	FGTModeSelectState Mode;
	FGTArcadeSession Session;
	FGTFreeFlyState FreeFly;
	FGTUnlockState Unlock;
	FGTFunFactState FunFact;
	FGTScanState Scan;
	/** TARGET ACQUISITION SEQUENCE: live while in Acquire, then the finished state and result (valid for Scan, Debrief and Recap). bAcquisitionAttempted is false until a run reaches the relay. */
	bool bAcquisitionAttempted = false;
	FGTAcqSnapshot Acquisition;
	FGTAcqResult AcquisitionResult;
	/** The latest feedback cue and its age in real seconds (for the flashes and shake); None until one has fired. Index: the tile a Reveal/InputOk/InputWrong/Timeout refers to. */
	EGTAcqCue AcqLastCue = EGTAcqCue::None;
	int AcqLastCueIndex = 0;
	double AcqCueAge = 1.0e9;
	/** The four glyph labels of the sequence for the device in use ("A", "LT", "K" ...), in order; empty strings until a run reaches the relay. */
	std::array<std::string, 4> AcquisitionLabels;
	/** The scoring knobs the HUD names before and during the sequence (2026-12-02, Jake: make the bonus clear and celebratory): the acquisition bonus, the extra per input pressed within
	 *  the timing window, and that window in seconds. From the flow config (data); 0 means unknown and the HUD says nothing about a bonus. */
	int AcquisitionBonusPoints = 0;
	int AcquisitionTimingPerInput = 0;
	double AcquisitionTimingWindowSeconds = 0.0;
	FGTDebriefData Debrief;

	/** Whole-loop capability log for the Recap (and live for the HUD if wanted). */
	std::vector<FGTCapabilityEntry> Capabilities;
	/** Tiles streamed in this session (peak loaded tiles); 0 when not measured. */
	int TilesLoadedPeak = 0;
	std::string SessionId;
	/** Short code shown as TEXT on the Recap (the QR image is WS15's, last). */
	std::string ShortCode;

	/** Kiosk (booth) mode: neither the pilot's gamepad nor Esc exits the game. */
	bool bKioskMode = false;
	/** True only in development mode: show a subtle "Esc to quit" hint. Never in kiosk mode. */
	bool bShowQuitHint = false;
	/** 0..1 progress of the staff exit chord while it is held (for a staff-only indicator; 0 normally). */
	double StaffExitProgress = 0.0;

	/** A problem the visitor-facing loop could not recover from (mission not loaded, ...). Empty when fine. */
	std::string ErrorText;
	/** Optional footer line. Empty: Jake, 2026-11-13, no disclaimer labels in the experience. */
	std::string FooterText;
	// [Gemini GEM-UI] True while running an autonomous idle booth attract demonstration.
	bool bAttractDemo = false;
	// [Gemini GEM-30] True while the Esc quit confirmation modal is open in development mode.
	bool bQuitConfirmOpen = false;
	/** The settings menu (Flow/GTPlayerSettings.h): open flag, highlighted row, and the values it shows. */
	bool bSettingsOpen = false;
	int SettingsCursor = 0;
	FGTPlayerSettings PlayerSettings;
	/** ARCADE: the cabinet's staff Settings screen (Updates page); bActive false = closed or on its second page (Arcade/GTArcadeSettings.h). */
	GTArcade::FSettingsView ArcadeSettings;
};

/** Implemented by the flow director; the UI holds a pointer and calls GetSnapshot() once per frame. */
class IGTFlowSnapshotSource
{
public:
	virtual ~IGTFlowSnapshotSource() = default;
	virtual const FGTFlowSnapshot& GetSnapshot() const = 0;
};
