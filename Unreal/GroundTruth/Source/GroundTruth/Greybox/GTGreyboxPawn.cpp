#include "Greybox/GTGreyboxPawn.h"
#include "Scoring/GTScoring.h"

#include "Aircraft/GTAircraftVisual.h"

#include "Greybox/GTGateRingsActor.h"
#include "Greybox/GTImpactFxActor.h"
#include "Greybox/GTRawInputUnreal.h"

#include "Camera/CameraComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "GroundTruth.h"
#include "InputCoreTypes.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
	constexpr int32 GTGBCubeParts = 5;      // body or fuselage, three more, nose marker
	constexpr int32 GTGBRotorParts = 6;     // rotor discs (multirotor)
	constexpr int32 GTGBNoseIndex = 4;
	constexpr float GTGBMaxFrameSeconds = 0.1f;




	bool GTGBConfirmPressed(const APlayerController* Controller)
	{
		return Controller->WasInputKeyJustPressed(EKeys::Gamepad_FaceButton_Bottom) ||
			Controller->WasInputKeyJustPressed(EKeys::SpaceBar) || Controller->WasInputKeyJustPressed(EKeys::Enter);
	}
}

AGTGreyboxPawn::AGTGreyboxPawn()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PrePhysics;
	SpawnCollisionHandlingMethod = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	SetCanBeDamaged(false);

	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);
	AircraftVisual = CreateDefaultSubobject<UGTAircraftVisualComponent>(TEXT("AircraftVisual"));
	AircraftVisual->SetupAttachment(Root);

	Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("ChaseCamera"));
	Camera->SetupAttachment(Root);
	Camera->bUsePawnControlRotation = false;
	// The camera is placed in world space by the chase-camera rig, independent of the aircraft's roll and pitch.
	Camera->SetUsingAbsoluteLocation(true);
	Camera->SetUsingAbsoluteRotation(true);

	BuildStandIn();
}

