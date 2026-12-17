#include "Greybox/GTGreyboxPawn.h"
#include "Scoring/GTScoring.h"

#include "Aircraft/GTAircraftVisual.h"
#include "Aircraft/GTHypersonicFx.h"
#include "Arcade/GTArcadeCeiling.h"
#include "Arcade/GTArcadeVersus.h"
#include "Arcade/GTArcadeMach.h"
#include "Arcade/GTArcadeCamera.h"
#include "Arcade/GTArcadeGuest.h"
#include "Arcade/GTArcadeModes.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

#include "Greybox/GTGateRingsActor.h"
#include "Greybox/GTImpactFxActor.h"
#include "Greybox/GTCueMeshComponent.h"
#include "Look/GTFlyLookSubsystem.h"
#include "Showcase/Splat/GTSplatTargetActor.h"
#include "Greybox/GTRawInputUnreal.h"

#include "Camera/CameraComponent.h"
#include "Cesium3DTileset.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/GameViewportClient.h"
#include "HAL/IConsoleManager.h"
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
	// Picture-only photogrammetry can disagree with the bake. Never query its geometry or place pickups in it.
	bool GTPickupSurfaceCovered(UWorld* World, const std::string& MissionId)
	{
		if (!World) { return false; }
		const bool bBakedBuildings = MissionId == "real_lantern_manhattan";
		FString Override;
		if (FParse::Value(FCommandLine::Get(), TEXT("GTBuildings="), Override)
			&& (Override.Equals(TEXT("google"), ESearchCase::IgnoreCase)
				|| (!bBakedBuildings && Override.Equals(TEXT("osm"), ESearchCase::IgnoreCase)))) { return false; }
		for (TActorIterator<ACesium3DTileset> It(World); It; ++It)
		{
			if (It->IsHidden() || It->ActorHasTag(TEXT("gt:brief-holo"))) { continue; }
			const int64 Asset = It->GetIonAssetID();
			if (Asset == 2275207 || It->ActorHasTag(TEXT("gt:tileset:google-picture-only"))) { return false; }
			if (!bBakedBuildings && (Asset == 96188 || It->ActorHasTag(TEXT("gt:tileset:osm-buildings-picture-only")))) { return false; }
		}
		return true;
	}

	/** -GTPowerUpDemo tries one of each kind 35 m apart ahead of the start, with the same clearance as normal placements. */
	std::vector<GTArcade::PowerUps::FPickup> GTPickupsFor(const FGTMissionSpec& Spec, const FGTHeightGrid& Surface)
	{
		using namespace GTArcade::PowerUps;
		if (FParse::Param(FCommandLine::Get(), TEXT("GTPowerUpDemo")))
		{
			double GroundM;
			if (!Surface.Sample(Spec.StartEastM, Spec.StartNorthM, GroundM) || !GT::IsFinite(GroundM)) { return {}; }
			const double Z = GroundM + (Spec.StartAglM > 0.0 ? Spec.StartAglM : 9.0);
			std::vector<FPickup> List;
			for (int32 K = 0; K < 4; ++K)
			{
				FPickup P;
				P.Kind = KindFor(K);
				const double D = 35.0 * (K + 1);
				const double Side = (K % 2 == 0 ? 5.0 : -5.0);
				P.CentreM = FGTVec3(Spec.StartEastM + std::sin(Spec.StartHeadingRadians) * D + std::cos(Spec.StartHeadingRadians) * Side, Spec.StartNorthM + std::cos(Spec.StartHeadingRadians) * D - std::sin(Spec.StartHeadingRadians) * Side, Z);
				if (TryPlace(P.CentreM, Surface)) { List.push_back(P); }
			}
			return List;
		}
		return Layout(Spec.Gates, Surface);
	}

	// First-person multirotor props (2026-11-30, BuildFpvProps / UpdateFpvProps): where the inner prop tips land, as fractions of the half-frame.
	TAutoConsoleVariable<float> CVarFpvPropEdgeX(TEXT("gt.Fpv.PropEdgeX"), 0.66f, TEXT("First-person multirotor props: inner tip at this fraction of the half-width from the centre (0.78 = near the edge)."));
	TAutoConsoleVariable<float> CVarFpvPropEdgeY(TEXT("gt.Fpv.PropEdgeY"), -0.80f, TEXT("First-person multirotor props: inner tip at this fraction of the half-height (negative = below the centre)."));
	TAutoConsoleVariable<float> CVarFpvPropTiltDeg(TEXT("gt.Fpv.PropTiltDeg"), 25.0f, TEXT("First-person multirotor props: the discs lean this many degrees toward the lens (front edge up)."));
	TAutoConsoleVariable<float> CVarFpvPropBlur(TEXT("gt.Fpv.PropBlur"), 0.30f, TEXT("First-person multirotor props: opacity of the dark motion-blur disc under each spinning prop (0 = none)."));
	TAutoConsoleVariable<float> CVarFpvPropDepthCm(TEXT("gt.Fpv.PropDepthCm"), 16.0f, TEXT("First-person multirotor props: extra distance in front of the lens, cm (the near clip plane is 10 cm)."));
}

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
	AircraftVisual->EnableFlightRim();
	HyperFx = CreateDefaultSubobject<UGTHypersonicFxComponent>(TEXT("HyperFx"));   // ANTIPODE hypersonic effects (builds nothing for other aircraft)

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
		const bool bJet = Id == EGTAircraftId::Halcyon || Id == EGTAircraftId::Nightjar;   // the two jets share the large stand-in (only seen if the authored model is missing)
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
		const bool bMoth = Id == EGTAircraftId::Moth || Id == EGTAircraftId::Wren;   // the two small quads share the small stand-in (only seen if the authored model is missing)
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
	// [Gemini GEM-FLIGHT] Ensure AircraftVisual ticks after the pawn so control surfaces and afterburner have zero 1-frame lag.
	if (AircraftVisual)
	{
		AircraftVisual->AddTickPrerequisiteActor(this);
	}
	Settings = GTGreyboxReadSettings();
	TintStandIn();
	LoadMission(Settings.Aircraft, Settings.MissionId);
}

