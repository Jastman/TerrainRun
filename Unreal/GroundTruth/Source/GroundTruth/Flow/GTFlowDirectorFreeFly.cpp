// TERRAIN RUN ARCADE: the director's side of Free Fly and of the Versus preview (Jake, 2026-12-07: "Free Fly > whole Cesium globe, user spins trackball to choose from a list of
// pre-set locations > then aircraft selection screen"). The rules live in the pure flow (Flow/GTFlowController.h, Arcade/GTArcadeFreeFly.h, tested in
// GroundTruthTests/Test_ArcadeFreeFly.cpp); this file is only what needs Unreal: the trackball (the mouse's raw travel), the globe camera's centre, the places' pins through the
// camera, the free flight's mission handed to the pawn, the prestream of its start area and the picture-only buildings of a city.
// Every function here is called from one line in GTFlowDirector.cpp, so the booth loop's code stays as it is and a merge from the booth touches almost nothing.

#include "Flow/GTFlowDirector.h"

#include "Arcade/GTArcadeFreeFly.h"
#include "Arcade/GTArcadeFreeFlyMission.h"
#include "Arcade/GTArcadeFreeFlyCollision.h"
#include "Arcade/GTArcadeLocations.h"

#include "Brief/GTBriefHoloActor.h"
#include "Camera/CameraComponent.h"
#include "Cesium3DTileset.h"
#include "CesiumGeoreference.h"
#include "CesiumSunSky.h"
#include "Components/DirectionalLightComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "Greybox/GTGreyboxPawn.h"
#include "Greybox/GTRawInputUnreal.h"
#include "Greybox/GTRelayCompoundActor.h"
#include "GroundTruth.h"
#include "InputCoreTypes.h"
#include "Look/GTGlobeMath.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Showcase/Splat/GTSplatTargetActor.h"

static_assert(GTArcade::kLocationCount <= kGTMaxFreeFlyPins, "the snapshot's pin arrays must hold every preset place");

namespace
{
	constexpr int64 GTFFWorldTerrainAssetId = 1;       // Cesium World Terrain (ion)
	constexpr int64 GTFFGoogleAssetId = 2275207;       // Google Photorealistic 3D Tiles (ion), picture only

	// The trackball's dead band. A ball at rest on a cabinet that is being leaned on reports a count now and then: it must not wake the globe (the list would lose its place
	// and the idle return would never run). Travel starts turning the globe once this many counts arrive inside the window; while it turns, every count passes.
	constexpr double GTFFBallWakeCounts = 6.0;
	constexpr double GTFFBallWakeWindowSeconds = 0.25;

	bool GTFFIsFreeFlyMission(const AGTGreyboxPawn* P)
	{
		return P && P->HasMission() && GTArcade::IsFreeFlyMissionId(P->GetMission()->MissionId);
	}
}

void AGTFlowDirector::BeginFreeFly()
{
	const TCHAR* Cmd = FCommandLine::Get();
	// Versus Battle stays COMING SOON on the cabinet (Arcade/GTArcadeModes.h); this opens its path for a check: cards -> mission list -> Brief -> flight with 2 players in the session.
	Flow.Config.bVersusPreview = FParse::Param(Cmd, TEXT("GTArcadeVersusPreview"));
	// A check of the locked tile (silhouette, padlock, the shake) on any roster aircraft, before an aircraft that really starts locked exists. After Flow.Reset(), which puts the table's locks back.
	FString LockName;
	if (FParse::Value(Cmd, TEXT("GTArcadeLockPreview="), LockName, false))
	{
		EGTAircraftId Id = EGTAircraftId::Petrel;
		if (GTAircraftFromString(TCHAR_TO_UTF8(*LockName), Id) && GTArcade::RosterIndexOf(Id) >= 0)
		{
			Flow.SetRosterLocked(Id, true);
			UE_LOG(LogGroundTruth, Display, TEXT("GTFREEFLY lock preview: %s is locked on the aircraft select (-GTArcadeLockPreview)."), UTF8_TO_TCHAR(GTAircraftName(Id)));
		}
		else { UE_LOG(LogGroundTruth, Warning, TEXT("GTFREEFLY lock preview: '%s' is not an aircraft of the roster; nothing locked."), *LockName); }
	}
	// The cabinet's ball: counts per design pixel differ from ball to ball, so the turn it gives is a launch setting (1 = a desktop mouse feels right).
	double Scale = 1.0;
	if (FParse::Value(Cmd, TEXT("GTArcadeBallScale="), Scale) && Scale > 0.0) { BallScale = FMath::Clamp(Scale, 0.01, 100.0); }
	// A ball rolled by the command line, for the packaged checks (nobody can roll a real one in an unattended run): x:y design pixels a second, from start seconds into the globe stage, for seconds.
	FString Roll;
	if (FParse::Value(Cmd, TEXT("GTArcadeBallTest="), Roll, false))
	{
		TArray<FString> Parts;
		Roll.ParseIntoArray(Parts, TEXT(":"), true);
		if (Parts.Num() >= 4)
		{
			BallTestX = FCString::Atod(*Parts[0]);
			BallTestY = FCString::Atod(*Parts[1]);
			BallTestStart = FMath::Max(0.0, FCString::Atod(*Parts[2]));
			BallTestSeconds = FMath::Max(0.0, FCString::Atod(*Parts[3]));
			UE_LOG(LogGroundTruth, Display, TEXT("GTFREEFLY ball test: %.0f, %.0f px/s from %.1f s for %.1f s of the globe stage (-GTArcadeBallTest)."), BallTestX, BallTestY, BallTestStart, BallTestSeconds);
		}
	}
	UE_LOG(LogGroundTruth, Log, TEXT("Flow: ARCADE Free Fly: %d places, %d aircraft in the roster, ball scale %.2f, a flight returns to the Wall after %.0f s without a pilot or %.0f s in all; Versus Battle %s."),
		GTArcade::kLocationCount, GTArcade::RosterCount(), BallScale, Flow.Config.IdleReturnSeconds, Flow.Config.FreeFlySeconds, Flow.Config.bVersusPreview ? TEXT("open as a preview") : TEXT("COMING SOON"));
}

