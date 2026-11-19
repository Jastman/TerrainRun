// Ground Truth aircraft visual (gt-assets). See GTAircraftVisual.h.

#include "Aircraft/GTAircraftVisual.h"

#include "Components/StaticMeshComponent.h"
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
	Parts.Reset();
	GroundComponents.Reset();
	Spinners.Reset();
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
	UStaticMesh* BodyMesh = GTVisualLoadMesh(Spec->Body.MeshPath);
	if (!BodyMesh)
	{
		SetFallback(FString::Printf(TEXT("%s body mesh not imported: %s"), *Name, *GTVisualString(Spec->Body.MeshPath)));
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

	Body = MakePart(BodyMesh, Spec->Body, false);
	if (!Body)
	{
		SetFallback(FString::Printf(TEXT("%s: could not create the body component"), *Name));
		return;
	}
	Parts.Add(Body);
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

	bAuthored = true;
	CurrentRpm = bPropsRunning ? GTPropTargetRpm(SpinSpec, SpeedFraction) : 0.0;
	SetComponentTickEnabled(Spinners.Num() > 0);
	Status = FString::Printf(TEXT("%s: authored model %s%s, %d rotor(s), %d ground part(s)"), *Name, *GTVisualString(Spec->SourceModel.empty() ? Spec->Body.MeshPath : Spec->SourceModel),
		VisualScale != 1.0 ? *FString::Printf(TEXT(" at scale %.2f"), VisualScale) : TEXT(""), Spinners.Num(), GroundComponents.Num());
	LastLoggedStatus.Reset();
	UE_LOG(LogGTAircraftVisual, Display, TEXT("GTAVIS %s"), *Status);
}

void UGTAircraftVisualComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!bAuthored || Spinners.Num() == 0)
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
