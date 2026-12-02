#include "Look/GTLoadingStillSubsystem.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Cameras/GTCinematicShots.h"
#include "Cesium3DTileset.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Flow/GTFlowDirector.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "GroundTruth.h"
#include "Greybox/GTGreyboxMission.h"
#include "Greybox/GTGreyboxPawn.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UObject/UObjectIterator.h"

namespace
{
	double GTStillValue(const TCHAR* Key, double Default)
	{
		double V = Default;
		FParse::Value(FCommandLine::Get(), Key, V);
		return V;
	}

	bool GTStillIsTerrainOwner(const AActor* Owner)
	{
		if (!Owner) { return false; }
		if (Owner->IsA<ACesium3DTileset>()) { return true; }
		// Glass Canyon (2026-11-29): the hand-built hero tower stands in a hole it clips out of the OSM buildings tileset, so it belongs to the picture (tag gt:hero, set by look_osm.py).
		if (Owner->ActorHasTag(TEXT("gt:hero"))) { return true; }
		const FString Name = Owner->GetClass()->GetName();
		return Name.Contains(TEXT("Sky")) || Name.Contains(TEXT("Fog")) || Name.Contains(TEXT("Atmosphere")) || Name.Contains(TEXT("Cloud"));
	}
}

bool UGTLoadingStillSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	FString Id;
	return Super::ShouldCreateSubsystem(Outer) && World && World->IsGameWorld() && !IsRunningCommandlet()
		&& FParse::Value(FCommandLine::Get(), TEXT("GTLoadingStill="), Id) && !Id.IsEmpty();
}

bool UGTLoadingStillSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId UGTLoadingStillSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UGTLoadingStillSubsystem, STATGROUP_Tickables);
}

void UGTLoadingStillSubsystem::Quit(const TCHAR* Why)
{
	UE_LOG(LogGroundTruth, Display, TEXT("GTLoadingStill: %s; quitting."), Why);
	Stage = EStage::Done;
	FPlatformMisc::RequestExit(false);
}

float UGTLoadingStillSubsystem::MinTilesetProgress(int32& OutCount) const
{
	float Min = 100.0f;
	OutCount = 0;
	for (TActorIterator<ACesium3DTileset> It(GetWorld()); It; ++It)
	{
		if (It->IsHidden() || !It->GetRootComponent() || !It->GetRootComponent()->IsVisible()) { continue; }
		++OutCount;
		Min = FMath::Min(Min, It->GetLoadProgress());
	}
	return Min;
}

void UGTLoadingStillSubsystem::HideEverythingButTerrain() const
{
	const UWorld* World = GetWorld();
	for (TObjectIterator<UPrimitiveComponent> It; It; ++It)
	{
		UPrimitiveComponent* C = *It;
		if (C->GetWorld() != World || !C->IsRegistered()) { continue; }
		const AActor* Owner = C->GetOwner();
		if (Owner == Camera || GTStillIsTerrainOwner(Owner)) { continue; }
		if (C->IsVisible() || !C->bHiddenInGame)
		{
			C->SetVisibility(false, true);
			C->SetHiddenInGame(true, true);
		}
	}
}

