#include "Arcade/GTArcadeVersusSubsystem.h"

#include "Aircraft/GTAircraftVisual.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"
#include "Camera/CameraActor.h"
#include "Components/PrimitiveComponent.h"
#include "Camera/CameraComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/ViewportSplitScreen.h"
#include "GameFramework/HUD.h"
#include "HAL/PlatformMisc.h"
#include "Arcade/GTArcadeInputFold.h"
#include "Arcade/GTArcadeStickTuning.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/App.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Flow/GTFlowDirector.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "Greybox/GTGreyboxMission.h"
#include "Greybox/GTGreyboxPawn.h"
#include "Greybox/GTGateRingsActor.h"
#include "Cesium3DTileset.h"
#include "Cameras/GTCinematicShots.h"
#include "Greybox/GTRawInputUnreal.h"
#include "Scoring/GTScoring.h"
#include "GroundTruth.h"

namespace
{
	namespace V = GTArcade::Versus;
	/** Pilot 2 keeps flying this long after pilot 1 has finished, then the round closes with what it has. */
	constexpr double kGraceSeconds = 12.0;
	constexpr double kFinishGraceS = 15.0;   // the other pilot's time to finish once one has resolved every gate
	constexpr double kRoundMaxS = 150.0;     // no race runs longer than two and a half minutes (Jake: races feel way too long)
}

bool UGTArcadeVersusSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return Super::ShouldCreateSubsystem(Outer) && World && World->IsGameWorld() && !IsRunningCommandlet();
}

bool UGTArcadeVersusSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId UGTArcadeVersusSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UGTArcadeVersusSubsystem, STATGROUP_Tickables);
}

void UGTArcadeVersusSubsystem::Deinitialize()
{
	SetSplit(false);
	V::StatusRef() = V::FStatus();
	if (RivalCamActor) { RivalCamActor->Destroy(); RivalCamActor = nullptr; }
	if (RivalActor) { RivalActor->Destroy(); RivalActor = nullptr; }
	RivalVisual = nullptr;
	Pawn.Reset();
	Director.Reset();
	Super::Deinitialize();
}

void UGTArcadeVersusSubsystem::FindActors(float DeltaTime)
{
	if (Pawn.IsValid() && Director.IsValid()) { return; }
	FindTimer -= DeltaTime;
	if (FindTimer > 0.0f) { return; }
	FindTimer = 0.5f;
	UWorld* World = GetWorld();
	if (!World) { return; }
	if (!Pawn.IsValid()) { TActorIterator<AGTGreyboxPawn> It(World); if (It) { Pawn = *It; } }
	if (!Director.IsValid()) { TActorIterator<AGTFlowDirector> It(World); if (It) { Director = *It; } }
}

void UGTArcadeVersusSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	FindActors(DeltaTime);
	AGTGreyboxPawn* P = Pawn.Get();
	const AGTFlowDirector* D = Director.Get();
	const bool bVersus = D && D->GetSnapshot().Session.bVersus;
	const float RealDt = FApp::GetDeltaTime();
	if (!bVersus || !P || !P->HasMission())
	{
		if (Pause.bPaused) { Pause.bPaused = false; }
		SetSimPaused(false);
		if (bSplitOn) { SetSplit(false); }
		V::MusicDuckRef() = V::StepDuck(V::MusicDuckRef(), false, RealDt);
		if (!bVersus)
		{
			bMatchLive = false;
			bTracking = false;
			if (P) { P->SetArcadePlayer(-1); P->SetVersusGateLimit(0); }   // back to either side and the whole course for every other mode
			bPreRolled = false;
		}
		UpdateRivalVisual(P, false);
		FillStatus(false);
		return;
	}
	P->SetArcadePlayer(0);   // pilot 1 steers with the left side only; the right side is pilot 2's
	if (D->GetSnapshot().State == EGTFlowState::Launch) { TickPreRoll(*P, DeltaTime, D->GetSnapshot().Launch.Phase, D->GetSnapshot().Launch.Count); return; }
	bLaunchPoseOn = false;
	V::StatusRef().LaunchWho = -1;
	const FGTFlightRun& Run = P->GetRun();
	const bool bFlyState = D->GetSnapshot().State == EGTFlowState::Fly;
	const bool bFlying = bFlyState && Run.IsRunning() && P->IsFlightActive();
	const uint64 TickIndex = Run.GetTickIndex();
	if (!bFlyState) { bPreRolled = false; }

	if (bFlying && (!bTracking || TickIndex < LastTickIndex)) { BeginRound(*P); }
	if (!bTracking) { UpdateRivalVisual(P, false); FillStatus(bFlyState); return; }
	LastTickIndex = TickIndex;
	TickPause(*P, RealDt);
	V::MusicDuckRef() = V::StepDuck(V::MusicDuckRef(), Pause.bPaused, RealDt);

	ToastAgeS += DeltaTime;
	if (!bRoundClosed)
	{
		const float Dt = FMath::Clamp(DeltaTime, 0.0f, 0.1f);
		// Pilot 2 flies while pilot 1 flies, and a little longer if pilot 1 is done first (same inputs, no pause).
		if (bFlying || (!Run.IsRunning() && Rival.IsRunning())) { AdvanceRival(Dt); }
		const FGTVec3 Now0 = Run.GetPositionM();
		const FGTVec3 Now1 = Rival.GetPositionM();
		if (bHavePrev)
		{
			const int Kind0 = PickupTracker.Tick(Pickups, PrevPos[0], Now0);
			if (Kind0 >= 0) { V::OnSabotage(Match.Round, 0, static_cast<V::ESabotage>(Kind0)); ToastBy = 0; ToastKind = Kind0; ToastAgeS = 0.0; }
			const int Kind1 = PickupTracker.Tick(Pickups, PrevPos[1], Now1);
			if (Kind1 >= 0) { V::OnSabotage(Match.Round, 1, static_cast<V::ESabotage>(Kind1)); ToastBy = 1; ToastKind = Kind1; ToastAgeS = 0.0; }
		}
		PrevPos[0] = Now0;
		PrevPos[1] = Now1;
		bHavePrev = true;
		ReadGates(0, Run);
		ReadGates(1, Rival);
		TickLives(*P, DeltaTime);
		if (!Run.IsRunning()) { V::MarkDone(Match.Round, 0); GraceSeconds += DeltaTime; }
		if (bRivalStarted && !Rival.IsRunning()) { V::MarkDone(Match.Round, 1); }
		if (GraceSeconds > kGraceSeconds) { V::MarkDone(Match.Round, 1); }
		{
			const bool bA = Match.Round.P[0].bFinished, bB = Match.Round.P[1].bFinished;
			OtherWaitS = (bA != bB) ? OtherWaitS + DeltaTime : 0.0;
			if (OtherWaitS > kFinishGraceS || Match.Round.ElapsedS > kRoundMaxS) { V::MarkDone(Match.Round, 0); V::MarkDone(Match.Round, 1); }
		}
		V::Tick(Match.Round, DeltaTime);
		if (V::BothFinished(Match.Round) || Match.Round.bOver) { EndRound(); }
	}
	// Two views while the round is flown; one (the results screen, the win camera) once it is closed.
	const bool bWantSplit = bFlyState && !bRoundClosed && bRivalStarted;
	if (bWantSplit != bSplitOn) { SetSplit(bWantSplit); }
	if (bSplitOn)
	{
		UpdateRivalCamera(FMath::Clamp(DeltaTime, 0.0f, 0.1f), *P);
		if (RivalRings) { RivalRings->ApplyStates(Rival.GetGateTracker().GetStates()); }   // pilot 2's own gates: a gate pilot 1 flew through stays open for pilot 2
		LogFrameTime(RealDt);
	}
	UpdateRivalVisual(P, bFlyState || (Rival.IsRunning() && !bRoundClosed) || (bRoundClosed && WinWho == 1));
	FillStatus(true);
}

