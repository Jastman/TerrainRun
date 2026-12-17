#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"

#include "Arcade/GTArcadeBoards.h"
#include "Arcade/GTArcadeCamera.h"
#include "Arcade/GTArcadeUnlocks.h"
#include "Audio/GTFlightAudio.h"
#include "Cameras/GTCinematicShots.h"
#include "Flight/GTRoutePilot.h"
#include "Flow/GTFlowAutopilot.h"
#include "Flow/GTFlowShots.h"
#include "Flow/GTWallCapture.h"
#include "Flow/GTInputLayer.h"
#include "Flow/GTInputScript.h"
#include "Flow/GTLoadGate.h"
#include "World/GTWorldPreload.h"
#include "Flow/GTUIInputAdapter.h"
#include "Look/GTGlobePicker.h"
#include "UI/GTUIInput.h"
#include "Flow/GTCapabilityLog.h"
#include "Flow/GTFlowController.h"
#include "Flow/GTFlowSnapshot.h"
#include "Greybox/GTGreyboxMission.h"
#include "Greybox/GTGreyboxSettings.h"
#include "Greybox/GTRelayCompound.h"
#include "Scoring/GTLeaderboard.h"
#include "Scoring/GTTrack.h"

#include "GTFlowDirector.generated.h"

struct FGTUIExtras;
class AGTGreyboxPawn;
class FGTFlightRun;
class AGTGlobeSceneActor;
class UAudioComponent;
class AGTRelayCompoundActor;
class AGTBriefHoloActor;
class AGTSplatTargetActor;

/**
 * The booth loop driver (WS5, gt-flow). It owns the pure state machine (FGTFlowController), the capability log, the placeholder relay
 * compound and the cinematic cameras, runs the Gate 1 greybox pawn and the flight core for the Fly state, and publishes one
 * FGTFlowSnapshot per frame for the UI through IGTFlowSnapshotSource.
 *
 * Spawned by AGTGreyboxGameMode when gt.Flow.Enabled is 1. The pawn is put in external-flow mode: it flies only while the
 * director says so, and the director places the camera in every state except Fly (the pawn's chase camera).
 *
 * Fictional and illustrative: the aircraft, the synthetic radar floor and the detection model are not real; the compound is a
 * placeholder built from engine basic shapes.
 */
UCLASS()
class GROUNDTRUTH_API AGTFlowDirector : public AActor, public IGTFlowSnapshotSource, public IGTUIInputSink
{
	GENERATED_BODY()

public:
	AGTFlowDirector();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

	// IGTFlowSnapshotSource
	virtual const FGTFlowSnapshot& GetSnapshot() const override { return Snapshot; }
	/** ARCADE: the play mode the visitor confirmed on the mode cards (Single Player until they confirm another). Read by ghost racing (Arcade/GTArcadeGhostSubsystem.cpp). */
	EGTPlayMode GetPlayMode() const { return Flow.GetPlayMode(); }
	/** ARCADE ghost intro (Flow/GTFlowDirectorArcadeCamera.cpp): true while the camera is on the ghost aircraft (the ghost is drawn, the player's own aircraft is hidden). */
	bool IsGhostIntroShowingGhost() const { return GhostIntro.IsActive() && !(GhostIntro.GetStage() == GTArcade::FGhostIntro::EStage::Back && GhostIntro.Blend() < 0.45); }

	// IGTUIInputSink (UI/GTUIInput.h): the UI reports a hover or a click or touch on one of its targets; each becomes exactly the loop input
	// the gamepad or keyboard gives for it (Flow/GTUIInputAdapter.h). The click-through autopilot calls these same two functions.
	virtual void OnUIPointerHover(const FGTUITarget& Target) override;
	virtual void OnUIPointerClick(const FGTUITarget& Target) override;
	virtual void OnUILoadingClipHold(bool bHold) override { bLoadingClipHold = bHold; }

