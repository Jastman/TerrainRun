#include "Arcade/GTArcadeGhostSubsystem.h"

#include "Aircraft/GTAircraftVisual.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Flow/GTFlowDirector.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "Greybox/GTCueMeshComponent.h"
#include "Greybox/GTGreyboxPawn.h"
#include "GroundTruth.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "RenderResource.h"
#include "Rendering/ColorVertexBuffer.h"
#include "StaticMeshComponentLODInfo.h"
#include "StaticMeshResources.h"

namespace
{
	/** The bests outlive a world (the own bests live only here): one store and one sitting for the process, used from the game thread only. */
	FGTGhostStore& GTGhostStore()
	{
		static FGTGhostStore Store;
		return Store;
	}
	FGTGhostSitting& GTGhostSittingState()
	{
		static FGTGhostSitting Sitting;
		return Sitting;
	}
	bool GGTGhostStoreReady = false;

	uint8 GTGhostByte(float V) { return static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(V * 255.0f), 0, 255)); }

	/** The cue material reads the vertex colour: RGB is the glow colour, A the opacity. */
	FColor GTGhostColour(float OpacityScale = 1.0f)
	{
		return FColor(GTGhostByte(GTArcade::kGhostColorR), GTGhostByte(GTArcade::kGhostColorG), GTGhostByte(GTArcade::kGhostColorB), GTGhostByte(GTArcade::kGhostOpacity * OpacityScale));
	}

	/** Gives every vertex of every LOD of the component one colour (a per-component override; the mesh asset is untouched). */
	void GTGhostPaint(UStaticMeshComponent* Component, const FColor& Colour)
	{
		UStaticMesh* Mesh = Component ? Component->GetStaticMesh() : nullptr;
		const FStaticMeshRenderData* RenderData = Mesh ? Mesh->GetRenderData() : nullptr;
		if (!RenderData) { return; }
		const int32 NumLODs = RenderData->LODResources.Num();
		if (NumLODs <= 0) { return; }
		Component->SetLODDataCount(NumLODs, NumLODs);
		for (int32 LOD = 0; LOD < NumLODs && LOD < Component->LODData.Num(); ++LOD)
		{
			FStaticMeshComponentLODInfo& Info = Component->LODData[LOD];
			Info.ReleaseOverrideVertexColorsAndBlock();
			const int32 NumVertices = RenderData->LODResources[LOD].GetNumVertices();
			if (NumVertices <= 0) { continue; }
			Info.OverrideVertexColors = new FColorVertexBuffer;
			Info.OverrideVertexColors->InitFromSingleColor(Colour, static_cast<uint32>(NumVertices));
			BeginInitResource(Info.OverrideVertexColors);
		}
		Component->MarkRenderStateDirty();
	}

	/** The same test the flow director uses for "not a visitor": the scripted loop or an input script. */
	bool GTGhostScriptedRun()
	{
		FString ScriptPath;
		if (FParse::Value(FCommandLine::Get(), TEXT("-GTInputScript="), ScriptPath) && !ScriptPath.IsEmpty()) { return true; }
		if (FParse::Param(FCommandLine::Get(), TEXT("GTFlowAutopilot"))) { return true; }
		const IConsoleVariable* Autopilot = IConsoleManager::Get().FindConsoleVariable(TEXT("gt.Flow.Autopilot"));
		return Autopilot && Autopilot->GetInt() != 0;
	}

	const TCHAR* GTGhostKindText(EGTGhostKind Kind)
	{
		switch (Kind)
		{
		case EGTGhostKind::Own: return TEXT("your own best");
		case EGTGhostKind::Cabinet: return TEXT("the cabinet best");
		default: return TEXT("no ghost");
		}
	}
}

FString UGTArcadeGhostSubsystem::GetGhostDirectory()
{
	return FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("GroundTruth") / TEXT("Ghosts"));
}

bool UGTArcadeGhostSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return GTArcade::kGhostRacing && Super::ShouldCreateSubsystem(Outer) && World && World->IsGameWorld() && !IsRunningCommandlet();
}

bool UGTArcadeGhostSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId UGTArcadeGhostSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UGTArcadeGhostSubsystem, STATGROUP_Tickables);
}

void UGTArcadeGhostSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	bRecordAny = FParse::Param(FCommandLine::Get(), TEXT("GTGhostRecordAny"));
	bSwitchedOff = FParse::Param(FCommandLine::Get(), TEXT("GTGhostOff"));
	const FString Dir = GetGhostDirectory();
	if (!GGTGhostStoreReady)
	{
		GGTGhostStoreReady = true;
		GTGhostSittingState().IdleSeconds = GTArcade::kGhostSittingIdleSeconds;
		FGTGhostIO IO;
		IO.Read = [Dir](const std::string& Name, std::vector<uint8_t>& Out)
		{
			const FString Path = Dir / FString(UTF8_TO_TCHAR(Name.c_str()));
			if (!IFileManager::Get().FileExists(*Path)) { return false; }
			TArray<uint8> Bytes;
			if (!FFileHelper::LoadFileToArray(Bytes, *Path, FILEREAD_Silent)) { return false; }
			Out.assign(Bytes.GetData(), Bytes.GetData() + Bytes.Num());
			return true;
		};
		IO.Write = [Dir](const std::string& Name, const std::vector<uint8_t>& Bytes)
		{
			IFileManager& Files = IFileManager::Get();
			if (!Files.MakeDirectory(*Dir, true)) { return false; }
			const FString Path = Dir / FString(UTF8_TO_TCHAR(Name.c_str()));
			const FString Temp = Path + TEXT(".tmp");   // written whole, then moved: a power cut never leaves half a ghost under the real name
			if (!FFileHelper::SaveArrayToFile(TArrayView64<const uint8>(Bytes.data(), static_cast<int64>(Bytes.size())), *Temp)) { return false; }
			return Files.Move(*Path, *Temp, true, true);
		};
		GTGhostStore().SetIO(MoveTemp(IO));
	}
	GTArcade::GhostStatus() = FGTGhostRaceStatus();
	UE_LOG(LogGroundTruth, Display, TEXT("GTGHOST ghost racing ready: cabinet bests in %s%s%s"), *Dir,
		bRecordAny ? TEXT("; -GTGhostRecordAny: scripted and autopilot runs are recorded too") : TEXT(""), bSwitchedOff ? TEXT("; -GTGhostOff: no ghost is shown") : TEXT(""));
}

void UGTArcadeGhostSubsystem::Deinitialize()
{
	if (GhostActor) { GhostActor->Destroy(); }
	GhostActor = nullptr;
	GhostVisual = nullptr;
	GhostFallback = nullptr;
	GhostMarker = nullptr;
	GhostMaterial = nullptr;
	Playback.Clear();
	Pawn.Reset();
	Director.Reset();
	FGTGhostRaceStatus& Status = GTArcade::GhostStatus();
	Status.bVisible = false;
	Status.bDeltaValid = false;
	Status.bGhostPlaced = false;
	Super::Deinitialize();
}

void UGTArcadeGhostSubsystem::FindActors(float DeltaTime)
{
	if (Pawn.IsValid() && Director.IsValid()) { return; }
	FindTimer -= DeltaTime;
	if (FindTimer > 0.0f) { return; }
	FindTimer = 0.5f;
	UWorld* World = GetWorld();
	if (!World) { return; }
	if (!Pawn.IsValid())
	{
		TActorIterator<AGTGreyboxPawn> It(World);
		if (It) { Pawn = *It; }
	}
	if (!Director.IsValid())
	{
		TActorIterator<AGTFlowDirector> It(World);
		if (It) { Director = *It; }
	}
}

void UGTArcadeGhostSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	FindActors(DeltaTime);
	FGTGhostRaceStatus& Status = GTArcade::GhostStatus();
	AGTGreyboxPawn* P = Pawn.Get();
	const AGTFlowDirector* D = Director.Get();

	// The sitting: the own bests are forgotten once the Wall (or its attract demo) has been showing for a while with nobody starting.
	const bool bAttract = D && D->GetSnapshot().bAttractDemo;
	const bool bOnWall = D && (D->GetSnapshot().State == EGTFlowState::Wall || bAttract);
	if (GTGhostSittingState().Tick(bOnWall, DeltaTime))
	{
		const int Forgotten = GTGhostStore().GetOwnCount();
		GTGhostStore().ResetOwn();
		Status.OwnBestSeconds = 0.0;
		UE_LOG(LogGroundTruth, Display, TEXT("GTGHOST the Wall sat idle for %.0f s: a new sitting (%d own best(s) forgotten; the cabinet bests stay)."), GTArcade::kGhostSittingIdleSeconds, Forgotten);
	}

	// Single player only (GTArcade::GhostAllowed). The mode is the one the visitor confirmed on the mode cards; a world without the flow director is single player.
	const bool bModeAllowed = GTArcade::GhostAllowed(D ? D->GetPlayMode() : EGTPlayMode::SinglePlayer);
	const bool bAllowed = bModeAllowed && !bSwitchedOff && GTArcade::GhostOptions().Choice != EGTGhostChoice::Off;
	Status.bAllowed = bAllowed;
	if (!P || !P->HasMission())
	{
		bRunTracked = false;
		SetGhostHidden(true);
		Status.bVisible = false;
		Status.bDeltaValid = false;
		Status.bGhostPlaced = false;
		return;
	}

	// ARCADE ghost intro: the ghost stands on the start line while the camera is on it (the director's FGhostIntro); the run itself has not started.
	if (D && D->IsGhostIntroShowingGhost()) { ShowIntro(*P); return; }
	if (bIntroShown) { bIntroShown = false; SetGhostHidden(true); Status.bVisible = false; }
	const FGTFlightRun& Run = P->GetRun();
	const bool bFlyState = !D || D->GetSnapshot().State == EGTFlowState::Fly;
	const bool bFlying = Run.IsRunning() && bFlyState && (P->IsExternalFlow() ? P->IsFlightActive() : P->GetPhase() == EGTGreyboxPhase::Flying);
	const uint64 TickIndex = Run.GetTickIndex();
	if (bFlying && (!bRunTracked || TickIndex < LastTickIndex))
	{
		BeginRun(*P, bAttract, bModeAllowed, bAllowed);
	}
	else if (bRunTracked && !bFlying && !Run.IsFinished() && TickIndex < LastTickIndex)
	{
		bRunTracked = false;   // re-armed at the start without finishing: the run was abandoned
	}
	if (bRunTracked)
	{
		LastTickIndex = TickIndex;
		if (Run.IsFinished()) { EndRun(*P); }
	}
	// Drawn through the Fly state while the run is live. A stopped flight clock (the settings menu) freezes the ghost where it is; it does not remove it.
	UpdateGhost(*P, bRunTracked && bFlyState && Run.IsRunning() && bAllowed && !bAttract);
}