void AGTGreyboxPawn::BuildStandIn()
{
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CubeFinder(TEXT("/Engine/BasicShapes/Cube.Cube"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CylinderFinder(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	for (int32 Index = 0; Index < GTGBCubeParts + GTGBRotorParts; ++Index)
	{
		UStaticMeshComponent* Part = CreateDefaultSubobject<UStaticMeshComponent>(*FString::Printf(TEXT("Part%d"), Index));
		Part->SetupAttachment(Root);
		const bool bCube = Index < GTGBCubeParts;
		UStaticMesh* Mesh = bCube ? CubeFinder.Object : CylinderFinder.Object;
		if (Mesh)
		{
			Part->SetStaticMesh(Mesh);
		}
		Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Part->SetGenerateOverlapEvents(false);
		Part->SetCanEverAffectNavigation(false);
		Part->SetVisibility(false);
		Parts.Add(Part);
	}
}

void AGTGreyboxPawn::ApplyStandIn(EGTAircraftId Id)
{
	// Sizes in metres (the basic cube is 1 m at scale 1, the cylinder 1 m across and 1 m high). Greybox shapes: a wing aircraft
	// is a fuselage, a wing, a tail plane and a fin; a multirotor is a body, three arms and six rotor discs. Unreal axes: X forward,
	// Y right, Z up, centimetres for locations.
	for (UStaticMeshComponent* Part : Parts)
	{
		Part->SetVisibility(false);
		Part->SetRelativeRotation(FRotator::ZeroRotator);
	}
	auto Place = [this](int32 Index, const FVector& LocationM, const FVector& ScaleM, const FRotator& Rotation = FRotator::ZeroRotator)
	{
		UStaticMeshComponent* Part = Parts[Index];
		Part->SetRelativeLocation(LocationM * 100.0);
		Part->SetRelativeScale3D(ScaleM);
		Part->SetRelativeRotation(Rotation);
		Part->SetVisibility(true);
	};
	if (GTGetAircraftSpec(Id).IsFixedWing())
	{
		const bool bJet = Id == EGTAircraftId::Halcyon;
		const double L = bJet ? 14.0 : 1.7;       // length
		const double S = bJet ? 9.0 : 3.0;        // span
		Place(0, FVector(0, 0, 0), FVector(L, 0.10 * L, 0.10 * L));
		Place(1, FVector(0.05 * L, 0, 0), FVector(0.20 * L, S, 0.018 * L));
		Place(2, FVector(-0.42 * L, 0, 0.02 * L), FVector(0.12 * L, 0.34 * S, 0.014 * L));
		Place(3, FVector(-0.43 * L, 0, 0.09 * L), FVector(0.14 * L, 0.014 * L, 0.14 * L));
		Place(GTGBNoseIndex, FVector(0.5 * L, 0, 0), FVector(0.08 * L, 0.11 * L, 0.11 * L));
	}
	else
	{
		const bool bMoth = Id == EGTAircraftId::Moth;
		const double Reach = bMoth ? 0.45 : 0.75;     // arm half-length
		Place(0, FVector(0, 0, 0), FVector(0.5 * Reach * 2.0 / 1.5 + 0.2, 0.5 * Reach * 2.0 / 1.5 + 0.2, 0.16));
		for (int32 Arm = 0; Arm < 3; ++Arm)
		{
			Place(1 + Arm, FVector(0, 0, 0.0), FVector(2.0 * Reach, 0.05, 0.035), FRotator(0.0, 60.0 * Arm, 0.0));
		}
		Place(GTGBNoseIndex, FVector(0.30, 0, 0.0), FVector(0.14, 0.14, 0.12));
		for (int32 Rotor = 0; Rotor < GTGBRotorParts; ++Rotor)
		{
			const double Angle = FMath::DegreesToRadians(60.0 * Rotor);
			Place(GTGBCubeParts + Rotor, FVector(Reach * FMath::Cos(Angle), Reach * FMath::Sin(Angle), 0.07), FVector(0.62 * Reach, 0.62 * Reach, 0.012));
		}
	}
}

void AGTGreyboxPawn::TintStandIn()
{
	UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	if (!Base) { return; }
	auto Tint = [this, Base](int32 Index, const FLinearColor& Color)
	{
		UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(Base, this);
		if (Material)
		{
			Material->SetVectorParameterValue(TEXT("Color"), Color);
			Parts[Index]->SetMaterial(0, Material);
		}
	};
	const FLinearColor Body(0.22f, 0.27f, 0.34f);
	const FLinearColor Light(0.55f, 0.62f, 0.70f);
	const FLinearColor Rotor(0.03f, 0.03f, 0.04f);
	const FLinearColor Nose(1.0f, 0.42f, 0.05f);
	for (int32 Index = 0; Index < GTGBCubeParts + GTGBRotorParts; ++Index)
	{
		Tint(Index, Index == GTGBNoseIndex ? Nose : (Index >= GTGBCubeParts ? Rotor : (Index == 1 ? Light : Body)));
	}
}

void AGTGreyboxPawn::BeginPlay()
{
	Super::BeginPlay();
	Settings = GTGreyboxReadSettings();
	TintStandIn();
	LoadMission(Settings.Aircraft, Settings.MissionId);
}

bool AGTGreyboxPawn::LoadMission(const FString& AircraftName, const FString& MissionId)
{
	// Stop using the old rasters before they go away.
	Run = FGTFlightRun();
	if (GateRings) { GateRings->Destroy(); GateRings = nullptr; }
	GroundQuery.Reset();
	FloorQuery.Reset();
	Mission.Reset();
	Settings = GTGreyboxReadSettings();

	const FString JsonPath = FPaths::Combine(FPaths::ProjectConfigDir(), TEXT("missions.json"));
	FString JsonText;
	if (!FFileHelper::LoadFileToString(JsonText, *JsonPath))
	{
		StatusMessage = FString::Printf(TEXT("Cannot read %s. Run Scripts/world_gen_missions.py --write."), *JsonPath);
		UE_LOG(LogGroundTruth, Error, TEXT("Greybox: %s"), *StatusMessage);
		return false;
	}
	const FString ProjectDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
	const FGTReadProjectFile Reader = [ProjectDir](const std::string& Relative, std::vector<uint8_t>& OutBytes) -> bool
	{
		TArray<uint8> Bytes;
		if (!FFileHelper::LoadFileToArray(Bytes, *FPaths::Combine(ProjectDir, FString(UTF8_TO_TCHAR(Relative.c_str())))))
		{
			return false;
		}
		OutBytes.assign(Bytes.GetData(), Bytes.GetData() + Bytes.Num());
		return true;
	};
	TSharedPtr<FGTGreyboxMission> Loaded = MakeShared<FGTGreyboxMission>();
	std::string Error;
	const std::string JsonUtf8(TCHAR_TO_UTF8(*JsonText));
	const std::string AircraftUtf8(TCHAR_TO_UTF8(*AircraftName));
	const std::string MissionUtf8(TCHAR_TO_UTF8(*MissionId));
	if (!GTLoadGreyboxMission(JsonUtf8, Reader, AircraftUtf8, MissionUtf8, *Loaded, Error, !Settings.bPreferSynthetic))
	{
		StatusMessage = FString::Printf(TEXT("Mission not loaded: %s"), UTF8_TO_TCHAR(Error.c_str()));
		UE_LOG(LogGroundTruth, Error, TEXT("Greybox: %s"), *StatusMessage);
		return false;
	}

	Mission = Loaded;
	StatusMessage.Reset();
	GroundQuery = MakeUnique<FGTGridGroundQuery>(&Mission->Ground);
	FloorQuery = MakeUnique<FGTGridFloorQuery>(&Mission->Floor);
	Mapper.Initialize(GetWorld(), *Mission, Settings.SnapGeoreferenceKm);
	MapperDescription = Mapper.Describe();
	ApplyStandIn(Mission->Spec.Aircraft);
	AircraftVisual->SetAircraft(Mission->Spec.Aircraft);
	if (AircraftVisual->IsAuthoredModelActive()) { for (UStaticMeshComponent* Part : Parts) { Part->SetVisibility(false); } }

	FGTGreyboxFlowConfig FlowConfig;
	FlowConfig.ReadyTimeoutSeconds = Settings.ReadyTimeoutSeconds;
	FlowConfig.EndedTimeoutSeconds = Settings.EndedTimeoutSeconds;
	Flow.Reset(FlowConfig);
	PrepareRun();
	UE_LOG(LogGroundTruth, Log, TEXT("Greybox: loaded mission %s (%s), ground and floor %d x %d nodes at %.2f m, %s. %s"), UTF8_TO_TCHAR(Mission->MissionId.c_str()),
		UTF8_TO_TCHAR(GTAircraftName(Mission->Spec.Aircraft)), Mission->Ground.Columns, Mission->Ground.Rows, Mission->Ground.CellSizeM, *MapperDescription,
		UTF8_TO_TCHAR(Mission->Label.c_str()));
	if (Mission->bHasCorridor)
	{
		UE_LOG(LogGroundTruth, Log, TEXT("Greybox: corridor loaded for %s from %s, %.0f m long, width read at %.0f m above ground; wall cues and assist are on (gt.Greybox.WallAssist)."), UTF8_TO_TCHAR(Mission->MissionId.c_str()),
			UTF8_TO_TCHAR(Mission->CorridorSource.c_str()), Mission->Corridor.GetLengthM(), Mission->CorridorLevelAglM);
	}
	else if (!Mission->CorridorError.empty())
	{
		UE_LOG(LogGroundTruth, Warning, TEXT("Greybox: corridor NOT loaded for %s: %s (the mission flies without wall cues)."), UTF8_TO_TCHAR(Mission->MissionId.c_str()), UTF8_TO_TCHAR(Mission->CorridorError.c_str()));
	}
	if (!Mission->Spec.Gates.empty())
	{
		UE_LOG(LogGroundTruth, Log, TEXT("Greybox: %d gates loaded for %s from %s%s (height check %.2f m); gates %s, rings %s (gt.Flight.Gates, gt.Flight.GateRings)."), static_cast<int32>(Mission->Spec.Gates.size()),
			UTF8_TO_TCHAR(Mission->MissionId.c_str()), UTF8_TO_TCHAR(Mission->GatesSource.c_str()), Mission->bGatesFixture ? TEXT(", a TEST FIXTURE") : TEXT(""), Mission->GatesHeightCheckM,
			Settings.bGates ? TEXT("on") : TEXT("off"), Settings.bGates && Settings.bGateRings ? TEXT("on") : TEXT("off"));
	}
	else if (!Mission->GatesError.empty())
	{
		UE_LOG(LogGroundTruth, Warning, TEXT("Greybox: gates NOT loaded for %s: %s (the mission flies without gates)."), UTF8_TO_TCHAR(Mission->MissionId.c_str()), UTF8_TO_TCHAR(Mission->GatesError.c_str()));
	}
	RebuildGateRings();
	HideBakedMarkers();
return true;
}

void AGTGreyboxPawn::SelectAircraft(EGTAircraftId Id)
{
	if (Flow.GetPhase() == EGTGreyboxPhase::Flying) { return; }
	if (Mission.IsValid() && Mission->Spec.Aircraft == Id) { return; }
	// Selecting by aircraft ignores gt.Mission, which pins one mission.
	LoadMission(FString(UTF8_TO_TCHAR(GTAircraftName(Id))), FString());
}

void AGTGreyboxPawn::PrepareRun()
{
	if (!Mission.IsValid()) { return; }
	FGTMissionSpec Spec = Mission->Spec;
	Spec.bTerrainAssist = Settings.bAssist;
	Spec.AssistMode = Settings.AssistMode;
	Spec.bCrashOnImpact = Settings.bCrash;
	Spec.bLightPullUp = Settings.bPullUp;
	if (!Settings.bGates) { Spec.Gates.clear(); }
	if (Settings.bStartHidden && Settings.bRadarRules && GroundQuery.IsValid() && FloorQuery.IsValid())
	{
		bool bChanged = false;
		const double Used = GTAdjustStartHeight(Spec, *GroundQuery, *FloorQuery, 5.0, 0.6, &bChanged);
		if (bChanged)
		{
			UE_LOG(LogGroundTruth, Log, TEXT("Greybox: the mission would start above the radar floor; start height lowered to %.0f m above ground (gt.Greybox.StartHidden)."), Used);
		}
	}
	++RunCounter;
	Run.SetCorridor(Mission->bHasCorridor ? &Mission->Corridor : nullptr);
	WallAssist.Config.bEnabled = Settings.bWallAssist;
	GTRadarRules() = Settings.bRadarRules;
	Run.Start(Spec, GroundQuery.Get(), Settings.bRadarRules ? FloorQuery.Get() : nullptr, RunCounter, false);   // gt.Flow.RadarRules=0: no floor, so never seen or locked
	UE_LOG(LogGroundTruth, Log, TEXT("Greybox: run %u on %s: height assist %s (gt.Flight.Assist), crashes %s (gt.Flight.Crash, hull %.1f m), %d gates, cruise %.0f m/s."), RunCounter, UTF8_TO_TCHAR(Spec.MissionId.c_str()),
		UTF8_TO_TCHAR(GTAssistModeName(Run.GetAssistMode())), Settings.bCrash ? TEXT("on") : TEXT("off"), Run.GetSpec().GetHullRadiusM(), static_cast<int32>(Spec.Gates.size()), Run.GetSpec().CruiseSpeedMps);
	bCrashFxSpawned = false;
	if (GateRings) { GateRings->SetGatesDrawn(!Spec.Gates.empty()); }   // the finale dome stays
	const double Heading = Spec.StartHeadingRadians;
	ChaseCamera.Reset(GTChaseCameraSettingsFor(Spec.Aircraft), Run.GetPositionM(), FGTVec3(std::sin(Heading), std::cos(Heading), 0.0));
	HeldInput = FGTPilotInput();
	FlightMapper.Reset();
}

void AGTGreyboxPawn::SampleInput(const APlayerController* Controller, float DeltaSeconds, bool bFixedWing)
{
	if (!Controller)
	{
		HeldInput = FGTPilotInput();
		FlightMapper.Reset();
		return;
	}
	// One input layer for gamepad and keyboard (Flow/GTInputLayer.h): the same mapping the tests check.
	FGTRawInput Raw;
	GTFillRawInput(Controller, Raw);
	HeldInput = FlightMapper.Update(Raw, bFixedWing, DeltaSeconds);
	// Once a second while flying with a stick or trigger off centre: the raw pad values and what the input layer made of them, so a playtest log
	// shows at once whether the pad reaches the game (a pad that steers but does not climb would show LY stuck at 0 here). Log only, never on screen.
	InputLogSeconds += DeltaSeconds;
	const bool bAnalog = FMath::Abs(Raw.LeftX) > 0.05f || FMath::Abs(Raw.LeftY) > 0.05f || FMath::Abs(Raw.RightX) > 0.05f || FMath::Abs(Raw.RightY) > 0.05f || Raw.LeftTrigger > 0.05f || Raw.RightTrigger > 0.05f;
	if (bAnalog && InputLogSeconds >= 1.0f)
	{
		InputLogSeconds = 0.0f;
		UE_LOG(LogGroundTruth, Log, TEXT("GTINPUT pad LX %+.2f LY %+.2f RX %+.2f RY %+.2f LT %.2f RT %.2f -> steer %+.2f climb %+.2f throttle %+.2f; speed %.1f m/s (fraction %.2f)"),
			Raw.LeftX, Raw.LeftY, Raw.RightX, Raw.RightY, Raw.LeftTrigger, Raw.RightTrigger, HeldInput.Right, HeldInput.Climb, HeldInput.Forward, Run.GetSpeedMps(), Run.GetSpeedFraction());
	}
}

void AGTGreyboxPawn::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	const float Dt = FMath::Clamp(DeltaSeconds, 0.0f, GTGBMaxFrameSeconds);
	const APlayerController* Controller = Cast<APlayerController>(GetController());

	if (bExternalFlow)
	{
		// The flow director decides when the core runs; the pawn only flies, draws and places the camera.
		if (Mission.IsValid() && bFlightActive && Run.IsRunning())
		{
			if (ScriptedInput)
			{
				Run.Advance(Dt, *ScriptedInput);
			}
			else
			{
				SampleInput(Controller, Dt, GTGetAircraftSpec(Mission->Spec.Aircraft).IsFixedWing());
				HeldSource.Input = HeldInput;
				FGTWallAssistSource Assisted(HeldSource, WallAssist);       // a no-op without a corridor
				Run.Advance(Dt, Assisted);
			}
			CheckCrash();
		}
		UpdateVisuals(Dt);
		return;
	}

	if (Mission.IsValid())
	{
		bool bConfirm = false;
		if (Controller)
		{
			bConfirm = GTGBConfirmPressed(Controller);
			if (Flow.GetPhase() != EGTGreyboxPhase::Flying)
			{
				// Aircraft selection: 1, 2, 3 or the D-pad (LANTERN, PETREL, HALCYON in that order).
				if (Controller->WasInputKeyJustPressed(EKeys::One)) { SelectAircraft(EGTAircraftId::Lantern); }
				else if (Controller->WasInputKeyJustPressed(EKeys::Two)) { SelectAircraft(EGTAircraftId::Petrel); }
				else if (Controller->WasInputKeyJustPressed(EKeys::Three)) { SelectAircraft(EGTAircraftId::Halcyon); }
				else if (Controller->WasInputKeyJustPressed(EKeys::Gamepad_DPad_Left) || Controller->WasInputKeyJustPressed(EKeys::Gamepad_DPad_Right))
				{
					const bool bRight = Controller->WasInputKeyJustPressed(EKeys::Gamepad_DPad_Right);
					const int32 Current = static_cast<int32>(Mission->Spec.Aircraft);
					static const EGTAircraftId Order[3] = {EGTAircraftId::Lantern, EGTAircraftId::Petrel, EGTAircraftId::Halcyon};
					int32 Slot = 1;
					for (int32 I = 0; I < 3; ++I) { if (static_cast<int32>(Order[I]) == Current) { Slot = I; } }
					SelectAircraft(Order[(Slot + (bRight ? 1 : 2)) % 3]);
				}
			}
		}
		// A new aircraft reloads the mission; read the (possibly new) state afterwards.
		if (Mission.IsValid())
		{
			if (Flow.GetPhase() == EGTGreyboxPhase::Flying)
			{
				SampleInput(Controller, Dt, GTGetAircraftSpec(Mission->Spec.Aircraft).IsFixedWing());
				HeldSource.Input = HeldInput;
				FGTWallAssistSource Assisted(HeldSource, WallAssist);
				Run.Advance(Dt, Assisted);
				CheckCrash();
			}
			const EGTGreyboxEvent Event = Flow.Tick(Dt, bConfirm, Run.IsFinished());
			if (Event == EGTGreyboxEvent::StartRun)
			{
				Settings = GTGreyboxReadSettings();
				PrepareRun();
			}
		}
	}
	UpdateVisuals(Dt);
}

void AGTGreyboxPawn::CheckCrash()
{
	if (bCrashFxSpawned || Run.GetOutcome() != EGTRunOutcome::Crashed) { return; }
	bCrashFxSpawned = true;
	const FGTCrashInfo& Hit = Run.GetCrash();
	FVector Location;
	FQuat Rotation;
	const FGTVec3 Travel = Run.GetVelocityMps().GetSafeNormal(1.e-8, FGTVec3(0.0, 1.0, 0.0));
	Mapper.CoreFrameToWorld(FGTVec3(Hit.EastM, Hit.NorthM, Hit.AltitudeM), Travel, FGTVec3(0.0, 0.0, 1.0), Location, Rotation);
	if (UWorld* World = GetWorld())
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		if (AGTImpactFxActor* Fx = World->SpawnActor<AGTImpactFxActor>(AGTImpactFxActor::StaticClass(), FTransform(Location), Params))
		{
			Fx->Burst(Rotation.GetForwardVector(), Hit.bWall);
		}
	}
	AircraftVisual->SetModelVisible(false);
	for (UStaticMeshComponent* Part : Parts) { if (Part) { Part->SetHiddenInGame(true, false); } }
	UE_LOG(LogGroundTruth, Display, TEXT("GTCRASH %s at %.1f s: east %.1f north %.1f altitude %.1f m (%.1f m above ground), %.1f m/s, gates %d of %d"), Hit.bWall ? TEXT("wall") : TEXT("terrain"),
		Hit.TimeSeconds, Hit.EastM, Hit.NorthM, Hit.AltitudeM, Hit.AglM, Hit.SpeedMps, Run.GetGateTracker().Passed, Run.GetGateTracker().GetTotal());
}

void AGTGreyboxPawn::ResetRun()
{
	PrepareRun();
	bFlightActive = false;
	bHasCinematicPose = false;
	if (ScriptedInput) { ScriptedInput = nullptr; }
}

void AGTGreyboxPawn::HideBakedMarkers()
{
	// The map build (Scripts/world_common.py place_markers_and_start) bakes unlit greybox spheres/cylinders/cone into every mission map. They are build/test aids and
	// read as stray green/cyan dots and a giant start circle in flight (Jake, 2026-11-19). Hidden in game only; the map keeps them (gt.Flight.Markers 1 shows them).
	UWorld* World = GetWorld();
	if (!World || Settings.bMarkers) { return; }
	static const TCHAR* const MarkerTags[] = {TEXT("gt:route"), TEXT("gt:radar"), TEXT("gt:goal"), TEXT("gt:relay"), TEXT("gt:start")};
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		if (*It == this) { continue; }
		for (const TCHAR* Tag : MarkerTags)
		{
			if (It->ActorHasTag(FName(Tag))) { It->SetActorHiddenInGame(true); break; }
		}
	}
}