	const FGTCapabilityLog& GetCapabilityLog() const { return Log; }

private:
	bool FindPawn();
	FGTFlowInput PollInput(const APlayerController* Controller, float DeltaSeconds);
	/** Choose location list: turns stick/pointer moves into the highlighted row, sets the controller's selection and hold flags, swallows confirm on a locked row. */
	void ApplyChooseListInput(FGTFlowInput& Input);
	int FindPinForAircraft(int AircraftIndex) const;
	void UpdateQuit(const APlayerController* Controller, float RealDt);
	void ConfigureCursor(APlayerController* Controller, float RealDt);
	void HandleUiTarget(const FGTUITarget& Target, bool bClick);
	void RequestExit(const TCHAR* Why);
	/** Player settings (Flow/GTPlayerSettings.h): the menu is a modal over the menu screens, development builds only (never in kiosk mode, never in flight). */
	bool SettingsMenuAllowed() const;
	void OpenSettings();
	void CloseSettings();
	void AskToQuitFromSettings();
	void LoadPlayerSettings();
	void SavePlayerSettings() const;
	void ApplyPlayerSettings() const;
	/** One input frame while the menu is open (the stick, d-pad or arrows move and change rows; A or Enter flips a switch; B, Esc or Tab closes). */
	void RunSettingsInput(const FGTFlowInput& In);
	void ChangeSetting(int32 Row, int32 Direction);
	void PushUiExtras(bool bKeyboardActive);
	void LoadMissionForSelection();
	void RebuildCompound();
	void RefreshChoices();
	void BuildBrief();
	// [Gemini GEM-R2] Populates Snapshot.Mission metadata immediately on Choose -> Brief BEFORE mission loading begins.
	void PopulateBriefPreviewFromSelection();
	void BeginSession();
	void EndSession(bool bWriteLog);
	/** Leaderboard (Scoring/GTLeaderboard.h): tab-separated file under Saved/GroundTruth/Leaderboard; rows only from completed runs. */
	void LoadBoard();
	void RecordBoardRow();
	void FillBoardExtras(FGTUIExtras& Extras) const;
	static int32 BoardToday();
	/** The autopilot's aircraft for this visit: the finished aircraft in turn (-GTFlowVisits), else the default. */
	int32 AutopilotAircraftIndex() const;
	void CaptureResult(bool bAborted);
	void UpdateCapabilities(float DeltaSeconds);
	void UpdateCameras(float DeltaSeconds, const FGTFlowEvents& Events);
	/** The orbit and dive look (Look/GTGlobeScene.h): space, stars, fixed exposure and no fog by the camera's altitude; the map's own values below 30 km. -GTNoGlobe turns it off. */
	void UpdateGlobeScene();
	/** Choose globe: ease the view toward the selected pin, and project every pin into the snapshot (Look/GTGlobeMath.h). */
	void UpdateGlobeCenter(float DeltaSeconds);
	void FillGlobePins();
	GTGlobe::FView GlobeViewNow() const;
	void UpdateCompoundColours(float DeltaSeconds);
	void UpdateFloorVisibility();
	/** Hides Cesium's own credits widget (bottom band) while the mission runs and after it (Launch to Recap); the menu screens keep it. Jake, 2026-11-29. */
	void UpdateCesiumCredits(float DeltaSeconds);
	float CreditsCheckTimer = 1.0f;
	bool bCreditsVisibilityKnown = false;
	uint8 CreditsOriginalVisibility = 0;
	/** The Brief hologram (Brief/GTBriefHoloActor.h): built after each BuildBrief, shown only in the Brief state; the old Brief picture stays if it cannot be built. */
	void RebuildBriefHolo();
	void UpdateBriefHolo();
	bool IsBriefHoloBuilt() const;
	void FillLive();
	/** The Fly HUD's numbers for one run (pilot 1's, or pilot 2's in a Versus split screen): its run, mission, the camera pose its view uses and its score feed. */
	void FillLiveFor(FGTLiveFlight& L, const FGTFlightRun& R, const FGTGreyboxMission& M, const FGTChaseCameraPose& Cam, FGTScoreFeed& Feed);
	FGTScoreFeed RivalScoreFeed;
	void StopScriptedPilot();
	void UpdateUnattended(float RealDt, const FGTFlowEvents& Events);
	/** -GTInputScript=<file>: the scripted gamepad pilot (Flow/GTInputScript.h) laid over the raw devices; shots and a clean quit. */
	void BeginInputScript();
	void UpdateInputScript(float RealDt);
	/** TARGET ACQUISITION feedback (Flow/GTAcqFeedback.h): each cue plays a synth sound and, for a gamepad, a rumble pattern; the picture is the Acquire screen. */
	void PlayAcqCues(const FGTFlowEvents& Events);
	void UpdateAcqHaptics(APlayerController* Controller, float RealDt);
	void StopAcqFeedback();
	bool ComputeStatePose(FGTChaseCameraPose& OutPose) const;
	// ARCADE camera work (Flow/GTFlowDirectorArcadeCamera.cpp, logic in Arcade/GTArcadeCamera.h): the trackball's free-look gimbal in a solo flight, the ghost intro before the countdown.
	void PollBallLook(const APlayerController* Controller, float RealDt);
	void UpdateGhostIntro(float RealDt, const FGTFlowEvents& Events, const FGTFlowInput& Input);
	void ApplyGhostIntroPose(FGTChaseCameraPose& InOutPose) const;
	GTArcade::FBallLook BallLook;
	GTArcade::FGhostIntro GhostIntro;
	int32 GhostIntroScore = -1;
	bool bGhostIntroPlayerHidden = false;
	/** Everything the pure shot functions need (map, route, compound, start, ground). Needs a loaded mission. */
	GTShots::FGTShotContext BuildShotContext() const;
	/** The world load gate (Flow/GTLoadGate.h): at app launch and at every mission Drop the Wall/Drop wait until every tileset is fully loaded, behind the loading screen. */
	void BeginLoadGate(EGTLoadReason Reason);
	void UpdateLoadGate(float RealDt, const FGTFlowEvents& Events);
	void FillLoading();
	/** Virtual Cesium cameras along the drop, the start view and the route, so the tiles the mission will show are streamed before it starts. */
	void BuildPreloadViews(TArray<FCesiumCamera>& Out, bool bRoute) const;   // bRoute: stage 2, the along-route views
	/** Choose/Brief: stream the highlighted / chosen mission's start area before it is loaded (2026-11-30, mission loading speed). */
	void UpdatePrestream(UWorld* World, float RealDt);
	/** While the loading cover is fully opaque: skip the 3D world render and lift the frame cap, so Cesium gets more game-thread ticks (2026-11-30). */
	void UpdateLoadRender(UWorld* World);
	bool bLoadRenderSkipped = false;
	bool bLoadFpsLifted = false;
	float LoadSavedMaxFps = 0.0f;
	float LoadSetMaxFps = 0.0f;

