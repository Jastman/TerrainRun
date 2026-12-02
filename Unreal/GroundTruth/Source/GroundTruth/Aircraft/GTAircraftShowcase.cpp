// Ground Truth aircraft showcase (gt-assets). See GTAircraftShowcase.h.

#include "Aircraft/GTAircraftShowcase.h"

#include "Aircraft/GTAircraftVisual.h"
#include "Camera/CameraActor.h"
#include "Cesium3DTileset.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Engine.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CommandLine.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

DEFINE_LOG_CATEGORY(LogGTAircraftShowcase);

namespace
{
	constexpr int32 GTAvisAircraftCount = static_cast<int32>(EGTAircraftId::Count);

	FString GTAvisName(EGTAircraftId Id)
	{
		return FString(UTF8_TO_TCHAR(GTAircraftName(Id)));
	}

	/** Longest dimension of the aircraft in centimetres (from the data: declared span and length times the visual scale). Zero when unknown. */
	double GTAvisSizeCm(EGTAircraftId Id)
	{
		FString Error;
		const FGTAircraftVisualTable* Table = UGTAircraftVisualComponent::GetTable(Error);
		const FGTAircraftVisualSpec* Spec = Table ? Table->Find(GTAircraftName(Id)) : nullptr;
		return Spec ? FMath::Max(Spec->DeclaredSpanM, Spec->DeclaredLengthM) * Spec->VisualScale * 100.0 : 0.0;
	}
}

// ---- holder -----------------------------------------------------------------------------------------------

AGTAircraftShowcaseHolder::AGTAircraftShowcaseHolder()
{
	PrimaryActorTick.bCanEverTick = false;
	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);
	Visual = CreateDefaultSubobject<UGTAircraftVisualComponent>(TEXT("AircraftVisual"));
	Visual->SetupAttachment(Root);
}

// ---- director ---------------------------------------------------------------------------------------------

AGTAircraftShowcaseHolder* AGTAircraftShowcaseDirector::GetHolder(EGTAircraftId Id) const
{
	const TObjectPtr<AGTAircraftShowcaseHolder>* Found = Holders.Find(static_cast<int32>(Id));
	return Found ? Found->Get() : nullptr;
}

AGTAircraftShowcaseDirector::AGTAircraftShowcaseDirector()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}

void AGTAircraftShowcaseDirector::BeginPlay()
{
	Super::BeginPlay();
	const TCHAR* Cmd = FCommandLine::Get();
	FString IdList;
	FParse::Value(Cmd, TEXT("GTAvisIds="), IdList);
	FParse::Value(Cmd, TEXT("GTAvisSettle="), SettleSeconds);
	FParse::Value(Cmd, TEXT("GTAvisZoom="), ZoomFactor);
	ZoomFactor = FMath::Clamp(ZoomFactor, 0.5, 4.0);
	bKeepOpen = FParse::Param(Cmd, TEXT("GTAvisKeepOpen"));
	FParse::Value(Cmd, TEXT("GTAvisView="), OnlyView);
	RunStamp = FDateTime::UtcNow().ToString(TEXT("%Y%m%d-%H%M%S"));
	if (IdList.IsEmpty())
	{
		for (int32 I = 0; I < GTAvisAircraftCount; ++I) { Ids.Add(static_cast<EGTAircraftId>(I)); }
	}
	else
	{
		TArray<FString> Parts;
		IdList.ParseIntoArray(Parts, TEXT(","), true);
		for (const FString& P : Parts)
		{
			EGTAircraftId Id;
			const FTCHARToUTF8 Utf8(*P);
			if (GTAircraftFromString(Utf8.Get(), Id)) { Ids.AddUnique(Id); }
			else { Warnings.Add(FString::Printf(TEXT("unknown aircraft '%s' in -GTAvisIds"), *P)); }
		}
	}
	SettleSeconds = FMath::Clamp(SettleSeconds, 0.5, 20.0);
	UE_LOG(LogGTAircraftShowcase, Display, TEXT("GTAVIS showcase: %d aircraft, settle %.1f s, out=%s"), Ids.Num(), SettleSeconds, *OutputDir());
}

