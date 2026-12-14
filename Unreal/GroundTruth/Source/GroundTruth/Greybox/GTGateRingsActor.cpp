#include "Greybox/GTGateRingsActor.h"

#include "Camera/PlayerCameraManager.h"
#include "Engine/World.h"
#include "GroundTruth.h"
#include "Arcade/GTArcadeCamera.h"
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
	// 2026-12-01 (Jake: on PETREL Waimea the castle splat covered the last gate and the finale). Gaussian splats are a translucent Niagara system that writes no
	// depth, so ring-versus-splat order is the per-primitive translucency sort: the ring mesh spans the whole route, its bounds centre sits mid-route, and near the end
	// the splat's centre is closer, so the splat drew last and painted over the rings. A higher priority draws the rings after every default (0) translucent
	// primitive, splats included: a gate or the finale behind the target now shows through it, which is what a "fly here" cue should do.
	Mesh->TranslucencySortPriority = 10;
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
	bFinaleAerial = false;
	if (!bHasFinale) { return; }
	FinaleWorld = Mapper.CoreToWorld(CentreM);
	FinaleRadiusM = RadiusM;
	if (Frames.IsEmpty())
	{
		Origin = FinaleWorld;
		SetActorLocation(Origin);
	}
}

void AGTGateRingsActor::BuildFinaleAerial(const FGTVec3& CentreM, const FGTVec3& ForwardM, double RadiusM, const FGTGeoMapper& Mapper)
{
	bHasFinale = RadiusM > 1.0;
	bFinaleAerial = bHasFinale;
	if (!bHasFinale) { return; }
	FGTVec3 Forward(ForwardM.X, ForwardM.Y, 0.0);
	Forward = Forward.GetSafeNormal(1.e-6, FGTVec3(0.0, 1.0, 0.0));
	// The portal plane is where the approach enters the goal circle (the goal test is that circle, horizontal, at any height).
	const FGTVec3 PlaneCentreM(CentreM.X - Forward.X * RadiusM, CentreM.Y - Forward.Y * RadiusM, CentreM.Z);
	Mapper.CoreFrameToWorld(PlaneCentreM, Forward, FGTVec3::Up(), FinaleWorld, FinaleFrame);
	FinaleRadiusM = RadiusM;
	if (Frames.IsEmpty())
	{
		Origin = FinaleWorld;
		SetActorLocation(Origin);
	}
}

void AGTGateRingsActor::BuildPickups(const std::vector<GTArcade::PowerUps::FPickup>& Pickups, const FGTGeoMapper& Mapper)
{
	PickupLocal.Reset();
	PickupKind.Reset();
	PickupTaken.Reset();
	PickupTakenAt.Reset();
	if (Frames.IsEmpty()) { return; }   // the origin is the first gate's
	for (const GTArcade::PowerUps::FPickup& P : Pickups)
	{
		PickupLocal.Add(Mapper.CoreToWorld(P.CentreM) - Origin);
		PickupKind.Add(static_cast<uint8>(P.Kind));
		PickupTaken.Add(0);
		PickupTakenAt.Add(-1.0);
	}
}

void AGTGateRingsActor::ApplyPickups(const GTArcade::PowerUps::FTracker& Tracker)
{
	const double Now = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
	for (int32 I = 0; I < PickupTaken.Num(); ++I)
	{
		const uint8 Taken = Tracker.IsTaken(static_cast<size_t>(I)) ? 1 : 0;
		if (Taken && !PickupTaken[I]) { PickupTakenAt[I] = Now; }   // the flash starts now
		if (!Taken) { PickupTakenAt[I] = -1.0; }
		PickupTaken[I] = Taken;
	}
}