	FGTFlowController Flow;
	FGTCapabilityLog Log;
	FGTFlowSnapshot Snapshot;
	FGTGreyboxSettings Settings;

	TWeakObjectPtr<AGTGreyboxPawn> Pawn;
	UPROPERTY(Transient)
	TObjectPtr<AGTRelayCompoundActor> Compound;
	UPROPERTY(Transient)
	TObjectPtr<AGTBriefHoloActor> BriefHolo;
	UPROPERTY(Transient)
	TObjectPtr<AGTGlobeSceneActor> GlobeScene;
	bool bGlobeSetupTried = false;
	bool bFreeFlyWaterOff = false;   // the Free Fly stay turned the Cesium World Terrain water mask off (UpdateGlobeScene)
	FGTRelayCompound CompoundData;
	std::vector<FGTStructureInfo> Structures;
	std::vector<FGTMissionListing> Listing;
	// [Gemini GEM-UI] Offered MissionId per entry in Flow.GetFinished() / Snapshot.Aircraft (supports multiple missions per aircraft, e.g. Manhattan & Zion for LANTERN).
	std::vector<std::string> OfferedMissionIds;
	/** Pins built from the listing in RefreshChoices (screen positions are filled every frame by FillGlobePins). */
	std::vector<FGTGlobePin> GlobePins;
	std::vector<std::pair<double, double>> GlobePinLatLon;
	TWeakObjectPtr<class ACesiumGeoreference> Georeference;   // pins are projected through it (FillGlobePins)
	double GlobeLatDeg = 0.0, GlobeLonDeg = 0.0;   // the spin's centre in degrees (derived each frame)
	bool bGlobeCenterSet = false;
	/** The globe view's centre: glides to the highlighted row along the shortest great circle (Look/GTGlobePicker.h). */
	GTGlobePicker::FSpin GlobeSpin;
	/** Choose: highlighted row of the location list (index into GlobePins), -1 outside Choose. */
	int ChoosePinCursor = -1;
	int ChooseStripFirst = 0;   // first row of the location list the strip shows; scrolls only when the cursor would leave the window
	double CursorLastMoveSeconds = 0.0;
	double LockedShakeStartSeconds = -100.0;