FString AGTAircraftShowcaseDirector::OutputDir() const
{
	const FString Dir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("GroundTruth"), TEXT("AircraftShowcase"), RunStamp);
	IFileManager::Get().MakeDirectory(*Dir, true);
	return FPaths::ConvertRelativePathToFull(Dir);
}

void AGTAircraftShowcaseDirector::BuildScene()
{
	UWorld* World = GetWorld();
	// 2026-11-29: on a mission map the world origin sits on the terrain, so the Cesium tiles poke through the backdrop sphere once they stream in (only the first
	// picture, taken before they loaded, was clean). The showcase is neutral: hide every tileset.
	for (TActorIterator<ACesium3DTileset> TileIt(World); TileIt; ++TileIt) { TileIt->SetActorHiddenInGame(true); }
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	auto MakeStatic = [&](const TCHAR* MeshPath, const FVector& Scale, UMaterialInterface* Material, const FLinearColor& Color, double Luminance) -> AStaticMeshActor*
	{
		AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), FTransform::Identity, Params);
		UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, MeshPath);
		if (!Actor || !Mesh) { return nullptr; }
		UStaticMeshComponent* C = Actor->GetStaticMeshComponent();
		C->SetMobility(EComponentMobility::Movable);
		C->SetStaticMesh(Mesh);
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Actor->SetActorScale3D(Scale);
		if (Material)
		{
			if (UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(Material, Actor))
			{
				Mid->SetVectorParameterValue(TEXT("BackdropColor"), Color);
				Mid->SetVectorParameterValue(TEXT("Color"), Color);
				Mid->SetScalarParameterValue(TEXT("Luminance"), static_cast<float>(Luminance));
				C->SetMaterial(0, Mid);
			}
		}
		return Actor;
	};

	UMaterialInterface* BackdropMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/GroundTruth/Aircraft/Materials/M_GT_AircraftBackdrop.M_GT_AircraftBackdrop"), nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (!BackdropMat)
	{
		Warnings.Add(TEXT("M_GT_AircraftBackdrop missing: the backdrop uses the engine basic-shape material (lit), the picture will be darker"));
		BackdropMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	}
	FLinearColor BackdropColour(0.42f, 0.44f, 0.47f);
	FString BackdropHex;   // -GTAvisBackdrop=RRGGBB (sRGB): a backdrop colour that no part of the aircraft shares, for keying a cut-out portrait
	const bool bColourBackdrop = FParse::Value(FCommandLine::Get(), TEXT("GTAvisBackdrop="), BackdropHex) && BackdropHex.Len() == 6;
	if (bColourBackdrop) { BackdropColour = FLinearColor::FromSRGBColor(FColor::FromHex(BackdropHex)); }
	double BackdropLum = 0.9;   // emissive scale of the unlit backdrop: the camera exposure decides how bright that looks (-GTAvisBackdropLum)
	FParse::Value(FCommandLine::Get(), TEXT("GTAvisBackdropLum="), BackdropLum);
	Backdrop = MakeStatic(TEXT("/Engine/BasicShapes/Sphere.Sphere"), FVector(400.0), BackdropMat, BackdropColour, BackdropLum);   // 200 m radius
	if (Backdrop) { Backdrop->GetStaticMeshComponent()->SetCastShadow(false); }
	UMaterialInterface* FloorMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	Floor = MakeStatic(TEXT("/Engine/BasicShapes/Plane.Plane"), FVector(400.0), FloorMat, FLinearColor(0.22f, 0.23f, 0.25f), 1.0);           // 400 m square
	if (Floor) { Floor->GetStaticMeshComponent()->SetReceivesDecals(false); }
	if (Floor && FParse::Param(FCommandLine::Get(), TEXT("GTAvisNoFloor"))) { Floor->SetActorHiddenInGame(true); }   // portraits: nothing but the aircraft on the backdrop

	// 2026-11-29: the studio sphere above does not show in the packaged game. With the floor hidden the camera sees the map's own sky and sun, not the sphere; the "grey
	// backdrop" of the first renders was the 400 m floor plane filling the frame. For cut-out portraits (-GTAvisBackdrop) a flat unlit plane facing the camera is placed
	// behind the aircraft each shot instead (PrepareShot). It is kept out of the indirect lighting, the sky captures and the reflections so it does not tint the aircraft.
	if (bColourBackdrop)
	{
		if (Backdrop) { Backdrop->SetActorHiddenInGame(true); }
		BackdropPlane = MakeStatic(TEXT("/Engine/BasicShapes/Plane.Plane"), FVector(100.0), BackdropMat, BackdropColour, BackdropLum);
		if (BackdropPlane)
		{
			UStaticMeshComponent* PlaneComp = BackdropPlane->GetStaticMeshComponent();
			PlaneComp->SetCastShadow(false);
			PlaneComp->SetReceivesDecals(false);
			PlaneComp->bAffectDynamicIndirectLighting = false;
			PlaneComp->bVisibleInRealTimeSkyCaptures = false;
			PlaneComp->bVisibleInReflectionCaptures = false;
			PlaneComp->MarkRenderStateDirty();
		}
	}
	UE_LOG(LogGTAircraftShowcase, Display, TEXT("GTAVIS scene: backdrop sphere=%s floor=%s plane=%s colour=(%.3f,%.3f,%.3f) lum=%.2f material=%s"), Backdrop ? TEXT("yes") : TEXT("NO"), Floor ? TEXT("yes") : TEXT("NO"),
		BackdropPlane ? TEXT("yes") : TEXT("no"), BackdropColour.R, BackdropColour.G, BackdropColour.B, BackdropLum, BackdropMat ? *BackdropMat->GetName() : TEXT("none"));

	if (ADirectionalLight* Sun = World->SpawnActor<ADirectionalLight>(ADirectionalLight::StaticClass(), FVector::ZeroVector, FRotator(-42.0, 35.0, 0.0), Params))
	{
		if (UDirectionalLightComponent* L = Cast<UDirectionalLightComponent>(Sun->GetLightComponent()))
		{
			L->SetMobility(EComponentMobility::Movable);
			L->SetIntensity(10.0f);
			L->LightSourceAngle = 1.2f;
		}
	}
	if (ASkyLight* Sky = World->SpawnActor<ASkyLight>(ASkyLight::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, Params))
	{
		if (USkyLightComponent* S = Sky->GetLightComponent())
		{
			S->SetMobility(EComponentMobility::Movable);
			S->SetRealTimeCapture(true);
			S->RecaptureSky();
		}
	}
	Camera = World->SpawnActor<ACameraActor>(ACameraActor::StaticClass(), FVector(1000.0, 0.0, 0.0), FRotator::ZeroRotator, Params);
	if (Camera && Camera->GetCameraComponent())
	{
		UCameraComponent* C = Camera->GetCameraComponent();
		C->bConstrainAspectRatio = false;
		C->PostProcessSettings.bOverride_AutoExposureSpeedUp = true;
		C->PostProcessSettings.AutoExposureSpeedUp = 20.0f;
		C->PostProcessSettings.bOverride_AutoExposureSpeedDown = true;
		C->PostProcessSettings.AutoExposureSpeedDown = 20.0f;
		C->PostProcessBlendWeight = 1.0f;
		double ExposureEv = 0.0;   // -GTAvisExposure=<EV100>: fixed exposure, so the sunlit aircraft is not blown out by whatever the sky or the backdrop meters at
		if (FParse::Value(FCommandLine::Get(), TEXT("GTAvisExposure="), ExposureEv))
		{
			C->PostProcessSettings.bOverride_AutoExposureMethod = true;
			C->PostProcessSettings.AutoExposureMethod = EAutoExposureMethod::AEM_Manual;
			C->PostProcessSettings.bOverride_AutoExposureBias = true;
			C->PostProcessSettings.AutoExposureBias = static_cast<float>(ExposureEv);
		}
	}
	for (const EGTAircraftId Id : Ids)
	{
		AGTAircraftShowcaseHolder* Holder = World->SpawnActor<AGTAircraftShowcaseHolder>(AGTAircraftShowcaseHolder::StaticClass(), FTransform::Identity, Params);
		if (Holder)
		{
			Holder->Visual->SetAircraft(Id);
			Holder->SetActorHiddenInGame(true);
			Holders.Add(static_cast<int32>(Id), Holder);
			const FVector Size = Holder->Visual->GetBodySizeMeters();
			FString Error;
			const FGTAircraftVisualTable* Table = UGTAircraftVisualComponent::GetTable(Error);
			const FGTAircraftVisualSpec* Spec = Table ? Table->Find(GTAircraftName(Id)) : nullptr;
			UE_LOG(LogGTAircraftShowcase, Display, TEXT("GTAVIS aircraft %s: authored=%s status=\"%s\" body size X/Y/Z = %.3f / %.3f / %.3f m, declared length %.3f span %.3f m, rotors %d"),
				*GTAvisName(Id), Holder->Visual->IsAuthoredModelActive() ? TEXT("yes") : TEXT("NO"), *Holder->Visual->GetStatusText(), Size.X, Size.Y, Size.Z,
				Spec ? Spec->DeclaredLengthM : 0.0, Spec ? Spec->DeclaredSpanM : 0.0, Holder->Visual->GetRotorCount());
			if (!Holder->Visual->IsAuthoredModelActive())
			{
				Warnings.Add(FString::Printf(TEXT("%s: %s"), *GTAvisName(Id), *Holder->Visual->GetStatusText()));
			}
		}
	}
	if (APlayerController* PC = World->GetFirstPlayerController())
	{
		if (APawn* Pawn = PC->GetPawn()) { Pawn->SetActorHiddenInGame(true); }
	}
	if (GEngine) { GEngine->Exec(World, TEXT("DisableAllScreenMessages")); }
}