void AGTGreyboxPawn::RebuildGateRings()
{
	if (GateRings) { GateRings->Destroy(); GateRings = nullptr; }
	if (!Mission.IsValid() || !Settings.bGateRings || !GetWorld()) { return; }
	const bool bDrawGates = Settings.bGates && !Mission->Spec.Gates.empty();
	const bool bDrawFinale = Mission->Spec.GoalRadiusM > 1.0 && GroundQuery.IsValid();   // the goal circle ends the run, then the target scan starts
	if (!bDrawGates && !bDrawFinale) { return; }
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	GateRings = GetWorld()->SpawnActor<AGTGateRingsActor>(AGTGateRingsActor::StaticClass(), FTransform::Identity, Params);
	if (!GateRings) { return; }
	if (bDrawGates) { GateRings->Build(Mission->Spec.Gates, Mapper); }
	if (bDrawFinale)
	{
		double GoalGroundM = 0.0;
		if (GroundQuery->GetGroundHeightM(Mission->Spec.GoalEastM, Mission->Spec.GoalNorthM, GoalGroundM))
		{
			GateRings->BuildFinale(FGTVec3(Mission->Spec.GoalEastM, Mission->Spec.GoalNorthM, GoalGroundM), Mission->Spec.GoalRadiusM, Mapper);
		}
	}
}