void UGTArcadeVersusSubsystem::BeginRound(AGTGreyboxPawn& P)
{
	const FGTFlightRun& Run = P.GetRun();
	const FGTGreyboxMission* M = P.GetMission();
	const int Gates = static_cast<int>(Run.GetGates().size());
	const std::string MissionId = M ? M->MissionId : std::string();
	const int Aircraft = static_cast<int>(Run.GetMission().Aircraft);
	// A new match when there is none, the last one is over (Start in the Debrief = rematch), or the mission or aircraft changed.
	if (!bMatchLive || Match.bOver || MatchMission != MissionId || MatchAircraft != Aircraft || Match.GateCount != Gates)
	{
		Match.Start(Gates);
		MatchMission = MissionId;
		MatchAircraft = Aircraft;
		bMatchLive = true;
	}
	else
	{
		Match.Round.Reset(Gates);   // the next round, or a retried one
	}
	{
		// Development only: -GTVersusLives=1 starts every pilot with that many lives (the first crash ends the round: the results screen without a long flight).
		int32 DebugLives = 0;
		if (FParse::Value(FCommandLine::Get(), TEXT("GTVersusLives="), DebugLives) && DebugLives > 0) { for (int I = 0; I < 2; ++I) { Match.Round.P[I].Lives = DebugLives; } }
	}
	DemoStage = 0;
	DemoRealS = 0.0;
	OtherWaitS = 0.0;
	bBoostLogged = false;
	DemoBoostFrom = -1.0;
	{ double B = 0.0; if (FParse::Value(FCommandLine::Get(), TEXT("GTVersusP2Boost="), B)) { DemoBoostFrom = B; } }
	Pickups = V::Layout(Run.GetGates());
	PickupTracker.Reset(Pickups.size());
	bHavePrev = false;
	bRoundClosed = false;
	GraceSeconds = 0.0;
	ToastAgeS = 99.0;
	RivalMapper.Reset();
	RivalMapper.ArcadePlayer = 1;
	WinWho = -1;
	P.SetVersusWinner(false);
	V::StatusRef().bWinCam = false;
	P.SetRespawnOnCrash(true);
	Rival.SetRespawnOnCrash(true);
	StartPos = Run.GetPositionM();
	StartFwd = FGTVec3(std::sin(Run.GetMission().StartHeadingRadians), std::cos(Run.GetMission().StartHeadingRadians), 0.0);
	GTArcade::InvertPitchSession(1) = false;
	Pause = V::FPause();
	bEndedByRules = false;
	if (!bPreRolled) { StartRival(P); }   // normally pilot 2 was placed beside pilot 1 during the countdown
	bPreRolled = false;
	bTracking = true;
	RouteCache.clear();
	for (const FGTGate& G : Run.GetGates()) { RouteCache.push_back(static_cast<float>(G.CentreM.X)); RouteCache.push_back(static_cast<float>(G.CentreM.Y)); }
	ResetRivalCamera(P);
	LastTickIndex = Run.GetTickIndex();
	EnsureRivalActor(P);
	EnsureRivalRings(P);
	UE_LOG(LogGroundTruth, Display, TEXT("GTVERSUS round %d on %s: %d gates, %d sabotage pickups; wins %d-%d."), Match.RoundNumber(), UTF8_TO_TCHAR(MissionId.c_str()), Gates, static_cast<int32>(Pickups.size()), Match.Wins[0], Match.Wins[1]);
}

void UGTArcadeVersusSubsystem::AdvanceRival(float Dt)
{
	if (!Rival.IsRunning()) { return; }
	const UWorld* World = GetWorld();
	const APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
	FGTPilotInput Held;
	if (Controller)
	{
		FGTRawInput Raw;
		GTFillRawInput(Controller, Raw);
		if (DemoBoostFrom >= 0.0 && Rival.GetElapsedSeconds() >= DemoBoostFrom && Rival.GetElapsedSeconds() < DemoBoostFrom + 4.0) { Raw.Set(EGTControl::ArcP2B1, true); }   // development: pilot 2 holds the boost button
			RivalMapper.bArcadeTuning = true;
		RivalMapper.bInvertKeyPitch = GTArcade::InvertPitchSession(1);
		Held = RivalMapper.Update(Raw, Rival.GetSpec().IsFixedWing(), Dt);
	}
	Rival.Advance(Dt, Held);
}