void AGTGateRingsActor::AppendPickups(TArray<FGTCueVertex>& Vertices, TArray<uint32>& Indices, const FVector& CameraLocalCm, const FVector& AircraftLocalCm, double Now, bool bOverview) const
{
	using GTArcade::PowerUps::EKind;
	const auto KindColour = [](uint8 K)
	{
		switch (static_cast<EKind>(K))
		{
		case EKind::Boost: return FLinearColor(0.35f, 1.0f, 0.55f);    // green
		case EKind::Double: return FLinearColor(1.0f, 0.35f, 0.9f);    // magenta
		case EKind::Wide: return FLinearColor(0.35f, 0.8f, 1.0f);      // sky blue
		default: return FLinearColor(1.0f, 0.82f, 0.2f);               // gold
		}
	};
	for (int32 I = 0; I < PickupLocal.Num(); ++I)
	{
		const FLinearColor Base = KindColour(PickupKind[I]);
		if (PickupTaken[I])
		{
			// The pickup flash: the gate-pass burst (expanding rings round the aircraft, GTCue::BurstFrame) in the pickup's colour, one more ring than a plain pass.
			const double Age = PickupTakenAt[I] >= 0.0 ? Now - PickupTakenAt[I] : -1.0;
			if (Age < 0.0 || bOverview) { continue; }
			FGateFrame Around;
			Around.CentreLocal = AircraftLocalCm;
			Around.Frame = FQuat::Identity;
			for (int32 K = 0; K < 4; ++K)
			{
				const GTCue::FBurstFrame F = GTCue::BurstFrame(Age, K);
				if (F.Alpha <= 0.01f) { continue; }
				AppendFlatRing(Vertices, Indices, Around, 0.9 + 1.7 * (F.RadiusScale - 0.2), 0.1, ToColour(Base.R, Base.G, Base.B, FMath::Min(1.0f, 0.95f * F.Alpha)), 96);
			}
			continue;
		}
		const float A = bOverview ? 0.4f : 1.0f;
		const double Bob = 50.0 * FMath::Sin(Now * 2.0 + I);
		const FVector C = PickupLocal[I] + FVector(0.0, 0.0, Bob);
		const double Spin = Now * 1.6 + I;
		const FVector Dir(FMath::Cos(Spin), FMath::Sin(Spin), 0.0), Side(-FMath::Sin(Spin), FMath::Cos(Spin), 0.0), Up(0.0, 0.0, 1.0);
		const double S = 260.0;   // base size, cm (a 2.6 m icon, the pickup itself still counts within 16 m)
		const double Dist = FVector::Dist(C, CameraLocalCm);
		const double LineW = FMath::Clamp(Dist * 0.0016, 9.0, 55.0);   // edge half-width in cm: thin, grows slowly with distance so it never vanishes
		const FColor Face = ToColour(Base.R * 0.55f, Base.G * 0.55f, Base.B * 0.55f, A * 0.42f);
		const FColor Edge = ToColour(Base.R, Base.G, Base.B, A);
		const FColor EdgeClear = ToColour(Base.R, Base.G, Base.B, 0.0f);
		const auto P = [&](double X, double Y, double Z) { return C + Dir * X + Side * Y + Up * Z; };
		const auto Tri = [&](const FVector& P0, const FVector& P1, const FVector& P2)
		{
			const uint32 First = static_cast<uint32>(Vertices.Num());
			FGTCueVertex V;
			V.Position = FVector3f(P0); V.Color = Face; Vertices.Add(V);
			V.Position = FVector3f(P1); V.Color = Face; Vertices.Add(V);
			V.Position = FVector3f(P2); V.Color = Face; Vertices.Add(V);
			Indices.Append({First, First + 1, First + 2, First, First + 2, First + 1});
		};
		// An edge is a bright line with soft (anti-aliased) sides, a camera-facing strip.
		const auto EdgeLine = [&](const FVector& P0, const FVector& P1)
		{
			const FVector Along = P1 - P0;
			const FVector ToCam = CameraLocalCm - (P0 + P1) * 0.5;
			const FVector N = FVector::CrossProduct(Along, ToCam).GetSafeNormal() * LineW;
			const uint32 First = static_cast<uint32>(Vertices.Num());
			FGTCueVertex V;
			V.Position = FVector3f(P0 - N); V.Color = EdgeClear; Vertices.Add(V);
			V.Position = FVector3f(P1 - N); V.Color = EdgeClear; Vertices.Add(V);
			V.Position = FVector3f(P0); V.Color = Edge; Vertices.Add(V);
			V.Position = FVector3f(P1); V.Color = Edge; Vertices.Add(V);
			V.Position = FVector3f(P0 + N); V.Color = EdgeClear; Vertices.Add(V);
			V.Position = FVector3f(P1 + N); V.Color = EdgeClear; Vertices.Add(V);
			Indices.Append({First, First + 1, First + 2, First + 2, First + 1, First + 3, First + 2, First + 3, First + 4, First + 4, First + 3, First + 5});
		};
		// A bipyramid (4 sides): Top/Bottom points, an equator of Radius, centred at Centre.
		const auto Bipyramid = [&](double Cy, double Radius, double Height)
		{
			const FVector Tp = P(0, Cy, Height), Bt = P(0, Cy, -Height);
			const FVector Eq[4] = { P(Radius, Cy, 0), P(0, Cy + Radius, 0), P(-Radius, Cy, 0), P(0, Cy - Radius, 0) };
			for (int32 K = 0; K < 4; ++K)
			{
				Tri(Tp, Eq[K], Eq[(K + 1) % 4]);
				Tri(Bt, Eq[K], Eq[(K + 1) % 4]);
				EdgeLine(Tp, Eq[K]); EdgeLine(Bt, Eq[K]); EdgeLine(Eq[K], Eq[(K + 1) % 4]);
			}
		};
		FGateFrame Flat;
		Flat.CentreLocal = C;
		const double RingW = FMath::Clamp(Dist * 0.0000016, 0.05, 0.22);
		switch (static_cast<EKind>(PickupKind[I]))
		{
		case EKind::Boost:   // a tall arrowhead: speed
			Bipyramid(0.0, 0.62 * S, 1.9 * S);
			break;
		case EKind::Double:  // two diamonds side by side: times two
			Bipyramid(-0.78 * S, 0.5 * S, 1.2 * S);
			Bipyramid(0.78 * S, 0.5 * S, 1.2 * S);
			break;
		case EKind::Wide:    // a wide flat diamond with a ring round it: bigger gates
			Bipyramid(0.0, 1.9 * S, 0.65 * S);
			Flat.Frame = FQuat::FindBetweenNormals(FVector::XAxisVector, FVector::ZAxisVector);
			AppendFlatRing(Vertices, Indices, Flat, 2.6 * S / 100.0, RingW, Edge, 96);
			break;
		default:             // CASH: a coin, a 12-sided disc standing on its edge
		{
			const int32 N = 12;
			const double Rad = 1.05 * S, Half = 0.16 * S;
			for (int32 K = 0; K < N; ++K)
			{
				const double A0 = 2.0 * PI * K / N, A1 = 2.0 * PI * (K + 1) / N;
				const FVector F0 = P(Half, Rad * FMath::Cos(A0), Rad * FMath::Sin(A0)), F1 = P(Half, Rad * FMath::Cos(A1), Rad * FMath::Sin(A1));
				const FVector B0 = P(-Half, Rad * FMath::Cos(A0), Rad * FMath::Sin(A0)), B1 = P(-Half, Rad * FMath::Cos(A1), Rad * FMath::Sin(A1));
				Tri(P(Half, 0, 0), F0, F1);
				Tri(P(-Half, 0, 0), B0, B1);
				Tri(F0, B0, F1); Tri(F1, B0, B1);
				EdgeLine(F0, F1); EdgeLine(B0, B1); EdgeLine(F0, B0);
			}
			break;
		}
		}
		// A halo ring round every kind (thin, 96 segments) and a faint beam so one can be found from far away.
		Flat.Frame = FQuat::FindBetweenNormals(FVector::XAxisVector, FVector::ZAxisVector);
		AppendFlatRing(Vertices, Indices, Flat, 3.6 * S / 100.0, RingW, ToColour(Base.R, Base.G, Base.B, A * 0.8f), 96);
		const FColor BeamTop(Edge.R, Edge.G, Edge.B, 0);
		const FColor BeamBase(Edge.R, Edge.G, Edge.B, static_cast<uint8>(Edge.A * 0.22f));
		for (int32 K = 0; K < 2; ++K)
		{
			const FVector Across = (K == 0 ? FVector::XAxisVector : FVector::YAxisVector) * 35.0;
			const uint32 First = static_cast<uint32>(Vertices.Num());
			FGTCueVertex V;
			V.Position = FVector3f(C - Across); V.Color = BeamBase; Vertices.Add(V);
			V.Position = FVector3f(C + Across); V.Color = BeamBase; Vertices.Add(V);
			V.Position = FVector3f(C - Across + FVector(0, 0, 6000.0)); V.Color = BeamTop; Vertices.Add(V);
			V.Position = FVector3f(C + Across + FVector(0, 0, 6000.0)); V.Color = BeamTop; Vertices.Add(V);
			Indices.Append({First, First + 1, First + 2, First + 2, First + 1, First + 3});
		}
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

void AGTGateRingsActor::AppendRing(TArray<FGTCueVertex>& Vertices, TArray<uint32>& Indices, const FGateFrame& Gate, double RadiusScale, double TubeM, const FColor& Colour, bool bTube, float HaloScale) const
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
	// [Gemini GEM-29] Dial back gate halo opacity (0.65 -> 0.22) and spread (6T/4T -> 2.4T/1.4T) so gates read crisply without blinding glow.
	const FColor Soft(Colour.R, Colour.G, Colour.B, static_cast<uint8>(Colour.A * 0.22f * HaloScale));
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
		// Halo: restrained soft aura around the tube so rings stay crisp at close range.
		Quad(Point(R + T, 0.0, A0), Point(R + T, 0.0, A1), Point(R + 2.4 * T, 0.0, A0), Point(R + 2.4 * T, 0.0, A1), Soft, Soft, Clear, Clear);
		Quad(Point(R - T, 0.0, A0), Point(R - T, 0.0, A1), Point(R - 1.4 * T, 0.0, A0), Point(R - 1.4 * T, 0.0, A1), Soft, Soft, Clear, Clear);
	}
}