void UGTArcadeGhostSubsystem::BeginRun(AGTGreyboxPawn& P, bool bAttract, bool bModeAllowed, bool bAllowed)
{
	const FGTFlightRun& Run = P.GetRun();
	const FGTMissionSpec& Mission = Run.GetMission();
	const FGTAircraftSpec& Spec = Run.GetSpec();
	bRunTracked = true;
	LastTickIndex = Run.GetTickIndex();
	// A best is a single-player run flown by a person: never the autopilot, an input script or the attract demo (-GTGhostRecordAny lifts that, for checking).
	NotRecordedWhy = nullptr;
	if (!bModeAllowed) { NotRecordedWhy = TEXT("only a single-player run can be a best"); }
	else if ((bAttract || GTGhostScriptedRun()) && !bRecordAny) { NotRecordedWhy = TEXT("a scripted, autopilot or attract run is never a best (-GTGhostRecordAny records it)"); }
	bRunRecordable = NotRecordedWhy == nullptr;

	Key = GTArcade::GhostKey(Mission.MissionId, GTAircraftName(Mission.Aircraft));
	Fingerprint = GTGhostMissionFingerprint(Mission);

	FGTGhostStore& Store = GTGhostStore();
	const std::shared_ptr<const FGTTrack> Mine = Store.GetOwnBest(Key, Fingerprint);
	const std::shared_ptr<const FGTTrack> Best = Store.GetCabinetBest(Key, Fingerprint);
	FGTGhostSelection Selection;
	if (bAllowed && !bAttract) { Selection = Store.Select(Key, Fingerprint, GTArcade::GhostOptions().Choice); }

	FGTGhostRaceStatus& Status = GTArcade::GhostStatus();
	Status.Kind = Selection.Kind;
	Status.GhostSeconds = Selection.Seconds;
	Status.bGhostFinished = false;
	Status.bGhostPlaced = false;
	Status.bVisible = false;
	Status.bDeltaValid = false;
	Status.DeltaSeconds = 0.0;
	Status.OwnBestSeconds = Mine ? Mine->Summary.FlightSeconds : 0.0;
	Status.CabinetBestSeconds = Best ? Best->Summary.FlightSeconds : 0.0;
	Status.bNewOwnBest = false;
	Status.bNewCabinetBest = false;

	FGTGhostPlaybackConfig Config;
	if (!Spec.IsFixedWing())
	{
		Config.MaxBankRadians = FMath::DegreesToRadians(25.0);    // a multirotor leans into a turn; it does not stand on its side
		Config.MaxPitchRadians = FMath::DegreesToRadians(20.0);
	}
	Playback.SetTrack(Selection.Track, Config);
	SplitReachM = FMath::Max(GTArcade::kGhostSplitMinM, GTArcade::kGhostSplitReachSeconds * (Spec.IsFixedWing() ? Spec.CruiseSpeedMps : Spec.MaxSpeedMps));
	Veil.Reset();
	NextSplitLogSeconds = 5.0;
	if (Selection.Track) { EnsureGhostActor(Mission.Aircraft); }

	const TCHAR* Why = Selection.Track ? TEXT("") : (!bAllowed ? TEXT(" (the ghost option is off)") : (bAttract ? TEXT(" (attract demo)") : TEXT(" (no best on this course yet)")));
	UE_LOG(LogGroundTruth, Display, TEXT("GTGHOST run start: mission %s, aircraft %s, difficulty %s, course %016llx: racing %s%s, ghost time %.2f s (own best %.2f s, cabinet best %.2f s); this run %s%s."),
		UTF8_TO_TCHAR(Key.MissionId.c_str()), UTF8_TO_TCHAR(Key.AircraftId.c_str()), UTF8_TO_TCHAR(Key.Difficulty.c_str()), static_cast<unsigned long long>(Fingerprint),
		GTGhostKindText(Selection.Kind), Why, Selection.Seconds, Status.OwnBestSeconds, Status.CabinetBestSeconds,
		bRunRecordable ? TEXT("can become a best") : TEXT("will not be recorded: "), bRunRecordable ? TEXT("") : NotRecordedWhy);
}

void UGTArcadeGhostSubsystem::EndRun(AGTGreyboxPawn& P)
{
	const FGTFlightRun& Run = P.GetRun();
	bRunTracked = false;
	LastTickIndex = 0;
	const EGTRunOutcome Outcome = Run.GetOutcome();
	const double Seconds = Run.GetElapsedSeconds();
	if (Outcome != EGTRunOutcome::Complete)
	{
		UE_LOG(LogGroundTruth, Display, TEXT("GTGHOST run ended %s after %.2f s: only a run that reaches the goal can be a ghost."), UTF8_TO_TCHAR(GTOutcomeText(Outcome)), Seconds);
		return;
	}
	if (!bRunRecordable)
	{
		UE_LOG(LogGroundTruth, Display, TEXT("GTGHOST run complete in %.2f s, not recorded: %s."), Seconds, NotRecordedWhy ? NotRecordedWhy : TEXT("recording is off"));
		return;
	}
	FGTGhostStore& Store = GTGhostStore();
	const FGTGhostOffer Offer = Store.Offer(Key, Fingerprint, Run.GetTrack());
	FGTGhostRaceStatus& Status = GTArcade::GhostStatus();
	Status.bNewOwnBest = Offer.bOwnBest;
	Status.bNewCabinetBest = Offer.bCabinetBest;
	const std::shared_ptr<const FGTTrack> Mine = Store.GetOwnBest(Key, Fingerprint);
	const std::shared_ptr<const FGTTrack> Best = Store.GetCabinetBest(Key, Fingerprint);
	Status.OwnBestSeconds = Mine ? Mine->Summary.FlightSeconds : 0.0;
	Status.CabinetBestSeconds = Best ? Best->Summary.FlightSeconds : 0.0;
	if (!Offer.bEligible)
	{
		UE_LOG(LogGroundTruth, Warning, TEXT("GTGHOST run complete in %.2f s but refused as a ghost: %s."), Seconds, UTF8_TO_TCHAR(Offer.Reason));
		return;
	}
	const FString File = GetGhostDirectory() / FString(UTF8_TO_TCHAR(Key.FileName().c_str()));
	UE_LOG(LogGroundTruth, Display, TEXT("GTGHOST run complete in %.2f s: %s%s (own best was %.2f s, cabinet best was %.2f s)%s%s"), Seconds,
		Offer.bOwnBest ? TEXT("new own best") : TEXT("not an own best"), Offer.bCabinetBest ? TEXT(", NEW CABINET BEST") : TEXT(""), Offer.PreviousOwnSeconds, Offer.PreviousCabinetSeconds,
		Offer.bCabinetBest ? (Offer.bSaved ? TEXT("; saved ") : TEXT("; COULD NOT SAVE ")) : TEXT(""), Offer.bCabinetBest ? *File : TEXT(""));
}