void AGTGreyboxPawn::UpdateVisuals(float DeltaSeconds)
{
	if (!Mission.IsValid()) { return; }
	if (GateRings) { GateRings->ApplyStates(Run.GetGateTracker().GetStates()); }
	const FGTVec3 Position = Run.GetRenderPosition();
	// The aircraft model and the chase camera roll with the turn, a little MORE than the flight model banks (FGTChaseCameraSettings::VisualRollScale): presentation only.
	const FGTChaseCameraSettings& CameraSettings = ChaseCamera.Settings;
	const FGTQuat Attitude = GTVisualAttitude(Run.GetRenderAttitude(), CameraSettings);
	const FGTVec3 Forward = Attitude.GetForwardVector();
	const FGTVec3 Up = Attitude.GetUpVector();
	FVector Location;
	FQuat Rotation;
	Mapper.CoreFrameToWorld(Position, Forward, Up, Location, Rotation);
	SetActorLocationAndRotation(Location, Rotation, false, nullptr, ETeleportType::TeleportPhysics);

	double GroundM = 0.0;
	const bool bGround = GroundQuery.IsValid() && GroundQuery->GetGroundHeightM(Position.X, Position.Y, GroundM);
	const bool bFlying = bExternalFlow ? bFlightActive : Flow.GetPhase() == EGTGreyboxPhase::Flying;
	const FGTVec3 Velocity = bFlying ? Run.GetVelocityMps() : FGTVec3();
	const double MaxSpeed = GTGetAircraftSpec(Mission->Spec.Aircraft).MaxSpeedMps;
	AircraftVisual->SetSpeedFraction(bFlying && MaxSpeed > 0.0 ? float(Velocity.Size() / MaxSpeed) : 0.f);
	// The chase camera is updated every frame, also while a cinematic pose is shown, so it is already behind the aircraft when the LAUNCH beat hands over to it
	// (the director blends the Brief camera to GetChasePose and the flight then starts without a camera jump).
	ChasePose = ChaseCamera.Update(DeltaSeconds, Position, Velocity, Forward, Up, bGround, GroundM);
	const FGTChaseCameraPose Pose = bHasCinematicPose ? CinematicPose : ChasePose;
	LastCameraPose = Pose;
	FVector CameraLocation;
	FQuat CameraRotation;
	if (Pose.bTangentFrame) { Mapper.TangentFrameToWorld(Pose.PositionM, Pose.ForwardDir, Pose.UpDir, CameraLocation, CameraRotation); }
	else { Mapper.CoreFrameToWorld(Pose.PositionM, Pose.ForwardDir, Pose.UpDir, CameraLocation, CameraRotation); }
	Camera->SetWorldLocationAndRotation(CameraLocation, CameraRotation);
	Camera->SetFieldOfView(static_cast<float>(Pose.FovDegrees));
}

