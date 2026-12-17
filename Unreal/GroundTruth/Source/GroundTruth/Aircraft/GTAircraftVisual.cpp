// Ground Truth aircraft visual (gt-assets). See GTAircraftVisual.h.

#include "Aircraft/GTAircraftVisual.h"
#include "Arcade/GTArcadeHypersonic.h"

#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Greybox/GTCueMeshComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY(LogGTAircraftVisual);

namespace
{
	struct FGTVisualTableCache
	{
		FGTAircraftVisualTable Table;
		bool bLoaded = false;
		FString Error;
	};

	FGTVisualTableCache& GTVisualCache()
	{
		static FGTVisualTableCache Cache;
		return Cache;
	}

	FString GTVisualDataPath()
	{
		return FPaths::Combine(FPaths::ProjectContentDir(), TEXT("GroundTruthData"), TEXT("Aircraft"), TEXT("aircraft_visuals.json"));
	}

	FString GTVisualString(const std::string& S)
	{
		return FString(UTF8_TO_TCHAR(S.c_str()));
	}

	FString GTVisualName(EGTAircraftId Id)
	{
		return FString(UTF8_TO_TCHAR(GTAircraftName(Id)));
	}

	UStaticMesh* GTVisualLoadMesh(const std::string& ObjectPath)
	{
		return LoadObject<UStaticMesh>(nullptr, *GTVisualString(ObjectPath), nullptr, LOAD_NoWarn | LOAD_Quiet);
	}

	void GTApplyFlightRim(UStaticMeshComponent& Part)
	{
		static const FMaterialParameterInfo RimStrength(TEXT("RimStrength"));
		static const FMaterialParameterInfo BaseColor(TEXT("BaseColor"));
		for (int32 Slot = 0; Slot < Part.GetNumMaterials(); ++Slot)
		{
			UMaterialInterface* Material = Part.GetMaterial(Slot);
			float ExistingRim = 0.0f;
			FLinearColor Albedo;
			if (!Material || !Material->GetScalarParameterValue(RimStrength, ExistingRim) || ExistingRim != 0.0f
				|| !Material->GetVectorParameterValue(BaseColor, Albedo))
			{
				continue;
			}
			// Reuse the solid master's Fresnel only on dark finishes; leave pale paint and authored rims alone.
			const float Brightness = FMath::Max3(Albedo.R, Albedo.G, Albedo.B);
			const float Strength = 2.4f * FMath::GetMappedRangeValueClamped(FVector2f(0.04f, 0.20f), FVector2f(1.0f, 0.0f), Brightness);
			if (Strength <= 0.0f) { continue; }
			if (UMaterialInstanceDynamic* Rim = Part.CreateDynamicMaterialInstance(Slot, Material))
			{
				Rim->SetScalarParameterValue(RimStrength.Name, Strength);
				Rim->SetVectorParameterValue(TEXT("RimColor"), FLinearColor(0.85f, 0.90f, 1.0f));
			}
		}
	}
}

const FGTAircraftVisualTable* UGTAircraftVisualComponent::GetTable(FString& OutError)
{
	FGTVisualTableCache& Cache = GTVisualCache();
	if (!Cache.bLoaded)
	{
		Cache.bLoaded = true;
		Cache.Table = FGTAircraftVisualTable();
		Cache.Error.Reset();
		const FString Path = GTVisualDataPath();
		FString Json;
		if (!FFileHelper::LoadFileToString(Json, *Path))
		{
			Cache.Error = FString::Printf(TEXT("aircraft_visuals.json not found at %s"), *Path);
		}
		else
		{
			const FTCHARToUTF8 Utf8(*Json);
			std::string Error;
			if (!GTParseAircraftVisuals(std::string(Utf8.Get(), static_cast<size_t>(Utf8.Length())), Cache.Table, Error))
			{
				Cache.Table = FGTAircraftVisualTable();
				Cache.Error = FString::Printf(TEXT("aircraft_visuals.json is invalid: %s"), *GTVisualString(Error));
			}
		}
	}
	OutError = Cache.Error;
	return Cache.Error.IsEmpty() ? &Cache.Table : nullptr;
}

void UGTAircraftVisualComponent::ReloadTable()
{
	GTVisualCache() = FGTVisualTableCache();
}

UGTAircraftVisualComponent::UGTAircraftVisualComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;   // switched on only when a model with props is attached
	bAutoActivate = true;
}

void UGTAircraftVisualComponent::BeginPlay()
{
	Super::BeginPlay();
	if (bHasAircraft && !bAuthored && Status == TEXT("waiting for registration"))
	{
		Rebuild();
	}
}

void UGTAircraftVisualComponent::SetAircraft(EGTAircraftId Id)
{
	AircraftId = Id;
	bHasAircraft = true;
	if (IsRegistered() && GetWorld())
	{
		Rebuild();
	}
	else
	{
		Status = TEXT("waiting for registration");
	}
}

bool UGTAircraftVisualComponent::SetAircraftByName(const FString& AircraftName)
{
	EGTAircraftId Id = EGTAircraftId::Petrel;
	const FTCHARToUTF8 Utf8(*AircraftName);
	if (!GTAircraftFromString(Utf8.Get(), Id))
	{
		SetFallback(FString::Printf(TEXT("unknown aircraft name '%s'"), *AircraftName));
		return false;
	}
	SetAircraft(Id);
	return true;
}

void UGTAircraftVisualComponent::SetSpeedFraction(float Fraction)
{
	SpeedFraction = FMath::IsFinite(Fraction) ? FMath::Clamp(static_cast<double>(Fraction), 0.0, 1.0) : 0.0;
}