void UGTArcadeGhostSubsystem::UpdateGhost(AGTGreyboxPawn& P, bool bWanted)
{
	FGTGhostRaceStatus& Status = GTArcade::GhostStatus();
	if (!bWanted || !Playback.HasTrack())
	{
		SetGhostHidden(true);
		Status.bVisible = false;
		Status.bDeltaValid = false;
		Status.bGhostPlaced = false;
		return;
	}
	const FGTFlightRun& Run = P.GetRun();
	const double T = Run.GetElapsedSeconds() + FMath::Clamp(Run.GetRenderAlpha(), 0.0, 1.0) * FGTFlightRun::StepSeconds;
	const FGTGhostPose Pose = Playback.PoseAt(T);
	const FGTVec3 Player = Run.GetRenderPosition();

	double Delta = 0.0;
	Status.bDeltaValid = Playback.UpdateDelta(Player, T, SplitReachM, Delta);
	if (Status.bDeltaValid) { Status.DeltaSeconds = Delta; }
	Status.bGhostFinished = Pose.bFinished;

	FVector Location;
	FQuat Rotation;
	P.GetMapper().CoreFrameToWorld(Pose.PositionM, Pose.Forward(), Pose.Up(), Location, Rotation);

	// Not drawn on top of the player's own aircraft (the start) or at the camera (GTArcade::FGhostVeil), nor long after it has reached the goal.
	double GhostToCameraM = 1.0e9, PlayerToCameraM = 0.0;
	const UWorld* World = GetWorld();
	const APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
	if (Controller && Controller->PlayerCameraManager)
	{
		const FVector Eye = Controller->PlayerCameraManager->GetCameraLocation();
		GhostToCameraM = FVector::Dist(Eye, Location) / 100.0;
		PlayerToCameraM = FVector::Dist(Eye, P.GetActorLocation()) / 100.0;
	}
	const double GhostToPlayerM = (Pose.PositionM - Player).Size();
	Status.bGhostPlaced = Pose.bValid;
	Status.GhostPositionM = Pose.PositionM;
	Status.GhostDistanceM = GhostToPlayerM;
	const bool bVeiled = Veil.Update(GhostToPlayerM, GhostToCameraM, PlayerToCameraM, GhostBodyLengthM);
	const bool bLingered = Pose.bFinished && T > Playback.GetDurationSeconds() + GTArcade::kGhostLingerSeconds;
	const bool bShow = Pose.bValid && !bLingered && !bVeiled && bGhostDrawable && GhostActor != nullptr;
	if (bShow)
	{
		GhostActor->SetActorLocationAndRotation(Location, Rotation, false, nullptr, ETeleportType::TeleportPhysics);
		if (GhostVisual)
		{
			const double MaxSpeed = Run.GetSpec().MaxSpeedMps;
			GhostVisual->SetSpeedFraction(MaxSpeed > 0.0 && !Pose.bFinished ? static_cast<float>(FMath::Clamp(Pose.SpeedMps / MaxSpeed, 0.0, 1.0)) : 0.0f);
		}
		if (GhostMarker)
		{
			// A bright diamond above the ghost once it is far: constant angular size, so it never vanishes into the terrain's glare.
			const bool bFar = GhostToCameraM > GTArcade::kGhostMarkerMinM;
			GhostMarker->SetHiddenInGame(!bFar);
			if (bFar)
			{
				const double DistCm = GhostToCameraM * 100.0;
				const double Size = DistCm * GTArcade::kGhostMarkerAngle;   // the diamond's radius in cm on screen terms
				GhostMarker->SetWorldLocationAndRotation(Location + FVector(0.0, 0.0, 300.0 + 2.0 * Size), FQuat::Identity);
				GhostMarker->SetWorldScale3D(FVector(Size / 50.0));
			}
		}
	}
	SetGhostHidden(!bShow);
	Status.bVisible = bShow;

	// One line every few seconds of flight, so a log tail shows the race (a screen draws the same status).
	if (T >= NextSplitLogSeconds)
	{
		NextSplitLogSeconds = T + 5.0;
		if (Status.bDeltaValid)
		{
			UE_LOG(LogGroundTruth, Log, TEXT("GTGHOST at %.1f s: %.2f s %s the ghost, which is %.0f m from the aircraft and %s."), T, FMath::Abs(Delta),
				Delta > 0.0 ? TEXT("behind") : TEXT("ahead of"), GhostToPlayerM, bShow ? TEXT("drawn") : TEXT("hidden"));
		}
		else
		{
			UE_LOG(LogGroundTruth, Log, TEXT("GTGHOST at %.1f s: no split (off the ghost's line); the ghost is %.0f m from the aircraft and %s."), T, GhostToPlayerM, bShow ? TEXT("drawn") : TEXT("hidden"));
		}
	}
}