void AGTGreyboxPawn::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	// [Gemini GEM-FLIGHT] Clean up spawned gate rings actor when the pawn leaves the world.
	if (GateRings)
	{
		GateRings->Destroy();
		GateRings = nullptr;
	}
	Super::EndPlay(EndPlayReason);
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
	GTArcade::GateSize::LoadEnabled() = GTArcadeCabinetProfileOn();   // ARCADE gate size (Arcade/GTArcadeGateSize.h): the loader applies it only for the cabinet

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
	// ARCADE guest aircraft (Arcade/GTArcadeGuest.h): WREN has no mission of its own, so asked for by name alone it loads its host mission ...
	const std::string MissionUtf8 = GTArcade::MissionIdToLoad(AircraftUtf8, std::string(TCHAR_TO_UTF8(*MissionId)));
	if (!GTLoadGreyboxMission(JsonUtf8, Reader, AircraftUtf8, MissionUtf8, *Loaded, Error, !Settings.bPreferSynthetic))
	{
		StatusMessage = FString::Printf(TEXT("Mission not loaded: %s"), UTF8_TO_TCHAR(Error.c_str()));
		UE_LOG(LogGroundTruth, Error, TEXT("Greybox: %s"), *StatusMessage);
		return false;
	}
	// ... and on its host mission the flight is the guest's: everything below (the model, the camera, the flight model, the HUD, the sound) follows Spec.Aircraft.
	if (GTArcade::ApplyGuestAircraft(AircraftUtf8, Loaded->MissionId, Loaded->Spec.Aircraft, Loaded->AircraftTuning, Loaded->bHasAircraftTuning))
	{
		UE_LOG(LogGroundTruth, Log, TEXT("Greybox: %s flies mission %s as a guest aircraft (Arcade/GTArcadeGuest.h)."), UTF8_TO_TCHAR(GTAircraftName(Loaded->Spec.Aircraft)), UTF8_TO_TCHAR(Loaded->MissionId.c_str()));
	}

	Mission = Loaded;
	AdoptMission();
	return true;
}

// ARCADE Free Fly (Arcade/GTArcadeFreeFlyMission.h): a mission built in memory (a preset place and a chosen aircraft) instead of one read from missions.json.
bool AGTGreyboxPawn::LoadBuiltMission(const TSharedRef<FGTGreyboxMission>& Built)
{
	// Stop using the old rasters before they go away (as LoadMission).
	Run = FGTFlightRun();
	if (GateRings) { GateRings->Destroy(); GateRings = nullptr; }
	GroundQuery.Reset();
	FloorQuery.Reset();
	Mission.Reset();
	Settings = GTGreyboxReadSettings();
	Mission = Built;
	AdoptMission();
	return true;
}

void AGTGreyboxPawn::AdoptMission()
{
	StatusMessage.Reset();
	GroundQuery = MakeUnique<FGTGridGroundQuery>(&Mission->Ground);
	FloorQuery = MakeUnique<FGTGridFloorQuery>(&Mission->Floor);
	Mapper.Initialize(GetWorld(), *Mission, Settings.SnapGeoreferenceKm);
	MapperDescription = Mapper.Describe();
	if (UWorld* LookWorld = GetWorld())
	{
		if (UGTFlyLookSubsystem* Look = LookWorld->GetSubsystem<UGTFlyLookSubsystem>())
		{
			const FGTMissionLighting& Li = Mission->Lighting;
			Look->ApplyMission(UTF8_TO_TCHAR(Mission->MissionId.c_str()), Li.bPresent, Li.TimeZone, Li.SolarTime, Li.Day, Li.Month, Li.Year, Li.bUseDaylightSaving, Li.CloudBottomKm, Li.CloudHeightKm);
			// WINDOWS-FIX 2026-11-29: the fog's reference height (lighting.fog_ref_height_m) in Unreal world Z, found where the goal stands on the globe (see SetFogReference).
			const bool bFogRef = Li.bPresent && Li.bHasFogRef;
			Look->SetFogReference(bFogRef, bFogRef ? Mapper.CoreToWorld(FGTVec3(Mission->Spec.GoalEastM, Mission->Spec.GoalNorthM, Li.FogRefHeightM)).Z : 0.0);
		}
	}
	ApplyStandIn(Mission->Spec.Aircraft);
	AircraftVisual->SetAircraft(Mission->Spec.Aircraft);
	if (AircraftVisual->IsAuthoredModelActive()) { for (UStaticMeshComponent* Part : Parts) { Part->SetVisibility(false); } }
	BuildFpvProps();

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
	if (VersusGateLimit > 0 && Spec.Gates.size() > static_cast<size_t>(VersusGateLimit)) { Spec.Gates.resize(static_cast<size_t>(VersusGateLimit)); }   // ARCADE Versus: the race is cut to about two minutes
	Spec.bTerrainAssist = Settings.bAssist;
	Spec.AssistMode = Settings.AssistMode;
	Spec.bCrashOnImpact = Settings.bCrash && !Spec.bFreeFly;   // ARCADE Free Fly: nothing ends the flight; the ground bounces (the older arcade contact)
	Spec.bLightPullUp = Settings.bPullUp;
	Spec.bSkim = GTArcadeCabinetProfileOn() && !Spec.bFreeFly;   // ARCADE terrain skim (Arcade/GTArcadeSkim.h): never in Free Fly, never in the booth
	Spec.BoostSecondsOverride = Settings.BoostSeconds;
	// Baked ground is the gameplay surface, including OSM rooftops in Manhattan. The radar floor is not geometry.
	Spec.PowerUps.clear();
	if (GTArcadeCabinetProfileOn() && !Spec.bFreeFly && Settings.bGates && Settings.bGateRings
		&& GTPickupSurfaceCovered(GetWorld(), Mission->MissionId))
	{
		Spec.PowerUps = GTPickupsFor(Spec, Mission->Ground);
	}
	Spec.BoostRefillSecondsOverride = Settings.BoostRefillSeconds;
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
	Run.Start(Spec, GroundQuery.Get(), Settings.bRadarRules ? FloorQuery.Get() : nullptr, RunCounter, false, Mission->GetSpecOverride());
	{
		double StartAltFt = 0.0;   // debug: -GTStartAltFt=<feet> lifts the jet there at the start (ANTIPODE stills at 60k, 120k, 150k, 250k ft)
		if (FParse::Value(FCommandLine::Get(), TEXT("GTStartAltFt="), StartAltFt) && StartAltFt > 0.0) { Run.DebugRaiseTo(StartAltFt / GTArcade::kFeetPerMetre); }
	}   // gt.Flow.RadarRules=0: no floor, so never seen or locked
	UE_LOG(LogGroundTruth, Log, TEXT("Greybox: run %u on %s: height assist %s (gt.Flight.Assist), crashes %s (gt.Flight.Crash, hull %.1f m), %d gates, cruise %.0f m/s."), RunCounter, UTF8_TO_TCHAR(Spec.MissionId.c_str()),
		UTF8_TO_TCHAR(GTAssistModeName(Run.GetAssistMode())), Settings.bCrash ? TEXT("on") : TEXT("off"), Run.GetSpec().GetHullRadiusM(), static_cast<int32>(Spec.Gates.size()), Run.GetSpec().CruiseSpeedMps);
	bCrashFxSpawned = false;
	ApplyAircraftVisibility();
	if (GateRings)
	{
		GateRings->SetGatesDrawn(Settings.bGateRings && !Spec.Gates.empty());   // the finale dome stays
		GateRings->BuildPickups(Run.GetPickups(), Mapper);
	}
	const double Heading = Spec.StartHeadingRadians;
	ChaseCamera.Reset(GTChaseCameraSettingsFor(Spec.Aircraft), Run.GetPositionM(), FGTVec3(std::sin(Heading), std::cos(Heading), 0.0));
	FpvPose = ChaseCamera.UpdateFirstPerson(0.0, Run.GetPositionM(), FGTVec3(), FGTVec3(std::sin(Heading), std::cos(Heading), 0.0), FGTVec3::Up(), Heading, Run.GetSpec().IsFixedWing(), false, 0.0, 0.0, 0.0);
	HeldInput = FGTPilotInput();
	FlightMapper.Reset();
}