void UGTAircraftVisualComponent::SetBoostAmount(float Amount)
{
	BoostTarget = FMath::IsFinite(Amount) ? FMath::Clamp(Amount, 0.0f, 1.0f) : 0.0f;
}

void UGTAircraftVisualComponent::SetPropsRunning(bool bRunning)
{
	bPropsRunning = bRunning;
}

void UGTAircraftVisualComponent::SetGearDown(bool bDown)
{
	bGearDown = bDown;
	ApplyVisibility();
}

void UGTAircraftVisualComponent::SetModelVisible(bool bShow)
{
	bModelVisible = bShow;
	ApplyVisibility();
}

double UGTAircraftVisualComponent::GetPropAngleDegrees(int32 Index) const
{
	return Spinners.IsValidIndex(Index) ? Spinners[Index].AngleDeg : 0.0;
}

bool UGTAircraftVisualComponent::GetRotorInfo(int32 Index, UStaticMesh*& OutMesh, FVector& OutHubCm, FQuat& OutBasis, double& OutSpin, FVector& OutScale, double& OutRadiusCm, TArray<UMaterialInterface*>& OutMaterials) const
{
	if (!Spinners.IsValidIndex(Index)) { return false; }
	const UStaticMeshComponent* Component = Spinners[Index].Component.Get();
	if (!Component || !Component->GetStaticMesh()) { return false; }
	OutMesh = Component->GetStaticMesh();
	OutHubCm = Component->GetRelativeLocation() * VisualScale;
	OutBasis = Spinners[Index].Basis;
	OutSpin = Spinners[Index].Spin;
	OutScale = Component->GetRelativeScale3D() * VisualScale;
	const FVector Extent = OutMesh->GetBounds().BoxExtent * Component->GetRelativeScale3D() * VisualScale;
	OutRadiusCm = FMath::Max(Extent.X, Extent.Y);
	OutMaterials.Reset();
	for (int32 Slot = 0; Slot < Component->GetNumMaterials(); ++Slot) { OutMaterials.Add(Component->GetMaterial(Slot)); }
	return true;
}

FVector UGTAircraftVisualComponent::GetBodySizeMeters() const
{
	if (!bAuthored || !Body || !Body->GetStaticMesh())
	{
		return FVector::ZeroVector;
	}
	const FBox Box = Body->GetStaticMesh()->GetBounds().GetBox();
	return Box.GetSize() * VisualScale / 100.0;
}

void UGTAircraftVisualComponent::ApplyVisibility()
{
	for (UStaticMeshComponent* Part : Parts)
	{
		if (Part) { Part->SetVisibility(bModelVisible, false); }
	}
	for (UStaticMeshComponent* Part : GroundComponents)
	{
		if (Part) { Part->SetVisibility(bModelVisible && bGearDown, false); }
	}
	if (NavCue) { NavCue->SetVisibility(bModelVisible, false); }
}

void UGTAircraftVisualComponent::ClearModel()
{
	for (UStaticMeshComponent* Part : Parts)
	{
		if (Part) { Part->DestroyComponent(); }
	}
	for (UStaticMeshComponent* Part : GroundComponents)
	{
		if (Part) { Part->DestroyComponent(); }
	}
	if (Afterburner) { Afterburner->DestroyComponent(); }
	if (AfterburnerTwin) { AfterburnerTwin->DestroyComponent(); }
	AfterburnerTwin = nullptr;
	if (AfterburnerLight) { AfterburnerLight->DestroyComponent(); }
	if (NavCue) { NavCue->DestroyComponent(); }
	Afterburner = nullptr;
	AfterburnerLight = nullptr;
	AfterburnerMaterial = nullptr;
	AfterburnerAmount = 0.0f;
	NavCue = nullptr;
	NavCueMaterial = nullptr;
	Parts.Reset();
	GroundComponents.Reset();
	Spinners.Reset();
	Surfaces.Reset();
	Body = nullptr;
	bAuthored = false;
	CurrentRpm = 0.0;
	SetRelativeScale3D(FVector::OneVector);
	SetComponentTickEnabled(false);
}

void UGTAircraftVisualComponent::SetFallback(const FString& Reason)
{
	ClearModel();
	Status = Reason;
	if (Status != LastLoggedStatus)
	{
		LastLoggedStatus = Status;
		UE_LOG(LogGTAircraftVisual, Warning, TEXT("GTAVIS %s: no authored model, the owner keeps its stand-in (%s)"), *GTVisualName(AircraftId), *Reason);
	}
}

UStaticMeshComponent* UGTAircraftVisualComponent::MakePart(UStaticMesh* Mesh, const FGTVisualPart& Part, bool bGround)
{
	AActor* Owner = GetOwner();
	if (!Owner || !Mesh)
	{
		return nullptr;
	}
	UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(Owner, NAME_None, RF_Transient);
	if (!Component)
	{
		return nullptr;
	}
	Component->SetMobility(EComponentMobility::Movable);
	Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Component->SetGenerateOverlapEvents(false);
	Component->SetCanEverAffectNavigation(false);
	Component->SetStaticMesh(Mesh);
	for (const std::pair<std::string, std::string>& Override : Part.MaterialOverrides)
	{
		const int32 Slot = Component->GetMaterialIndex(FName(*GTVisualString(Override.first)));
		UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr, *GTVisualString(Override.second), nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (Slot != INDEX_NONE && Material)
		{
			Component->SetMaterial(Slot, Material);
		}
		else
		{
			UE_LOG(LogGTAircraftVisual, Warning, TEXT("GTAVIS %s: material override %s -> %s skipped (slot %s, material %s)"), *GTVisualName(AircraftId),
				*GTVisualString(Override.first), *GTVisualString(Override.second), Slot != INDEX_NONE ? TEXT("found") : TEXT("missing"), Material ? TEXT("loaded") : TEXT("missing"));
		}
	}
	Component->SetupAttachment(this);
	Component->SetRelativeLocation(FVector(Part.LocationCm[0], Part.LocationCm[1], Part.LocationCm[2]));
	Component->SetRelativeRotation(FQuat(Part.RotationXYZW[0], Part.RotationXYZW[1], Part.RotationXYZW[2], Part.RotationXYZW[3]));
	Component->SetRelativeScale3D(FVector(Part.Scale));
	Component->SetVisibility(bGround ? (bModelVisible && bGearDown) : bModelVisible, false);
	Owner->AddInstanceComponent(Component);
	Component->RegisterComponent();
	return Component;
}