bool UGTLoadingStillSubsystem::PlaceCamera(AGTGreyboxPawn& Pawn)
{
	const FGTGreyboxMission* M = Pawn.GetMission();
	if (!M) { return false; }
	const IGTGroundQuery* Ground = Pawn.GetGroundQuery();
	// Defaults chosen by looking at the three missions' stills (2026-11-29): high and back enough that the foreground ridge does not fill the frame, aimed far down the route.
	const double Back = GTStillValue(TEXT("GTStillBack="), 420.0);
	const double Agl = GTStillValue(TEXT("GTStillAgl="), 330.0);
	const double Ahead = GTStillValue(TEXT("GTStillAhead="), 2200.0);
	const double AimUp = GTStillValue(TEXT("GTStillAimUp="), 0.0);
	const double Fov = GTStillValue(TEXT("GTStillFov="), 58.0);
	const double YawDeg = GTStillValue(TEXT("GTStillYaw="), 0.0);

	const double Heading = M->Spec.StartHeadingRadians + FMath::DegreesToRadians(YawDeg);
	const FGTVec3 H(std::sin(Heading), std::cos(Heading), 0.0);
	double StartGround = 0.0;
	const bool bGround = Ground && Ground->GetGroundHeightM(M->Spec.StartEastM, M->Spec.StartNorthM, StartGround);
	if (!bGround) { UE_LOG(LogGroundTruth, Warning, TEXT("GTLoadingStill: no ground height at the start; using 0 m (the picture may be wrong).")); }
	const FGTVec3 Start(M->Spec.StartEastM, M->Spec.StartNorthM, StartGround);

	FGTVec3 Eye = Start - H * Back + FGTVec3(0.0, 0.0, Agl);
	FGTVec3 Aim = Start + H * Ahead;
	double AimGround = StartGround;
	if (Ground) { Ground->GetGroundHeightM(Aim.X, Aim.Y, AimGround); }
	Aim.Z = AimGround + AimUp;
	if (Ground)
	{
		// The same terrain clearance the flow's cameras use: lift the eye clear of the ground around it and of the sight line toward the aim point.
		GTShots::FGTShotClearance Clear;
		Clear.MarginM = 60.0;
		Clear.StencilRadiusM = 120.0;
		double Need = GTShots::RiseNeeded(*Ground, Eye, Clear);
		for (int K = 1; K <= 10; ++K)
		{
			const double T = 0.09 * K;
			const FGTVec3 Pt = Eye + (Aim - Eye) * T;
			double G = 0.0;
			if (Ground->GetGroundHeightM(Pt.X, Pt.Y, G)) { Need = std::max(Need, (G + 25.0 - Pt.Z) / (1.0 - T)); }
		}
		Eye.Z += std::max(0.0, Need);
	}
	const FGTVec3 Fwd = (Aim - Eye).GetSafeNormal(1.e-8, H);

	FVector Location;
	FQuat Rotation;
	Pawn.GetMapper().CoreFrameToWorld(Eye, Fwd, FGTVec3::Up(), Location, Rotation);

	UWorld* World = GetWorld();
	if (!Camera)
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		Camera = World->SpawnActor<ACameraActor>(ACameraActor::StaticClass(), FTransform(Rotation, Location), Params);
		if (!Camera) { return false; }
	}
	Camera->SetActorLocationAndRotation(Location, Rotation);
	if (UCameraComponent* Cam = Camera->GetCameraComponent())
	{
		Cam->bConstrainAspectRatio = false;   // never letterbox: the shot is rendered at exactly the size asked for
		Cam->SetFieldOfView(static_cast<float>(Fov));
	}
	UE_LOG(LogGroundTruth, Display, TEXT("GTLoadingStill: %s start ground %.1f m, eye %.0f m behind and %.0f m above the start (lifted %.0f m for clearance), aiming %.0f m ahead, fov %.0f."),
		*MissionId, StartGround, Back, Agl, Eye.Z - (StartGround + Agl), Ahead, Fov);
	return true;
}

void UGTLoadingStillSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	if (Stage == EStage::Done) { return; }
	UWorld* World = GetWorld();
	if (!World) { return; }
	Clock += DeltaTime;
	StageClock += DeltaTime;

	if (MissionId.IsEmpty())
	{
		FParse::Value(FCommandLine::Get(), TEXT("GTLoadingStill="), MissionId);
		FParse::Value(FCommandLine::Get(), TEXT("GTLoadingAircraft="), AircraftName);
		if (!FParse::Value(FCommandLine::Get(), TEXT("GTLoadingOut="), OutDir) || OutDir.IsEmpty())
		{
			OutDir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("LoadingStills"));
		}
		OutDir = FPaths::ConvertRelativePathToFull(OutDir);
		IFileManager::Get().MakeDirectory(*OutDir, true);
		UE_LOG(LogGroundTruth, Display, TEXT("GTLoadingStill: mission %s, aircraft %s, output %s."), *MissionId, *AircraftName, *OutDir);
	}
	const double TimeoutS = GTStillValue(TEXT("GTStillTimeout="), 300.0);
	if (Clock > TimeoutS + 120.0 && Stage != EStage::Shot) { Quit(TEXT("watchdog: gave up")); return; }

	APlayerController* PC = World->GetFirstPlayerController();
	if (Stage != EStage::WaitPawn && PC && Camera && PC->GetViewTarget() != Camera)
	{
		PC->bAutoManageActiveCameraTarget = false;
		PC->SetViewTarget(Camera);
	}
	if (Stage != EStage::WaitPawn)
	{
		// The greybox HUD and any on-screen messages draw into the 3D frame (HighResShot only leaves out Slate), so switch them off.
		if (PC)
		{
			if (AHUD* Hud = PC->GetHUD()) { Hud->bShowHUD = false; }
			if (!bScreenMessagesOff) { bScreenMessagesOff = true; PC->ConsoleCommand(TEXT("DISABLEALLSCREENMESSAGES")); }
		}
		HideClock += DeltaTime;
		if (HideClock > 0.5) { HideClock = 0.0; HideEverythingButTerrain(); }
	}

	switch (Stage)
	{
	case EStage::WaitPawn:
	{
		AGTGreyboxPawn* Pawn = nullptr;
		for (TActorIterator<AGTGreyboxPawn> It(World); It; ++It) { Pawn = *It; break; }
		if (!Pawn || !PC) { if (Clock > 120.0) { Quit(TEXT("no pawn or player controller")); } return; }
		const bool bRight = Pawn->HasMission() && Pawn->GetMission() && UTF8_TO_TCHAR(Pawn->GetMission()->MissionId.c_str()) == MissionId;
		if (!bRight)
		{
			if (!bLoadRequested)
			{
				bLoadRequested = true;
				const bool bOk = Pawn->LoadMission(AircraftName, MissionId);
				UE_LOG(LogGroundTruth, Display, TEXT("GTLoadingStill: LoadMission(%s, %s) -> %s"), *AircraftName, *MissionId, bOk ? TEXT("ok") : TEXT("failed"));
				if (!bOk) { Quit(TEXT("mission failed to load")); }
			}
			else if (Clock > 60.0) { Quit(TEXT("the requested mission never became active")); }
			return;
		}
		// The flow director would take the camera and draw the UI: remove it (this is a capture run, not a play session).
		for (TActorIterator<AGTFlowDirector> It(World); It; ++It) { It->Destroy(); }
		Pawn->SetExternalFlow(true);
		Pawn->SetAircraftVisible(false);
		if (!PlaceCamera(*Pawn)) { Quit(TEXT("could not place the camera")); return; }
		int32 NumTilesets = 0;
		const double Sse = GTStillValue(TEXT("GTStillSSE="), 2.0);
		for (TActorIterator<ACesium3DTileset> It(World); It; ++It)
		{
			if (It->IsHidden()) { continue; }
			It->SetMaximumScreenSpaceError(Sse);
			It->MaximumCachedBytes = 3LL * 1024 * 1024 * 1024;   // keep every tile of this view resident while the finest ones stream in
			++NumTilesets;
		}
		UE_LOG(LogGroundTruth, Display, TEXT("GTLoadingStill: camera placed; %d visible tileset(s) set to screen-space error %.1f."), NumTilesets, Sse);
		Stage = EStage::Settle;
		StageClock = 0.0;
		StableClock = 0.0;
		break;
	}
	case EStage::Settle:
	{
		int32 Count = 0;
		const float Progress = MinTilesetProgress(Count);
		if (FParse::Param(FCommandLine::Get(), TEXT("GTDumpUnbuilt")) && !bDumped && StageClock > 5.0 && PC)
		{
			bDumped = true;
			PC->ConsoleCommand(TEXT("DumpUnbuiltLightInteractions"));
		}
		StableClock = (Count > 0 && Progress >= 99.9f) ? StableClock + DeltaTime : 0.0;
		static double LastLog = -10.0;
		if (Clock - LastLog > 5.0) { LastLog = Clock; UE_LOG(LogGroundTruth, Display, TEXT("GTLoadingStill: waiting for tiles, min progress %.1f over %d tileset(s), stable %.1f s."), Progress, Count, StableClock); }
		if ((StageClock > 8.0 && StableClock > 4.0) || StageClock > TimeoutS)
		{
			if (StageClock > TimeoutS) { UE_LOG(LogGroundTruth, Warning, TEXT("GTLoadingStill: timed out waiting for tiles (progress %.1f); shooting anyway."), Progress); }
			Stage = EStage::Shot;
			StageClock = 0.0;
		}
		break;
	}
	case EStage::Shot:
	{
		static bool bIssued = false;
		if (!bIssued && PC)
		{
			bIssued = true;
			const FString File = FPaths::Combine(OutDir, MissionId + TEXT(".png"));
			IFileManager::Get().Delete(*File, false, true, true);
			PC->ConsoleCommand(FString::Printf(TEXT("HighResShot 3840x2160 filename=\"%s\""), *File));
			UE_LOG(LogGroundTruth, Display, TEXT("GTLoadingStill: HighResShot requested -> %s"), *File);
			StageClock = 0.0;
		}
		else if (bIssued && StageClock > 12.0) { Quit(TEXT("shot taken")); }
		break;
	}
	default: break;
	}
}