void AGTAircraftShowcaseDirector::BuildShotList()
{
	Shots.Reset();
	auto AddShot = [this](const FShot& Shot)
	{
		if (OnlyView.IsEmpty() || OnlyView.Equals(Shot.View, ESearchCase::IgnoreCase)) { Shots.Add(Shot); }   // -GTAvisView=<view>: only that picture
	};
	for (const EGTAircraftId Id : Ids)
	{
		const AGTAircraftShowcaseHolder* Holder = GetHolder(Id);
		const bool bAuthored = Holder && Holder->Visual->IsAuthoredModelActive();
		if (!bAuthored) { continue; }
		for (const TCHAR* View : { TEXT("3q"), TEXT("side"), TEXT("top"), TEXT("front") })
		{
			FShot S;
			S.Id = Id;
			S.View = View;
			S.bPropsRunning = false;
			AddShot(S);
		}
		if (Holder->Visual->GetRotorCount() > 0)
		{
			FShot Stopped;
			Stopped.Id = Id;
			Stopped.View = TEXT("prop_stopped");
			AddShot(Stopped);
			FShot Fast;
			Fast.Id = Id;
			Fast.View = TEXT("prop_fast");
			Fast.SpeedFraction = 1.0;
			Fast.bPropsRunning = true;
			AddShot(Fast);
			FShot Wide;
			Wide.Id = Id;
			Wide.View = TEXT("3q_fast");
			Wide.SpeedFraction = 1.0;
			Wide.bPropsRunning = true;
			AddShot(Wide);
		}
	}
	if (Ids.Num() > 1)
	{
		FShot Lineup;
		Lineup.Id = Ids[0];
		Lineup.View = TEXT("lineup");
		Lineup.FovDeg = 50.0;
		AddShot(Lineup);
	}
}