	// Session and result.
	bool bSessionActive = false;
	bool bAttractSession = false;  // [Gemini GEM-UI] true while active session is an idle booth attract demo (skips leaderboard/flights.tsv & logs)
	bool bMissionLoadedForSession = false;
	bool bMissionLoadFailed = false;
	bool bResultCaptured = false;
	bool bRunAborted = false;
	FGTRunSummary CachedSummary;
	FGTTrack CachedTrack;
	GTArcade::FGTArcadeBoards Board{ [] { return AGTFlowDirector::BoardToday(); } };   // ARCADE: the cabinet's own scores (Arcade/GTArcadeBoards.h), never the booth's leaderboard.tsv
	int32 AutopilotVisitsDone = 0;
	bool bBoardRowAdded = false;   // this session's row is added once, when the initials are confirmed
	FGTBoardEvent BoardEvent;      // the show whose dates add its own boards to the Wall (DefaultGame.ini GTBooth BoardEventName/Start/End); invalid = all time only
	int32 BoardDayPushed = -1;    // the day number the Wall's "today's top 10" was last built for (re-pushed when midnight passes)
	double SessionClockSeconds = 0.0;

	// World load gate.
	FGTLoadGate LoadGate;
	FGTWorldPreload Preload;
	bool bLoadGateDisabled = false;   // -GTNoLoadGate: QA and offline runs without tiles
	bool bLaunchGateStarted = false;
	bool bPreloadForWall = false;   // BuildPreloadViews adds the early-dive views (Wall preload only)
	bool bLoadingClipHold = false;     // ARCADE loading cutscene: the UI is playing a clip that has not ended; the reveal and the Drop wait (Arcade/GTArcadeLoadingClip.h)
	bool bLoadingClipSkip = false;     // confirm since the load began
	double LoadingClipHoldSeconds = 0.0;
	double LoadRevealSeconds = -1.0;  // counts up after the gate is ready (the loading screen fades out over GTLoadRevealSeconds), -1 while loading
	std::string PrestreamMissionId;   // the mission whose start area the Choose/Brief prestream views stream ("" = none set)
	std::string PrestreamCandidate;   // Choose: the highlighted mission, adopted once it has stayed highlighted briefly
	double PrestreamCandidateSeconds = 0.0;
	// 2026-12-01: the globe's own tiles come before any mission preload view (Jake: "globe maps dont seem to be loading, only the area around a mission").
	bool bGlobeSettled = false;       // the Choose/Brief globe's tiles are resident (or the wait timed out): prestream views may start
	double GlobeSettleSeconds = 0.0;  // how long the current Choose/Brief visit has waited for that
	int32 LoadMilestone = 0;          // GTLOADSTAT: index of the next tile-progress milestone of this gate to log