void AGTFlowDirector::PollFreeFlyInput(const APlayerController* Controller, float RealDt, FGTFlowInput& Input)
{
	if (!Flow.IsFreeFlyGlobe())
	{
		BallPendingX = 0.0; BallPendingY = 0.0; BallPendingSeconds = 0.0;
		BallStillSeconds = 1000.0;
		return;
	}
	const double Dt = FMath::Clamp(static_cast<double>(RealDt), 0.0, 0.1);
	double X = 0.0, Y = 0.0;
	if (Controller && !Settings.bFlowAutopilot && !bQuitConfirmOpen && !bSettingsOpen)
	{
		// The globe stage hides the pointer and gives the game the mouse (UI/GTUIHost.cpp), so the viewport reports the device's own travel, frame after frame, with no screen edge to
		// stop at: a ball can spin for ever. The RAW value: GetKeyValue would scale it by the look sensitivity of a mouse.
		if (const UPlayerInput* Devices = Controller->PlayerInput)
		{
			X += static_cast<double>(Devices->GetRawKeyValue(EKeys::MouseX)) * BallScale;
			Y -= static_cast<double>(Devices->GetRawKeyValue(EKeys::MouseY)) * BallScale;   // Unreal's MouseY is up positive; the ball's travel is down positive, as a pointer moves
		}
		// There is no pointer on this stage; the booth mouse can select, but cabinet trackball buttons do not.
		if (!GTArcadeCabinetProfileOn() && (Controller->WasInputKeyJustPressed(EKeys::LeftMouseButton)
			|| Controller->WasInputKeyJustPressed(EKeys::RightMouseButton) || Controller->WasInputKeyJustPressed(EKeys::MiddleMouseButton)))
		{
			Input.bConfirm = true;
			Input.bAnyButton = true;
		}
	}
	const double StageSeconds = Snapshot.FreeFly.StageSeconds;
	if (BallTestSeconds > 0.0 && StageSeconds >= BallTestStart && StageSeconds < BallTestStart + BallTestSeconds)
	{
		X += BallTestX * Dt;
		Y += BallTestY * Dt;
	}
	const bool bMoved = X != 0.0 || Y != 0.0;
	if (BallStillSeconds < GTArcade::kBallRestSeconds)
	{
		// The ball is turning the globe: every count passes, until it has rested as long as the flow's own rest rule.
		if (bMoved) { BallStillSeconds = 0.0; Input.GlobeSpinX = X; Input.GlobeSpinY = Y; }
		else { BallStillSeconds += Dt; }
		BallPendingX = 0.0; BallPendingY = 0.0; BallPendingSeconds = 0.0;
		return;
	}
	if (!bMoved && BallPendingSeconds <= 0.0) { return; }
	BallPendingX += X;
	BallPendingY += Y;
	BallPendingSeconds += Dt;
	if (FMath::Abs(BallPendingX) + FMath::Abs(BallPendingY) >= GTFFBallWakeCounts)
	{
		Input.GlobeSpinX = BallPendingX;
		Input.GlobeSpinY = BallPendingY;
		BallStillSeconds = 0.0;
		BallPendingX = 0.0; BallPendingY = 0.0; BallPendingSeconds = 0.0;
	}
	else if (BallPendingSeconds >= GTFFBallWakeWindowSeconds)
	{
		BallPendingX = 0.0; BallPendingY = 0.0; BallPendingSeconds = 0.0;   // a stray count or two: dropped
	}
}