void AGTAircraftShowcaseDirector::PrepareShot(const FShot& Shot)
{
	const bool bLineup = Shot.View == TEXT("lineup");
	double SizeCm = GTAvisSizeCm(Shot.Id);
	if (SizeCm <= 0.0) { SizeCm = 200.0; }

	// Which aircraft are visible, and where.
	double TotalSpanCm = 0.0;
	if (bLineup)
	{
		for (const EGTAircraftId Id : Ids) { TotalSpanCm += GTAvisSizeCm(Id) + 250.0; }
		double Y = -0.5 * TotalSpanCm;
		for (const EGTAircraftId Id : Ids)
		{
			if (AGTAircraftShowcaseHolder* H = GetHolder(Id))
			{
				const double Size = GTAvisSizeCm(Id);
				H->SetActorLocation(FVector(0.0, Y + 0.5 * Size, 0.0));
				H->SetActorHiddenInGame(false);
				H->Visual->SetPropsRunning(false);
			}
			Y += GTAvisSizeCm(Id) + 250.0;
		}
	}
	else
	{
		for (TPair<int32, TObjectPtr<AGTAircraftShowcaseHolder>>& Pair : Holders)
		{
			const bool bThis = Pair.Key == static_cast<int32>(Shot.Id);
			if (Pair.Value)
			{
				Pair.Value->SetActorHiddenInGame(!bThis);
				Pair.Value->SetActorLocation(FVector::ZeroVector);
			}
		}
		if (AGTAircraftShowcaseHolder* H = GetHolder(Shot.Id))
		{
			H->Visual->SetPropsRunning(Shot.bPropsRunning);
			H->Visual->SetSpeedFraction(static_cast<float>(Shot.SpeedFraction));
		}
	}

	// Floor below the aircraft so the sun puts a soft shadow on it; the aircraft floats (it is a flight view, gear up).
	if (Floor) { Floor->SetActorLocation(FVector(0.0, 0.0, bLineup ? -350.0 : -0.75 * SizeCm)); }

	FVector Target = FVector::ZeroVector;
	FVector Dir = FVector(1.0, -0.85, 0.42).GetSafeNormal();
	double Distance = 1.9 * SizeCm;
	FVector Up = FVector::UpVector;
	if (Shot.View == TEXT("side")) { Dir = FVector(0.0, -1.0, 0.04).GetSafeNormal(); Distance = 1.8 * SizeCm; }
	else if (Shot.View == TEXT("front")) { Dir = FVector(1.0, 0.0, 0.08).GetSafeNormal(); Distance = 2.0 * SizeCm; }
	else if (Shot.View == TEXT("top")) { Dir = FVector(0.0, 0.0, 1.0); Distance = 1.9 * SizeCm; Up = FVector::ForwardVector; }
	else if (Shot.View == TEXT("3q_fast")) { Distance = 1.9 * SizeCm; }
	else if (Shot.View == TEXT("prop_stopped") || Shot.View == TEXT("prop_fast"))
	{
		FString Error;
		const FGTAircraftVisualTable* Table = UGTAircraftVisualComponent::GetTable(Error);
		const FGTAircraftVisualSpec* Spec = Table ? Table->Find(GTAircraftName(Shot.Id)) : nullptr;
		if (Spec && !Spec->Rotors.empty())
		{
			// Look at the first rotor from behind, above and to the side so the blade disc faces the camera.
			const FGTVisualPart& R = Spec->Rotors[0];
			Target = FVector(R.LocationCm[0], R.LocationCm[1], R.LocationCm[2]) * Spec->VisualScale;
			Dir = FVector(-0.35, -0.75, 0.55).GetSafeNormal();
			Distance = 0.55 * SizeCm;
		}
	}
	else if (bLineup)
	{
		Target = FVector(0.0, 0.0, 60.0);
		Dir = FVector(1.0, 0.0, 0.12).GetSafeNormal();
		Distance = FMath::Max(1500.0, 0.62 * TotalSpanCm / FMath::Tan(FMath::DegreesToRadians(0.5 * Shot.FovDeg)));
	}
	Distance *= bLineup ? 1.0 : ZoomFactor;
	const FVector Position = Target + Dir * Distance;
	const FVector Forward = (Target - Position).GetSafeNormal();
	if (BackdropPlane)
	{
		// A flat colour wall square to the camera, well behind the aircraft and wide enough for any aspect ratio at this field of view.
		const double PlaneDist = Distance + BackdropPlaneCm;
		const double Width = 2.0 * PlaneDist * FMath::Tan(FMath::DegreesToRadians(0.5 * Shot.FovDeg)) * 1.7;
		BackdropPlane->SetActorLocationAndRotation(Position + Forward * PlaneDist, FRotationMatrix::MakeFromZ(-Forward).Rotator());
		BackdropPlane->SetActorScale3D(FVector(Width / 100.0, Width / 100.0, 1.0));
	}
	if (Camera)
	{
		Camera->SetActorLocationAndRotation(Position, FRotationMatrix::MakeFromXZ(Forward, Up).Rotator());
		if (UCameraComponent* C = Camera->GetCameraComponent()) { C->SetFieldOfView(static_cast<float>(Shot.FovDeg)); }
	}
	if (APlayerController* PC = GetWorld()->GetFirstPlayerController())
	{
		if (PC->GetViewTarget() != Camera) { PC->SetViewTargetWithBlend(Camera, 0.0f); }
		if (PC->PlayerCameraManager) { PC->PlayerCameraManager->SetViewTarget(Camera); }
		PC->bAutoManageActiveCameraTarget = false;
	}
	ShotFrames = 0;
	if (const AGTAircraftShowcaseHolder* H = GetHolder(Shot.Id))
	{
		AngleAtPrepare = H->Visual->GetPropAngleDegrees(0);
	}
}