void AGTGateRingsActor::AppendFlatRing(TArray<FGTCueVertex>& Vertices, TArray<uint32>& Indices, const FGateFrame& Gate, double RadiusM, double WidthM, const FColor& Colour, int32 Segments) const
{
	const int32 Seg = Segments > 0 ? Segments : GTRingSegments;
	const double R = RadiusM * 100.0;
	const double W = WidthM * 100.0;
	const FColor Clear(Colour.R, Colour.G, Colour.B, 0);
	const auto Point = [&](double Radial, double Angle) { return FVector3f(Gate.CentreLocal + Gate.Frame.RotateVector(FVector(0.0, Radial * FMath::Cos(Angle), Radial * FMath::Sin(Angle)))); };
	for (int32 K = 0; K < Seg; ++K)
	{
		const double A0 = 2.0 * PI * K / Seg;
		const double A1 = 2.0 * PI * (K + 1) / Seg;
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

void AGTGateRingsActor::AppendGatePips(TArray<FGTCueVertex>& Vertices, TArray<uint32>& Indices, const FGateFrame& Gate, int32 Lit, float Alpha) const
{
	// Four small squares on an arc at 0.78 of the radius, centred on the top of the ring, 18 degrees apart (angle 90 degrees is straight up in the gate's Y-Z plane).
	const double R = Gate.RadiusM * 100.0;
	const double Half = FMath::Max(25.0, Gate.RadiusM * 0.055 * 100.0);
	const GTCue::FRgb G = GTCue::FinaleGreen();
	const auto AtPlane = [&](double Y, double Z) { return FVector3f(Gate.CentreLocal + Gate.Frame.RotateVector(FVector(0.0, Y, Z))); };
	for (int32 K = 0; K < GTCue::kFinalGatePips; ++K)
	{
		const double A = FMath::DegreesToRadians(90.0 + 18.0 * (static_cast<double>(K) - 1.5));
		const double Cy = FMath::Cos(A) * R * 0.78, Cz = FMath::Sin(A) * R * 0.78;
		const FColor C = ToColour(G.R, G.G, G.B, (K < Lit ? 0.95f : 0.28f) * Alpha);
		const uint32 First = static_cast<uint32>(Vertices.Num());
		FGTCueVertex V;
		V.Color = C;
		V.Position = AtPlane(Cy - Half, Cz - Half); Vertices.Add(V);
		V.Position = AtPlane(Cy + Half, Cz - Half); Vertices.Add(V);
		V.Position = AtPlane(Cy - Half, Cz + Half); Vertices.Add(V);
		V.Position = AtPlane(Cy + Half, Cz + Half); Vertices.Add(V);
		Indices.Append({First, First + 1, First + 2, First + 2, First + 1, First + 3});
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
	// 2026-11-28: caps scale with the goal radius so HALCYON's 300 m goal (seen from 20+ km at ~100 m AGL) reads; goals up to ~60 m (PETREL, LANTERN) are unchanged.
	const double Tube = FMath::Clamp(DistanceM * 0.004, 0.6, FMath::Max(3.0, FinaleRadiusM * 0.02));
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
	// the beam: two crossed vertical quads, bright at the ground and fading to nothing 170 m up (2.5 x the goal radius for big goals: 750 m for HALCYON)
	const double Height = FMath::Max(170.0, FinaleRadiusM * 2.5) * 100.0, Half = FMath::Clamp(DistanceM * 0.004, 0.8, FMath::Max(4.0, FinaleRadiusM * 0.06)) * 100.0;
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

void AGTGateRingsActor::AppendPolyFrame(TArray<FGTCueVertex>& Vertices, TArray<uint32>& Indices, const FGateFrame& Gate, double CircumRadiusM, int32 Sides, double TubeM, const FColor& Colour, float HaloScale) const
{
	const double R = CircumRadiusM * 100.0;
	const double T = TubeM * 100.0;
	const double L = 90.0;      // half length along the flight direction, cm
	const auto Point = [&](double Radial, double Axial, int32 Corner)
	{
		const double A = 2.0 * PI * Corner / Sides;
		return FVector3f(Gate.CentreLocal + Gate.Frame.RotateVector(FVector(Axial, Radial * FMath::Cos(A), Radial * FMath::Sin(A))));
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
	const FColor Soft(Colour.R, Colour.G, Colour.B, static_cast<uint8>(Colour.A * 0.22f * HaloScale));
	for (int32 K = 0; K < Sides; ++K)
	{
		const int32 N = K + 1;
		Quad(Point(R + T, -L, K), Point(R + T, -L, N), Point(R + T, L, K), Point(R + T, L, N), Colour, Colour, Colour, Colour);   // outer face
		Quad(Point(R - T, -L, K), Point(R - T, -L, N), Point(R - T, L, K), Point(R - T, L, N), Colour, Colour, Colour, Colour);   // inner face
		Quad(Point(R - T, L, K), Point(R - T, L, N), Point(R + T, L, K), Point(R + T, L, N), Colour, Colour, Colour, Colour);     // front
		Quad(Point(R - T, -L, K), Point(R - T, -L, N), Point(R + T, -L, K), Point(R + T, -L, N), Colour, Colour, Colour, Colour); // back
		Quad(Point(R + T, 0.0, K), Point(R + T, 0.0, N), Point(R + 2.4 * T, 0.0, K), Point(R + 2.4 * T, 0.0, N), Soft, Soft, Clear, Clear);
		Quad(Point(R - T, 0.0, K), Point(R - T, 0.0, N), Point(R - 1.4 * T, 0.0, K), Point(R - 1.4 * T, 0.0, N), Soft, Soft, Clear, Clear);
	}
}

void AGTGateRingsActor::AppendScanPortal(TArray<FGTCueVertex>& Vertices, TArray<uint32>& Indices, const FVector& CameraLocation, double Now, bool bOverview, bool bPreview) const
{
	// The scan portal: green like the old dome (gates are amber and cyan), but a HEXAGON with a scan line, so it cannot be taken for a gate. See BuildFinaleAerial.
	// bPreview: the last regular gate is still ahead, and the portal stands in line behind it, so only a dim hexagon is drawn (no echoes, scan line or reticle) until that gate is passed.
	// 2026-12-02 (Jake: "way too big", "low resolution", "layered on top of the last gate"): the portal is half the goal radius (12 m at most, a gate is 8 m), and everything that
	// is not the frame has hard edges (the first version feathered the reticle and the scan line over a few pixels, which read as a blur).
	constexpr int32 Sides = 6;
	const double R = FMath::Min(FinaleRadiusM * 0.5, 12.0);
	const double Apothem = R * 0.8660254;
	const FVector Base = FinaleWorld - Origin;
	const FVector Axis = FinaleFrame.GetForwardVector();
	const double DistanceM = FVector::Dist(CameraLocation, FinaleWorld) / 100.0;
	const float Pulse = 0.85f + 0.15f * FMath::Sin(static_cast<float>(Now) * 3.0f);
	const float Alpha = (bOverview ? 0.5f : 0.95f) * Pulse;
	// A clear green (the first version, 0.20/1.0/0.65, rendered as a pale mint close to the cyan of passed gates); the amber gates and cyan passed rings stay distinct.
	const FLinearColor Green(0.32f, 1.0f, 0.18f);

	// The frame fades only when the camera is close to the frame itself; the filled parts (scan line, reticle) and the halo fade near the portal's plane, where they
	// would be a bright sheet across the picture (the chase camera sits about 7 m behind the aircraft).
	const FVector RelCm = CameraLocation - FinaleWorld;
	const double AxialM = FVector::DotProduct(RelCm, Axis) / 100.0;
	const double RadialM = (RelCm - Axis * (AxialM * 100.0)).Size() / 100.0;
	const double CircleDistM = FMath::Sqrt(AxialM * AxialM + FMath::Square(FMath::Max(0.0, RadialM - Apothem)));
	const float NearFade = GTCue::CameraProximityFade(CircleDistM, R * 0.15, R * 0.9);
	const float PlaneFade = GTCue::CameraProximityFade(FMath::Abs(AxialM), R * 0.3, R * 1.0);
	const double Tube = FMath::Clamp(DistanceM * 0.004, 0.45, 1.5);
	const double LineHalfM = FMath::Max(0.1, DistanceM * 0.002);   // about 1.5 px, so the thin parts stay crisp at any range
	const double HaloDeg = FMath::RadiansToDegrees(FMath::Atan2(R + 2.4 * Tube, FMath::Max(DistanceM, 0.1)));
	const float HaloFade = (1.0f - static_cast<float>(FMath::SmoothStep(6.0, 14.0, HaloDeg))) * PlaneFade;

	FGateFrame Plane;
	Plane.Frame = FinaleFrame;
	Plane.RadiusM = R;
	// 1. The frame, and two smaller, fainter echoes beyond it toward the target: a tunnel that says "fly through".
	static const double EchoOffsetM[] = {0.0, 0.55, 1.1};
	static const double EchoScale[] = {1.0, 0.78, 0.56};
	static const float EchoAlpha[] = {1.0f, 0.5f, 0.25f};
	for (int32 E = 0; E < (bPreview ? 1 : 3); ++E)
	{
		Plane.CentreLocal = Base + Axis * (EchoOffsetM[E] * R * 100.0);
		const FColor C = ToColour(Green.R, Green.G, Green.B, Alpha * (bPreview ? 0.45f : 1.0f) * EchoAlpha[E] * (E == 0 ? NearFade : FMath::Min(NearFade, PlaneFade)));
		if (C.A < 3) { continue; }
		AppendPolyFrame(Vertices, Indices, Plane, R * EchoScale[E], Sides, Tube * EchoScale[E], C, (E == 0 && !bPreview) ? HaloFade * 0.5f : 0.0f);
	}
	Plane.CentreLocal = Base;

	if (bPreview || PlaneFade < 0.02f) { return; }
	// 2. The scan line: a bright band sweeping down across the hexagon, with a soft trail above it, then starting again at the top.
	const double Period = 2.6;
	const double Phase = FMath::Fmod(Now, Period) / Period;                           // 0..1, top to bottom
	const float EndFade = static_cast<float>(FMath::SmoothStep(0.0, 0.1, Phase) * (1.0 - FMath::SmoothStep(0.9, 1.0, Phase)));
	const double LineZ = Apothem * (1.0 - 2.0 * Phase);
	const auto HalfWidth = [&](double Z) { return R - FMath::Abs(Z) / 1.7320508; };   // chord half-width of a flat-top hexagon
	const auto AtPlane = [&](double Y, double Z) { return FVector3f(Base + FinaleFrame.RotateVector(FVector(0.0, Y * 100.0, Z * 100.0))); };
	// A hard, bright core line (its lower edge is sharp) with a short trail above it that fades out: the leading edge is what reads as "a scan".
	const double TrailM = 0.22 * R, CoreM = FMath::Max(0.3, LineHalfM * 2.0);
	const double Rows[4] = {FMath::Min(Apothem, LineZ + TrailM), FMath::Min(Apothem, LineZ + CoreM), LineZ, LineZ};
	const float LineAlpha = Alpha * PlaneFade * EndFade;
	const float RowAlpha[4] = {0.0f, 0.55f * LineAlpha, 0.95f * LineAlpha, 0.95f * LineAlpha};
	if (RowAlpha[2] > 0.01f)
	{
		const uint32 First = static_cast<uint32>(Vertices.Num());
		for (int32 Row = 0; Row < 3; ++Row)   // three rows: trail top (clear), the line's top edge, the line's sharp lower edge
		{
			const double Z = FMath::Clamp(Row == 2 ? LineZ - CoreM * 0.3 : Rows[Row], -Apothem, Apothem);
			const double W = HalfWidth(Z) * 0.97;
			const FColor C = ToColour(Green.R, Green.G, Green.B, Row == 2 ? RowAlpha[2] : RowAlpha[Row]);
			FGTCueVertex V;
			V.Position = AtPlane(-W, Z); V.Color = C; Vertices.Add(V);
			V.Position = AtPlane(W, Z); V.Color = C; Vertices.Add(V);
		}
		Indices.Append({First, First + 1, First + 2, First + 2, First + 1, First + 3, First + 2, First + 3, First + 4, First + 4, First + 3, First + 5});
	}

	// 3. The targeting reticle: a thin HARD-edged ring with four ticks, so the building stays visible through it.
	const FColor ReticleColour = ToColour(Green.R, Green.G, Green.B, 0.75f * Alpha * PlaneFade);
	{
		constexpr int32 ReticleSegments = 48;
		const double Ring = 0.2 * R;
		const auto OnRing = [&](double Radius, int32 K) { const double A = 2.0 * PI * K / ReticleSegments; return AtPlane(Radius * FMath::Cos(A), Radius * FMath::Sin(A)); };
		for (int32 K = 0; K < ReticleSegments; ++K)
		{
			const uint32 First = static_cast<uint32>(Vertices.Num());
			FGTCueVertex V;
			V.Color = ReticleColour;
			V.Position = OnRing(Ring - LineHalfM, K); Vertices.Add(V);
			V.Position = OnRing(Ring - LineHalfM, K + 1); Vertices.Add(V);
			V.Position = OnRing(Ring + LineHalfM, K); Vertices.Add(V);
			V.Position = OnRing(Ring + LineHalfM, K + 1); Vertices.Add(V);
			Indices.Append({First, First + 1, First + 2, First + 2, First + 1, First + 3});
		}
	}
	for (int32 Tick = 0; Tick < 4; ++Tick)
	{
		const double A = 0.5 * PI * Tick;
		const double Cy = FMath::Cos(A), Cz = FMath::Sin(A);
		const double In = 0.26 * R, Out = 0.40 * R, Half = LineHalfM;
		const uint32 First = static_cast<uint32>(Vertices.Num());
		FGTCueVertex V;
		V.Color = ReticleColour;
		V.Position = AtPlane(Cy * In - Cz * Half, Cz * In + Cy * Half); Vertices.Add(V);
		V.Position = AtPlane(Cy * In + Cz * Half, Cz * In - Cy * Half); Vertices.Add(V);
		V.Position = AtPlane(Cy * Out - Cz * Half, Cz * Out + Cy * Half); Vertices.Add(V);
		V.Position = AtPlane(Cy * Out + Cz * Half, Cz * Out - Cy * Half); Vertices.Add(V);
		Indices.Append({First, First + 1, First + 2, First + 2, First + 1, First + 3});
	}

	// 4. A short bracket inward from each corner of the frame: the silhouette of a scanner, not of a gate.
	for (int32 Corner = 0; Corner < Sides; ++Corner)
	{
		const double A = 2.0 * PI * Corner / Sides;
		const double Cy = FMath::Cos(A), Cz = FMath::Sin(A);
		const double In = 0.78 * R, Out = 0.92 * R, Half = LineHalfM * 1.5;
		const FColor Bracket = ToColour(Green.R, Green.G, Green.B, 0.8f * Alpha * PlaneFade);
		const uint32 First = static_cast<uint32>(Vertices.Num());
		FGTCueVertex V;
		V.Color = Bracket;
		V.Position = AtPlane(Cy * In - Cz * Half, Cz * In + Cy * Half); Vertices.Add(V);
		V.Position = AtPlane(Cy * In + Cz * Half, Cz * In - Cy * Half); Vertices.Add(V);
		V.Position = AtPlane(Cy * Out - Cz * Half, Cz * Out + Cy * Half); Vertices.Add(V);
		V.Position = AtPlane(Cy * Out + Cz * Half, Cz * Out - Cy * Half); Vertices.Add(V);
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
			// 2026-12-02: the last two gates shift toward the finale's green (GTCue::FinaleGreenBlend); the streak tier still sets the base colour.
			// 2026-12-02 (Jake): not with the aerial scan portal, which stands in line behind the last gate; a green last gate merged with it, so that gate stays amber.
			const GTCue::FRgb C = GTCue::BlendTowardFinaleGreen(GTCue::NextRingColour(Tier), bFinaleAerial ? 0.0f : GTCue::FinaleGreenBlend(I, Frames.Num()));
			Alpha = GTCue::GateAlpha(GTCue::kGateOpen, 0, 0.0f, -1.0) * Pulse;
			Colour = ToColour(C.R, C.G, C.B, Alpha);
		}
		else if (States[I] == GTCue::kGateOpen && I == Hint)
		{
			Alpha = FMath::Max(0.5f, GTCue::GateAlpha(GTCue::kGateOpen, 1, 0.0f, -1.0));
			const GTCue::FRgb HintC = GTCue::BlendTowardFinaleGreen(GTCue::FRgb{GTRingHint.R, GTRingHint.G, GTRingHint.B}, bFinaleAerial ? 0.0f : GTCue::FinaleGreenBlend(I, Frames.Num()));
			Colour = ToColour(HintC.R, HintC.G, HintC.B, Alpha);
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
		// WINDOWS-REVIEW 2026-11-29 (Jake: a ring "washes out the view"; the flow screenshot showed it is the ring's HALO, a wide soft sheet that reaches about twice the ring's
		// radius, filling a third of the picture when the ring is 30 m ahead, in the near-white of the streak tiers; and the camera sits only ~7 m behind the aircraft, so
		// at the pass it is next to or inside the ring). Two separate fades:
		//  * the BODY (the tube) fades only when the camera is close to the ring ITSELF (distance to the circle, not to the centre): nothing at 0.15 radius, full by 0.9 radius,
		//    so it stays readable until the aircraft is through;
		//  * the HALO fades by how much of the picture it would cover (its angular radius from the camera): full while it is under 10 degrees (a glow that helps find a far
		//    ring), gone by 22 degrees, and also gone when the camera is near the ring's plane (it is a flat sheet: from the side it is a bright edge).
		const FVector RelCm = CameraLocation - Gate.CentreWorld;
		const FVector AxisDir = Gate.Frame.GetForwardVector();
		const double AxialM = FVector::DotProduct(RelCm, AxisDir) / 100.0;
		const double RadialM = (RelCm - AxisDir * (AxialM * 100.0)).Size() / 100.0;
		const double CircleDistM = FMath::Sqrt(AxialM * AxialM + FMath::Square(RadialM - Gate.RadiusM));
		const float NearFade = GTCue::CameraProximityFade(CircleDistM, Gate.RadiusM * 0.15, Gate.RadiusM * 0.9);
		// [Gemini GEM-29] Scale minimum tube thickness proportionally to gate radius (fixes 1.5 m tube filling 6 m NYC gates) and fade halo earlier (6..14 deg).
		const double MinTube = FMath::Clamp(Gate.RadiusM * 0.045, 0.22, 1.2);
		const double MaxTube = FMath::Max(MinTube, FMath::Min(3.2, Gate.RadiusM * 0.065));
		const double Tube = FMath::Clamp(DistanceM * 0.0045, MinTube, MaxTube);
		const double HaloOuterM = Gate.RadiusM + 2.4 * Tube;
		const double HaloDeg = FMath::RadiansToDegrees(FMath::Atan2(HaloOuterM, FMath::Max(DistanceM, 0.1)));
		const float HaloCover = 1.0f - static_cast<float>(FMath::SmoothStep(6.0, 14.0, HaloDeg));
		const float HaloFade = HaloCover * GTCue::CameraProximityFade(FMath::Abs(AxialM), Gate.RadiusM * 0.4, Gate.RadiusM * 1.2);
		Alpha *= NearFade;
		Colour.A = static_cast<uint8>(Colour.A * NearFade);
		if (Alpha > 0.01f)
		{
			AppendRing(Vertices, Indices, Gate, 1.0, Tube, Colour, bTube, HaloFade);
			// ARCADE centre-of-gate cue (Jake 2026-12-07: "flying more in the center of the gate gets more points"): on the next gate (and the hint gate), the BULLSEYE ring (the
			// full-precision zone, GTGateConstants::BullseyeFraction of the radius) and a centre dot, in a bright mint that fades in as the gate nears. Picture only.
			if (!bOverview && States[I] == GTCue::kGateOpen && (I == Next || I == Hint) && GTArcade::kModeSelect)
			{
				const float Near = I == Next ? 1.0f : 0.45f;
				const float BA = FMath::Min(1.0f, 0.95f * Near * NearFade * (0.8f + 0.2f * Pulse));
				const FColor Mint = ToColour(0.35f, 1.0f, 0.65f, BA);
				AppendFlatRing(Vertices, Indices, Gate, Gate.RadiusM * GTGateConstants::BullseyeFraction, FMath::Max(0.22, Gate.RadiusM * 0.022), Mint, 160);   // thin, 160 segments: a crisp circle
				AppendFlatRing(Vertices, Indices, Gate, FMath::Max(0.8, Gate.RadiusM * 0.045), FMath::Max(0.2, Gate.RadiusM * 0.02), Mint, 64);
			}
			// The last gate carries four pips that light as you close on it (the four inputs of the scan that follows, without saying which).
			if (!bOverview && !bFinaleAerial && I == Frames.Num() - 1 && Frames.Num() >= 2 && States[I] == GTCue::kGateOpen && (I == Next || I == Hint))
			{
				AppendGatePips(Vertices, Indices, Gate, GTCue::FinalGatePipsLit(DistanceM, Gate.RadiusM), FMath::Min(1.0f, Alpha * 1.4f));
			}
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
	if (bGatesDrawn) { AppendPickups(Vertices, Indices, CameraLocation - Origin, AircraftLocal, Now, bOverview); }
	// ARCADE (EASY missions): the chevron stream from the active gate to the next one in the sequence.
	if (bChevronTrail && bGatesDrawn && !bOverview && Next != INDEX_NONE && Next >= 0 && Next < Frames.Num() && Hint != INDEX_NONE && Hint >= 0 && Hint < Frames.Num() && Hint != Next)
	{
		AppendChevronTrail(Vertices, Indices, Frames[Next].CentreLocal, Frames[Hint].CentreLocal, CameraLocation - Origin, Now);
		if (ChevronLoggedGate != Next) { ChevronLoggedGate = Next; UE_LOG(LogGroundTruth, Display, TEXT("GTCHEVRON trail from gate %d to gate %d (%.0f m apart), %d vertices in the mesh so far."), Next, Hint, FVector::Dist(Frames[Next].CentreLocal, Frames[Hint].CentreLocal) / 100.0, Vertices.Num()); }
	}
	// [Gemini GEM-R2] Keep the green finale dome/beacon visible throughout Fly (even after the target splat streams in ~1 km out) so players always see the finish zone; it clears automatically when Fly ends or when bFinaleSuppressed is set.
	// 2026-12-01 (Jake: the dome showed early, while he still had to turn away from it for the remaining gates): in Fly it appears only once the next open gate is one
	// of the last two (or no gate is left open, or there are no gates); the pre-run overview still shows it.
	// 2026-12-02 (Jake: only when ONE regular gate is left): the last gate only, then the finale. The aerial portal stands in line behind that last gate, so while the gate
	// is still ahead it is a dim frame only (bPreview) and it gets its scan line, echoes and reticle once the gate is passed.
	const bool bFinaleNear = bOverview || !bGatesDrawn || Frames.Num() == 0 || Next == INDEX_NONE || Next < 0 || Next >= Frames.Num() - 1;
	if (bHasFinale && !bFinaleSuppressed && bFinaleNear)
	{
		const bool bGateAhead = bGatesDrawn && !bOverview && Frames.Num() > 0 && Next != INDEX_NONE && Next >= 0;
		if (bFinaleAerial) { AppendScanPortal(Vertices, Indices, CameraLocation, Now, bOverview, bGateAhead); }
		else { AppendFinale(Vertices, Indices, CameraLocation, Now, bOverview); }
	}
	Mesh->SetWorldLocation(Origin);
	Mesh->SetMesh(MoveTemp(Vertices), MoveTemp(Indices));
}

void AGTGateRingsActor::AppendChevronTrail(TArray<FGTCueVertex>& Vertices, TArray<uint32>& Indices, const FVector& FromLocalCm, const FVector& ToLocalCm, const FVector& CameraLocalCm, double Now) const
{
	// The stream is a pure function of time and the camera (Arcade/GTArcadeCamera.h): metres in the mesh's own local frame (Unreal axes; only "up" matters, and it is +Z in both).
	std::vector<GTArcade::FChevron> Chevrons;
	GTArcade::ChevronTrail(FGTVec3(FromLocalCm.X, FromLocalCm.Y, FromLocalCm.Z) / 100.0, FGTVec3(ToLocalCm.X, ToLocalCm.Y, ToLocalCm.Z) / 100.0,
		FGTVec3(CameraLocalCm.X, CameraLocalCm.Y, CameraLocalCm.Z) / 100.0, Now, GTArcade::FChevronConfig(), Chevrons);
	const auto Cm = [](const FGTVec3& P) { return FVector3f(static_cast<float>(P.X * 100.0), static_cast<float>(P.Y * 100.0), static_cast<float>(P.Z * 100.0)); };
	for (const GTArcade::FChevron& V : Chevrons)
	{
		const FGTVec3 Tip = V.PositionM + V.Dir * V.DepthM;
		const FGTVec3 WingL = V.PositionM - V.Side * V.HalfWidthM;
		const FGTVec3 WingR = V.PositionM + V.Side * V.HalfWidthM;
		const FGTVec3 Back = V.Dir * V.ThicknessM;
		// Holographic cyan-white: brightest at the tip, the arms trail off to a third of it.
		const FColor TipColour = ToColour(0.80f, 1.0f, 1.0f, V.Alpha);
		const FColor WingColour = ToColour(0.35f, 0.90f, 1.0f, V.Alpha * 0.45f);
		const FGTVec3 Pts[2][4] = { { Tip, WingL, WingL - Back, Tip - Back }, { Tip, WingR, WingR - Back, Tip - Back } };
		for (int Arm = 0; Arm < 2; ++Arm)
		{
			const uint32 First = static_cast<uint32>(Vertices.Num());
			FGTCueVertex Vx;
			Vx.Position = Cm(Pts[Arm][0]); Vx.Color = TipColour; Vertices.Add(Vx);
			Vx.Position = Cm(Pts[Arm][1]); Vx.Color = WingColour; Vertices.Add(Vx);
			Vx.Position = Cm(Pts[Arm][2]); Vx.Color = WingColour; Vertices.Add(Vx);
			Vx.Position = Cm(Pts[Arm][3]); Vx.Color = TipColour; Vertices.Add(Vx);
			Indices.Append({First, First + 1, First + 2, First, First + 2, First + 3});
		}
	}
}