bool UGTArcadeGhostSubsystem::EnsureGhostActor(EGTAircraftId Aircraft)
{
	UWorld* World = GetWorld();
	if (!World) { return false; }
	if (!GhostActor)
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		Params.ObjectFlags |= RF_Transient;
		GhostActor = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Params);
		if (!GhostActor) { return false; }
		USceneComponent* Root = NewObject<USceneComponent>(GhostActor, TEXT("GhostRoot"), RF_Transient);
		Root->SetMobility(EComponentMobility::Movable);
		GhostActor->SetRootComponent(Root);
		Root->RegisterComponent();
		GhostVisual = NewObject<UGTAircraftVisualComponent>(GhostActor, TEXT("GhostVisual"), RF_Transient);
		GhostVisual->SetupAttachment(Root);
		GhostVisual->RegisterComponent();
		GhostActor->SetActorEnableCollision(false);
		GhostActor->SetActorHiddenInGame(true);
		bGhostHidden = true;
		bHaveGhostAircraft = false;
	}
	if (GhostVisual && (!bHaveGhostAircraft || GhostAircraft != Aircraft))
	{
		GhostAircraft = Aircraft;
		bHaveGhostAircraft = true;
		GhostVisual->SetAircraft(Aircraft);
		GhostVisual->SetGearDown(false);
		GhostVisual->SetPropsRunning(true);
		GhostVisual->SetBoostAmount(0.0f);
		ApplyGhostLook();
	}
	return true;
}