void UGTArcadeVersusSubsystem::ReadGates(int Who, const FGTFlightRun& Run)
{
	const std::vector<EGTGateState>& States = Run.GetGateTracker().GetStates();
	V::FRound& R = Match.Round;
	const std::vector<FGTGate>& Gates = Run.GetGates();
	FGTGateEvent Ev;
	const bool bEv = Run.GetGateTracker().GetLastEvent(Ev);
	const double T = Run.GetElapsedSeconds();
	for (size_t I = 0; I < States.size() && I < Gates.size(); ++I)
	{
		if (States[I] == EGTGateState::Open || R.P[Who].Done.size() <= I || R.P[Who].Done[I]) { continue; }
		if (States[I] == EGTGateState::Missed) { V::OnMiss(R, Who, static_cast<int>(I)); continue; }
		const bool bThis = bEv && Ev.Index == static_cast<int>(I);
		const double Miss = bThis ? Ev.MissM : 0.0;
		const int Base = bThis ? Ev.Points : static_cast<int>(GTGateConstants::PassPoints * Gates[I].PointScale);
		V::OnGate(R, Who, static_cast<int>(I), V::PassPoints(R, Who, Miss, Gates[I].RadiusM, Base), T);
	}
}

void UGTArcadeVersusSubsystem::EndRound()
{
	if (bRoundClosed) { return; }
	bRoundClosed = true;
	Match.EndRound();
	if (AGTGreyboxPawn* WP = Pawn.Get()) { MarkWinner(*WP); }
	if (true)   // elimination, both finished the (shortened) course, or the clock ran out: pilot 1's run ends here either way
	{
		// A pilot lost the last life: the screen goes to the results at once. Pilot 1's run ends as a crash (the results screen: A = rematch, a tap of B = exit).
		if (AGTGreyboxPawn* P = Pawn.Get()) { P->VersusEnd(EGTRunOutcome::Crashed); }
	}
	// the closed round stays in Match.LastRound for the screens; the next run (the Debrief's retry) opens a fresh one
	UE_LOG(LogGroundTruth, Display, TEXT("GTVERSUS round over: wins %d-%d%s."), Match.Wins[0], Match.Wins[1], Match.bOver ? TEXT(", MATCH OVER") : TEXT(""));
}

void UGTArcadeVersusSubsystem::EnsureRivalActor(AGTGreyboxPawn& P)
{
	UWorld* World = GetWorld();
	if (!World) { return; }
	if (!RivalActor)
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		Params.ObjectFlags |= RF_Transient;
		RivalActor = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Params);
		if (!RivalActor) { return; }
		USceneComponent* Root = NewObject<USceneComponent>(RivalActor, TEXT("RivalRoot"), RF_Transient);
		Root->SetMobility(EComponentMobility::Movable);
		RivalActor->SetRootComponent(Root);
		Root->RegisterComponent();
		RivalVisual = NewObject<UGTAircraftVisualComponent>(RivalActor, TEXT("RivalVisual"), RF_Transient);
		RivalVisual->SetupAttachment(Root);
		RivalVisual->EnableFlightRim();
		RivalVisual->RegisterComponent();
		RivalActor->SetActorEnableCollision(false);
		RivalActor->SetActorHiddenInGame(true);
	}
	if (RivalVisual)
	{
		RivalVisual->SetAircraft(P.GetRun().GetMission().Aircraft);
		RivalVisual->SetGearDown(false);
		RivalVisual->SetPropsRunning(true);
		RivalVisual->SetBoostAmount(0.0f);
	}
}

void UGTArcadeVersusSubsystem::UpdateRivalVisual(AGTGreyboxPawn* P, bool bWanted, bool bPre)
{
	if (!RivalActor || !P) { bRivalDrawn = false; return; }
	// Cloak on pilot 1's effects: pilot 1 cannot see pilot 2 (the screen follows pilot 1).
	const bool bWinShow = bRoundClosed && WinWho == 1;   // the results camera is on pilot 2
	const bool bShow = bWinShow || (bWanted && bRivalStarted && (bTracking || bPre) && P->HasMission() && (bPre || V::GhostVisibleTo(Match.Round, 0)) && !Rival.IsDowned() && (bPre || V::BlinkVisible(Match.Round.P[1])));
	if (bShow)
	{
		const FGTVec3 Pos = Rival.GetRenderPosition();
		const FGTQuat Att = Rival.GetRenderAttitude();
		FVector Location;
		FQuat Rotation;
		P->GetMapper().CoreFrameToWorld(Pos, Att.GetForwardVector(), Att.GetUpVector(), Location, Rotation);
		RivalActor->SetActorLocationAndRotation(Location, Rotation, false, nullptr, ETeleportType::TeleportPhysics);
		if (RivalVisual)
		{
			const double Max = Rival.GetSpec().MaxSpeedMps;
			RivalVisual->SetSpeedFraction(Max > 0.0 ? static_cast<float>(FMath::Clamp(Rival.GetSpeedMps() / Max, 0.0, 1.0)) : 0.0f);
		}
	}
	// The afterburner: the same flame the pilot's own aircraft shows (the visual smooths it).
	if (RivalBoost > 0.5f && !bBoostLogged) { bBoostLogged = true; UE_LOG(LogGroundTruth, Display, TEXT("GTVERSUS pilot 2 afterburner: look %.2f, engine thrust %.2f, boost %.2f (audio voice reads the same)."), RivalBoost, Rival.GetThrustFraction(), Rival.GetBoost().Intensity); }
	RivalBoost = FMath::FInterpTo(RivalBoost, bShow ? static_cast<float>(Rival.GetBoost().Intensity) : 0.0f, FMath::Min(FApp::GetDeltaTime(), 0.1f), 10.0f);
	if (RivalVisual) { RivalVisual->SetBoostAmount(RivalBoost); }
	if (RivalActor->IsHidden() == bShow) { RivalActor->SetActorHiddenInGame(!bShow); }
	bRivalDrawn = bShow;
}

// The tag over the other pilot (and the edge arrow), also during the countdown, when no match is live yet and the run is not flying.
void UGTArcadeVersusSubsystem::FillTags(const V::FRound& R)
{
	V::FStatus& S = V::StatusRef();
	S.bTag[0] = S.bTag[1] = false;
	if (bSplitOn && Pawn.IsValid() && bRivalStarted)
	{
		const double A = SplitAspect > 0.1 ? SplitAspect : 0.889;
		const FGTChaseCameraPose& C0 = Pawn->GetLastCameraPose();
		const FGTChaseCameraPose& C1 = RivalPose;
		const V::FTagPoint T0 = V::ProjectTag(C0.PositionM, C0.ForwardDir, C0.UpDir, V::SplitHorizontalFov(C0.FovDegrees, A), A, Rival.GetRenderPosition());
		const V::FTagPoint T1 = V::ProjectTag(C1.PositionM, C1.ForwardDir, C1.UpDir, V::SplitHorizontalFov(C1.FovDegrees, A), A, Pawn->GetRun().GetRenderPosition());
		S.bTag[0] = bRivalDrawn;
		S.TagX[0] = T0.X; S.TagY[0] = T0.Y; S.TagDistM[0] = T0.DistM;
		S.bTag[1] = !Pawn->GetRun().IsDowned() && V::BlinkVisible(R.P[0]) && !Pawn->IsVersusWinner();
		S.TagX[1] = T1.X; S.TagY[1] = T1.Y; S.TagDistM[1] = T1.DistM;
		if (S.bTag[1] && !Pawn->GetRun().IsRunning() && !bPreRolled) { S.bTag[1] = false; }
	}
}