void AGTGreyboxPawn::SampleInput(const APlayerController* InController, float DeltaSeconds, bool bFixedWing)
{
	if (!InController)
	{
		HeldInput = FGTPilotInput();
		FlightMapper.Reset();
		return;
	}
	// One input layer for gamepad and keyboard (Flow/GTInputLayer.h): the same mapping the tests check.
	FGTRawInput Raw;
	GTFillRawInput(InController, Raw);
	// [Gemini GEM-FLIGHT] Apply gt.Input.InvertPitch dynamically each frame (fixed-wing gamepad LS-Y only).
	FlightMapper.bInvertPitch = GTInputInvertPitch();
	{
		// Player settings (the menu: Tab or Start): keyboard pitch, look stick, dead zone and response curve.
		const FGTPlayerSettings& Player = GTPlayerSettings();
		FlightMapper.bInvertKeyPitch = Player.bInvertKeyPitch;   // booth only
		FlightMapper.bArcadeTuning = GTArcadeCabinetProfileOn();   // ARCADE: ease-in, auto-level, coordinated yaw (Arcade/GTArcadeStickTuning.h)
		FlightMapper.bInvertLookY = Player.bInvertLookY;
		FlightMapper.DeadZone = Player.StickDeadZone;
		FlightMapper.Expo = Player.StickResponse;
	}
	HeldInput = FlightMapper.Update(Raw, bFixedWing, DeltaSeconds);
	// Once a second while flying with a stick or trigger off centre: the raw pad values and what the input layer made of them, so a playtest log
	// shows at once whether the pad reaches the game (a pad that steers but does not climb would show LY stuck at 0 here). Log only, never on screen.
	InputLogSeconds += DeltaSeconds;
	const bool bAnalog = FMath::Abs(Raw.LeftX) > 0.05f || FMath::Abs(Raw.LeftY) > 0.05f || FMath::Abs(Raw.RightX) > 0.05f || FMath::Abs(Raw.RightY) > 0.05f || Raw.LeftTrigger > 0.05f || Raw.RightTrigger > 0.05f;
	if (bAnalog && InputLogSeconds >= 1.0f)
	{
		InputLogSeconds = 0.0f;
		UE_LOG(LogGroundTruth, Log, TEXT("GTINPUT pad LX %+.2f LY %+.2f RX %+.2f RY %+.2f LT %.2f RT %.2f -> steer %+.2f climb %+.2f yaw %+.2f throttle %+.2f; speed %.1f m/s (fraction %.2f)"),
			Raw.LeftX, Raw.LeftY, Raw.RightX, Raw.RightY, Raw.LeftTrigger, Raw.RightTrigger, HeldInput.Right, HeldInput.Climb, HeldInput.Yaw, HeldInput.Forward, Run.GetSpeedMps(), Run.GetSpeedFraction());
	}
}

