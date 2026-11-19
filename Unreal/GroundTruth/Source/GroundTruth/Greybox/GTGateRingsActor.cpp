#include "Greybox/GTGateRingsActor.h"

#include "Camera/PlayerCameraManager.h"
#include "Engine/World.h"
#include "GroundTruth.h"
#include "Greybox/GTCueMeshComponent.h"
#include "Greybox/GTFlightCueLogic.h"
#include "Greybox/GTFlightCuesSubsystem.h"
#include "Greybox/GTGeoMapper.h"
#include "Greybox/GTGreyboxPawn.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInterface.h"

namespace
{
	constexpr int32 GTRingSegments = 40;
	const FLinearColor GTRingHint(1.0f, 0.55f, 0.05f);
	const FLinearColor GTRingPassed(0.10f, 0.85f, 0.95f);

	FColor ToColour(float R, float G, float B, float Alpha)
	{
		const auto C = [](float V) { return static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(V * 255.0f), 0, 255)); };
		return FColor(C(R), C(G), C(B), C(Alpha));
	}
}

AGTGateRingsActor::AGTGateRingsActor()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;
	Mesh = CreateDefaultSubobject<UGTCueMeshComponent>(TEXT("RingMesh"));
	SetRootComponent(Mesh);
}

void AGTGateRingsActor::BeginPlay()
{
	Super::BeginPlay();
	if (UGTFlightCuesSubsystem* Cues = GetWorld() ? GetWorld()->GetSubsystem<UGTFlightCuesSubsystem>() : nullptr)
	{
		Cues->OnGatePassed.AddDynamic(this, &AGTGateRingsActor::HandleGatePassed);
	}
}

void AGTGateRingsActor::EndPlay(const EEndPlayReason::Type Reason)
{
	if (UGTFlightCuesSubsystem* Cues = GetWorld() ? GetWorld()->GetSubsystem<UGTFlightCuesSubsystem>() : nullptr)
	{
		Cues->OnGatePassed.RemoveDynamic(this, &AGTGateRingsActor::HandleGatePassed);
	}
	Super::EndPlay(Reason);
}

void AGTGateRingsActor::Build(const std::vector<FGTGate>& Gates, const FGTGeoMapper& Mapper)
{
	Frames.Reset();
	States.Reset();
	PassTime.Reset();
	BurstTier.Reset();
	if (Gates.empty()) { return; }
	TArray<FVector> Centres;
	TArray<FQuat> Quats;
	for (const FGTGate& G : Gates)
	{
		// The ring stands upright across the horizontal part of the gate's forward direction.
		FGTVec3 Forward(G.Forward.X, G.Forward.Y, 0.0);
		Forward = Forward.GetSafeNormal(1.e-6, FGTVec3(0.0, 1.0, 0.0));
		FVector Centre;
		FQuat Frame;
		Mapper.CoreFrameToWorld(G.CentreM, Forward, FGTVec3::Up(), Centre, Frame);
		Centres.Add(Centre);
		Quats.Add(Frame);
	}
	Origin = Centres[0];
	SetActorLocation(Origin);
	for (int32 I = 0; I < Centres.Num(); ++I)
	{
		FGateFrame F;
		F.CentreWorld = Centres[I];
		F.CentreLocal = Centres[I] - Origin;
		F.Frame = Quats[I];
		F.RadiusM = Gates[static_cast<size_t>(I)].RadiusM;
		Frames.Add(F);
	}
	States.Init(GTCue::kGateOpen, Frames.Num());
	PassTime.Init(-1.0, Frames.Num());
	BurstTier.Init(0, Frames.Num());
}

void AGTGateRingsActor::BuildFinale(const FGTVec3& CentreM, double RadiusM, const FGTGeoMapper& Mapper)
{
	bHasFinale = RadiusM > 1.0;
	if (!bHasFinale) { return; }
	FinaleWorld = Mapper.CoreToWorld(CentreM);
	FinaleRadiusM = RadiusM;
	if (Frames.IsEmpty())
	{
		Origin = FinaleWorld;
		SetActorLocation(Origin);
	}
}