void UGTAircraftVisualComponent::Rebuild()
{
	ClearModel();
	const FString Name = GTVisualName(AircraftId);
	FString Error;
	const FGTAircraftVisualTable* Table = GetTable(Error);
	if (!Table)
	{
		SetFallback(Error);
		return;
	}
	const FGTAircraftVisualSpec* Spec = Table->Find(GTAircraftName(AircraftId));
	if (!Spec)
	{
		SetFallback(FString::Printf(TEXT("%s has no entry in aircraft_visuals.json"), *Name));
		return;
	}

	// Resolve every mesh before attaching anything, so a partial import never leaves half an aircraft.
	// Moving control surfaces need every surface mesh and the cut body; otherwise the uncut model is shown and nothing moves (never a body with holes).
	TArray<UStaticMesh*> SurfaceMeshes;
	for (const FGTControlSurface& Surface : Spec->Surfaces)
	{
		UStaticMesh* Mesh = GTVisualLoadMesh(Surface.Part.MeshPath);
		if (!Mesh)
		{
			UE_LOG(LogGTAircraftVisual, Warning, TEXT("GTAVIS %s: control surface mesh not imported (%s): showing the model without moving surfaces"), *Name,
				*GTVisualString(Surface.Part.MeshPath));
			SurfaceMeshes.Reset();
			break;
		}
		SurfaceMeshes.Add(Mesh);
	}
	const bool bSurfaces = !Spec->Surfaces.empty() && SurfaceMeshes.Num() == static_cast<int32>(Spec->Surfaces.size());
	const FGTVisualPart& BodyPart = (!Spec->Surfaces.empty() && !bSurfaces && Spec->bHasBodyWithoutSurfaces) ? Spec->BodyWithoutSurfaces : Spec->Body;
	UStaticMesh* BodyMesh = GTVisualLoadMesh(BodyPart.MeshPath);
	if (!BodyMesh)
	{
		SetFallback(FString::Printf(TEXT("%s body mesh not imported: %s"), *Name, *GTVisualString(BodyPart.MeshPath)));
		return;
	}
	TArray<UStaticMesh*> RotorMeshes;
	for (const FGTVisualPart& Rotor : Spec->Rotors)
	{
		UStaticMesh* Mesh = GTVisualLoadMesh(Rotor.MeshPath);
		if (!Mesh)
		{
			SetFallback(FString::Printf(TEXT("%s rotor mesh not imported: %s"), *Name, *GTVisualString(Rotor.MeshPath)));
			return;
		}
		RotorMeshes.Add(Mesh);
	}
	TArray<UStaticMesh*> GroundMeshes;
	for (const FGTVisualPart& Ground : Spec->GroundParts)
	{
		GroundMeshes.Add(GTVisualLoadMesh(Ground.MeshPath));   // optional: a missing ground part only means no skids or gear
	}

	VisualScale = Spec->VisualScale;
	SpinSpec = Spec->Spin;
	SetRelativeScale3D(FVector(VisualScale));

	Body = MakePart(BodyMesh, BodyPart, false);
	if (!Body)
	{
		SetFallback(FString::Printf(TEXT("%s: could not create the body component"), *Name));
		return;
	}
	Parts.Add(Body);
	const bool bAddFlightRim = bFlightRim && AircraftId != EGTAircraftId::Nightjar; // ANTIPODE drives its own rim with the heat effect.
	if (bAddFlightRim) { GTApplyFlightRim(*Body); }
	for (int32 Index = 0; Index < static_cast<int32>(Spec->Rotors.size()); ++Index)
	{
		const FGTVisualPart& Rotor = Spec->Rotors[Index];
		UStaticMeshComponent* Component = MakePart(RotorMeshes[Index], Rotor, false);
		if (!Component)
		{
			SetFallback(FString::Printf(TEXT("%s: could not create rotor %d"), *Name, Index));
			return;
		}
		Parts.Add(Component);
		FSpinner Spinner;
		Spinner.Component = Component;
		Spinner.Basis = FQuat(Rotor.RotationXYZW[0], Rotor.RotationXYZW[1], Rotor.RotationXYZW[2], Rotor.RotationXYZW[3]);
		Spinner.Spin = Rotor.Spin >= 0 ? 1.0 : -1.0;
		Spinners.Add(Spinner);
	}
	for (int32 Index = 0; Index < static_cast<int32>(Spec->GroundParts.size()); ++Index)
	{
		if (!GroundMeshes[Index]) { continue; }
		if (UStaticMeshComponent* Component = MakePart(GroundMeshes[Index], Spec->GroundParts[Index], true))
		{
			GroundComponents.Add(Component);
		}
	}

	for (int32 Index = 0; bSurfaces && Index < SurfaceMeshes.Num(); ++Index)
	{
		const FGTControlSurface& SurfaceSpec = Spec->Surfaces[Index];
		UStaticMeshComponent* Component = MakePart(SurfaceMeshes[Index], SurfaceSpec.Part, false);
		if (!Component) { continue; }
		Parts.Add(Component);
		if (bAddFlightRim) { GTApplyFlightRim(*Component); }
		FSurface Surface;
		Surface.Component = Component;
		Surface.Spec = SurfaceSpec;
		Surface.HingeA = FVector(SurfaceSpec.HingeACm[0], SurfaceSpec.HingeACm[1], SurfaceSpec.HingeACm[2]);
		Surface.Axis = (FVector(SurfaceSpec.HingeBCm[0], SurfaceSpec.HingeBCm[1], SurfaceSpec.HingeBCm[2]) - Surface.HingeA).GetSafeNormal();
		Surface.Location = FVector(SurfaceSpec.Part.LocationCm[0], SurfaceSpec.Part.LocationCm[1], SurfaceSpec.Part.LocationCm[2]);
		Surface.Rotation = FQuat(SurfaceSpec.Part.RotationXYZW[0], SurfaceSpec.Part.RotationXYZW[1], SurfaceSpec.Part.RotationXYZW[2], SurfaceSpec.Part.RotationXYZW[3]);
		Surfaces.Add(Surface);
	}
	SurfaceSeconds = Spec->SurfaceSeconds;

	if (AircraftId == EGTAircraftId::Halcyon || AircraftId == EGTAircraftId::Nightjar) { MakeAfterburner(); }
	if (AircraftId == EGTAircraftId::Lantern || AircraftId == EGTAircraftId::Moth) { MakeNavCue(); }

	bAuthored = true;
	CurrentRpm = bPropsRunning ? GTPropTargetRpm(SpinSpec, SpeedFraction) : 0.0;
	SetComponentTickEnabled(Spinners.Num() > 0 || Afterburner != nullptr || Surfaces.Num() > 0);
	Status = FString::Printf(TEXT("%s: authored model %s%s, %d rotor(s), %d ground part(s), %d moving surface(s)"), *Name,
		*GTVisualString(Spec->SourceModel.empty() ? BodyPart.MeshPath : Spec->SourceModel),
		VisualScale != 1.0 ? *FString::Printf(TEXT(" at scale %.2f"), VisualScale) : TEXT(""), Spinners.Num(), GroundComponents.Num(), Surfaces.Num());
	LastLoggedStatus.Reset();
	UE_LOG(LogGTAircraftVisual, Display, TEXT("GTAVIS %s"), *Status);
}

void UGTAircraftVisualComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!bAuthored)
	{
		return;
	}
	UpdateAfterburner(DeltaTime);
	UpdateSurfaces(DeltaTime);
	if (Spinners.Num() == 0)
	{
		return;
	}
	const double Target = bPropsRunning ? GTPropTargetRpm(SpinSpec, SpeedFraction) : 0.0;
	CurrentRpm = GTPropSpoolRpm(CurrentRpm, Target, DeltaTime, SpinSpec.SpoolSeconds);
	const double Step = GTPropStepDegrees(CurrentRpm, DeltaTime, SpinSpec.Blades, SpinSpec.MaxStepFraction);
	if (Step <= 0.0)
	{
		return;
	}
	for (FSpinner& Spinner : Spinners)
	{
		UStaticMeshComponent* Component = Spinner.Component.Get();
		if (!Component) { continue; }
		Spinner.AngleDeg = GTWrapDegrees(Spinner.AngleDeg + Step * Spinner.Spin);
		// The rotor turns about its own up axis, then takes the authored orientation (the same convention as the FOB flight assembly).
		Component->SetRelativeRotation(Spinner.Basis * FQuat(FVector::UpVector, FMath::DegreesToRadians(Spinner.AngleDeg)));
	}
}

void UGTAircraftVisualComponent::UpdateSurfaces(float DeltaTime)
{
	if (Surfaces.Num() == 0 || DeltaTime <= 0.0f) { return; }
	const double Alpha = 1.0 - FMath::Exp(-static_cast<double>(DeltaTime) / FMath::Max(0.01, SurfaceSeconds));
	FxClock += DeltaTime;
	int32 Index = -1;
	for (FSurface& Surface : Surfaces)
	{
		++Index;
		UStaticMeshComponent* Component = Surface.Component.Get();
		if (!Component) { continue; }
		const double Target = GTSurfaceTargetDeg(Surface.Spec, SurfaceDemand) * FxAuthority;
		Surface.AngleDeg += (Target - Surface.AngleDeg) * Alpha;
		// ANTIPODE at speed: flutter on top of the servo angle (the rudders flutter harder and in opposition: split), and the rudders toe out as an air brake.
		double Extra = 0.0;
		if (FxFlutterDeg > 0.001f || FxToeOutDeg > 0.001f)
		{
			const bool bRudder = Surface.Spec.YawDeg != 0.0 && Surface.Spec.PitchDeg == 0.0 && Surface.Spec.RollDeg == 0.0;
			const double Side = Surface.HingeA.Y < 0.0 ? -1.0 : 1.0;   // Unreal Y is right: the left rudder is negative
			Extra = FxFlutterDeg * GTArcade::HyperFlutterWave(FxClock, Index) * (bRudder ? 1.6 * Side : 1.0);
			if (bRudder) { Extra += Side * FxToeOutDeg; }
		}
		const double Shown = Surface.AngleDeg + Extra;
		if (FMath::Abs(Shown - Surface.ShownDeg) < 1.0e-4) { continue; }
		Surface.ShownDeg = Shown;
		// Turn about the hinge line: T(A) * R(axis, angle) * T(-A), applied to the part's own placement (the aircraft frame, before the visual scale).
		const FQuat Turn(Surface.Axis, FMath::DegreesToRadians(Shown));
		Component->SetRelativeLocationAndRotation(Surface.HingeA + Turn.RotateVector(Surface.Location - Surface.HingeA), Turn * Surface.Rotation);
	}
}