void AGTGreyboxPawn::LaunchRun()
{
	Settings = GTGreyboxReadSettings();
	PrepareRun();
	bFlightActive = true;
	bHasCinematicPose = false;
}

void AGTGreyboxPawn::SetCinematicPose(const FGTChaseCameraPose* Pose)
{
	bHasCinematicPose = Pose != nullptr;
	if (Pose) { CinematicPose = *Pose; }
}

void AGTGreyboxPawn::SetAircraftVisible(bool bVisible)
{
	AircraftVisual->SetModelVisible(bVisible);
	for (UStaticMeshComponent* Part : Parts)
	{
		if (!Part) { continue; }
		Part->SetHiddenInGame(!bVisible, false);
	}
}

void AGTGreyboxPawn::GetControlHints(FString& OutGamepad, FString& OutKeyboard) const
{
	const bool bFixedWing = Mission.IsValid() && GTGetAircraftSpec(Mission->Spec.Aircraft).IsFixedWing();
	// The 2026-11-10 scheme (Flow/GTInputLayer.h, FGTFlightInputMapper).
	if (bFixedWing)
	{
		OutGamepad = TEXT("Left stick: steer (left/right) and climb or descend (up/down)   RT: faster   LT: slower   A: launch, restart");
		OutKeyboard = TEXT("A/D or Left/Right: steer   W/S or Up/Down: climb / descend   Shift or E: faster   Ctrl or Q: slower   Space or Enter: launch   Esc: quit (development)");
	}
	else
	{
		OutGamepad = TEXT("Left stick: move and strafe   Right stick: turn   RT: up   LT: down   A: launch, restart");
		OutKeyboard = TEXT("WASD or arrows: move and strafe   Q / E: turn   Space or Shift: up   Ctrl: down   Enter: launch   Esc: quit (development)");
	}
}