void AGTGreyboxPawn::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	const float Dt = FMath::Clamp(DeltaSeconds, 0.0f, GTGBMaxFrameSeconds);
	const APlayerController* PlayerCtrl = Cast<APlayerController>(GetController());

	if (bExternalFlow)
	{
		// The flow director decides when the core runs; the pawn only flies, draws and places the camera.
		if (Mission.IsValid() && bFlightActive && Run.IsRunning())
		{
			const FGTVec3 FrameStart = Run.GetPositionM();   // ARCADE Free Fly: the swept collision check below starts here
			if (ScriptedInput)
			{
				Run.Advance(Dt, *ScriptedInput);
			}
			else
			{
				SampleInput(PlayerCtrl, Dt, GTGetAircraftSpec(Mission->Spec.Aircraft).IsFixedWing());
				HeldSource.Input = HeldInput;
				FGTWallAssistSource Assisted(HeldSource, WallAssist);       // a no-op without a corridor
				Run.Advance(Dt, Assisted);
			}
			CheckFreeFlyCollision(FrameStart);
			CheckCrash();
		}
		UpdateVisuals(Dt);
		return;
	}

	if (Mission.IsValid())
	{
		bool bConfirm = false;
		if (PlayerCtrl)
		{
			bConfirm = GTGBConfirmPressed(PlayerCtrl);
			if (PlayerCtrl->WasInputKeyJustPressed(EKeys::Gamepad_FaceButton_Top) || PlayerCtrl->WasInputKeyJustPressed(EKeys::V))
			{
				ToggleFirstPerson();
			}
			if (Flow.GetPhase() != EGTGreyboxPhase::Flying)
			{
				// Aircraft selection: 1, 2, 3 or the D-pad (LANTERN, PETREL, HALCYON in that order).
				if (PlayerCtrl->WasInputKeyJustPressed(EKeys::One)) { SelectAircraft(EGTAircraftId::Lantern); }
				else if (PlayerCtrl->WasInputKeyJustPressed(EKeys::Two)) { SelectAircraft(EGTAircraftId::Petrel); }
				else if (PlayerCtrl->WasInputKeyJustPressed(EKeys::Three)) { SelectAircraft(EGTAircraftId::Halcyon); }
				else if (PlayerCtrl->WasInputKeyJustPressed(EKeys::Gamepad_DPad_Left) || PlayerCtrl->WasInputKeyJustPressed(EKeys::Gamepad_DPad_Right))
				{
					const bool bRight = PlayerCtrl->WasInputKeyJustPressed(EKeys::Gamepad_DPad_Right);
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
				SampleInput(PlayerCtrl, Dt, GTGetAircraftSpec(Mission->Spec.Aircraft).IsFixedWing());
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

void AGTGreyboxPawn::SetFreeFlyCollision(bool bOn, bool bBuildings)
{
	if (!bOn)
	{
		if (FreeFlyObstacles.IsValid()) { FreeFlyObstacles->Disable(); }
		return;
	}
	if (!FreeFlyObstacles.IsValid()) { FreeFlyObstacles = MakeUnique<FGTFreeFlyObstacles>(); }
	FreeFlyObstacles->Enable(GetWorld(), &Mapper, this, bBuildings);
}

TOptional<float> AGTGreyboxPawn::FreeFlyCopterSpawnLoadProgress() const
{
	return FreeFlyObstacles ? FreeFlyObstacles->CopterSpawnLoadProgress() : TOptional<float>();
}

bool AGTGreyboxPawn::ResolveFreeFlyCopterStart(double FallbackHeightM)
{
	check(Mission.IsValid() && Mission->Spec.bFreeFly && !Run.GetSpec().IsFixedWing());
	if (FreeFlyObstacles && FreeFlyObstacles->IsCopterSpawnClear(Run.GetPositionM(), Mission->Spec.StartHeadingRadians, Run.GetSpec().GetHullRadiusM(), FallbackHeightM))
	{
		return true;
	}
	Mission->Spec.StartAglM = FallbackHeightM - Mission->WorldFrame.GetHeightM();
	ResetRun();   // the fallback is also the start used by Restart
	return false;
}

void AGTGreyboxPawn::CheckFreeFlyCollision(const FGTVec3& FrameStart)
{
	if (!FreeFlyObstacles.IsValid() || !FreeFlyObstacles->IsEnabled() || !Mission.IsValid() || !Mission->Spec.bFreeFly || !Run.IsRunning()) { return; }
	const FGTVec3 FrameEnd = Run.GetPositionM();
	// Any speed: a slow quad that creeps into a wall crashes too, it never passes through.
	const GTArcade::FFCollision::FDecision D = GTArcade::FFCollision::Evaluate(*FreeFlyObstacles, FrameStart, FrameEnd, Run.GetSpec().GetHullRadiusM(), Run.GetElapsedSeconds(), 1.0e9, 0.0);
	if (D.bCrash)
	{
		UE_LOG(LogGroundTruth, Display, TEXT("GTFFCOLLISION crash: %s at %.1f s, speed %.1f m/s."), D.bWall ? TEXT("side") : TEXT("surface"), Run.GetElapsedSeconds(), Run.GetVelocityMps().Size());
		Run.ExternalCrash(D.Point, D.bWall);
	}
}

void AGTGreyboxPawn::CheckCrash()
{
	if (bVersusWinner || bCrashFxSpawned || (Run.GetOutcome() != EGTRunOutcome::Crashed && !Run.IsDowned())) { return; }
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
	ApplyAircraftVisibility();
	UE_LOG(LogGroundTruth, Display, TEXT("GTCRASH %s at %.1f s: east %.1f north %.1f altitude %.1f m (%.1f m above ground), %.1f m/s, gates %d of %d"), Hit.bWall ? TEXT("wall") : TEXT("terrain"),
		Hit.TimeSeconds, Hit.EastM, Hit.NorthM, Hit.AltitudeM, Hit.AglM, Hit.SpeedMps, Run.GetGateTracker().Passed, Run.GetGateTracker().GetTotal());
}

void AGTGreyboxPawn::ResetRun()
{
	PrepareRun();
	bFlightActive = false;
	bVersusWinner = false;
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
	const bool bDrawGates = !Run.GetGates().empty();
	const bool bDrawFinale = Mission->Spec.GoalRadiusM > 1.0 && GroundQuery.IsValid();   // the goal circle ends the run, then the target scan starts
	if (!bDrawGates && !bDrawFinale) { return; }
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	GateRings = GetWorld()->SpawnActor<AGTGateRingsActor>(AGTGateRingsActor::StaticClass(), FTransform::Identity, Params);
	if (!GateRings) { return; }
	GateRings->SetFinaleSuppressed(bFinaleSuppressed);
	GateRings->SetChevronTrail(GTArcade::kModeSelect && GTArcade::IsEasyAircraft(Mission->Spec.Aircraft) && !FParse::Param(FCommandLine::Get(), TEXT("GTNoChevrons")));   // ARCADE, EASY missions only
	if (bDrawGates)
	{
		GateRings->Build(Run.GetGates(), Mapper);
		GateRings->BuildPickups(Run.GetPickups(), Mapper);
	}
	if (bDrawFinale)
	{
		double GoalGroundM = 0.0;
		if (GroundQuery->GetGroundHeightM(Mission->Spec.GoalEastM, Mission->Spec.GoalNorthM, GoalGroundM))
		{
			const FGTMissionSpec& Spec = Mission->Spec;
			// A scan target that is a real building (splat_targets.json "scene_target", Glass Canyon) is flown up to at a high flight level: the way in is a portal in the air at
			// that level, not a dome on the street (Jake 2026-12-02: it read as "go down to the ground"). Everything else keeps the green dome.
			const bool bAerial = AGTSplatTargetActor::LoadIsSceneTarget(FString(UTF8_TO_TCHAR(Spec.MissionId.c_str())));
			if (bAerial)
			{
				// Height: the last gate's (the line the player has just flown), else the start height above the goal's ground. Direction: the last leg of the route.
				const double FlightZ = !Spec.Gates.empty() ? Spec.Gates.back().CentreM.Z : GoalGroundM + (Spec.StartAglM > 0.0 ? Spec.StartAglM : 100.0);
				FGTVec3 Approach(0.0, 1.0, 0.0);
				for (int32 I = static_cast<int32>(Spec.Route.size()) - 2; I >= 0; --I)
				{
					const FGTVec3 Leg(Spec.GoalEastM - Spec.Route[static_cast<size_t>(I)].EastM, Spec.GoalNorthM - Spec.Route[static_cast<size_t>(I)].NorthM, 0.0);
					if (Leg.Size() > 8.0) { Approach = Leg; break; }   // far enough back that the direction is not noise
				}
				GateRings->BuildFinaleAerial(FGTVec3(Spec.GoalEastM, Spec.GoalNorthM, FlightZ), Approach, Spec.GoalRadiusM, Mapper);
			}
			else
			{
				GateRings->BuildFinale(FGTVec3(Spec.GoalEastM, Spec.GoalNorthM, GoalGroundM), Spec.GoalRadiusM, Mapper);
			}
		}
	}
}

void AGTGreyboxPawn::SetVersusGateLimit(int32 Max)
{
	if (VersusGateLimit == Max) { return; }
	VersusGateLimit = Max;
	if (Mission.IsValid() && !bFlightActive) { PrepareRun(); }
	if (Mission.IsValid()) { RebuildGateRings(); }
}

void AGTGreyboxPawn::SetFinaleSuppressed(bool bSuppressed)
{
	bFinaleSuppressed = bSuppressed;
	if (GateRings) { GateRings->SetFinaleSuppressed(bSuppressed); }
}

void AGTGreyboxPawn::UpdateVisuals(float DeltaSeconds)
{
	if (!Mission.IsValid()) { return; }
	if (GateRings) { GateRings->ApplyStates(Run.GetGateTracker().GetStates()); GateRings->ApplyPickups(Run.GetPowerUps()); }
	const FGTVec3 Position = Run.GetRenderPosition();
	// The aircraft model and the chase camera roll with the turn, a little MORE than the flight model banks (FGTChaseCameraSettings::VisualRollScale): presentation only.
	const FGTChaseCameraSettings& CameraSettings = ChaseCamera.Settings;
	const FGTQuat TrueAttitude = Run.GetRenderAttitude();
	const FGTQuat Attitude = GTVisualAttitude(TrueAttitude, CameraSettings);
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
	// Boost presentation state: the run's meter, or gt.Boost.Preview (captures only; visuals, never the flight).
	const FGTBoostState LookBoost = FGTBoostLook::WithPreview(Run.GetBoost());
	AircraftVisual->SetBoostAmount(bFlying && !bHasCinematicPose ? static_cast<float>(LookBoost.Intensity) : 0.f);   // HALCYON afterburner (2026-11-28)
	// Control surfaces (2026-11-28): the player's stick plus the model's own body rates (so autopilot and attract runs move them too). Presentation only.
	{
		double RollRate = 0.0, PitchRate = 0.0, YawRate = 0.0;
		if (bHaveLastVisualRotation && DeltaSeconds > 1.0e-4f)
		{
			FQuat Delta = LastVisualRotation.Inverse() * Rotation;
			if (Delta.W < 0.0) { Delta = FQuat(-Delta.X, -Delta.Y, -Delta.Z, -Delta.W); }
			FVector Axis;
			double Angle = 0.0;
			Delta.ToAxisAndAngle(Axis, Angle);
			if (Angle < 0.5)   // a larger step is a teleport or a respawn, not a turn
			{
				const FVector Omega = Axis * (Angle / DeltaSeconds);
				RollRate = -Omega.X;
				PitchRate = -Omega.Y;
				YawRate = Omega.Z;
			}
		}
		LastVisualRotation = Rotation;
		bHaveLastVisualRotation = true;
		const bool bStick = bFlying && !bHasCinematicPose && !ScriptedInput;
		AircraftVisual->SetSurfaceDemand(bFlying && !bHasCinematicPose
			? GTSurfaceDemandFrom(bStick ? HeldInput.Climb : 0.0, bStick ? HeldInput.Right : 0.0, bStick ? HeldInput.Yaw : 0.0, PitchRate, RollRate, YawRate)
			: FGTSurfaceDemand());
	}
	// The chase camera is updated every frame, also while a cinematic pose is shown, so it is already behind the aircraft when the LAUNCH beat hands over to it
	// (the director blends the Brief camera to GetChasePose and the flight then starts without a camera jump).
	// [Gemini GEM-FLIGHT] Pass G-load for Ace Combat camera pullback, and clamp orbited camera XY against terrain so canyon walls never clip the view.
	const bool bLookAround = bFlying && !bHasCinematicPose && !ScriptedInput;
	const bool bWing = Run.GetSpec().IsFixedWing();
	const double HeadRad = Run.GetHeadingRadians();
	const FGTVec3 CamForward = bWing ? Forward : FGTVec3(std::sin(HeadRad), std::cos(HeadRad), 0.0);
	const double LookInputX = bLookAround ? FMath::Clamp(HeldInput.LookX + BallLookX, -1.0, 1.0) : 0.0;   // the stick's look plus the trackball's gimbal (ARCADE, 0 elsewhere)
	const double LookInputY = bLookAround ? FMath::Clamp(HeldInput.LookY + BallLookY, -1.0, 1.0) : 0.0;
	ChasePose = ChaseCamera.Update(DeltaSeconds, Position, Velocity, CamForward, Up, bGround, GroundM, LookInputX, LookInputY, Run.GetLoadFactor());
	FpvPose = ChaseCamera.UpdateFirstPerson(DeltaSeconds, Position, Velocity, TrueAttitude.GetForwardVector(), TrueAttitude.GetUpVector(), HeadRad, bWing, bGround, GroundM, LookInputX, LookInputY);
	if (!bFirstPerson && GroundQuery.IsValid() && ChaseCamera.GetOrbitAmount() > 0.05)
	{
		double OrbitGroundM = 0.0;
		if (GroundQuery->GetGroundHeightM(ChasePose.PositionM.X, ChasePose.PositionM.Y, OrbitGroundM))
		{
			ChaseCamera.ClampPoseToGround(ChasePose, Position, OrbitGroundM);
		}
	}
	FGTChaseCameraPose Pose = bHasCinematicPose ? CinematicPose : (bFirstPerson ? FpvPose : ChasePose);
	// ANTIPODE hypersonic look (2026-12-08): Mach, boost, G and height drive the smoothed effect intensities; the camera surges back, breathes and buffets while the Mach climbs.
	{
		const bool bAntipode = Mission->Spec.Aircraft == EGTAircraftId::Nightjar;
		if (HyperFx) { HyperFx->Sync(AircraftVisual, bAntipode); }
		GTArcade::FHyperInput HI;
		HI.Dt = DeltaSeconds;
		HI.bActive = bAntipode && bFlying && !bHasCinematicPose;
		HI.Mach = GTArcade::MachNumber(Velocity.Size(), Position.Z);
		HI.Boost = LookBoost.Intensity;
		HI.Throttle = Run.GetThrustFraction();
		HI.GLoad = Run.GetLoadFactor();
		HI.AglM = bGround ? Position.Z - GroundM : -1.0;
		HyperDriver.Update(HI);
		const GTArcade::FHyperOutput& HO = HyperDriver.Get();
		AircraftVisual->SetEngineMode(static_cast<float>(HO.EngineMode));
		AircraftVisual->SetSurfaceFx(static_cast<float>(HO.SurfaceAuthority), static_cast<float>(HO.FlutterDeg), static_cast<float>(HO.RudderToeOutDeg));
		if (HO.bActive && !bHasCinematicPose && !bFirstPerson)
		{
			const FGTVec3 CamRight = Pose.ForwardDir.Cross(Pose.UpDir).GetSafeNormal();
			Pose.PositionM = Pose.PositionM - Pose.ForwardDir * HO.SurgeM + CamRight * HO.ShakeRightM + Pose.UpDir * HO.ShakeUpM;
			Pose.UpDir = Pose.UpDir + CamRight * (HO.ShakeRollDeg * (3.14159265 / 180.0));
			Pose.FovDegrees += HO.FovExtraDeg;
		}
	}
	LastCameraPose = Pose;
	FVector CameraLocation;
	FQuat CameraRotation;
	if (Pose.bTangentFrame) { Mapper.TangentFrameToWorld(Pose.PositionM, Pose.ForwardDir, Pose.UpDir, CameraLocation, CameraRotation); }
	else { Mapper.CoreFrameToWorld(Pose.PositionM, Pose.ForwardDir, Pose.UpDir, CameraLocation, CameraRotation); }
	{
		// Debug: -GTCloseCam=<metres> puts the camera that far from the airframe, up and to the right, looking at it (to inspect surface detail and glint in a still).
		static const double CloseM = []{ double V = 0.0; FParse::Value(FCommandLine::Get(), TEXT("GTCloseCam="), V); return V; }();
		if (CloseM > 0.1 && AircraftVisual)
		{
			const FVector Target = AircraftVisual->GetComponentLocation();
			const FVector Off = CameraRotation.RotateVector(FVector(-0.8, 0.55, 0.45)) * (CloseM * 100.0);
			CameraLocation = Target + Off;
			CameraRotation = (Target - CameraLocation).Rotation().Quaternion();
		}
	}
	Camera->SetWorldLocationAndRotation(CameraLocation, CameraRotation);
	Camera->SetFieldOfView(static_cast<float>(SplitAspect > 0.0 ? GTArcade::Versus::SplitHorizontalFov(Pose.FovDegrees, SplitAspect) : Pose.FovDegrees));
	if (HyperFx && HyperFx->IsBound())
	{
		UGTHypersonicFxComponent::FFrame HF;
		HF.Dt = DeltaSeconds;
		HF.CameraWorld = CameraLocation;
		HF.AltitudeM = Position.Z;
		{
			FVector UpLocation;
			FQuat UpRotation;
			Mapper.CoreFrameToWorld(Position, Forward, Up, UpLocation, UpRotation);
			HF.WorldUp = UpRotation.GetUpVector();
		}
		if (bGround)
		{
			FQuat GroundRotation;
			Mapper.CoreFrameToWorld(FGTVec3(Position.X, Position.Y, GroundM), Forward, Up, HF.GroundWorld, GroundRotation);
			HF.bGround = true;
		}
		HyperFx->Update(HyperDriver.Get(), HF);
	}
	// Boost feel (2026-11-28): FOV kick, shake and post-process on top of the chase pose; eases out under a cinematic pose.
	BoostLook.Update(DeltaSeconds, LookBoost, bFlying && !bHasCinematicPose);
	BoostLook.Apply(Camera);
	UpdateFpvProps();
}

void AGTGreyboxPawn::BuildFpvProps()
{
	for (UStaticMeshComponent* Old : FpvProps) { if (Old) { Old->DestroyComponent(); } }
	for (UGTCueMeshComponent* Old : FpvBlur) { if (Old) { Old->DestroyComponent(); } }
	FpvProps.Reset();
	FpvBlur.Reset();
	FpvPropInfo.Reset();
	if (!Mission.IsValid() || !AircraftVisual || !Camera || !AircraftVisual->IsAuthoredModelActive()) { return; }
	if (GTGetAircraftSpec(Mission->Spec.Aircraft).IsFixedWing()) { return; }
	// The front pair: the rotors furthest forward (largest X), the leftmost and the rightmost of them.
	struct FCand { int32 Index; FVector Hub; };
	TArray<FCand> Cands;
	double FrontX = -1.0e9;
	for (int32 I = 0; I < AircraftVisual->GetRotorCount(); ++I)
	{
		UStaticMesh* Mesh = nullptr; FVector Hub, Scale; FQuat Basis; double Spin = 1.0, Radius = 0.0; TArray<UMaterialInterface*> Mats;
		if (!AircraftVisual->GetRotorInfo(I, Mesh, Hub, Basis, Spin, Scale, Radius, Mats)) { continue; }
		Cands.Add({I, Hub});
		FrontX = FMath::Max(FrontX, Hub.X);
	}
	int32 Left = INDEX_NONE, Right = INDEX_NONE;
	for (int32 K = 0; K < Cands.Num(); ++K)
	{
		const FVector& Hub = Cands[K].Hub;
		if (Hub.X < FrontX - 5.0) { continue; }
		if (Hub.Y < 0.0 && (Left == INDEX_NONE || Hub.Y < Cands[Left].Hub.Y)) { Left = K; }
		if (Hub.Y > 0.0 && (Right == INDEX_NONE || Hub.Y > Cands[Right].Hub.Y)) { Right = K; }
	}
	for (const int32 Pick : { Left, Right })
	{
		if (Pick == INDEX_NONE) { continue; }
		UStaticMesh* Mesh = nullptr; FVector Hub, Scale; FQuat Basis; double Spin = 1.0, Radius = 0.0; TArray<UMaterialInterface*> Mats;
		if (!AircraftVisual->GetRotorInfo(Cands[Pick].Index, Mesh, Hub, Basis, Spin, Scale, Radius, Mats)) { continue; }
		UStaticMeshComponent* Copy = NewObject<UStaticMeshComponent>(this, NAME_None, RF_Transient);
		Copy->SetMobility(EComponentMobility::Movable);
		Copy->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Copy->SetGenerateOverlapEvents(false);
		Copy->SetCanEverAffectNavigation(false);
		Copy->SetCastShadow(false);   // the real model is hidden in first person; a prop shadow under the camera would float on the ground
		Copy->SetStaticMesh(Mesh);
		for (int32 Slot = 0; Slot < Mats.Num(); ++Slot) { if (Mats[Slot]) { Copy->SetMaterial(Slot, Mats[Slot]); } }
		Copy->SetupAttachment(Camera);
		Copy->SetRelativeScale3D(Scale);
		Copy->SetHiddenInGame(true);
		Copy->RegisterComponent();
		FpvProps.Add(Copy);
		// The spinning blades are often turned away from the frame edge in any one frame, so a dark translucent disc (the motion blur a camera
		// sees on a running prop) keeps the prop readable at the edge. A child of the copy, in the copy's local frame (the mesh's own units).
		if (UMaterialInterface* CueBase = UGTCueMeshComponent::LoadCueMaterial())
		{
			const float BlurAlpha = FMath::Clamp(CVarFpvPropBlur.GetValueOnGameThread(), 0.0f, 1.0f);
			UGTCueMeshComponent* Blur = NewObject<UGTCueMeshComponent>(this, NAME_None, RF_Transient);
			UMaterialInstanceDynamic* BlurMat = UMaterialInstanceDynamic::Create(CueBase, this);
			BlurMat->SetScalarParameterValue(TEXT("GridStrength"), 0.0f);
			BlurMat->SetScalarParameterValue(TEXT("FadeDistance"), 1.0f);
			BlurMat->SetScalarParameterValue(TEXT("Boost"), 1.0f);
			Blur->SetCueMaterial(BlurMat);
			Blur->SetupAttachment(Copy);
			Blur->SetHiddenInGame(true);
			Blur->RegisterComponent();
			const float LocalR = static_cast<float>(Radius / FMath::Max(0.01, Scale.X));
			const FVector3f LocalCentre(Mesh->GetBounds().Origin);
			TArray<FGTCueVertex> V;
			TArray<uint32> Tri;
			constexpr int32 Segs = 48;
			const FColor Dark(18, 20, 22, 255);
			auto Ring = [&](float RFrac, float Alpha)
			{
				const int32 Base = V.Num();
				for (int32 S = 0; S < Segs; ++S)
				{
					const float A = 2.0f * PI * static_cast<float>(S) / static_cast<float>(Segs);
					FGTCueVertex Vx;
					Vx.Position = FVector3f(LocalCentre.X + FMath::Cos(A) * LocalR * RFrac, LocalCentre.Y + FMath::Sin(A) * LocalR * RFrac, LocalCentre.Z - 0.5f);
					Vx.Color = FColor(Dark.R, Dark.G, Dark.B, static_cast<uint8>(FMath::Clamp(Alpha, 0.0f, 1.0f) * 255.0f));
					V.Add(Vx);
				}
				return Base;
			};
			const int32 R0 = Ring(0.10f, BlurAlpha * 0.45f);
			const int32 R1 = Ring(0.55f, BlurAlpha);
			const int32 R2 = Ring(0.85f, BlurAlpha * 0.55f);
			const int32 R3 = Ring(1.00f, 0.0f);   // fades out toward the tips, so the far rim never draws a line across the view
			for (const TPair<int32, int32> Band : { TPair<int32, int32>(R0, R1), TPair<int32, int32>(R1, R2), TPair<int32, int32>(R2, R3) })
			{
				for (int32 S = 0; S < Segs; ++S)
				{
					const uint32 A0 = Band.Key + S, A1 = Band.Key + (S + 1) % Segs, B0 = Band.Value + S, B1 = Band.Value + (S + 1) % Segs;
					Tri.Append({A0, B0, B1, A0, B1, A1});
				}
			}
			Blur->SetMesh(MoveTemp(V), MoveTemp(Tri));
			FpvBlur.Add(Blur);
		}
		FFpvProp Info;
		Info.Rotor = Cands[Pick].Index;
		Info.Side = Hub.Y < 0.0 ? -1.0f : 1.0f;
		Info.RadiusCm = FMath::Max(5.0, Radius);
		Info.Basis = Basis;
		const FVector MeshCentre = Mesh->GetBounds().Origin;   // the prop mesh pivot sits below the blades: aim and blur around the bounds centre
		Info.CentreCm = MeshCentre * Scale;
		FpvPropInfo.Add(Info);
		UE_LOG(LogGroundTruth, Log, TEXT("Greybox: first-person prop %s from rotor %d (hub %.1f, %.1f, %.1f cm, radius %.1f cm, blade centre %.1f, %.1f, %.1f cm from the pivot)"),
			Info.Side < 0.0f ? TEXT("left") : TEXT("right"), Info.Rotor, Hub.X, Hub.Y, Hub.Z, Info.RadiusCm, Info.CentreCm.X, Info.CentreCm.Y, Info.CentreCm.Z);
	}
}

void AGTGreyboxPawn::UpdateFpvProps()
{
	if (FpvProps.Num() == 0 || !Camera) { return; }
	const bool bShow = bFirstPerson && !bHasCinematicPose && bFlowAircraftVisible && !bCrashFxSpawned;
	double Aspect = 16.0 / 9.0;
	if (UWorld* World = GetWorld())
	{
		if (UGameViewportClient* Gvc = World->GetGameViewport())
		{
			FVector2D Size(0.0, 0.0);
			Gvc->GetViewportSize(Size);
			if (Size.X > 1.0 && Size.Y > 1.0) { Aspect = Size.X / Size.Y; }
		}
	}
	const double TanH = FMath::Tan(FMath::DegreesToRadians(FMath::Clamp(static_cast<double>(Camera->FieldOfView), 30.0, 140.0) * 0.5));
	const double TanV = TanH / Aspect;
	const double EdgeX = CVarFpvPropEdgeX.GetValueOnGameThread();
	const double EdgeY = CVarFpvPropEdgeY.GetValueOnGameThread();
	const FQuat Tilt = FRotator(CVarFpvPropTiltDeg.GetValueOnGameThread(), 0.0f, 0.0f).Quaternion();   // front edge up: the disc leans toward the lens, as seen from an up-tilted FPV camera
	for (int32 I = 0; I < FpvProps.Num(); ++I)
	{
		UStaticMeshComponent* Copy = FpvProps[I];
		if (!Copy) { continue; }
		Copy->SetHiddenInGame(!bShow, true);   // the blur disc is a child
		if (!bShow) { continue; }
		const FFpvProp& Info = FpvPropInfo[I];
		// The disc centre sits just outside the frame: its inner tip (centre - radius, toward the middle) lands at EdgeX of the half-width and EdgeY of
		// the half-height, at a depth that keeps the visible tip well beyond the near clip plane.
		const double Depth = Info.RadiusCm * 0.9 + CVarFpvPropDepthCm.GetValueOnGameThread();
		const double SideCm = Info.Side * (EdgeX * TanH * Depth + Info.RadiusCm);
		const double UpCm = EdgeY * TanV * Depth;
		const double Angle = AircraftVisual ? AircraftVisual->GetPropAngleDegrees(Info.Rotor) : 0.0;
		const FQuat Rot = Tilt * Info.Basis * FQuat(FVector::UpVector, FMath::DegreesToRadians(Angle));
		Copy->SetRelativeRotation(Rot);
		Copy->SetRelativeLocation(FVector(Depth, SideCm, UpCm) - Rot.RotateVector(Info.CentreCm));   // the blade disc centre, not the mesh pivot, lands on the target
	}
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

void AGTGreyboxPawn::ApplyAircraftVisibility()
{
	const bool bShow = bFlowAircraftVisible && !bCrashFxSpawned && !bBlinkHidden && !(bFirstPerson && bFpvAllowsHide);
	if (AircraftVisual) { AircraftVisual->SetModelVisible(bShow); }
	for (UStaticMeshComponent* Part : Parts)
	{
		if (!Part) { continue; }
		Part->SetHiddenInGame(!bShow, false);
	}
}

double AGTGreyboxPawn::GetAircraftSizeM() const
{
	// ARCADE ghost intro framing: the longest side of the authored model's bounds (the cue meshes are effects, not the airframe); the crash hull gives a floor and a fallback.
	const double HullM = 2.0 * Run.GetSpec().GetHullRadiusM();
	FBox Box(ForceInit);
	TArray<USceneComponent*> Kids;
	if (AircraftVisual) { AircraftVisual->GetChildrenComponents(true, Kids); }
	for (USceneComponent* C : Kids)
	{
		const UPrimitiveComponent* Prim = Cast<UPrimitiveComponent>(C);
		if (!Prim || Prim->IsA<UGTCueMeshComponent>() || !Prim->IsRegistered()) { continue; }
		Box += Prim->Bounds.GetBox();
	}
	const double ModelM = Box.IsValid ? 0.01 * static_cast<double>(Box.GetSize().GetMax()) : 0.0;
	return FMath::Clamp(ModelM > 0.0 ? ModelM : 1.1 * HullM, 0.8 * HullM, 12.0 * HullM);
}

void AGTGreyboxPawn::SetAircraftVisible(bool bVisible)
{
	bFlowAircraftVisible = bVisible;
	ApplyAircraftVisibility();
}

void AGTGreyboxPawn::SetFirstPerson(bool bEnable)
{
	if (bFirstPerson == bEnable) { return; }
	bFirstPerson = bEnable;
	ApplyAircraftVisibility();
}

void AGTGreyboxPawn::ToggleFirstPerson()
{
	SetFirstPerson(!bFirstPerson);
}

void AGTGreyboxPawn::SetFpvAllowsHide(bool bAllows)
{
	if (bFpvAllowsHide == bAllows) { return; }
	bFpvAllowsHide = bAllows;
	ApplyAircraftVisibility();
}

void AGTGreyboxPawn::GetControlHints(FString& OutGamepad, FString& OutKeyboard) const
{
	const bool bFixedWing = Mission.IsValid() && GTGetAircraftSpec(Mission->Spec.Aircraft).IsFixedWing();
	// [Gemini GEM-FLIGHT / GEM-35] Gold-standard Xbox / Ace Combat 7 control layout (Flow/GTInputLayer.h) + Y/V 1st/3rd camera toggle.
	if (bFixedWing)
	{
		OutGamepad = TEXT("LS: steer & climb   RS: look around   LB/RB: rudder   RT: boost   LT: brake   Y: 1st/3rd view   A: launch, restart");
		OutKeyboard = TEXT("A/D or Left/Right: steer   W/S or Up/Down: climb / descend   IJKL: look around   Shift/E: boost   Ctrl/Q: brake   V: 1st/3rd view   Space/Enter: launch   Esc: quit (dev)");
	}
	else
	{
		OutGamepad = TEXT("LS: move & strafe   RS: turn & look   LB/RB: glance   RT: up   LT: down   Y: 1st/3rd view   A: launch, restart");
		OutKeyboard = TEXT("WASD or arrows: move & strafe   Q/E: turn   IJKL: look   Space/Shift: up   Ctrl: down   V: 1st/3rd view   Enter: launch   Esc: quit (dev)");
		if (Mission.IsValid() && GTGetAircraftSpec(Mission->Spec.Aircraft).HasMultirotorBoost())
		{
			OutGamepad += TEXT("   Hold X: boost");
			OutKeyboard += TEXT("   Hold X: boost");
		}
	}
}

void AGTGreyboxPawn::SetVersusWinner(bool bWon)
{
	bVersusWinner = bWon;
	if (bWon) { bCrashFxSpawned = false; bBlinkHidden = false; }
	ApplyAircraftVisibility();
}

void AGTGreyboxPawn::VersusRespawn(const FGTVec3& Pos, const FGTVec3& Forward, double SpeedMps)
{
	Run.Respawn(Pos, Forward, SpeedMps);
	bCrashFxSpawned = false;
	bBlinkHidden = false;
	if (Mission.IsValid()) { ChaseCamera.Reset(GTChaseCameraSettingsFor(Mission->Spec.Aircraft), Run.GetPositionM(), FGTVec3(Forward.X, Forward.Y, 0.0).GetSafeNormal(1.e-8, FGTVec3(0.0, 1.0, 0.0))); }
	ApplyAircraftVisibility();
}