void AGTAircraftShowcaseDirector::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	PhaseTime += DeltaSeconds;
	switch (Phase)
	{
	case EPhase::Boot:
		if (++BootFrames == 3)
		{
			BuildScene();
			BuildShotList();
			if (Shots.Num() == 0) { Finish(TEXT("no aircraft has an authored model (nothing to photograph)")); return; }
			ShotIndex = 0;
			Phase = EPhase::Prepare;
			PhaseTime = 0.0;
		}
		return;

	case EPhase::Prepare:
		PrepareShot(Shots[ShotIndex]);
		Phase = EPhase::Settle;
		PhaseTime = 0.0;
		return;

	case EPhase::Settle:
		++ShotFrames;
		if (PhaseTime >= (ShotIndex == 0 ? SettleSeconds + 2.0 : SettleSeconds))
		{
			const FShot& S = Shots[ShotIndex];
			const FString File = FString::Printf(TEXT("%02d_%s_%s.png"), ShotIndex + 1, *GTAvisName(S.Id).ToLower(), *S.View);
			FScreenshotRequest::RequestScreenshot(FPaths::Combine(OutputDir(), File), false, false);
			double Rpm = 0.0, Angle = 0.0;
			int32 Rotors = 0;
			if (const AGTAircraftShowcaseHolder* H = GetHolder(S.Id))
			{
				Rpm = H->Visual->GetCurrentRpm();
				Angle = H->Visual->GetPropAngleDegrees(0);
				Rotors = H->Visual->GetRotorCount();
			}
			const APlayerController* PC = GetWorld()->GetFirstPlayerController();
			const bool bViewOk = PC && PC->GetViewTarget() == Camera;
			if (!bViewOk) { Warnings.Add(FString::Printf(TEXT("%s: view target is not the showcase camera"), *File)); }
			UE_LOG(LogGTAircraftShowcase, Display, TEXT("GTAVIS shot %s: view_target_ok=%s frames=%d rpm=%.1f rotor0_angle=%.1f (at start %.1f, rotors %d) -> %s"), *S.View, bViewOk ? TEXT("yes") : TEXT("NO"),
				ShotFrames, Rpm, Angle, AngleAtPrepare, Rotors, *File);
			Lines.Add(FString::Printf(TEXT("{\"file\":\"%s\",\"aircraft\":\"%s\",\"view\":\"%s\",\"rpm\":%.2f,\"rotor0_angle_deg\":%.2f,\"rotor0_angle_at_start_deg\":%.2f,\"frames\":%d}"),
				*File, *GTAvisName(S.Id), *S.View, Rpm, Angle, AngleAtPrepare, ShotFrames));
			CaptureFrames = 0;
			Phase = EPhase::Capture;
			PhaseTime = 0.0;
		}
		return;

	case EPhase::Capture:
		if (++CaptureFrames >= 4)
		{
			++ShotIndex;
			PhaseTime = 0.0;
			if (ShotIndex >= Shots.Num()) { Finish(FString()); }
			else { Phase = EPhase::Prepare; }
		}
		return;

	default:
		return;
	}
}