	// Cameras.
	double WallClockSeconds = 0.0;
	double ShotClockSeconds = 0.0;
	/** Turns gate and combo changes into the Fly HUD's score pops (2026-12-02; Scoring/GTScoreFeed.h). Filled by FillLive. */
	FGTScoreFeed ScoreFeed;
	/** Brief chase camera state (2026-11-18, Jake: it jumped with the drone's terrain and clipped through it). The followed point and heading are low-passed,
	 *  and the eye is lifted clear of the ground, so the camera drifts after the drone instead of being locked to it. Reset when the state changes. */
	mutable bool bBriefCamInit = false;
	mutable FVector BriefCamFocus = FVector::ZeroVector;
	mutable double BriefCamHeading = 0.0;
	mutable double BriefCamLiftM = 0.0;
	float BriefCamDt = 0.0f;
	double BlendSeconds = 1.0;
	FGTChaseCameraPose BlendFrom;
	double ScanStartAngle = 0.0;
	/** Horizontal flight direction when the aircraft froze for TARGET ACQUISITION (the chase camera looked along it): the over-the-shoulder camera sits behind this way. */
	FGTVec3 AcquireHeading = FGTVec3(0.0, 1.0, 0.0);
	FGTVec3 MapCenter;
	double MapExtentM = 1000.0;
	FGTVec3 RouteCenterAndExtent;   // route centre (Z = ground there); the extent is RouteExtentM
	double RouteExtentM = 1000.0;
	float CapabilityRefreshTimer = 0.0f;

	// Unattended runs: scripted buttons and pilot, screenshots, quit.
	FGTFlowAutopilot Autopilot;
	TUniquePtr<FGTRoutePilot> AutoPilotPilot;
	TUniquePtr<FGTFlowShots> Shots;
	TUniquePtr<FGTWallCapture> WallCapture;   // -GTWallCapture: every frame of the visit for the Wall loop edit (WALL_LOOP.md)
	double RealSeconds = 0.0;
	double StartGoalDistanceM = 1.0;
	bool bQuitPending = false;
	double QuitGraceSeconds = 0.0;
	bool bShotsFinished = false;

	// Input layer (Flow/GTInputLayer.h): devices and pointer targets to loop actions; the staff exit; the cursor.
	FGTFlowInputMapper InputMapper;
	FGTQuitGuard QuitGuard;
	FGTFlowInput PendingPointer;
	bool bQuitRequested = false;
	double LastPointerSeconds = -1000.0;
	float LastMouseX = -1.0f, LastMouseY = -1.0f;
	bool bCursorConfigured = false;
	bool bKeyboardActiveLast = false;
	bool bExtrasPushed = false;

	// The translucent radar-floor mesh actors of the map (tag gt:floor): shown on the Brief (Y toggles them) and, only with gt.Flow.FloorInFlight, in flight.
	TArray<TWeakObjectPtr<AActor>> FloorActors;
	double FloorSearchSeconds = -1000.0;
	int32 FloorShown = -1;   // -1 unknown, 0 hidden, 1 shown

	// The scripted gamepad pilot (-GTInputScript): its events, real seconds since it began, and the quit it asked for (after the last picture).
	TSharedPtr<FGTInputScript> InputScript;
	double InputScriptSeconds = 0.0;
	bool bInputScriptQuit = false;
	double InputScriptQuitGrace = 0.0;

	// TARGET ACQUISITION feedback: one procedural voice (no audio asset) and a queue of delayed rumble pulses on a real-time clock.
	UPROPERTY(Transient)
	TObjectPtr<UGTFlightSynthWave> AcqWave;
	UPROPERTY(Transient)
	TObjectPtr<UAudioComponent> AcqAudio;
	struct FAcqRumble { double StartAt = 0.0; double Duration = 0.0; float Large = 0.f; float Small = 0.f; };
	TArray<FAcqRumble> AcqRumbleQueue;
	double AcqRumbleClock = 0.0;

	// Input edges.
	bool bPrevStickLeft = false, bPrevStickRight = false, bPrevStickUp = false, bPrevStickDown = false;