// ---- HALCYON afterburner (2026-11-28, boost session) ----------------------------------------------------------------------------------------------------
// A procedural flame at the nozzle exit: a glowing disc in the nozzle, a white-hot inner core and a longer orange outer cone, rebuilt every frame with a
// flicker, drawn with the cue material (translucent, unlit, vertex colour, eye-adapted so it reads in daylight; /Game/GroundTruth/Materials is always cooked).
// Plus a warm point light. Presentation only.

namespace
{
	// Nozzle exit of SM_Drone_FlightJet in the aircraft frame, centimetres (Blender/scripts/build_flight_jet.py: exhaust socket (X_S1 - 0.272, 0, Z_N)).
	const FVector GTJetNozzleCm(-490.2, 0.0, -4.5);
	constexpr float GTJetNozzleRadiusCm = 25.0f;
	constexpr float GTJetFlameLengthCm = 600.0f;   // 420 read short (0.3-0.4 of the jet) in the 2026-11-28 packaged stills

	FColor GTFlameColor(const FLinearColor& A, const FLinearColor& B, float T, float Alpha)
	{
		FLinearColor C = FMath::Lerp(A, B, FMath::Clamp(T, 0.0f, 1.0f));
		C.A = FMath::Clamp(Alpha, 0.0f, 1.0f);
		return C.ToFColor(false);
	}

	// A lathe along -X: Rings+1 rings from the nozzle to the tip, radius and colour per ring.
	void GTAddFlameCone(TArray<FGTCueVertex>& V, TArray<uint32>& I, float Length, float Radius, float Bulge, const FLinearColor& Hot, const FLinearColor& Cool,
		float AlphaMax, float AlphaPower, float Phase)
	{
		constexpr int32 Rings = 8;
		constexpr int32 Segs = 20;
		const uint32 Base = V.Num();
		for (int32 R = 0; R <= Rings; ++R)
		{
			const float T = float(R) / Rings;
			const float Radial = Radius * FMath::Pow(1.0f - T, 0.75f) * (1.0f + Bulge * FMath::Sin(PI * T) + 0.06f * FMath::Sin(Phase + T * 9.0f));
			const float Alpha = AlphaMax * FMath::Pow(1.0f - T, AlphaPower);
			const FColor Col = GTFlameColor(Hot, Cool, T, Alpha);
			for (int32 K = 0; K < Segs; ++K)
			{
				const float A = 2.0f * PI * K / Segs;
				FGTCueVertex Vert;
				Vert.Position = FVector3f(-T * Length, Radial * FMath::Cos(A), Radial * FMath::Sin(A));
				Vert.Color = Col;
				V.Add(Vert);
			}
		}
		for (int32 R = 0; R < Rings; ++R)
		{
			for (int32 K = 0; K < Segs; ++K)
			{
				const uint32 A0 = Base + R * Segs + K, A1 = Base + R * Segs + (K + 1) % Segs;
				const uint32 B0 = A0 + Segs, B1 = A1 + Segs;
				I.Append({ A0, B0, B1, A0, B1, A1 });
			}
		}
	}

	void GTAddNozzleDisc(TArray<FGTCueVertex>& V, TArray<uint32>& I, float Radius, float Alpha)
	{
		constexpr int32 Segs = 20;
		const uint32 Center = V.Num();
		FGTCueVertex C;
		C.Position = FVector3f(-4.0f, 0.0f, 0.0f);
		C.Color = GTFlameColor(FLinearColor(1.0f, 0.97f, 0.85f), FLinearColor::White, 0.0f, Alpha);
		V.Add(C);
		for (int32 K = 0; K < Segs; ++K)
		{
			const float A = 2.0f * PI * K / Segs;
			FGTCueVertex Rim;
			Rim.Position = FVector3f(-4.0f, Radius * FMath::Cos(A), Radius * FMath::Sin(A));
			Rim.Color = GTFlameColor(FLinearColor(1.0f, 0.62f, 0.25f), FLinearColor::White, 0.0f, 0.75f * Alpha);
			V.Add(Rim);
		}
		for (int32 K = 0; K < Segs; ++K) { I.Append({ Center, Center + 1 + K, Center + 1 + (K + 1) % Segs }); }
	}

	// ANTIPODE dual-mode plume (2026-12-08): a tight column of violet-blue shock diamonds, hot white-blue at each node, ringed by a faint violet sheath.
	void GTAddShockDiamonds(TArray<FGTCueVertex>& V, TArray<uint32>& I, float Length, float Radius, float AlphaMax, float Phase)
	{
		constexpr int32 Rings = 40;
		constexpr int32 Segs = 12;
		const uint32 Base = V.Num();
		for (int32 R = 0; R <= Rings; ++R)
		{
			const float T = float(R) / Rings;
			const float Cell = FMath::Abs(FMath::Sin(T * PI * 6.0f + Phase * 0.05f));
			const float Radial = Radius * (0.30f + 0.70f * Cell) * FMath::Pow(1.0f - T, 0.45f) * (1.0f + 0.03f * FMath::Sin(Phase + T * 17.0f));
			const float Node = 1.0f - Cell;
			const FLinearColor Colour = FMath::Lerp(FLinearColor(0.34f, 0.22f, 1.0f), FLinearColor(0.82f, 0.88f, 1.0f), Node * Node);
			const FColor C = GTFlameColor(Colour, Colour, 0.0f, AlphaMax * FMath::Pow(1.0f - T, 0.7f) * (0.55f + 0.45f * Node));
			for (int32 K = 0; K < Segs; ++K)
			{
				const float A = 2.0f * PI * K / Segs;
				FGTCueVertex Vert;
				Vert.Position = FVector3f(-T * Length, Radial * FMath::Cos(A), Radial * FMath::Sin(A));
				Vert.Color = C;
				V.Add(Vert);
			}
		}
		for (int32 R = 0; R < Rings; ++R)
		{
			for (int32 K = 0; K < Segs; ++K)
			{
				const uint32 A0 = Base + R * Segs + K, A1 = Base + R * Segs + (K + 1) % Segs;
				const uint32 B0 = A0 + Segs, B1 = A1 + Segs;
				I.Append({ A0, B0, B1, A0, B1, A1 });
			}
		}
	}