void UGTArcadeVersusSubsystem::FillStatus(bool bActive)
{
	V::FStatus& S = V::StatusRef();
	S.bActive = bActive && bMatchLive && bTracking;
	S.bMatchLive = bMatchLive;
	if (!bMatchLive) { S.bSplit = bSplitOn; S.SplitViewAspect = bSplitOn ? SplitAspect : 0.0; FillTags(Match.Round); return; }   // the countdown of the first round: the split is already up, no match yet
	const V::FRound& R = bRoundClosed ? Match.LastRound : Match.Round;
	S.RoundNumber = bRoundClosed ? Match.RoundsPlayed : Match.RoundNumber();
	for (int I = 0; I < 2; ++I)
	{
		S.Wins[I] = Match.Wins[I];
		S.Score[I] = R.P[I].Score();
		S.Gates[I] = R.P[I].Gates;
		S.bFinished[I] = R.P[I].bFinished;
		S.bJammed[I] = R.P[I].Fx.Jammed();
		S.bSqueezed[I] = R.P[I].Fx.Squeezed();
		S.bCloaked[I] = R.P[I].Fx.Cloaked();
		S.EffectLeftS[I] = FMath::Max3(R.P[I].Fx.SqueezeLeftS, R.P[I].Fx.JamLeftS, R.P[I].Fx.CloakLeftS);
	}
	for (int I = 0; I < 2; ++I)
	{
		S.Lives[I] = R.P[I].Lives;
		S.Crashes[I] = R.P[I].Crashes;
		S.bDown[I] = R.P[I].bDown;
		S.bBlinkOff[I] = !V::BlinkVisible(R.P[I]);
		S.bInvert[I] = Pause.bInvertPitch[I];
		S.PauseCursor[I] = Pause.Cursor[I];
	}
	S.bElimination = R.bElimination;
	S.bSplit = bSplitOn;
	S.SplitViewAspect = bSplitOn ? SplitAspect : 0.0;
	if (S.RouteXY.size() != RouteCache.size()) { S.RouteXY = RouteCache; }
	if (Pawn.IsValid() && bRivalStarted)
	{
		const FGTVec3 P0 = Pawn->GetRun().GetPositionM();
		const FGTVec3 P1 = Rival.GetPositionM();
		S.PilotXY[0][0] = static_cast<float>(P0.X); S.PilotXY[0][1] = static_cast<float>(P0.Y);
		S.PilotXY[1][0] = static_cast<float>(P1.X); S.PilotXY[1][1] = static_cast<float>(P1.Y);
		S.PilotHeadingDeg[0] = static_cast<float>(FMath::Fmod(FMath::Fmod(Pawn->GetRun().GetTrackRadians() * 57.29577951, 360.0) + 360.0, 360.0));
		S.PilotHeadingDeg[1] = static_cast<float>(FMath::Fmod(FMath::Fmod(Rival.GetTrackRadians() * 57.29577951, 360.0) + 360.0, 360.0));
	}
	S.bPaused = Pause.bPaused;
	S.PausedBy = Pause.PausedBy;
	S.GateTotal = R.GateCount;
	S.CourseGates = Match.GateCount;
	S.bRivalEngine = bRivalStarted && bTracking && !bRoundClosed && Rival.IsRunning() && !Rival.IsDowned();
	S.RivalThrust = S.bRivalEngine ? static_cast<float>(Rival.GetThrustFraction()) : 0.0f;
	S.RivalSpeed = S.bRivalEngine ? static_cast<float>(Rival.GetSpeedFraction()) : 0.0f;
	S.RivalBoost = S.bRivalEngine ? RivalBoost : 0.0f;
	FillTags(R);
	S.ElapsedS = R.ElapsedS;
	S.bRivalVisible = bRivalDrawn;
	S.bRoundOver = bRoundClosed;
	S.RoundWinner = bRoundClosed ? Match.LastRound.Winner : -1;
	S.bMatchOver = Match.bOver;
	S.MatchWinner = Match.Winner;
	S.LastTakenBy = ToastBy;
	S.LastTakenKind = ToastKind;
	S.LastTakenAgeS = ToastAgeS;
	if (Pawn.IsValid() && bRivalStarted)
	{
		S.RivalDistanceM = (Pawn->GetRun().GetPositionM() - Rival.GetPositionM()).Size();
		S.bRivalAhead = S.Gates[1] > S.Gates[0];
	}
}

void UGTArcadeVersusSubsystem::DoRespawn(AGTGreyboxPawn& P, int Who)
{
	const FGTFlightRun& Run = P.GetRun();
	const V::FPlayer& PL = Match.Round.P[Who];
	const std::vector<FGTGate>& Gates = Run.GetGates();
	const FGTVec3 Probe = (PL.LastGatePassed >= 0 && PL.LastGatePassed < static_cast<int>(Gates.size())) ? Gates[static_cast<size_t>(PL.LastGatePassed)].CentreM : StartPos;
	double GroundM = 0.0;
	const bool bGround = P.GetGroundQuery() && P.GetGroundQuery()->GetGroundHeightM(Probe.X, Probe.Y, GroundM);
	const V::FRespawnPoint Pt = V::RespawnPoint(Gates, PL.LastGatePassed, StartPos, StartFwd, bGround ? GroundM : Probe.Z - 100.0);
	const double Speed = Run.GetSpec().CruiseSpeedMps;
	if (Who == 0) { P.VersusRespawn(Pt.PosM, Pt.Forward, Speed); } else { Rival.Respawn(Pt.PosM + PreRight * PreSpacing, Pt.Forward, Speed); ResetRivalCamera(P); }   // pilot 2 comes back beside pilot 1, not on top of them
	bHavePrev = false;   // no pickup or gate sweep across the jump
	UE_LOG(LogGroundTruth, Display, TEXT("GTVERSUS pilot %d back at %s (%.0f, %.0f, %.0f), %d lives left."), Who + 1, Pt.bAtStart ? TEXT("the start") : TEXT("the last gate"), Pt.PosM.X, Pt.PosM.Y, Pt.PosM.Z, PL.Lives);
}