void AGTGateRingsActor::ApplyStates(const std::vector<EGTGateState>& NewStates)
{
	if (static_cast<int32>(NewStates.size()) != Frames.Num()) { return; }
	for (int32 I = 0; I < Frames.Num(); ++I)
	{
		const EGTGateState S = NewStates[static_cast<size_t>(I)];
		States[I] = S == EGTGateState::Passed ? GTCue::kGatePassed : (S == EGTGateState::Missed ? GTCue::kGateMissed : GTCue::kGateOpen);
	}
}

void AGTGateRingsActor::HandleGatePassed(int32 Streak, int32 GateIndex, int32 /*Points*/, bool /*bBullseye*/)
{
	if (!Frames.IsValidIndex(GateIndex) || !GetWorld()) { return; }
	PassTime[GateIndex] = GetWorld()->GetTimeSeconds();
	BurstTier[GateIndex] = GTCue::StreakTier(Streak);
}

void AGTGateRingsActor::AppendRing(TArray<FGTCueVertex>& Vertices, TArray<uint32>& Indices, const FGateFrame& Gate, double RadiusScale, double TubeM, const FColor& Colour, bool bTube) const
{
	// A square-section tube (so the ring reads from the side as well as head on) plus a soft halo that fades outward.
	const double R = Gate.RadiusM * RadiusScale * 100.0;
	const double T = TubeM * 100.0;
	const double L = 120.0;      // half length along the flight direction, cm
	const auto Point = [&](double Radial, double Axial, double Angle)
	{
		return FVector3f(Gate.CentreLocal + Gate.Frame.RotateVector(FVector(Axial, Radial * FMath::Cos(Angle), Radial * FMath::Sin(Angle))));
	};
	const auto Quad = [&](const FVector3f& A, const FVector3f& B, const FVector3f& C, const FVector3f& D, const FColor& CA, const FColor& CB, const FColor& CC, const FColor& CD)
	{
		const uint32 First = static_cast<uint32>(Vertices.Num());
		FGTCueVertex V;
		V.Position = A; V.Color = CA; Vertices.Add(V);
		V.Position = B; V.Color = CB; Vertices.Add(V);
		V.Position = C; V.Color = CC; Vertices.Add(V);
		V.Position = D; V.Color = CD; Vertices.Add(V);
		Indices.Append({First, First + 1, First + 2, First + 2, First + 1, First + 3});
	};
	const FColor Clear(Colour.R, Colour.G, Colour.B, 0);
	const FColor Soft(Colour.R, Colour.G, Colour.B, static_cast<uint8>(Colour.A * 0.65f));
	for (int32 K = 0; K < GTRingSegments; ++K)
	{
		const double A0 = 2.0 * PI * K / GTRingSegments;
		const double A1 = 2.0 * PI * (K + 1) / GTRingSegments;
		if (bTube)
		{
			Quad(Point(R + T, -L, A0), Point(R + T, -L, A1), Point(R + T, L, A0), Point(R + T, L, A1), Colour, Colour, Colour, Colour);   // outer face
			Quad(Point(R - T, -L, A0), Point(R - T, -L, A1), Point(R - T, L, A0), Point(R - T, L, A1), Colour, Colour, Colour, Colour);   // inner face
			Quad(Point(R - T, L, A0), Point(R - T, L, A1), Point(R + T, L, A0), Point(R + T, L, A1), Colour, Colour, Colour, Colour);     // front
			Quad(Point(R - T, -L, A0), Point(R - T, -L, A1), Point(R + T, -L, A0), Point(R + T, -L, A1), Colour, Colour, Colour, Colour); // back
		}
		// Halo: from the tube outward to five tubes out, opacity falling to nothing.
		Quad(Point(R + T, 0.0, A0), Point(R + T, 0.0, A1), Point(R + 6.0 * T, 0.0, A0), Point(R + 6.0 * T, 0.0, A1), Soft, Soft, Clear, Clear);
		Quad(Point(R - T, 0.0, A0), Point(R - T, 0.0, A1), Point(R - 4.0 * T, 0.0, A0), Point(R - 4.0 * T, 0.0, A1), Soft, Soft, Clear, Clear);
	}
}