void AGTFlowDirector::FillFreeFlyHost(const APlayerController* Controller, FGTFlowHostStatus& Host) const
{
	Host.bGlobeViewKnown = bGlobeCenterSet;
	Host.GlobeViewLatDeg = GlobeLatDeg;
	Host.GlobeViewLonDeg = GlobeLonDeg;
	if (!Controller || !Flow.IsFreeFly() || Flow.GetState() != EGTFlowState::Fly) { return; }
	// Somebody is flying: any control held or deflected (the same reading of the devices the staff exit and the glyphs use).
	FGTRawInput Raw;
	GTFillRawInput(Controller, Raw);
	bool bActive = FMath::Abs(Raw.LeftX) > 0.3f || FMath::Abs(Raw.LeftY) > 0.3f || FMath::Abs(Raw.RightX) > 0.3f || FMath::Abs(Raw.RightY) > 0.3f || Raw.LeftTrigger > 0.3f || Raw.RightTrigger > 0.3f;
	for (size_t I = 0; I < static_cast<size_t>(EGTControl::Count) && !bActive; ++I) { bActive = Raw.Down[I]; }
	Host.bPilotActive = bActive;
}

void AGTFlowDirector::LoadFreeFlyMission()
{
	bFreeFlyCopterStartPending = false;
	bMissionLoadFailed = false;
	bMissionLoadedForSession = false;
	if (!Pawn.IsValid()) { bMissionLoadFailed = true; Snapshot.ErrorText = "No aircraft pawn."; return; }
	const GTArcade::FLocation& Place = Flow.GetFreeFly().Place();
	const EGTAircraftId Id = Flow.GetSelectedAircraft();
	// The mission of the mission list the pawn holds now comes back when the loop returns to the Wall (UpdateFreeFly). A second free flight keeps the first one's note.
	if (Pawn->HasMission() && !GTFFIsFreeFlyMission(Pawn.Get()))
	{
		FreeFlyRestoreMissionId = Pawn->GetMission()->MissionId;
		FreeFlyRestoreAircraft = GTAircraftName(Pawn->GetMission()->Spec.Aircraft);
	}
	const TSharedRef<FGTGreyboxMission> Built = MakeShared<FGTGreyboxMission>();
	GTArcade::BuildFreeFlyMission(Place, Id, *Built);
	if (!Pawn->LoadBuiltMission(Built))
	{
		bMissionLoadFailed = true;
		Snapshot.ErrorText = std::string(TCHAR_TO_UTF8(*Pawn->GetStatusMessage()));
		return;
	}
	bMissionLoadedForSession = true;
	Pawn->SetFlightActive(false);
	Pawn->SetAircraftVisible(false);

	// A free flight has no relay, no scan target and no Brief: whatever the mission before left in the world goes, and nothing is built in its place.
	if (Compound) { Compound->Destroy(); Compound = nullptr; }
	if (BriefHolo) { BriefHolo->SetShown(false); BriefHolo->Destroy(); BriefHolo = nullptr; }
	Structures.clear();
	CompoundData = FGTRelayCompound();
	CompoundData.CenterGroundM = Place.FloorM;
	bSceneTarget = false;
	AGTSplatTargetActor::SpawnForMission(GetWorld(), FString(UTF8_TO_TCHAR(Built->MissionId.c_str())), FVector::ZeroVector);   // no entry for a free flight: this only removes the splat of the mission before
	bSplatShowing = false;
	SplatActor = nullptr;
	Flow.SetScanStructureCount(0);
	Flow.SetPickedStructure(-1);
	bAppliedValid = false;

	// The screens' mission block: the place and the aircraft, a map box around the start, and nothing a free flight does not have (no route, no relay, no radar, no par).
	FGTMissionBrief B;
	B.bValid = true;
	B.MissionId = Built->MissionId;
	B.DisplayName = Built->DisplayName;
	B.DeveloperName = Built->Name;
	B.MissionName = Built->DisplayName;
	B.Label = Built->Label;
	B.Attribution = Built->Attribution;
	B.AircraftName = GTAircraftName(Id);
	B.bSynthetic = false;
	B.Start = {0.0, 0.0};
	B.Goal = {Built->Spec.GoalEastM, Built->Spec.GoalNorthM};
	B.Relay = B.Goal;
	B.MapMinEastM = -GTArcade::kFreeFlyMapHalfExtentM;
	B.MapMaxEastM = GTArcade::kFreeFlyMapHalfExtentM;
	B.MapMinNorthM = -GTArcade::kFreeFlyMapHalfExtentM;
	B.MapMaxNorthM = GTArcade::kFreeFlyMapHalfExtentM;
	B.bHasGeoFrame = false;   // the Free Fly HUD has no minimap, so no Bing imagery is asked for the place (UI/GTUIHost.cpp asks only for a mission with a geo frame). Set it when a minimap is wanted: the frame below is ready
	B.FrameLatDeg = Built->WorldFrame.GetLatDeg();
	B.FrameLonDeg = Built->WorldFrame.GetLonDeg();
	B.FrameHeightM = Built->WorldFrame.GetHeightM();
	Snapshot.Mission = B;
	MapCenter = FGTVec3(0.0, 0.0, Built->WorldFrame.GetHeightM());
	MapExtentM = 2.0 * GTArcade::kFreeFlyMapHalfExtentM;
	RouteCenterAndExtent = MapCenter;
	RouteExtentM = MapExtentM;

	Log.SetMission(Built->MissionId, GTAircraftName(Id), false);
	SetFreeFlyBuildings(true);   // Google Photorealistic 3D Tiles everywhere in Free Fly (picture only); the collision layers (World Terrain, OSM Buildings at a city) are loaded hidden
	bFreeFlyCopterStartPending = Place.CopterStart.AglM > 0.0 && !GTGetAircraftSpec(Id).IsFixedWing();
	if (bLoadGateDisabled) { ResolveFreeFlyCopterStart(); }
	UE_LOG(LogGroundTruth, Display, TEXT("GTFREEFLY flight loaded: %s with %s, start %.0f m (ellipsoid), flat safety floor %.0f m, heading %.0f, buildings %s. No goal, no clock, no score. Collision: Cesium World Terrain and OSM Buildings (hidden), swept per frame."),
		UTF8_TO_TCHAR(Place.Name), UTF8_TO_TCHAR(GTAircraftName(Id)), Pawn->GetRun().GetAltitudeM(), Built->WorldFrame.GetHeightM(), FMath::RadiansToDegrees(Built->Spec.StartHeadingRadians), TEXT("Google Photorealistic (picture only)"));
}