void UGTArcadeVersusSubsystem::TickLives(AGTGreyboxPawn& P, float RealDt)
{
	V::FRound& R = Match.Round;
	for (int Who = 0; Who < 2; ++Who)
	{
		const bool bDowned = Who == 0 ? P.GetRun().IsDowned() : Rival.IsDowned();
		if (bDowned && !R.P[Who].bDown)
		{
			const V::ECrash C = V::OnCrash(R, Who);
			if (C == V::ECrash::Ignored) { DoRespawn(P, Who); }   // crashed while blinking: straight back, no cost
			else
			{
				ToastBy = Who;
				ToastKind = C == V::ECrash::Eliminated ? -3 : -2;
				ToastAgeS = 0.0;
				UE_LOG(LogGroundTruth, Display, TEXT("GTVERSUS pilot %d crashed: %d lives left, score %d."), Who + 1, R.P[Who].Lives, R.P[Who].Score());
			}
		}
		if (V::TakeRespawn(R, Who)) { DoRespawn(P, Who); }
	}
	P.SetBlinkHidden(!V::BlinkVisible(R.P[0]));
}

void UGTArcadeVersusSubsystem::SetSimPaused(bool bPaused)
{
	UWorld* World = GetWorld();
	AWorldSettings* WS = World ? World->GetWorldSettings() : nullptr;
	if (!WS) { return; }
	if (bPaused && !bDilationHeld) { SavedDilation = WS->TimeDilation; WS->SetTimeDilation(0.0001f); bDilationHeld = true; }
	else if (!bPaused && bDilationHeld) { WS->SetTimeDilation(SavedDilation > 0.001f ? SavedDilation : 1.0f); bDilationHeld = false; }
}

void UGTArcadeVersusSubsystem::TickPauseDemo(float RealDt, const FGTFlightRun& Run)
{
	static const bool bDemo = FParse::Param(FCommandLine::Get(), TEXT("GTVersusPauseDemo"));
	if (!bDemo || bRoundClosed || DemoStage >= 3) { return; }
	if (DemoStage == 0 && Run.GetElapsedSeconds() >= 2.0) { Pause.StartPressed(1); DemoStage = 1; DemoRealS = 0.0; UE_LOG(LogGroundTruth, Display, TEXT("GTVERSUS pause demo: paused by pilot 2 (duck target 0.5).")); return; }
	if (DemoStage == 0) { return; }
	DemoRealS += RealDt;
	if (DemoStage == 1)
	{
		static bool bShot = false;
		if (!bShot && DemoRealS >= 1.5) { bShot = true; FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir() / TEXT("GroundTruth/FlowShots/versus_pause.png"), true, false); UE_LOG(LogGroundTruth, Display, TEXT("GTVERSUS pause demo: picture requested, music duck %.2f, sim paused %d."), V::MusicDuckRef(), Pause.bPaused ? 1 : 0); }
		if (DemoRealS >= 3.0) { Pause.StartPressed(0); DemoStage = 2; DemoRealS = 0.0; UE_LOG(LogGroundTruth, Display, TEXT("GTVERSUS pause demo: resumed by pilot 1.")); }
	}
	else if (DemoStage == 2 && DemoRealS >= 2.5) { DemoStage = 3; UE_LOG(LogGroundTruth, Display, TEXT("GTVERSUS pause demo: resumed, paused %d, music duck %.2f."), Pause.bPaused ? 1 : 0, V::MusicDuckRef()); }
}

void UGTArcadeVersusSubsystem::TickPause(AGTGreyboxPawn& P, float RealDt)
{
	TickPauseDemo(RealDt, P.GetRun());
	const UWorld* World = GetWorld();
	const APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
	if (!Controller || bRoundClosed) { SetSimPaused(false); return; }
	FGTRawInput Raw;
	GTFillRawInput(Controller, Raw);
	for (int Who = 0; Who < 2; ++Who)
	{
		const bool bStart = Raw.IsDown(GTArcade::SideControl(Who, GTArcade::SideStart));
		if (bStart && !bPrevStart[Who]) { Pause.StartPressed(Who); }
		bPrevStart[Who] = bStart;
		const bool bNav[3] = { Raw.IsDown(GTArcade::SideControl(Who, GTArcade::SideUp)), Raw.IsDown(GTArcade::SideControl(Who, GTArcade::SideDown)), Raw.IsDown(GTArcade::SideControl(Who, GTArcade::SideButton1)) };
		if (Pause.bPaused)
		{
			if (bNav[0] && !bPrevNav[Who][0]) { Pause.Move(Who, -1); }
			if (bNav[1] && !bPrevNav[Who][1]) { Pause.Move(Who, +1); }
			if (bNav[2] && !bPrevNav[Who][2])
			{
				const V::EPauseAction A = Pause.Confirm(Who);
				if (A == V::EPauseAction::InvertToggled) { GTArcade::InvertPitchSession(Who) = Pause.bInvertPitch[Who]; }
				if (A == V::EPauseAction::Restart || A == V::EPauseAction::Exit)
				{
					// Both lead to the results screen (A = rematch, a tap of B = exit): pilot 1's run ends as a crash, nothing is credited, and the next run is a fresh battle.
					bMatchLive = false;
					bRoundClosed = true;
					P.VersusEnd(EGTRunOutcome::Crashed);
				}
			}
		}
		for (int K = 0; K < 3; ++K) { bPrevNav[Who][K] = bNav[K]; }
	}
	SetSimPaused(Pause.bPaused && !bRoundClosed);
}

// ---- split screen --------------------------------------------------------------------------------------------------------------------