void AGTGateRingsActor::AppendFlatRing(TArray<FGTCueVertex>& Vertices, TArray<uint32>& Indices, const FGateFrame& Gate, double RadiusM, double WidthM, const FColor& Colour) const
{
	const double R = RadiusM * 100.0;
	const double W = WidthM * 100.0;
	const FColor Clear(Colour.R, Colour.G, Colour.B, 0);
	const auto Point = [&](double Radial, double Angle) { return FVector3f(Gate.CentreLocal + Gate.Frame.RotateVector(FVector(0.0, Radial * FMath::Cos(Angle), Radial * FMath::Sin(Angle)))); };
	for (int32 K = 0; K < GTRingSegments; ++K)
	{
		const double A0 = 2.0 * PI * K / GTRingSegments;
		const double A1 = 2.0 * PI * (K + 1) / GTRingSegments;
		const uint32 First = static_cast<uint32>(Vertices.Num());
		FGTCueVertex V;
		V.Position = Point(R - W, A0); V.Color = Clear; Vertices.Add(V);
		V.Position = Point(R - W, A1); V.Color = Clear; Vertices.Add(V);
		V.Position = Point(R, A0); V.Color = Colour; Vertices.Add(V);
		V.Position = Point(R, A1); V.Color = Colour; Vertices.Add(V);
		V.Position = Point(R + W, A0); V.Color = Clear; Vertices.Add(V);
		V.Position = Point(R + W, A1); V.Color = Clear; Vertices.Add(V);
		Indices.Append({First, First + 1, First + 2, First + 2, First + 1, First + 3, First + 2, First + 3, First + 4, First + 4, First + 3, First + 5});
	}
}

void AGTGateRingsActor::AppendFinale(TArray<FGTCueVertex>& Vertices, TArray<uint32>& Indices, const FVector& CameraLocation, double Now, bool bOverview) const
{
	// Green (the gates are amber and cyan): a dome of stacked rings over the goal circle, a ring on the ground at its radius, and a tall beam that clears the
	// canyon walls so the finish can be seen from the start of the run.
	const FVector Base = FinaleWorld - Origin;
	const double DistanceM = FVector::Dist(CameraLocation, FinaleWorld) / 100.0;
	const float Pulse = 0.8f + 0.2f * FMath::Sin(static_cast<float>(Now) * 3.0f);
	const float Alpha = (bOverview ? 0.45f : 0.9f) * Pulse;
	const FColor Colour = ToColour(0.20f, 1.0f, 0.65f, Alpha);
	const FColor Faint = ToColour(0.20f, 1.0f, 0.65f, Alpha * 0.5f);
	const double Tube = FMath::Clamp(DistanceM * 0.004, 0.6, 3.0);
	FGateFrame Ring;
	Ring.Frame = FQuat::FindBetweenNormals(FVector::ForwardVector, FVector::UpVector);   // the ring's axis (its X) points up: a horizontal circle
	Ring.RadiusM = FinaleRadiusM;
	static const double LatitudeDeg[] = {0.0, 30.0, 55.0, 75.0};
	for (const double Lat : LatitudeDeg)
	{
		const double Rad = FMath::DegreesToRadians(Lat);
		Ring.CentreLocal = Base + FVector(0.0, 0.0, FMath::Sin(Rad) * FinaleRadiusM * 100.0);
		AppendRing(Vertices, Indices, Ring, FMath::Cos(Rad), Tube, Lat == 0.0 ? Colour : Faint, true);
	}
	Ring.CentreLocal = Base + FVector(0.0, 0.0, 50.0);
	AppendFlatRing(Vertices, Indices, Ring, FinaleRadiusM, 1.6, Colour);
	// the beam: two crossed vertical quads, bright at the ground and fading to nothing 170 m up
	const double Height = 17000.0, Half = FMath::Clamp(DistanceM * 0.004, 0.8, 4.0) * 100.0;
	const FColor Top(Colour.R, Colour.G, Colour.B, 0);
	for (int32 Cross = 0; Cross < 2; ++Cross)
	{
		const FVector Side = Cross == 0 ? FVector(Half, 0.0, 0.0) : FVector(0.0, Half, 0.0);
		const uint32 First = static_cast<uint32>(Vertices.Num());
		FGTCueVertex V;
		V.Position = FVector3f(Base - Side); V.Color = Colour; Vertices.Add(V);
		V.Position = FVector3f(Base + Side); V.Color = Colour; Vertices.Add(V);
		V.Position = FVector3f(Base - Side + FVector(0.0, 0.0, Height)); V.Color = Top; Vertices.Add(V);
		V.Position = FVector3f(Base + Side + FVector(0.0, 0.0, Height)); V.Color = Top; Vertices.Add(V);
		Indices.Append({First, First + 1, First + 2, First + 2, First + 1, First + 3});
	}
}