	// Capability evidence.
	double TileCountTimer = 0.0;
	int TilesLoadedNow = 0;
	EGTLens LastLens = EGTLens::Exposure;
	bool bPickRecorded = false;
	bool bColouringRecorded = false;
	EGTLens AppliedLens = EGTLens::Exposure;
	bool bAppliedValid = false;
	// Placeholder boxes over a captured scene: whether the mission's splat is on screen (AGTSplatTargetActor::OnShowingChanged), and whether the last colour apply was a Scan frame.
	bool bSplatShowing = false;
	/** The scan target is a real building in the map (splat_targets.json "scene_target"): the boxes ghost over it in the Scan and the Debrief without any splat. */
	bool bSceneTarget = false;
	TWeakObjectPtr<AGTSplatTargetActor> SplatActor;
	bool bLastApplyWasScan = false;
	// [Gemini GEM-30] Development-mode Esc quit confirmation modal state.
	bool bQuitConfirmOpen = false;
	// Settings menu (Tab or Start): open flag, highlighted row, and whether a value changed since it opened (saved when it closes).
	bool bSettingsOpen = false;
	int32 SettingsCursor = 0;
	bool bSettingsDirty = false;

	// ---- TERRAIN RUN ARCADE: the staff Settings screen with its Updates section (Flow/GTFlowDirectorArcadeSettings.cpp, rules in Arcade/GTArcadeSettings.h) ----
	GTArcade::FSettingsController ArcSettings;
	double ArcSettingsPollAt = 0.0;
	FString ArcNotesKey;   // notes file + time stamp as last loaded
	/** The hold combo opens it, only on a menu screen: never in a flight, on the loading screen or in the attract demo. */
	bool ArcadeSettingsAllowed() const;
	/** Every frame, after the staff chord: the combo, the 60 s idle close, the once-a-second read of arcade_update_state.json, and leaving once an install is ready. */
	void TickArcadeSettings(const APlayerController* Controller, float RealDt);
	void OpenArcadeSettings(bool bStaff = true);
	/** The players' route (START+COIN, or the SETTINGS item with the stick and A): Wall, the Choose screens, Debrief and Recap only (never Brief, never a flight), opened without staff access. */
	bool ArcadePublicSettingsAllowed() const;
	bool ArcadeChipFocusable() const;
	void FillArcadeSettingsChip(FGTUIExtras& Extras) const;
	/** Before the loop sees the frame: the SETTINGS item's focus (stick down), A to open, up or B to give it back. */
	void RunArcadeSettingsChip(FGTFlowInput& In);
	GTArcade::FStartCoinCombo ArcStartCoin[2];
	bool bArcChipFocus = false;   // the SETTINGS item on the Wall and the mode cards has the stick's focus (A opens it, up or B gives it back)
	int32 ArcChipPushedKey = -1;   // the focus and focusable bits last pushed to the UI (it only gets new extras when something changed)
	void RunArcadeSettingsInput(const FGTFlowInput& In);
	void HandleArcadeSettingsResult(GTArcade::FSettingsController::EResult Result);
	void PollArcadeUpdateState();
	void WriteArcadeUpdateRequest(const char* Action);