void UGTArcadeVersusSubsystem::SetSplit(bool bOn)
{
	UWorld* World = GetWorld();
	UGameInstance* GI = World ? World->GetGameInstance() : nullptr;
	UGameViewportClient* Viewport = World ? World->GetGameViewport() : nullptr;
	if (!GI || !Viewport) { bSplitOn = false; return; }
	if (bOn)
	{
		// Two views side by side: each exactly half the window, full height, edge to edge (about 8:9; the cameras take the view's own aspect).
		for (const int32 Type : { static_cast<int32>(ESplitScreenType::TwoPlayer_Horizontal), static_cast<int32>(ESplitScreenType::TwoPlayer_Vertical) })
		{
			if (!Viewport->SplitscreenInfo.IsValidIndex(Type)) { continue; }
			TArray<FPerPlayerSplitscreenData>& Data = Viewport->SplitscreenInfo[Type].PlayerData;
			Data.Reset();
			Data.Add(FPerPlayerSplitscreenData(0.5f, 1.0f, 0.0f, 0.0f));
			Data.Add(FPerPlayerSplitscreenData(0.5f, 1.0f, 0.5f, 0.0f));
		}
		Viewport->SetForceDisableSplitscreen(false);
		if (GI->GetNumLocalPlayers() < 2)
		{
			FString Error;
			SecondPlayer = GI->CreateLocalPlayer(FPlatformMisc::GetPlatformUserForUserIndex(1), Error, true);
			if (!SecondPlayer.IsValid()) { UE_LOG(LogGroundTruth, Warning, TEXT("GTVERSUS split screen: no second local player (%s)."), *Error); bSplitOn = false; return; }
		}
		else { SecondPlayer = GI->GetLocalPlayerByIndex(1); }
		if (!RivalCamActor)
		{
			FActorSpawnParameters Params;
			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			Params.ObjectFlags |= RF_Transient;
			RivalCamActor = World->SpawnActor<ACameraActor>(ACameraActor::StaticClass(), FTransform::Identity, Params);
		}
		if (RivalCamActor) { if (UCameraComponent* CamComp = RivalCamActor->GetCameraComponent()) { CamComp->bConstrainAspectRatio = false; } }
		if (APlayerController* PC2 = SecondPlayer.IsValid() ? SecondPlayer->PlayerController.Get() : nullptr)
		{
			if (RivalCamActor) { PC2->SetViewTarget(RivalCamActor); }
			if (PC2->MyHUD) { PC2->MyHUD->bShowHUD = false; }
		}
		bSplitOn = true;
		WipeS = 0.0;
		{ double D = 0.5; FParse::Value(FCommandLine::Get(), TEXT("GTVersusWipeS="), D); WipeDur = FMath::Max(0.05, D); }
		ApplySplitLayout(WipeFraction());
		ApplyTileBudget(true);
		if (Pawn.IsValid()) { EnsureRivalRings(*Pawn); }
		ApplySplitVisibility(true);
		FrameAccumS = 0.0; FrameWorstS = 0.0; FrameCount = 0;
		UE_LOG(LogGroundTruth, Display, TEXT("GTVERSUS split screen on: two views."));
	}
	else
	{
		if (SecondPlayer.IsValid()) { GI->RemoveLocalPlayer(SecondPlayer.Get()); }
		ApplySplitVisibility(false);
		ApplyTileBudget(false);
		V::StatusRef().WipeT = 1.0;
		SecondPlayer.Reset();
		if (AGTGreyboxPawn* SplitPawn = Pawn.Get()) { SplitPawn->SetSplitAspect(0.0); }
		SplitAspect = 0.0;
		bSplitOn = false;
		if (World) { UE_LOG(LogGroundTruth, Display, TEXT("GTVERSUS split screen off: one view.")); }
	}
}

void UGTArcadeVersusSubsystem::ApplySplitVisibility(bool bOn)
{
	// Both aircraft are drawn in both views now (each pilot sees the other, tagged); only the GATE RINGS are per view: pilot 1's rings show pilot 1's gates, pilot 2's rings show pilot 2's.
	if (AGTGreyboxPawn* Owner1 = Pawn.Get())
	{
		if (AGTGateRingsActor* Rings1 = Owner1->GetGateRings())
		{
			Rings1->SetOwner(bOn ? static_cast<AActor*>(Owner1) : nullptr);
			TInlineComponentArray<UPrimitiveComponent*> RPrims;
			Rings1->GetComponents(RPrims);
			for (UPrimitiveComponent* C : RPrims) { if (C) { C->SetOnlyOwnerSee(bOn); } }
		}
	}
	if (RivalRings)
	{
		RivalRings->SetActorHiddenInGame(!bOn);
		RivalRings->SetOwner(bOn ? static_cast<AActor*>(RivalCamActor.Get()) : nullptr);
		TInlineComponentArray<UPrimitiveComponent*> RPrims2;
		RivalRings->GetComponents(RPrims2);
		for (UPrimitiveComponent* C : RPrims2) { if (C) { C->SetOnlyOwnerSee(bOn); } }
	}
	AGTGreyboxPawn* P = Pawn.Get();
	if (P)
	{
		// Pilot 1's aircraft is seen only through views whose view target owns it (view 1: the pawn itself), so not in pilot 2's view.
		TInlineComponentArray<UPrimitiveComponent*> Prims;
		P->GetComponents(Prims);
		for (UPrimitiveComponent* C : Prims) { if (C) { C->SetOnlyOwnerSee(false); } }
	}
	if (RivalActor)
	{
		// Pilot 2's aircraft is owned by pilot 1's pawn and hidden from the owner's view, so only pilot 2's view draws it.
		RivalActor->SetOwner(nullptr);
		TInlineComponentArray<UPrimitiveComponent*> Prims;
		RivalActor->GetComponents(Prims);
		for (UPrimitiveComponent* C : Prims) { if (C) { C->SetOwnerNoSee(false); } }
	}
}

void UGTArcadeVersusSubsystem::ResetRivalCamera(AGTGreyboxPawn& P)
{
	const FGTVec3 Fwd = (Rival.IsRunning() ? FGTVec3(Rival.GetRenderAttitude().GetForwardVector().X, Rival.GetRenderAttitude().GetForwardVector().Y, 0.0) : StartFwd).GetSafeNormal(1.e-8, FGTVec3(0.0, 1.0, 0.0));
	RivalCam.Reset(GTChaseCameraSettingsFor(P.GetRun().GetMission().Aircraft), Rival.GetPositionM(), Fwd);
}