void AGTAircraftShowcaseDirector::WriteResults()
{
	const FString Path = FPaths::Combine(OutputDir(), TEXT("results.json"));
	FString Json = FString::Printf(TEXT("{\"result\":\"%s\",\"reason\":\"%s\",\"shots\":[\n"), FailReason.IsEmpty() ? TEXT("OK") : TEXT("FAIL"), *FailReason.ReplaceCharWithEscapedChar());
	Json += FString::Join(Lines, TEXT(",\n"));
	Json += TEXT("\n],\"warnings\":[");
	for (int32 I = 0; I < Warnings.Num(); ++I)
	{
		Json += FString::Printf(TEXT("%s\"%s\""), I ? TEXT(",") : TEXT(""), *Warnings[I].ReplaceCharWithEscapedChar());
	}
	Json += TEXT("]}\n");
	FFileHelper::SaveStringToFile(Json, *Path);
	UE_LOG(LogGTAircraftShowcase, Display, TEXT("GTAVIS RESULT %s shots=%d out=%s"), FailReason.IsEmpty() ? TEXT("OK") : TEXT("FAIL"), Lines.Num(), *Path);
	for (const FString& W : Warnings) { UE_LOG(LogGTAircraftShowcase, Warning, TEXT("GTAVIS warning: %s"), *W); }
}