	// [Gemini GEM-FLIGHT] Bright white-blue Mach shock-diamond inner core for HALCYON's Ace Combat afterburner.
	void GTAddShockCore(TArray<FGTCueVertex>& V, TArray<uint32>& I, float Length, float Radius, float AlphaMax, float Phase)
	{
		constexpr int32 Rings = 12;
		constexpr int32 Segs = 16;
		const FLinearColor CoreHot(0.85f, 0.95f, 1.0f);
		const FLinearColor CoreCool(0.45f, 0.72f, 1.0f);
		const uint32 Base = V.Num();
		for (int32 R = 0; R <= Rings; ++R)
		{
			const float T = float(R) / Rings;
			const float Diamond = FMath::Abs(FMath::Sin(T * PI * 3.5f + Phase * 0.15f));
			const float Radial = Radius * FMath::Pow(1.0f - T, 0.65f) * (0.72f + 0.36f * Diamond);
			const float NodeBoost = 0.65f + 0.35f * Diamond * Diamond;
			const float Alpha = AlphaMax * FMath::Pow(1.0f - T, 0.9f) * NodeBoost;
			const FColor Col = GTFlameColor(CoreHot, CoreCool, T * 0.85f, Alpha);
			for (int32 K = 0; K < Segs; ++K)
			{
				const float Ang = 2.0f * PI * K / Segs;
				FGTCueVertex Vert;
				Vert.Position = FVector3f(-T * Length, Radial * FMath::Cos(Ang), Radial * FMath::Sin(Ang));
				Vert.Color = Col;
				V.Add(Vert);
			}
		}
		for (int32 R = 0; R < Rings; ++R)
		{
			for (int32 K = 0; K < Segs; ++K)
			{
				const uint32 A0 = Base + R * Segs + K, A1 = Base + R * Segs + (K + 1) % Segs;
				const uint32 B0 = A0 + Segs, B1 = A1 + Segs;
				I.Append({ A0, B0, B1, A0, B1, A1 });
			}
		}
	}
}

void UGTAircraftVisualComponent::MakeAfterburner()
{
	AActor* Owner = GetOwner();
	UMaterialInterface* Base = UGTCueMeshComponent::LoadCueMaterial();
	if (!Owner || !Base)
	{
		UE_LOG(LogGTAircraftVisual, Warning, TEXT("GTAVIS HALCYON: no afterburner (%s)"), Owner ? TEXT("cue material missing") : TEXT("no owner"));
		return;
	}
	// ANTIPODE (2026-12-07): twin nozzles 0.6 m either side of the centreline, 9.2 m aft of the origin (ArtSource/Aircraft/Nightjar nightjar_meshes.json sockets), a bigger and longer flame.
	if (AircraftId == EGTAircraftId::Nightjar)
	{
		NozzleCm = FVector(-917.0, 60.0, -30.0);
		NozzleRadiusCm = 30.0f;
		FlameLengthCm = 1500.0f;
		AfterburnerTwin = NewObject<UGTCueMeshComponent>(Owner, NAME_None, RF_Transient);
	}
	Afterburner = NewObject<UGTCueMeshComponent>(Owner, NAME_None, RF_Transient);
	AfterburnerMaterial = UMaterialInstanceDynamic::Create(Base, this);
	AfterburnerMaterial->SetScalarParameterValue(TEXT("GridStrength"), 0.0f);
	AfterburnerMaterial->SetScalarParameterValue(TEXT("FadeDistance"), 5.0f);
	AfterburnerMaterial->SetScalarParameterValue(TEXT("Boost"), 2.5f);
	Afterburner->SetCueMaterial(AfterburnerMaterial);
	Afterburner->SetupAttachment(this);
	Afterburner->SetRelativeLocation(NozzleCm);
	Afterburner->SetVisibility(false, false);
	Owner->AddInstanceComponent(Afterburner);
	Afterburner->RegisterComponent();
	if (AfterburnerTwin)
	{
		AfterburnerTwin->SetCueMaterial(AfterburnerMaterial);
		AfterburnerTwin->SetupAttachment(this);
		AfterburnerTwin->SetRelativeLocation(FVector(NozzleCm.X, -NozzleCm.Y, NozzleCm.Z));
		AfterburnerTwin->SetVisibility(false, false);
		Owner->AddInstanceComponent(AfterburnerTwin);
		AfterburnerTwin->RegisterComponent();
	}

	AfterburnerLight = NewObject<UPointLightComponent>(Owner, NAME_None, RF_Transient);
	AfterburnerLight->SetMobility(EComponentMobility::Movable);
	AfterburnerLight->SetCastShadows(false);
	AfterburnerLight->SetIntensityUnits(ELightUnits::Candelas);
	AfterburnerLight->SetIntensity(0.0f);
	AfterburnerLight->SetLightColor(FLinearColor(1.0f, 0.55f, 0.2f));
	AfterburnerLight->SetAttenuationRadius(1500.0f);
	AfterburnerLight->SetupAttachment(this);
	AfterburnerLight->SetRelativeLocation(FVector(NozzleCm.X - 120.0, 0.0, NozzleCm.Z));
	AfterburnerLight->SetVisibility(false, false);
	Owner->AddInstanceComponent(AfterburnerLight);
	AfterburnerLight->RegisterComponent();
}