void UGTArcadeVersusSubsystem::ComputeRivalPose(float Dt, AGTGreyboxPawn& P)
{
	const FGTChaseCameraSettings& CS = RivalCam.Settings;
	const FGTVec3 Pos = Rival.GetRenderPosition();
	const FGTQuat Att = GTVisualAttitude(Rival.GetRenderAttitude(), CS);
	const FGTVec3 Up = Att.GetUpVector();
	const bool bWing = Rival.GetSpec().IsFixedWing();
	const double Head = Rival.GetHeadingRadians();
	const FGTVec3 CamForward = bWing ? Att.GetForwardVector() : FGTVec3(std::sin(Head), std::cos(Head), 0.0);
	double GroundM = 0.0;
	const bool bGround = P.GetGroundQuery() && P.GetGroundQuery()->GetGroundHeightM(Pos.X, Pos.Y, GroundM);
	RivalPose = RivalCam.Update(Dt, Pos, Rival.GetVelocityMps(), CamForward, Up, bGround, GroundM, 0.0, 0.0, Rival.GetLoadFactor());
}

void UGTArcadeVersusSubsystem::UpdateRivalCamera(float Dt, AGTGreyboxPawn& P)
{
	if (!RivalCamActor) { return; }
	ComputeRivalPose(Dt, P);
	if (WipeS < WipeDur + 0.1) { WipeS += FApp::GetDeltaTime(); ApplySplitLayout(WipeFraction()); }
	V::StatusRef().WipeT = FMath::Clamp(WipeS / WipeDur, 0.0, 1.0);
	FVector Location;
	FQuat Rotation;
	P.GetMapper().CoreFrameToWorld(RivalPose.PositionM, RivalPose.ForwardDir, RivalPose.UpDir, Location, Rotation);
	RivalCamActor->SetActorLocationAndRotation(Location, Rotation, false, nullptr, ETeleportType::TeleportPhysics);
	FVector2D ViewSize(1920.0, 1080.0);
	if (UGameViewportClient* Viewport = GetWorld() ? GetWorld()->GetGameViewport() : nullptr) { Viewport->GetViewportSize(ViewSize); }
	SplitAspect = ViewSize.Y > 1.0 ? 0.5 * ViewSize.X / ViewSize.Y : 0.889;
	const double Full = ViewSize.Y > 1.0 ? ViewSize.X / ViewSize.Y : 1.778;
	const double Share1 = WipeFraction();   // pilot 1's share of the width: all of it at GO, half once the divider has slid in
	P.SetSplitAspect(Share1 * Full);   // pilot 1's camera takes its view's shape
	if ((++VisTick % 30) == 1) { ApplySplitVisibility(true); }   // the aircraft's parts are made after the mission loads, so re-apply now and then
	if (UCameraComponent* Cam = RivalCamActor->GetCameraComponent()) { Cam->SetFieldOfView(static_cast<float>(V::SplitHorizontalFov(RivalPose.FovDegrees, FMath::Max(0.1, (1.0 - Share1) * Full)))); }
}

void UGTArcadeVersusSubsystem::MarkWinner(AGTGreyboxPawn& P)
{
	V::FStatus& S = V::StatusRef();
	WinWho = Match.LastRound.Winner;
	S.bWinCam = WinWho >= 0;
	if (WinWho == 0)
	{
		const FGTVec3 Pos = P.GetRun().GetPositionM();
		S.WinPos[0] = Pos.X; S.WinPos[1] = Pos.Y; S.WinPos[2] = Pos.Z;
		S.WinSizeM = 2.0 * P.GetRun().GetSpec().GetHullRadiusM();
		P.SetVersusWinner(true);   // stays drawn, no crash effect
	}
	else if (WinWho == 1)
	{
		const FGTVec3 Pos = Rival.GetPositionM();
		S.WinPos[0] = Pos.X; S.WinPos[1] = Pos.Y; S.WinPos[2] = Pos.Z;
		S.WinSizeM = 2.0 * Rival.GetSpec().GetHullRadiusM();
	}
}

void UGTArcadeVersusSubsystem::LogFrameTime(float RealDt)
{
	FrameAccumS += RealDt;
	FrameWorstS = FMath::Max(FrameWorstS, static_cast<double>(RealDt));
	++FrameCount;
	if (FrameAccumS >= 5.0 && FrameCount > 0)
	{
		UE_LOG(LogGroundTruth, Display, TEXT("GTVERSUS frame time, two views: %.1f ms average (%.0f fps), %.1f ms worst, %d frames."), 1000.0 * FrameAccumS / FrameCount, FrameCount / FrameAccumS, 1000.0 * FrameWorstS, FrameCount);
		FString Tiles;
		if (UWorld* W = GetWorld()) { for (TActorIterator<ACesium3DTileset> It(W); It; ++It) { if (!It->IsHidden()) { Tiles += FString::Printf(TEXT(" %s %.0f%% (sse %.1f, cache %lld MB)"), *It->GetActorNameOrLabel(), 100.0f * It->GetLoadProgress() / 100.0f, It->GetMaximumScreenSpaceError(), It->MaximumCachedBytes / (1024 * 1024)); } } }
		UE_LOG(LogGroundTruth, Display, TEXT("GTVERSUS tiles:%s"), *Tiles);
		FrameAccumS = 0.0; FrameWorstS = 0.0; FrameCount = 0;
	}
}

double UGTArcadeVersusSubsystem::WipeFraction() const
{
	const double T = FMath::Clamp(WipeS / WipeDur, 0.0, 1.0);
	return FMath::Min(0.98, 1.0 - 0.5 * T * T * (3.0 - 2.0 * T));
}

void UGTArcadeVersusSubsystem::ApplySplitLayout(double Share1)
{
	UGameViewportClient* Viewport = GetWorld() ? GetWorld()->GetGameViewport() : nullptr;
	if (!Viewport) { return; }
	const float F = static_cast<float>(Share1);
	for (const int32 Type : { static_cast<int32>(ESplitScreenType::TwoPlayer_Horizontal), static_cast<int32>(ESplitScreenType::TwoPlayer_Vertical) })
	{
		if (!Viewport->SplitscreenInfo.IsValidIndex(Type)) { continue; }
		TArray<FPerPlayerSplitscreenData>& Data = Viewport->SplitscreenInfo[Type].PlayerData;
		Data.Reset();
		Data.Add(FPerPlayerSplitscreenData(F, 1.0f, 0.0f, 0.0f));
		Data.Add(FPerPlayerSplitscreenData(1.0f - F, 1.0f, F, 0.0f));
	}
	Viewport->LayoutPlayers();
}