void AGTFlowDirector::ResolveFreeFlyCopterStart()
{
	if (!bFreeFlyCopterStartPending) { return; }
	bFreeFlyCopterStartPending = false;
	if (!Pawn.IsValid() || !Pawn->HasMission()) { return; }
	const GTArcade::FLocation& Place = Flow.GetFreeFly().Place();
	if (Pawn->ResolveFreeFlyCopterStart(GTArcade::CopterFallbackHeightM(Place)))
	{
		UE_LOG(LogGroundTruth, Display, TEXT("GTFREEFLY copter start verified against terrain and buildings at %s."), UTF8_TO_TCHAR(Place.Id));
	}
	else
	{
		UE_LOG(LogGroundTruth, Warning, TEXT("GTFREEFLY copter start at %s blocked or missing collision data; starting above the skyline at %.0f m."), UTF8_TO_TCHAR(Place.Id), Pawn->GetRun().GetAltitudeM());
	}
}

void AGTFlowDirector::UpdateFreeFly(const FGTFlowEvents& Events)
{
	if (Events.bFreeFlyRestart && Pawn.IsValid())
	{
		// The mission retains the verified downtown start or its skyline fallback, never the crash position.
		Pawn->ResetRun();
		Pawn->LaunchRun();
		UE_LOG(LogGroundTruth, Display, TEXT("GTFREEFLY restart after a crash: back at the place's safe start, %.1f s grace before collisions count."), GTArcade::FFCollision::kGraceSeconds);
	}
	if (Events.bEndFreeFlight)
	{
		const double FlownSeconds = Pawn.IsValid() && Pawn->HasMission() ? Pawn->GetRun().GetElapsedSeconds() : 0.0;
		if (Pawn.IsValid()) { Pawn->SetFlightActive(false); Pawn->SetAircraftVisible(false); }
		UE_LOG(LogGroundTruth, Display, TEXT("GTFREEFLY flight ended after %.0f s (run outcome %d): back to %s. Nothing is scored or saved."), FlownSeconds, Pawn.IsValid() ? static_cast<int32>(Pawn->GetRun().GetOutcome()) : -1, UTF8_TO_TCHAR(GTFlowStateName(Flow.GetState())));
	}
	// The buildings belong to a Free Fly session at a city. Gone the moment the session is another mode's or the Wall's, well before any other mission loads: Manhattan's own
	// scenery looks for an OSM tileset in the world and would adopt this one.
	if (FreeFlyBuildings.IsValid() && (!Flow.IsFreeFly() || Flow.GetState() == EGTFlowState::Wall)) { SetFreeFlyBuildings(false); }
	if (GTFFIsFreeFlyMission(Pawn.Get()) && (!Flow.IsFreeFly() || (Events.bStateChanged && Events.To == EGTFlowState::Wall)))
	{
		bFreeFlyCopterStartPending = false;
		// The Free Fly session is over after a flight (Back to the mode cards, or the Wall): the pawn takes the mission it held before again, so the mission list, the Wall and
		// their preload, and the sun over the globe, are the same after Free Fly as before it.
		SetFreeFlyBuildings(false);
		const std::vector<EGTAircraftId>& Finished = Flow.GetFinished();
		const FString DefaultAircraft = Finished.empty() ? FString() : FString(UTF8_TO_TCHAR(GTAircraftName(Finished[static_cast<size_t>(Flow.DefaultIndex())])));
		bool bRestored = !FreeFlyRestoreAircraft.empty() && Pawn->LoadMission(FString(UTF8_TO_TCHAR(FreeFlyRestoreAircraft.c_str())), FString(UTF8_TO_TCHAR(FreeFlyRestoreMissionId.c_str())));
		if (!bRestored && !DefaultAircraft.IsEmpty()) { bRestored = Pawn->LoadMission(DefaultAircraft, FString()); }
		Pawn->SetFlightActive(false);
		RebuildCompound();
		BuildBrief();
		RebuildBriefHolo();
		Pawn->SetAircraftVisible(false);
		// As at the start of a session: the pawn holds a mission, but none is loaded for what the visitor picks next. (Left set, a mission picked from the list after a free
		// flight got the Brief of a mission already loaded, the fly-again one, over whatever mission the pawn held.)
		bMissionLoadedForSession = false;
		UE_LOG(LogGroundTruth, Display, TEXT("GTFREEFLY session over (%s): mission %s %s."), UTF8_TO_TCHAR(GTFlowStateName(Flow.GetState())),
			bRestored && Pawn->HasMission() ? UTF8_TO_TCHAR(Pawn->GetMission()->MissionId.c_str()) : TEXT("(none)"), bRestored ? TEXT("restored") : TEXT("NOT restored"));
	}
}