void UGTAircraftVisualComponent::UpdateAfterburner(float DeltaTime)
{
	if (!Afterburner)
	{
		AfterburnerAmount = 0.0f;
		return;
	}
	// Lights fast (about 0.1 s), dies away a little slower (about 0.3 s).
	const float Target = bModelVisible ? BoostTarget : 0.0f;
	const float Tau = Target > AfterburnerAmount ? 0.10f : 0.30f;
	AfterburnerAmount += (Target - AfterburnerAmount) * (1.0f - FMath::Exp(-FMath::Max(DeltaTime, 0.0f) / Tau));
	if (Target <= 0.0f && AfterburnerAmount < 0.01f) { AfterburnerAmount = 0.0f; }
	AfterburnerTime += DeltaTime;

	// [Gemini GEM-FLIGHT] Subtle cruise mil-power nozzle glow (when flying) + Ace Combat orange plume & white-blue Mach shock-diamond core on boost.
	const float MilGlow = (bModelVisible && SpeedFraction > 0.1) ? FMath::Clamp(static_cast<float>((SpeedFraction - 0.1) / 0.6), 0.0f, 1.0f) : 0.0f;
	const bool bShow = bModelVisible && (AfterburnerAmount > 0.0f || MilGlow > 0.0f);
	Afterburner->SetVisibility(bShow, false);
	if (AfterburnerTwin) { AfterburnerTwin->SetVisibility(bShow, false); }
	if (AfterburnerLight) { AfterburnerLight->SetVisibility(bShow, false); }
	if (!bShow)
	{
		if (AfterburnerLight) { AfterburnerLight->SetIntensity(0.0f); }
		return;
	}
	const float A = AfterburnerAmount;
	const float T = AfterburnerTime;
	const float M = AircraftId == EGTAircraftId::Nightjar ? EngineMode : 0.0f;   // dual-mode blend (ANTIPODE above Mach 3.5)
	const float Flicker = 1.0f + 0.07f * FMath::Sin(T * 53.0f) + 0.05f * FMath::Sin(T * 91.7f + 1.1f) + 0.04f * FMath::FRandRange(-1.0f, 1.0f);
	TArray<FGTCueVertex> V;
	TArray<uint32> I;
	V.Reserve(600);
	I.Reserve(3200);
	const float DiscAlpha = FMath::Max(0.45f * MilGlow, 0.95f * A);
	GTAddNozzleDisc(V, I, NozzleRadiusCm * (A > 0.01f ? 0.95f : 0.88f), DiscAlpha);
	if (A > 0.0f)
	{
		const float Length = FlameLengthCm * (0.45f + 0.55f * A) * Flicker * (1.0f + 0.3f * M);
		GTAddFlameCone(V, I, Length, NozzleRadiusCm * 1.04f * (1.0f - 0.4f * M), 0.18f - 0.1f * M, FMath::Lerp(FLinearColor(1.0f, 0.62f, 0.22f), FLinearColor(0.5f, 0.38f, 1.0f), M), FMath::Lerp(FLinearColor(0.85f, 0.22f, 0.08f), FLinearColor(0.16f, 0.08f, 0.8f), M), 0.58f * A * (1.0f - 0.3f * M), 1.4f + 0.6f * M, T * 31.0f);
		GTAddShockCore(V, I, Length * 0.58f, NozzleRadiusCm * 0.56f, 0.95f * A * (1.0f - 0.7f * M), T * 43.0f);
		if (M > 0.01f) { GTAddShockDiamonds(V, I, Length * 1.0f, NozzleRadiusCm * 0.95f, M * (0.8f + 0.2f * A), T * 40.0f); }
		GTAddFlameCone(V, I, Length * 0.26f, NozzleRadiusCm * 0.42f, 0.08f, FLinearColor(0.95f, 0.98f, 1.0f), FLinearColor(0.85f, 0.95f, 1.0f), 0.90f * A * (1.0f - 0.75f * M), 1.0f, T * 61.0f + 1.5f);
	}
	else if (MilGlow > 0.0f)
	{
		const float MilLength = FlameLengthCm * (0.14f + 0.2f * M) * (0.85f + 0.15f * MilGlow) * (0.97f + 0.03f * FMath::Sin(T * 37.0f));
		GTAddFlameCone(V, I, MilLength, NozzleRadiusCm * 0.78f * (1.0f - 0.35f * M), 0.06f, FMath::Lerp(FLinearColor(1.0f, 0.68f, 0.30f), FLinearColor(0.5f, 0.38f, 1.0f), M), FMath::Lerp(FLinearColor(0.75f, 0.32f, 0.12f), FLinearColor(0.16f, 0.08f, 0.8f), M), 0.28f * MilGlow, 1.6f, T * 23.0f);
		if (M > 0.01f) { GTAddShockDiamonds(V, I, MilLength * 1.6f, NozzleRadiusCm * 0.7f, M * 0.7f * MilGlow, T * 40.0f); }
	}
	if (AfterburnerTwin) { AfterburnerTwin->SetMesh(TArray<FGTCueVertex>(V), TArray<uint32>(I)); }
	Afterburner->SetMesh(MoveTemp(V), MoveTemp(I));
	const float BoostBlend = FMath::Clamp(A * 2.0f, 0.0f, 1.0f);
	if (AfterburnerMaterial) { AfterburnerMaterial->SetScalarParameterValue(TEXT("Boost"), FMath::Lerp(1.25f * MilGlow, 2.2f + 1.4f * A * Flicker, BoostBlend)); }
	if (AfterburnerLight)
	{
		AfterburnerLight->SetLightColor(FMath::Lerp(FMath::Lerp(FLinearColor(1.0f, 0.52f, 0.18f), FLinearColor(1.0f, 0.68f, 0.38f), BoostBlend), FLinearColor(0.45f, 0.38f, 1.0f), M));
		AfterburnerLight->SetIntensity((1200.0f * MilGlow + 9500.0f * A * Flicker) * (AfterburnerTwin ? 2.5f : 1.0f));
	}
}