void UGTArcadeGhostSubsystem::ApplyGhostLook()
{
	if (!GhostActor) { return; }
	if (!GhostMaterial)
	{
		// The cue material (translucent, unlit, colour and opacity from the vertex colour) without its world grid lines, which would stripe the aircraft.
		UMaterialInterface* Cue = UGTCueMeshComponent::LoadCueMaterial();
		UMaterialInstanceDynamic* Plain = Cue ? UMaterialInstanceDynamic::Create(Cue, this) : nullptr;
		if (Plain) { Plain->SetScalarParameterValue(TEXT("GridStrength"), 0.0f); Plain->SetScalarParameterValue(TEXT("Boost"), GTArcade::kGhostGlowBoost); }
		GhostMaterial = Plain ? static_cast<UMaterialInterface*>(Plain) : Cue;
	}
	const bool bAuthored = GhostVisual && GhostVisual->IsAuthoredModelActive();
	int32 Meshes = 0;
	TInlineComponentArray<UStaticMeshComponent*> Parts(GhostActor);
	for (UStaticMeshComponent* Part : Parts)
	{
		if (!Part || !Part->GetStaticMesh()) { continue; }
		Part->SetForceDisableNanite(true);
		Part->SetCastShadow(false);
		Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Part->bReceivesDecals = false;
		Part->TranslucencySortPriority = 5;
		if (GhostMaterial)
		{
			for (int32 Slot = 0; Slot < Part->GetNumMaterials(); ++Slot) { Part->SetMaterial(Slot, GhostMaterial); }
			GTGhostPaint(Part, GTGhostColour());
			++Meshes;
		}
		else
		{
			Part->SetHiddenInGame(true);   // never an opaque second aircraft
		}
	}
	// The aircraft's own glowing extras (the multirotor's nose cue, the afterburner flame) are not part of a ghost.
	TInlineComponentArray<UGTCueMeshComponent*> Cues(GhostActor);
	for (UGTCueMeshComponent* Cue : Cues)
	{
		if (Cue && Cue != GhostFallback && Cue != GhostMarker) { Cue->SetHiddenInGame(true); }
	}

	const FVector Size = bAuthored ? GhostVisual->GetBodySizeMeters() : FVector::ZeroVector;
	const double HullM = GTGetAircraftSpec(GhostAircraft).GetHullRadiusM();
	GhostBodyLengthM = FMath::Max(FMath::Max3(Size.X, Size.Y, Size.Z), FMath::Max(1.0, 4.0 * HullM));

	// No authored model (the data file or the meshes are missing): a plain dart of the aircraft's rough size, so there is still something to race.
	const bool bNeedFallback = GhostMaterial && (!bAuthored || Meshes == 0);
	if (bNeedFallback)
	{
		if (!GhostFallback)
		{
			GhostFallback = NewObject<UGTCueMeshComponent>(GhostActor, TEXT("GhostDart"), RF_Transient);
			GhostFallback->SetupAttachment(GhostActor->GetRootComponent());
			GhostFallback->RegisterComponent();
			GhostFallback->SetCueMaterial(GhostMaterial);
		}
		const float L = static_cast<float>(GhostBodyLengthM * 100.0), W = L * 0.7f, H = L * 0.22f;
		const FColor Colour = GTGhostColour(2.0f);
		TArray<FGTCueVertex> Vertices;
		const auto Add = [&Vertices, &Colour](float X, float Y, float Z)
		{
			FGTCueVertex V;
			V.Position = FVector3f(X, Y, Z);
			V.Color = Colour;
			Vertices.Add(V);
		};
		Add(0.5f * L, 0.0f, 0.0f);            // 0 nose
		Add(-0.5f * L, -0.5f * W, 0.0f);      // 1 left tip
		Add(-0.5f * L, 0.5f * W, 0.0f);       // 2 right tip
		Add(-0.3f * L, 0.0f, 0.0f);           // 3 tail notch
		Add(-0.5f * L, 0.0f, H);              // 4 fin top
		Add(-0.5f * L, 0.0f, 0.0f);           // 5 fin root
		TArray<uint32> Indices = {0, 2, 3, 0, 3, 1, 3, 4, 5};
		GhostFallback->SetMesh(MoveTemp(Vertices), MoveTemp(Indices));
		GhostFallback->SetHiddenInGame(false);
	}
	else if (GhostFallback)
	{
		GhostFallback->ClearMesh();
		GhostFallback->SetHiddenInGame(true);
	}
	if (GhostMaterial && !GhostMarker)
	{
		// A unit octahedron (radius 50 cm), cyan, scaled each frame to a constant angular size (UpdateGhostMarker).
		GhostMarker = NewObject<UGTCueMeshComponent>(GhostActor, TEXT("GhostMarker"), RF_Transient);
		GhostMarker->SetupAttachment(GhostActor->GetRootComponent());
		GhostMarker->RegisterComponent();
		GhostMarker->SetCueMaterial(GhostMaterial);
		const FColor Colour(GTGhostByte(GTArcade::kGhostColorR), GTGhostByte(GTArcade::kGhostColorG), GTGhostByte(GTArcade::kGhostColorB), 235);
		TArray<FGTCueVertex> Vertices;
		for (const FVector3f& Corner : {FVector3f(50, 0, 0), FVector3f(-50, 0, 0), FVector3f(0, 50, 0), FVector3f(0, -50, 0), FVector3f(0, 0, 50), FVector3f(0, 0, -50)})
		{
			FGTCueVertex V;
			V.Position = Corner;
			V.Color = Colour;
			Vertices.Add(V);
		}
		// Both windings, so it shows from any side whatever the material's culling.
		TArray<uint32> Indices = {4, 0, 2, 4, 2, 1, 4, 1, 3, 4, 3, 0, 5, 2, 0, 5, 1, 2, 5, 3, 1, 5, 0, 3,
			4, 2, 0, 4, 1, 2, 4, 3, 1, 4, 0, 3, 5, 0, 2, 5, 2, 1, 5, 1, 3, 5, 3, 0};
		GhostMarker->SetMesh(MoveTemp(Vertices), MoveTemp(Indices));
		GhostMarker->SetHiddenInGame(true);
	}
	bGhostDrawable = GhostMaterial != nullptr;
	UE_LOG(LogGroundTruth, Display, TEXT("GTGHOST ghost aircraft %s: %s, %d mesh part(s), %s, body %.1f m."), UTF8_TO_TCHAR(GTAircraftName(GhostAircraft)),
		bAuthored ? TEXT("authored model") : TEXT("no authored model (plain dart)"), Meshes,
		GhostMaterial ? TEXT("translucent cue material") : TEXT("THE CUE MATERIAL IS MISSING: the ghost is not drawn"), GhostBodyLengthM);
}