void AGTFlowDirector::UpdateGlobeMenuSun()
{
	// The level's sun stands where the mission the pawn holds has it (CesiumSunSky: that place's date and solar time), so half of the world's places would be picked in the dark:
	// the Free Fly places, and on the mission list and its Brief the missions in Europe while the pawn still holds one in Hawaii (the mission picked is loaded at the Drop).
	// While a globe screen is up the sun stands over the viewer's left shoulder instead, however the globe has turned. Only the light's direction is touched: the sky's own numbers
	// stay, and the moment the globe screens are left (the Drop, where the mission and its own sun are loaded) it works its sun out from them again.
	const EGTFlowState SunState = Flow.GetState();
	const bool bGlobeMenu = Flow.Config.bModeSelect && bGlobeCenterSet && (SunState == EGTFlowState::Choose || (SunState == EGTFlowState::Brief && !bMissionLoadedForSession));
	if (!bGlobeMenu && !bGlobeSunTurned) { return; }
	UWorld* World = GetWorld();
	ACesiumSunSky* Sky = nullptr;
	if (World) { for (TActorIterator<ACesiumSunSky> It(World); It; ++It) { if (!It->IsHidden()) { Sky = *It; break; } } }
	if (!bGlobeMenu)
	{
		if (Sky) { Sky->UpdateSun(); }
		bGlobeSunTurned = false;
		return;
	}
	UCameraComponent* Cam = Pawn.IsValid() ? Pawn->GetCameraComponent() : nullptr;
	ACesiumGeoreference* Geo = Georeference.Get();
	if (!Sky || !Sky->DirectionalLight || !Cam || !Geo || !World) { return; }
	const FVector EarthCentre = Geo->GetActorTransform().TransformPosition(Geo->TransformEarthCenteredEarthFixedPositionToUnreal(FVector::ZeroVector));
	const FVector ToEarth = (EarthCentre - Cam->GetComponentLocation()).GetSafeNormal();
	if (ToEarth.IsNearlyZero()) { return; }
	// 35 degrees off the line of sight, from the upper left: the whole face of the globe is in daylight (the night begins behind the limb) and the relief still has a shadow side.
	const FQuat CamRot = Cam->GetComponentQuat();
	const FVector Wanted = (ToEarth * 0.819 + (CamRot.GetRightVector() * 0.80 - CamRot.GetUpVector() * 0.60) * 0.574).GetSafeNormal();
	const FVector Now = Sky->DirectionalLight->GetComponentRotation().Vector();
	const double Ease = bGlobeSunTurned ? 1.0 - FMath::Exp(-8.0 * FMath::Clamp(static_cast<double>(World->GetDeltaSeconds()), 0.0, 0.1)) : 0.35;   // the first frame goes a third of the way: no hard cut as the globe comes up
	Sky->DirectionalLight->SetWorldRotation(FVector::SlerpNormals(Now, Wanted, Ease).Rotation());
	bGlobeSunTurned = true;
}