void AGTGateRingsActor::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	UWorld* World = GetWorld();
	UGTFlightCuesSubsystem* Cues = World ? World->GetSubsystem<UGTFlightCuesSubsystem>() : nullptr;
	if (!Cues || (Frames.IsEmpty() && !bHasFinale)) { return; }
	const bool bFly = Cues->IsFlying();
	const bool bOverview = !bFly && Cues->IsBeforeRun();
	if (!bFly && !bOverview) { Mesh->ClearMesh(); return; }
	if (!Material && !bMaterialTried)
	{
		bMaterialTried = true;
		Material = UGTCueMeshComponent::LoadCueMaterial();
		if (Material) { Mesh->SetCueMaterial(Material); }
		else { UE_LOG(LogGroundTruth, Warning, TEXT("Cues: /Game/GroundTruth/Materials/M_GT_RadarCueBand is missing (run Scripts/hud_make_cue_material.py in the editor); the gate rings are not drawn.")); }
	}
	if (!Material) { return; }

	const double Now = World->GetTimeSeconds();
	// A fresh run puts every gate back to open: forget the old passes.
	bool bAnyDone = false;
	for (uint8 S : States) { bAnyDone = bAnyDone || S != GTCue::kGateOpen; }
	if (!bAnyDone) { for (double& T : PassTime) { T = -1.0; } }

	FVector CameraLocation = GetActorLocation();
	FVector CameraForward = FVector::ForwardVector;
	if (const APlayerCameraManager* Camera = UGameplayStatics::GetPlayerCameraManager(this, 0))
	{
		CameraLocation = Camera->GetCameraLocation();
		CameraForward = Camera->GetCameraRotation().Vector();
	}
	std::vector<uint8> StateVector(States.GetData(), States.GetData() + States.Num());
	const int32 Next = GTCue::NextOpenGate(StateVector);
	const int32 Hint = GTCue::HintGate(StateVector);
	const int32 Tier = GTCue::StreakTier(Cues->GetGateStreak());
	const float Pulse = 0.86f + 0.14f * FMath::Sin(static_cast<float>(Now) * 4.0f);

	FVector AircraftLocal = FVector::ZeroVector;
	if (const AGTGreyboxPawn* Pawn = Cues->GetPawn()) { if (Pawn->HasMission()) { AircraftLocal = Pawn->GetMapper().CoreToWorld(Pawn->GetRun().GetRenderPosition()) - Origin; } }

	TArray<FGTCueVertex> Vertices;
	TArray<uint32> Indices;
	for (int32 I = 0; I < (bGatesDrawn ? Frames.Num() : 0); ++I)
	{
		const FGateFrame& Gate = Frames[I];
		const double DistanceM = FVector::Dist(CameraLocation, Gate.CentreWorld) / 100.0;
		float Alpha = 0.0f;
		FColor Colour = FColor::White;
		bool bTube = true;
		if (bOverview)
		{
			if (States[I] != GTCue::kGateOpen) { continue; }
			Alpha = 0.38f;
			Colour = ToColour(GTRingHint.R, GTRingHint.G, GTRingHint.B, Alpha);
		}
		else if (States[I] == GTCue::kGateOpen && I == Next)
		{
			const GTCue::FRgb C = GTCue::NextRingColour(Tier);
			Alpha = GTCue::GateAlpha(GTCue::kGateOpen, 0, 0.0f, -1.0) * Pulse;
			Colour = ToColour(C.R, C.G, C.B, Alpha);
		}
		else if (States[I] == GTCue::kGateOpen && I == Hint)
		{
			Alpha = FMath::Max(0.5f, GTCue::GateAlpha(GTCue::kGateOpen, 1, 0.0f, -1.0));
			Colour = ToColour(GTRingHint.R, GTRingHint.G, GTRingHint.B, Alpha);
			bTube = true;
		}
		else if (States[I] == GTCue::kGatePassed)
		{
			const FVector ToGate = (Gate.CentreWorld - CameraLocation).GetSafeNormal();
			const float LookBack = GTCue::LookBackAlpha(FVector::DotProduct(CameraForward, ToGate), DistanceM);
			const double SincePass = PassTime[I] >= 0.0 ? Now - PassTime[I] : -1.0;
			Alpha = GTCue::GateAlpha(GTCue::kGatePassed, 0, LookBack, SincePass);
			Colour = ToColour(GTRingPassed.R, GTRingPassed.G, GTRingPassed.B, Alpha);
		}
		if (Alpha > 0.01f)
		{
			// Rings stay readable from far away: the tube widens with the distance.
			// 2026-11-19: bolder (was 0.0035 per m, 0.9 to 2.4 m): the rings read pale and thin against bright terrain.
			const double Tube = FMath::Clamp(DistanceM * 0.0055, 1.5, 3.6);
			AppendRing(Vertices, Indices, Gate, 1.0, Tube, Colour, bTube);
		}
		// The burst of a pass: expanding rings, more of them and brighter at the streak steps.
		if (PassTime[I] >= 0.0)
		{
			const double Age = Now - PassTime[I];
			const int32 BurstTierNow = BurstTier[I];
			const GTCue::FRgb BC = GTCue::BurstColour(BurstTierNow);
			const float Intensity = GTCue::BurstIntensity(BurstTierNow);
			for (int32 K = 0; K < GTCue::BurstRingCount(BurstTierNow); ++K)
			{
				const GTCue::FBurstFrame F = GTCue::BurstFrame(Age, K);
				if (F.Alpha <= 0.01f) { continue; }
				// The rings open around the aircraft and travel with it (0.9 m to 3.2 m): the chase camera is only about 7 m behind
				// the aircraft (wingspan under 3 m), so a ring left at the gate, or a bigger one, would sit off the edge of the picture.
				FGateFrame Around = Gate;
				Around.CentreLocal = AircraftLocal;
				AppendFlatRing(Vertices, Indices, Around, 0.9 + 2.3 * (F.RadiusScale - 0.2), 0.14, ToColour(BC.R, BC.G, BC.B, FMath::Min(1.0f, 0.8f * F.Alpha * Intensity)));
			}
		}
	}
	if (bHasFinale) { AppendFinale(Vertices, Indices, CameraLocation, Now, bOverview); }
	Mesh->SetWorldLocation(Origin);
	Mesh->SetMesh(MoveTemp(Vertices), MoveTemp(Indices));
}