namespace
{
	void GTAddCueBox(TArray<FGTCueVertex>& V, TArray<uint32>& I, const FVector3f& Center, const FVector3f& HalfExtent, const FLinearColor& Color)
	{
		const FColor C = Color.ToFColor(false);
		const uint32 Base = V.Num();
		const FVector3f P[8] = {
			Center + FVector3f(-HalfExtent.X, -HalfExtent.Y, -HalfExtent.Z),
			Center + FVector3f(+HalfExtent.X, -HalfExtent.Y, -HalfExtent.Z),
			Center + FVector3f(+HalfExtent.X, +HalfExtent.Y, -HalfExtent.Z),
			Center + FVector3f(-HalfExtent.X, +HalfExtent.Y, -HalfExtent.Z),
			Center + FVector3f(-HalfExtent.X, -HalfExtent.Y, +HalfExtent.Z),
			Center + FVector3f(+HalfExtent.X, -HalfExtent.Y, +HalfExtent.Z),
			Center + FVector3f(+HalfExtent.X, +HalfExtent.Y, +HalfExtent.Z),
			Center + FVector3f(-HalfExtent.X, +HalfExtent.Y, +HalfExtent.Z),
		};
		for (int32 K = 0; K < 8; ++K)
		{
			FGTCueVertex Vert;
			Vert.Position = P[K];
			Vert.Color = C;
			V.Add(Vert);
		}
		const uint32 Quads[6][4] = {
			{ 0, 3, 2, 1 }, { 4, 5, 6, 7 }, { 0, 1, 5, 4 },
			{ 2, 3, 7, 6 }, { 1, 2, 6, 5 }, { 3, 0, 4, 7 },
		};
		for (int32 Q = 0; Q < 6; ++Q)
		{
			I.Append({ Base + Quads[Q][0], Base + Quads[Q][1], Base + Quads[Q][2], Base + Quads[Q][0], Base + Quads[Q][2], Base + Quads[Q][3] });
		}
	}

	void GTAddNoseChevron(TArray<FGTCueVertex>& V, TArray<uint32>& I, float XBack, float XTip, float YSpan, float ZMid, float ZHalf, const FLinearColor& Color)
	{
		const FColor C = Color.ToFColor(false);
		const uint32 Base = V.Num();
		// Octahedral-style sharp forward pointer spear along +X so the aircraft nose reads cleanly from any camera angle.
		const FVector3f Pts[6] = {
			FVector3f(XTip, 0.0f, ZMid),
			FVector3f(XBack, -YSpan, ZMid),
			FVector3f(XBack + 0.25f * (XTip - XBack), 0.0f, ZMid),
			FVector3f(XBack, +YSpan, ZMid),
			FVector3f(XBack + 0.22f * (XTip - XBack), 0.0f, ZMid + ZHalf),
			FVector3f(XBack + 0.22f * (XTip - XBack), 0.0f, ZMid - ZHalf),
		};
		for (int32 K = 0; K < 6; ++K)
		{
			FGTCueVertex Vert;
			Vert.Position = Pts[K];
			Vert.Color = C;
			V.Add(Vert);
		}
		I.Append({
			Base + 0, Base + 1, Base + 4,  Base + 0, Base + 4, Base + 3,
			Base + 0, Base + 5, Base + 1,  Base + 0, Base + 3, Base + 5,
			Base + 1, Base + 2, Base + 4,  Base + 3, Base + 4, Base + 2,
			Base + 2, Base + 1, Base + 5,  Base + 2, Base + 5, Base + 3,
		});
	}
}

void UGTAircraftVisualComponent::MakeNavCue()
{
	AActor* Owner = GetOwner();
	UMaterialInterface* Base = UGTCueMeshComponent::LoadCueMaterial();
	if (!Owner || !Base)
	{
		return;
	}
	NavCue = NewObject<UGTCueMeshComponent>(Owner, NAME_None, RF_Transient);
	NavCueMaterial = UMaterialInstanceDynamic::Create(Base, this);
	NavCueMaterial->SetScalarParameterValue(TEXT("GridStrength"), 0.0f);
	NavCueMaterial->SetScalarParameterValue(TEXT("FadeDistance"), 5.0f);
	NavCueMaterial->SetScalarParameterValue(TEXT("Boost"), 2.8f);
	NavCue->SetCueMaterial(NavCueMaterial);
	NavCue->SetupAttachment(this);
	NavCue->SetRelativeLocation(FVector::ZeroVector);
	NavCue->SetVisibility(bModelVisible, false);
	Owner->AddInstanceComponent(NavCue);
	NavCue->RegisterComponent();

	TArray<FGTCueVertex> V;
	TArray<uint32> I;
	const FLinearColor FrontCyanGreen(0.10f, 1.0f, 0.78f, 0.95f);
	const FLinearColor RearRedOrange(1.0f, 0.26f, 0.08f, 0.95f);

	// Front directional spear chevron (+X nose). The four square motor beacons above the corner rotors were removed on request (2026-12-01).
	GTAddNoseChevron(V, I, 62.0f, 125.0f, 18.0f, 2.0f, 4.5f, FrontCyanGreen);

	// Rear red-orange tail strobe bar so the tail-facing chase view is unmistakable.
	GTAddCueBox(V, I, FVector3f(-62.0f, 0.0f, 4.0f), FVector3f(3.5f, 17.0f, 2.6f), RearRedOrange);

	NavCue->SetMesh(MoveTemp(V), MoveTemp(I));
}