bool AGTFlowDirector::UpdateFreeFlyGlobeCenter(float DeltaSeconds)
{
	(void)DeltaSeconds;   // the glide is the flow's own (FFreeFlyStage::Advance), so the tests and the screen share one rule
	const GTArcade::FFreeFlyStage& F = Flow.GetFreeFly();
	const EGTFlowState State = Flow.GetState();
	double Lat = 0.0, Lon = 0.0;
	if (State == EGTFlowState::Choose && F.IsGlobe()) { Lat = F.ViewLatDeg(); Lon = F.ViewLonDeg(); }   // the ball's turn, or the glide to the highlighted place
	else if ((State == EGTFlowState::Choose && F.IsAircraft()) || (Flow.IsFreeFly() && (State == EGTFlowState::Drop || State == EGTFlowState::Launch || State == EGTFlowState::Fly)))
	{
		// The aircraft select covers the globe, and the Drop dives on the chosen place: the centre is the place itself.
		Lat = F.Place().LatDeg;
		Lon = F.Place().LonDeg;
	}
	else { return false; }
	GlobeSpin.Snap(Lat, Lon);
	bGlobeCenterSet = true;
	GlobeLatDeg = GlobeSpin.LatDeg();
	GlobeLonDeg = GlobeSpin.LonDeg();
	return true;
}

void AGTFlowDirector::FillFreeFlyPins()
{
	FGTFreeFlyState& S = Snapshot.FreeFly;
	for (int I = 0; I < kGTMaxFreeFlyPins; ++I) { S.bPinVisible[I] = false; }
	if (!Georeference.IsValid() && GetWorld()) { Georeference = ACesiumGeoreference::GetDefaultGeoreference(GetWorld()); }
	UpdateGlobeMenuSun();   // here because this runs once a frame after the camera moved, in every state (it is not only the Free Fly globe's sun)
	if (!Flow.IsFreeFlyGlobe() || !bGlobeCenterSet) { return; }
	// As the mission list's pins (FillGlobePins): through the camera that renders this frame and the real georeference, so a pin stays on its place through the turn and the drift.
	UCameraComponent* Cam = Pawn.IsValid() ? Pawn->GetCameraComponent() : nullptr;
	UWorld* World = GetWorld();
	if (!Georeference.IsValid() && World) { Georeference = ACesiumGeoreference::GetDefaultGeoreference(World); }
	ACesiumGeoreference* Geo = Georeference.Get();
	if (Cam && Geo)
	{
		const FTransform GeoXf = Geo->GetActorTransform();
		const FVector Eye = Cam->GetComponentLocation();
		const FQuat Rot = Cam->GetComponentQuat();
		const double Fov = FMath::Clamp(static_cast<double>(Cam->FieldOfView), 5.0, 170.0);
		const double Tn = std::tan(0.5 * Fov * GTGlobe::kDeg);
		const double Aspect = Cam->bConstrainAspectRatio && Cam->AspectRatio > 0.1f ? static_cast<double>(Cam->AspectRatio) : 16.0 / 9.0;
		for (int I = 0; I < GTArcade::kLocationCount; ++I)
		{
			const GTArcade::FLocation& Place = GTArcade::Location(I);
			const FVector P0 = GeoXf.TransformPosition(Geo->TransformLongitudeLatitudeHeightPositionToUnreal(FVector(Place.LonDeg, Place.LatDeg, 0.0)));
			const FVector P1 = GeoXf.TransformPosition(Geo->TransformLongitudeLatitudeHeightPositionToUnreal(FVector(Place.LonDeg, Place.LatDeg, 1000.0)));
			const double Dot = FVector::DotProduct((P1 - P0).GetSafeNormal(), (Eye - P0).GetSafeNormal());   // 1 under the camera, 0 on the limb, < 0 on the far side
			const FVector D = Rot.UnrotateVector(P0 - Eye);                                                     // camera space: X forward, Y right, Z up
			S.PinFacing[I] = static_cast<float>(Dot * 0.75);
			if (D.X > 1.0)
			{
				const double Nx = (D.Y / D.X) / Tn, Ny = (D.Z / D.X) * Aspect / Tn;
				S.PinX[I] = static_cast<float>(0.5 + 0.5 * Nx);
				S.PinY[I] = static_cast<float>(0.5 - 0.5 * Ny);
				S.bPinVisible[I] = Dot > 0.04 && S.PinX[I] > 0.0f && S.PinX[I] < 1.0f && S.PinY[I] > 0.0f && S.PinY[I] < 1.0f;
			}
		}
		return;
	}
	const GTGlobe::FView View = GlobeViewNow();
	for (int I = 0; I < GTArcade::kLocationCount; ++I)
	{
		const GTGlobe::FScreenPin Sp = GTGlobe::Project(View, GTArcade::Location(I).LatDeg, GTArcade::Location(I).LonDeg);
		S.PinX[I] = static_cast<float>(Sp.X);
		S.PinY[I] = static_cast<float>(Sp.Y);
		S.PinFacing[I] = static_cast<float>(Sp.Facing);
		S.bPinVisible[I] = Sp.bOnScreen && Sp.Facing > 0.03;
	}
}