	// ---- TERRAIN RUN ARCADE: Free Fly and the Versus preview (all of it in Flow/GTFlowDirectorFreeFly.cpp; the hooks in GTFlowDirector.cpp are one line each) ----
	/** BeginPlay, once the flow is configured: -GTArcadeVersusPreview, -GTArcadeLockPreview=<aircraft>, -GTArcadeBallTest=<x>:<y>:<start>:<seconds>, -GTArcadeBallScale=<f>. */
	void BeginFreeFly();
	/** Every input poll. On the Free Fly globe the trackball (the mouse's travel) turns the globe and any of its buttons picks the place. */
	void PollFreeFlyInput(const APlayerController* Controller, float RealDt, FGTFlowInput& Input);
	/** Before the flow ticks: where the globe on screen is centred, and whether anybody is at the controls (a free flight nobody flies returns to the Wall). */
	void FillFreeFlyHost(const APlayerController* Controller, FGTFlowHostStatus& Host) const;
	/** The aircraft select was confirmed: builds the free flight's mission at the chosen place for the chosen aircraft and hands it to the pawn (in place of LoadMissionForSelection). */
	void LoadFreeFlyMission();
	void ResolveFreeFlyCopterStart();
	/** After the flow ticked: a free flight ended, or the Free Fly session is over after one (the mission the pawn held before comes back). */
	void UpdateFreeFly(const FGTFlowEvents& Events);
	/** The globe's centre in a Free Fly session; false = not one (the mission list's rule applies). */
	bool UpdateFreeFlyGlobeCenter(float DeltaSeconds);
	/** The places' pins through the camera that renders the frame, into Snapshot.FreeFly (the globe stage only). */
	void FillFreeFlyPins();
	/** The arcade's globe screens (the mode cards, the mission list, the Free Fly globe, the Brief before its mission is loaded) light the side of the world that faces the viewer:
	 *  the level's own sun stands where the last loaded mission has it, so half of the world's places, and the missions in Europe, would be picked in the dark. The sky's own sun
	 *  is back the moment a mission loads (the Drop). */
	void UpdateGlobeMenuSun();
	bool bGlobeSunTurned = false;
	/** The aircraft select streams the chosen place's start area before the Drop loads it; true = a Free Fly stage is up (the mission list's prestream stays out of it). */
	bool UpdateFreeFlyPrestream(UWorld* World);
	/** Picture only: Google Photorealistic 3D Tiles (ion 2275207) for the whole of a free flight, Cesium World Terrain hidden under them. Never flown against, never sampled. */
	void SetFreeFlyBuildings(bool bWanted);
	/** The mission the pawn held before the first free flight replaced it: put back when the Free Fly session is over (the mode cards or the Wall), so every other mode starts as it always has. */
	std::string FreeFlyRestoreAircraft, FreeFlyRestoreMissionId;
	TWeakObjectPtr<class ACesium3DTileset> FreeFlyBuildings;
	bool bFreeFlyCopterStartPending = false;
	TArray<TWeakObjectPtr<class ACesium3DTileset>> FreeFlyHiddenTerrain;   // Cesium World Terrain, hidden while Google Photorealistic 3D Tiles show in a free flight
	/** The trackball: counts gathered while it is not yet turning the globe (a resting ball on a shaking cabinet reports one now and then), and how long it has been still. */
	double BallPendingX = 0.0, BallPendingY = 0.0, BallPendingSeconds = 0.0, BallStillSeconds = 1000.0;
	double BallScale = 1.0;
	/** -GTArcadeBallTest: a ball rolled by the command line (design pixels a second, from Start seconds into the globe stage, for Seconds), for the packaged checks. */
	double BallTestX = 0.0, BallTestY = 0.0, BallTestStart = 0.0, BallTestSeconds = 0.0;

	// ---- TERRAIN RUN ARCADE: the session unlock of the fifth aircraft, ANTIPODE (all of it in Flow/GTFlowDirectorUnlocks.cpp; the hooks in GTFlowDirector.cpp are one line each) ----
	/** The unlock's launch switch (-GTArcadeUnlocked) and its starting state, after the reset and before the mission list is built. */
	void BeginUnlocks();
	/** The flow's events against the rule (Arcade/GTArcadeUnlocks.h): a session starts, a flight's result is known, the result screen is left for the cards, the session ends.
	 *  Called after the result is captured and the board row recorded. */
	void UpdateUnlocks(const FGTFlowEvents& Events);
	/** What a change of the lock changes elsewhere: the Free Fly roster's tile, the mission list's row, the attract flight's skip. */
	void ApplyUnlockState();
	/** The locked aircraft's card in Snapshot.Aircraft, or -1 when this run does not offer it. */
	int32 UnlockCardIndex() const;
	/** True while the aircraft is behind the lock (its mission row is listed LOCKED and cannot be chosen). */
	bool IsCardLocked(EGTAircraftId Id) const;
	GTArcade::FUnlockSession UnlockSession;
	bool bUnlockPreview = false;     // -GTArcadeUnlocked: every session starts with the jet unlocked (a check of the jet without an ACE RUN first)
	GTArcade::FDayUnlock DayUnlock;  // the jet's unlock for the day (saved Saved/GroundTruth/Arcade/unlocks.json; Arcade/GTArcadeUnlocks.h)
	double DayCheckRealSeconds = 0.0;
	bool bUnlockJetFlown = false;    // the unattended autopilot flies the unlocked jet once, then lets the session end
};
