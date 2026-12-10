#include "Arcade/GTArcadeVersusSubsystem.h"

#include "Aircraft/GTAircraftVisual.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Flow/GTFlowDirector.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "Greybox/GTGreyboxMission.h"
#include "Greybox/GTGreyboxPawn.h"
#include "Greybox/GTRawInputUnreal.h"
#include "Scoring/GTScoring.h"
#include "GroundTruth.h"

namespace
{
	namespace V = GTArcade::Versus;
	/** Pilot 2 keeps flying this long after pilot 1 has finished, then the round closes with what it has. */
	constexpr double kGraceSeconds = 12.0;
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
	V::StatusRef() = V::FStatus();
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
	if (!bVersus || !P || !P->HasMission())
	{
		if (!bVersus)
		{
			bMatchLive = false;
			bTracking = false;
			if (P) { P->SetArcadePlayer(-1); }   // back to either side for every other mode
		}
		UpdateRivalVisual(P, false);
		FillStatus(false);
		return;
	}
	P->SetArcadePlayer(0);   // pilot 1 steers with the left side only; the right side is pilot 2's
	const FGTFlightRun& Run = P->GetRun();
	const bool bFlyState = D->GetSnapshot().State == EGTFlowState::Fly;
	const bool bFlying = bFlyState && Run.IsRunning() && P->IsFlightActive();
	const uint64 TickIndex = Run.GetTickIndex();

	if (bFlying && (!bTracking || TickIndex < LastTickIndex)) { BeginRound(*P); }
	if (!bTracking) { UpdateRivalVisual(P, false); FillStatus(bFlyState); return; }
	LastTickIndex = TickIndex;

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
		if (!Run.IsRunning()) { V::MarkDone(Match.Round, 0); GraceSeconds += DeltaTime; }
		if (bRivalStarted && !Rival.IsRunning()) { V::MarkDone(Match.Round, 1); }
		if (GraceSeconds > kGraceSeconds) { V::MarkDone(Match.Round, 1); }
		V::Tick(Match.Round, DeltaTime);
		if (V::BothFinished(Match.Round)) { EndRound(); }
	}
	UpdateRivalVisual(P, bFlyState || (Rival.IsRunning() && !bRoundClosed));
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
	Pickups = V::Layout(Run.GetGates());
	PickupTracker.Reset(Pickups.size());
	bHavePrev = false;
	bRoundClosed = false;
	GraceSeconds = 0.0;
	ToastAgeS = 99.0;
	RivalMapper.Reset();
	RivalMapper.ArcadePlayer = 1;
	Rival.SetCorridor(M && M->bHasCorridor ? &M->Corridor : nullptr);
	Rival.Start(Run.GetMission(), P.GetGroundQuery(), GTRadarRules() ? P.GetFloorQuery() : nullptr, 7u, false, M ? M->GetSpecOverride() : nullptr);
	bRivalStarted = true;
	bTracking = true;
	LastTickIndex = Run.GetTickIndex();
	EnsureRivalActor(P);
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
		RivalMapper.bArcadeTuning = true;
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
	Match.EndRound();   // the closed round stays in Match.LastRound for the screens; the next run (the Debrief's retry) opens a fresh one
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

void UGTArcadeVersusSubsystem::UpdateRivalVisual(AGTGreyboxPawn* P, bool bWanted)
{
	if (!RivalActor || !P) { bRivalDrawn = false; return; }
	// Cloak on pilot 1's effects: pilot 1 cannot see pilot 2 (the screen follows pilot 1).
	const bool bShow = bWanted && bRivalStarted && bTracking && P->HasMission() && V::GhostVisibleTo(Match.Round, 0);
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
	if (RivalActor->IsHidden() == bShow) { RivalActor->SetActorHiddenInGame(!bShow); }
	bRivalDrawn = bShow;
}

void UGTArcadeVersusSubsystem::FillStatus(bool bActive)
{
	V::FStatus& S = V::StatusRef();
	S.bActive = bActive && bMatchLive && bTracking;
	S.bMatchLive = bMatchLive;
	if (!bMatchLive) { return; }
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
	S.GateTotal = R.GateCount;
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