bool AGTFlowDirector::UpdateFreeFlyPrestream(UWorld* World)
{
	const GTArcade::FFreeFlyStage& F = Flow.GetFreeFly();
	if (Flow.GetState() != EGTFlowState::Choose || !F.IsActive()) { return false; }
	// The globe stage streams the globe alone (the highlight moves all the time, and a start area's near tiles would run ahead of the globe's own in Cesium's queue). The place is
	// final once the aircraft select is up: its start area streams behind the hangar while the visitor picks, so the Drop's wait is short.
	const std::string Want = F.IsAircraft() ? GTArcade::FreeFlyMissionId(F.Place()) : std::string();
	PrestreamCandidate = Want;
	if (Want == PrestreamMissionId) { return true; }
	PrestreamMissionId = Want;
	if (Want.empty())
	{
		if (Preload.HasViews()) { Preload.Clear(World); }
		return true;
	}
	const GTArcade::FLocation& JetPlace = F.Place();
	// Stream each aircraft class's start area while the visitor picks an aircraft.
	const GTArcade::FLocation SlowPlace = GTArcade::PlaceFor(JetPlace, GTArcade::EStartClass::Multirotor);
	constexpr double EarthR = 6378137.0;
	auto AlongOf = [&](const GTArcade::FLocation& Place, double AheadM, double BackM, double& OutLat, double& OutLon)
	{
		const double H = FMath::DegreesToRadians(Place.HeadingDeg);
		const double D = AheadM - BackM;
		OutLat = Place.LatDeg + FMath::RadiansToDegrees(FMath::Cos(H) * D / EarthR);
		OutLon = Place.LonDeg + FMath::RadiansToDegrees(FMath::Sin(H) * D / (EarthR * FMath::Max(0.05, FMath::Cos(FMath::DegreesToRadians(Place.LatDeg)))));
	};
	TArray<FCesiumCamera> Views;
	FCesiumCamera C;
	double ELat = 0.0, ELon = 0.0, ALat = 0.0, ALon = 0.0;
	// 1. The start area from 3 km over the highest start, straight down: the coarse tiles the dive ends on.
	AlongOf(JetPlace, -1.0, 0.0, ALat, ALon);
	if (FGTWorldPreload::MakeGeoCamera(World, JetPlace.LonDeg, JetPlace.LatDeg, GTArcade::StartHeightM(JetPlace, GTArcade::EStartClass::HighJet) + 3000.0, ALon, ALat, JetPlace.FloorM, 75.0, C)) { Views.Add(C); }
	// 2. The end of the dive: behind and above a wing's start, looking down the first stretch.
	const GTArcade::FLocation WingPlace = GTArcade::PlaceFor(JetPlace, GTArcade::EStartClass::PropWing);
	AlongOf(WingPlace, 0.0, 700.0, ELat, ELon);
	AlongOf(WingPlace, 400.0, 0.0, ALat, ALon);
	if (FGTWorldPreload::MakeGeoCamera(World, ELon, ELat, GTArcade::StartHeightM(WingPlace, GTArcade::EStartClass::PropWing) + 300.0, ALon, ALat, JetPlace.FloorM, 90.0, C)) { Views.Add(C); }
	// 3. The chase view of the lowest start (a multirotor's): the near ground in full detail.
	AlongOf(SlowPlace, 0.0, 150.0, ELat, ELon);
	AlongOf(SlowPlace, 700.0, 0.0, ALat, ALon);
	const double LowStart = GTArcade::StartHeightM(SlowPlace, GTArcade::EStartClass::Multirotor);
	if (FGTWorldPreload::MakeGeoCamera(World, ELon, ELat, LowStart + 20.0, ALon, ALat, LowStart - 120.0, 90.0, C)) { Views.Add(C); }
	if (Views.Num() > 0)
	{
		Preload.SetViews(World, Views);
		UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW prestream on the aircraft select: %d view(s) for %s"), Views.Num(), UTF8_TO_TCHAR(Want.c_str()));
	}
	return true;
}