void UGTArcadeGhostSubsystem::SetGhostHidden(bool bHidden)
{
	if (!GhostActor || bGhostHidden == bHidden) { return; }
	bGhostHidden = bHidden;
	GhostActor->SetActorHiddenInGame(bHidden);
}

bool UGTArcadeGhostSubsystem::PrepareIntro(AGTGreyboxPawn& P, bool bAttract)
{
	const AGTFlowDirector* D = Director.Get();
	const bool bModeAllowed = GTArcade::GhostAllowed(D ? D->GetPlayMode() : EGTPlayMode::SinglePlayer);
	if (!bModeAllowed || bSwitchedOff || bAttract || GTArcade::GhostOptions().Choice == EGTGhostChoice::Off || !P.HasMission()) { return false; }
	const FGTMissionSpec& Mission = P.GetMission()->Spec;
	const FGTAircraftSpec& Spec = GTGetAircraftSpec(Mission.Aircraft);
	Key = GTArcade::GhostKey(Mission.MissionId, GTAircraftName(Mission.Aircraft));
	Fingerprint = GTGhostMissionFingerprint(Mission);
	const FGTGhostSelection Selection = GTGhostStore().Select(Key, Fingerprint, GTArcade::GhostOptions().Choice);
	if (!Selection.Track) { return false; }
	FGTGhostPlaybackConfig Config;
	if (!Spec.IsFixedWing())
	{
		Config.MaxBankRadians = FMath::DegreesToRadians(25.0);
		Config.MaxPitchRadians = FMath::DegreesToRadians(20.0);
	}
	Playback.SetTrack(Selection.Track, Config);
	return EnsureGhostActor(Mission.Aircraft) && bGhostDrawable && GhostActor != nullptr;
}

void UGTArcadeGhostSubsystem::ShowIntro(AGTGreyboxPawn& P)
{
	if (!GhostActor || !bGhostDrawable || !Playback.HasTrack()) { return; }
	const FGTGhostPose Pose = Playback.PoseAt(0.0);
	if (!Pose.bValid) { return; }
	FVector Location;
	FQuat Rotation;
	P.GetMapper().CoreFrameToWorld(Pose.PositionM, Pose.Forward(), Pose.Up(), Location, Rotation);
	GhostActor->SetActorLocationAndRotation(Location, Rotation, false, nullptr, ETeleportType::TeleportPhysics);
	if (GhostVisual) { GhostVisual->SetSpeedFraction(0.0f); }
	if (GhostMarker) { GhostMarker->SetHiddenInGame(true); }
	SetGhostHidden(false);
	bIntroShown = true;
}