void AGTAircraftShowcaseDirector::Finish(const FString& Error)
{
	FailReason = Error;
	if (!Error.IsEmpty()) { UE_LOG(LogGTAircraftShowcase, Error, TEXT("GTAVIS FAIL: %s"), *Error); }
	Phase = EPhase::Done;
	WriteResults();
	if (!bKeepOpen) { FPlatformMisc::RequestExit(false, TEXT("GTAircraftShowcase")); }
}

// ---- subsystem --------------------------------------------------------------------------------------------

bool UGTAircraftShowcaseSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	return FParse::Param(FCommandLine::Get(), TEXT("GTAircraftShowcase")) && Super::ShouldCreateSubsystem(Outer);
}

bool UGTAircraftShowcaseSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UGTAircraftShowcaseSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	if (TActorIterator<AGTAircraftShowcaseDirector>(&InWorld))
	{
		return;
	}
	FActorSpawnParameters Params;
	Params.Name = FName(TEXT("GTAircraftShowcaseDirector"));
	Params.NameMode = FActorSpawnParameters::ESpawnActorNameMode::Requested;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	if (InWorld.SpawnActor<AGTAircraftShowcaseDirector>(AGTAircraftShowcaseDirector::StaticClass(), FTransform::Identity, Params))
	{
		UE_LOG(LogGTAircraftShowcase, Display, TEXT("GTAVIS -GTAircraftShowcase: director spawned in %s"), *InWorld.GetMapName());
	}
}