void AGTFlowDirector::SetFreeFlyBuildings(bool bWanted)
{
	if (ACesium3DTileset* Old = FreeFlyBuildings.Get())
	{
		Old->Destroy();
		UE_LOG(LogGroundTruth, Display, TEXT("GTFREEFLY photorealistic tiles removed."));
	}
	FreeFlyBuildings = nullptr;
	// Cesium World Terrain comes back as it was (it was only hidden, never unloaded).
	for (const TWeakObjectPtr<ACesium3DTileset>& Hidden : FreeFlyHiddenTerrain)
	{
		if (ACesium3DTileset* HiddenTerrain = Hidden.Get()) { HiddenTerrain->SetActorHiddenInGame(false); }
	}
	FreeFlyHiddenTerrain.Reset();
	UWorld* World = GetWorld();
	// The collision layers (Greybox/GTFreeFlyObstacles.h): Cesium World Terrain with its physics meshes (hidden) and, at a city, OSM Buildings (hidden): the aircraft cannot pass through them.
	if (Pawn.IsValid()) { Pawn->SetFreeFlyCollision(bWanted, bWanted && Flow.GetFreeFly().Place().bOsmBuildings); }
	if (!bWanted || !World || FParse::Param(FCommandLine::Get(), TEXT("GTNoScenery")) || FParse::Param(FCommandLine::Get(), TEXT("GTFreeFlyNoGoogle"))) { return; }
	// Google Photorealistic 3D Tiles (ion asset 2275207), PICTURE ONLY: no physics meshes, never sampled, never part of the flight's ground or the radar floor (a Free Fly flight has a flat
	// safety floor anyway). Set up as the missions' "google" scenery mode is (Look/GTMissionScenery.cpp SpawnTileset): the token and the ion server of the map's own Cesium World Terrain,
	// handed over in memory (never read from a file here, never logged). Cesium World Terrain stays loaded as the terrain and floor reference but is hidden, or it would z-fight with the photogrammetry.
	ACesium3DTileset* Terrain = nullptr;
	for (TActorIterator<ACesium3DTileset> It(World); It; ++It)
	{
		if (It->GetTilesetSource() == ETilesetSource::FromCesiumIon && It->GetIonAssetID() == GTFFWorldTerrainAssetId
			&& !It->Tags.Contains(FName(TEXT("gt:brief-holo"))) && !It->Tags.Contains(FName(TEXT("gt:scenery")))) { Terrain = *It; break; }
	}
	ACesiumGeoreference* Geo = Terrain ? Terrain->ResolveGeoreference() : ACesiumGeoreference::GetDefaultGeoreference(World);
	ACesium3DTileset* Google = World->SpawnActorDeferred<ACesium3DTileset>(ACesium3DTileset::StaticClass(), FTransform::Identity, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!Google) { return; }
	Google->Tags.Add(FName(TEXT("gt:tileset:google-picture-only")));
	Google->Tags.Add(FName(TEXT("gt:picture-only")));
	Google->Tags.Add(FName(TEXT("gt:scenery")));
	Google->Tags.Add(FName(TEXT("gt:freefly")));
	Google->SetTilesetSource(ETilesetSource::FromCesiumIon);
	Google->SetIonAssetID(GTFFGoogleAssetId);
	if (Terrain)
	{
		const FString TerrainToken = Terrain->GetIonAccessToken();
		if (!TerrainToken.IsEmpty()) { Google->SetIonAccessToken(TerrainToken); }
		if (Terrain->GetCesiumIonServer()) { Google->SetCesiumIonServer(Terrain->GetCesiumIonServer()); }
	}
	if (Geo) { Google->SetGeoreference(TSoftObjectPtr<ACesiumGeoreference>(Geo)); }
	double Sse = 16.0;
	FParse::Value(FCommandLine::Get(), TEXT("GTFreeFlyGoogleSse="), Sse);
	Google->SetCreatePhysicsMeshes(false);
	Google->SetMaximumScreenSpaceError(Sse);
	Google->MaximumCachedBytes = 512ll * 1024 * 1024;
	Google->ShowCreditsOnScreen = true;   // Google's data attribution (the credit line of the Cesium credit system) is a condition of the data's terms
	Google->FinishSpawning(FTransform::Identity);
	FreeFlyBuildings = Google;
	for (TActorIterator<ACesium3DTileset> It(World); It; ++It)
	{
		ACesium3DTileset* Other = *It;
		if (Other == Google || Other->IsHidden() || Other->Tags.Contains(FName(TEXT("gt:brief-holo"))) || Other->Tags.Contains(FName(TEXT("gt:scenery")))) { continue; }
		if (Other->GetIonAssetID() == GTFFWorldTerrainAssetId) { Other->SetActorHiddenInGame(true); FreeFlyHiddenTerrain.Add(Other); }
	}
	UE_LOG(LogGroundTruth, Display, TEXT("GTFREEFLY photorealistic: Google Photorealistic 3D Tiles (ion %lld) spawned for %s, screen-space error %.1f, picture only (no physics); Cesium World Terrain hidden (%d actor(s)) but still the terrain reference."),
		GTFFGoogleAssetId, UTF8_TO_TCHAR(Flow.GetFreeFly().Place().Name), Sse, FreeFlyHiddenTerrain.Num());
}