// Two views stream twice the tiles: the second view's tile selection keeps the first view's tiles from being evicted from a cache sized for one view, so tiles blinked out across the terrain
// (Jake, Switzerland, 2026-12-15). While two views are on screen: a bigger cache (x2, at most 2 GB) and a coarser screen-space error budget (x1.5: each view is half the width). Restored after.
void UGTArcadeVersusSubsystem::ApplyTileBudget(bool bOn)
{
	UWorld* World = GetWorld();
	if (!World) { return; }
	if (bOn)
	{
		if (FParse::Param(FCommandLine::Get(), TEXT("GTVersusNoTileBudget"))) { return; }   // A/B: the old behaviour
		double SseScale = 1.5, CacheScale = 2.0;
		FParse::Value(FCommandLine::Get(), TEXT("GTVersusTileSseScale="), SseScale);
		FParse::Value(FCommandLine::Get(), TEXT("GTVersusTileCacheScale="), CacheScale);
		int32 Count = 0;
		for (TActorIterator<ACesium3DTileset> It(World); It; ++It)
		{
			ACesium3DTileset* T = *It;
			if (!T || T->IsHidden() || TileSaved.Contains(T)) { continue; }
			FTileSave Save;
			Save.Sse = T->GetMaximumScreenSpaceError();
			Save.Cache = T->MaximumCachedBytes;
			TileSaved.Add(T, Save);
			T->SetMaximumScreenSpaceError(Save.Sse * SseScale);
			T->MaximumCachedBytes = FMath::Min<int64>(static_cast<int64>(static_cast<double>(Save.Cache) * CacheScale), 2048ll * 1024 * 1024);
			++Count;
		}
		UE_LOG(LogGroundTruth, Display, TEXT("GTVERSUS tile budget for two views: %d tileset(s), screen-space error x%.2f, cache x%.2f."), Count, SseScale, CacheScale);
	}
	else
	{
		for (const TPair<TWeakObjectPtr<ACesium3DTileset>, FTileSave>& KV : TileSaved)
		{
			if (ACesium3DTileset* T = KV.Key.Get()) { T->SetMaximumScreenSpaceError(KV.Value.Sse); T->MaximumCachedBytes = KV.Value.Cache; }
		}
		TileSaved.Reset();
	}
}

void UGTArcadeVersusSubsystem::EnsureRivalRings(AGTGreyboxPawn& P)
{
	UWorld* World = GetWorld();
	if (!World || RivalRings || !P.GetGateRings() || P.GetRun().GetGates().empty()) { return; }
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Params.ObjectFlags |= RF_Transient;
	RivalRings = World->SpawnActor<AGTGateRingsActor>(AGTGateRingsActor::StaticClass(), FTransform::Identity, Params);
	if (!RivalRings) { return; }
	RivalRings->Build(P.GetRun().GetGates(), P.GetMapper());
	RivalRings->SetGatesDrawn(true);
}

void UGTArcadeVersusSubsystem::StartRival(AGTGreyboxPawn& P)
{
	const FGTFlightRun& Run = P.GetRun();
	const FGTGreyboxMission* M = P.GetMission();
	FGTMissionSpec Spec = Run.GetMission();
	// Side by side: pilot 2 starts to the right of pilot 1 on the same heading, about two wingspans apart (never overlapping at the spawn).
	const double Head = Spec.StartHeadingRadians;
	PreRight = FGTVec3(std::cos(Head), -std::sin(Head), 0.0);
	PreSpacing = FMath::Clamp(4.0 * Run.GetSpec().GetHullRadiusM(), 8.0, 20.0);
	Spec.StartEastM += PreRight.X * PreSpacing;
	Spec.StartNorthM += PreRight.Y * PreSpacing;
	Rival.SetCorridor(M && M->bHasCorridor ? &M->Corridor : nullptr);
	Rival.Start(Spec, P.GetGroundQuery(), GTRadarRules() ? P.GetFloorQuery() : nullptr, 7u, false, M ? M->GetSpecOverride() : nullptr);
	bRivalStarted = true;
	EnsureRivalActor(P);
	ResetRivalCamera(P);
}

// The countdown (Launch): pilot 2 is placed beside pilot 1, the race is cut to about two minutes, the split view slides in first (SetSplit) and the 3-2-1 runs over both views.
void UGTArcadeVersusSubsystem::TickPreRoll(AGTGreyboxPawn& P, float Dt, int Phase, int Count)
{
	const FGTFlightRun& Run = P.GetRun();
	const FGTGreyboxMission* M = P.GetMission();
	if (!M || Run.GetMission().MissionId != M->Spec.MissionId) { UpdateRivalVisual(&P, false); FillStatus(false); return; }   // the run of this mission is not ready yet
	if (!bPreRolled)
	{
		bTracking = false;
		bRoundClosed = false;
		WinWho = -1;
		P.SetVersusWinner(false);
		V::StatusRef().bWinCam = false;
		if (bSplitOn) { SetSplit(false); }
		if (!FParse::Param(FCommandLine::Get(), TEXT("GTVersusFullCourse")))
		{
			const int Full = static_cast<int>(Run.GetGates().size());
			const double CourseSpeed = Run.GetSpec().CruiseSpeedMps > 0.1 ? Run.GetSpec().CruiseSpeedMps : Run.GetSpec().MaxSpeedMps;   // a multirotor (LANTERN) has no cruise speed: its top speed is the pace
			const int Cap = V::CourseGateCap(Run.GetGates(), Run.GetPositionM(), CourseSpeed);
			UE_LOG(LogGroundTruth, Display, TEXT("GTVERSUS course: %d of %d gates, about %.0f s at cruise %.0f m/s (the full course is %.0f s)."), Cap, Full, V::CourseSeconds(Run.GetGates(), Cap, Run.GetPositionM(), CourseSpeed), CourseSpeed, V::CourseSeconds(Run.GetGates(), Full, Run.GetPositionM(), CourseSpeed));
			if (Cap < Full) { P.SetVersusGateLimit(Cap); }
		}
		StartRival(P);
		SetSplit(true);   // the split view is up first; the 3-2-1 runs over it
		bPreRolled = true;
	}
	if (bSplitOn) { UpdateRivalCamera(FMath::Clamp(Dt, 0.0f, 0.1f), P); } else { ComputeRivalPose(Dt, P); }
	V::StatusRef().LaunchWho = -1;   // no cinematic: both views are on screen from the start of Launch
	bLaunchPoseOn = false;
	UpdateRivalVisual(&P, true, true);
	FillStatus(false);
}
