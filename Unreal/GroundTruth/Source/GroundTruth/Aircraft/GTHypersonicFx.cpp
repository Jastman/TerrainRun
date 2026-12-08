#include "Aircraft/GTHypersonicFx.h"

#include "Aircraft/GTAircraftVisual.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Greybox/GTCueMeshComponent.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace
{
	float HyperSmooth01(float A, float B, float X) { return static_cast<float>(GTArcade::HyperSmooth01(A, B, X)); }
	/** ANTIPODE's planform half-width (metres) at station X (ArtSource/Aircraft/Nightjar/build_nightjar.py: the chine from the nose, then the 70 degree delta leading edge to the tip at X -6.6). */
	float PlanformHalfWidthM(float X)
	{
		static const float P[][2] = {{11.0f, 0.0f}, {10.9f, 0.028f}, {10.6f, 0.085f}, {10.0f, 0.19f}, {9.0f, 0.34f}, {7.5f, 0.54f}, {6.0f, 0.74f}, {4.5f, 0.95f}, {3.0f, 1.22f}, {2.0f, 1.48f}, {1.0f, 1.8f}};
		if (X >= 11.0f) { return 0.0f; }
		if (X >= 1.0f)
		{
			for (int32 I = 0; I < 10; ++I)
			{
				if (X <= P[I][0] && X >= P[I + 1][0]) { return FMath::Lerp(P[I + 1][1], P[I][1], (X - P[I + 1][0]) / (P[I][0] - P[I + 1][0])); }
			}
		}
		if (X >= -6.6f) { return 1.8f + (1.0f - X) * 0.3684f; }
		return 4.6f;
	}
	float CentreZM(float X)
	{
		static const float P[][2] = {{11.0f, -0.30f}, {9.0f, -0.25f}, {6.0f, -0.17f}, {3.0f, -0.10f}, {0.0f, -0.06f}, {-4.0f, -0.04f}};
		if (X >= 11.0f) { return -0.30f; }
		for (int32 I = 0; I < 5; ++I)
		{
			if (X <= P[I][0] && X >= P[I + 1][0]) { return FMath::Lerp(P[I + 1][1], P[I][1], (X - P[I + 1][0]) / (P[I][0] - P[I + 1][0])); }
		}
		return -0.04f;
	}
	FColor Col(const FLinearColor& C, float Alpha)
	{
		return FColor(static_cast<uint8>(FMath::Clamp(C.R * 255.0f, 0.0f, 255.0f)), static_cast<uint8>(FMath::Clamp(C.G * 255.0f, 0.0f, 255.0f)),
			static_cast<uint8>(FMath::Clamp(C.B * 255.0f, 0.0f, 255.0f)), static_cast<uint8>(FMath::Clamp(Alpha * 255.0f, 0.0f, 255.0f)));
	}
	void AddVert(TArray<FGTCueVertex>& V, const FVector3f& P, const FColor& C)
	{
		FGTCueVertex Vert;
		Vert.Position = P;
		Vert.Color = C;
		V.Add(Vert);
	}
	/** A cheap animated wisp in 0..1. */
	float Wisp(float A, float B, float T)
	{
		return 0.5f + 0.25f * FMath::Sin(A * 3.1f + T * 7.3f) + 0.15f * FMath::Sin(B * 5.3f - T * 11.0f + A) + 0.10f * FMath::Sin((A + B) * 9.7f + T * 17.0f);
	}
}

UGTCueMeshComponent* UGTHypersonicFxComponent::MakeCue(bool bAttached, TObjectPtr<UMaterialInstanceDynamic>& OutMaterial, float Boost)
{
	AActor* Owner = GetOwner();
	UMaterialInterface* Base = UGTCueMeshComponent::LoadCueMaterial();
	if (!Owner || !Base || !Visual) { return nullptr; }
	UGTCueMeshComponent* C = NewObject<UGTCueMeshComponent>(Owner, NAME_None, RF_Transient);
	OutMaterial = UMaterialInstanceDynamic::Create(Base, this);
	OutMaterial->SetScalarParameterValue(TEXT("GridStrength"), 0.0f);
	OutMaterial->SetScalarParameterValue(TEXT("FadeDistance"), 12.0f);
	OutMaterial->SetScalarParameterValue(TEXT("Boost"), Boost);
	C->SetCueMaterial(OutMaterial);
	if (bAttached) { C->SetupAttachment(Visual); }
	C->SetVisibility(false, false);
	Owner->AddInstanceComponent(C);
	C->RegisterComponent();
	return C;
}

void UGTHypersonicFxComponent::Teardown()
{
	for (UGTCueMeshComponent* C : {Plasma.Get(), Boom.Get(), Sheet.Get(), VortexTrail.Get(), DustTrail.Get()}) { if (C) { C->DestroyComponent(); } }
	for (UStaticMeshComponent* C : HazePlanes) { if (C) { C->DestroyComponent(); } }
	Plasma = Boom = Sheet = VortexTrail = DustTrail = nullptr;
	PlasmaMaterial = BoomMaterial = SheetMaterial = VortexMaterial = DustMaterial = HazeMaterial = nullptr;
	HazePlanes.Reset();
	HeatMaterials.Reset();
	HeatBase.Reset();
	RimBase.Reset();
	History.Reset();
	Visual = nullptr;
	bHaveSeenBoom = false;
	BoomAge = 99.0f;
}

void UGTHypersonicFxComponent::Sync(UGTAircraftVisualComponent* InVisual, bool bAntipode)
{
	const bool bWant = InVisual && bAntipode && InVisual->IsAuthoredModelActive() && InVisual->GetBodyComponent();
	if (!bWant) { if (Visual) { Teardown(); } return; }
	if (Visual == InVisual && BoundBody.Get() == InVisual->GetBodyComponent()) { return; }   // the model is rebuilt when the aircraft changes: rebind then
	Bind(InVisual);
}

void UGTHypersonicFxComponent::Bind(UGTAircraftVisualComponent* InVisual)
{
	Teardown();
	if (!InVisual || !GetOwner()) { return; }
	Visual = InVisual;
	BoundBody = InVisual->GetBodyComponent();
	Plasma = MakeCue(true, PlasmaMaterial, 4.0f);
	Boom = MakeCue(true, BoomMaterial, 3.0f);
	Sheet = MakeCue(true, SheetMaterial, 1.0f);
	VortexTrail = MakeCue(false, VortexMaterial, 1.0f);
	DustTrail = MakeCue(false, DustMaterial, 1.0f);

	// The heat glow: dynamic instances of the jet's own heat slots (the nose cone and wing leading edge bands are authored on them).
	if (UStaticMeshComponent* Body = Visual->GetBodyComponent())
	{
		for (int32 Slot = 0; Slot < Body->GetNumMaterials(); ++Slot)
		{
			UMaterialInterface* Mat = Body->GetMaterial(Slot);
			if (!Mat) { continue; }
			const FString Name = Mat->GetName();
			// Heat glow strength (the emissive at gain 1) and the thin rim light (M_GT_AircraftSolid's RimStrength, Scripts/hypersonic_make_materials.py) per slot.
			float Base = 0.0f, Rim = 0.0f;
			if (Name.Contains(TEXT("HeatHot"))) { Base = 26.0f; }
			else if (Name.Contains(TEXT("HeatWarm"))) { Base = 17.0f; }
			else if (Name.Contains(TEXT("EdgeCarbon"))) { Base = 5.0f; Rim = 10.0f; }
			else if (Name.Contains(TEXT("Seam"))) { Base = 7.0f; Rim = 6.0f; }
			else if (Name.Contains(TEXT("SkinBlack")) || Name.Contains(TEXT("PanelGraphite"))) { Rim = 14.0f; }
			if (Base <= 0.0f && Rim <= 0.0f) { continue; }
			if (UMaterialInstanceDynamic* M = Body->CreateDynamicMaterialInstance(Slot, Mat))
			{
				HeatMaterials.Add(M);
				HeatBase.Add(Base);
				RimBase.Add(Rim);
			}
		}
	}

	// The refractive heat haze behind the two nozzles (optional asset).
	UMaterialInterface* HazeBase = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/GroundTruth/Materials/M_GT_HeatHaze.M_GT_HeatHaze"), nullptr, LOAD_NoWarn | LOAD_Quiet);
	UStaticMesh* Plane = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"), nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (HazeBase && Plane)
	{
		HazeMaterial = UMaterialInstanceDynamic::Create(HazeBase, this);
		UE_LOG(LogGTAircraftVisual, Display, TEXT("GTHYPER heat haze material and planes built"));
		for (int32 Side = 0; Side < 2; ++Side)
		{
			UStaticMeshComponent* P = NewObject<UStaticMeshComponent>(GetOwner(), NAME_None, RF_Transient);
			P->SetStaticMesh(Plane);
			P->SetMaterial(0, HazeMaterial);
			P->SetMobility(EComponentMobility::Movable);
			P->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			P->SetCastShadow(false);
			P->SetGenerateOverlapEvents(false);
			P->SetCanEverAffectNavigation(false);
			P->SetupAttachment(Visual);
			P->SetVisibility(false, false);
			GetOwner()->AddInstanceComponent(P);
			P->RegisterComponent();
			HazePlanes.Add(P);
		}
	}
}

void UGTHypersonicFxComponent::Update(const GTArcade::FHyperOutput& H, const FFrame& F)
{
	if (!Visual) { return; }
	Clock += F.Dt;
	LogClock += F.Dt;
	if (LogClock >= 1.0f)
	{
		LogClock = 0.0f;
		UE_LOG(LogGTAircraftVisual, Display, TEXT("GTHYPER mach %.2f heat %.2f plasma %.2f mode %.2f surge %.1f buffet %.2f haze %.2f vortex %.2f dust %.2f boom %u switch %u"), H.Mach, H.HeatLevel, H.Plasma,
			H.EngineMode, H.SurgeM, H.Buffet, H.Haze, H.Vortex, H.Dust, H.BoomCount, H.ModeSwitchCount);
	}
	UpdateHeat(H);
	UpdatePlasma(H, F);
	UpdateBoom(H, F);
	UpdateTrails(H, F);
	UpdateVaporSheet(H, F);
	UpdateHaze(H, F);
}

void UGTHypersonicFxComponent::UpdateHeat(const GTArcade::FHyperOutput& H)
{
	const FLinearColor C(static_cast<float>(H.Heat.R), static_cast<float>(H.Heat.G), static_cast<float>(H.Heat.B));
	for (int32 I = 0; I < HeatMaterials.Num(); ++I)
	{
		UMaterialInstanceDynamic* M = HeatMaterials[I];
		if (!M) { continue; }
		if (HeatBase[I] > 0.0f)
		{
			M->SetVectorParameterValue(TEXT("EmissiveColor"), C);
			M->SetScalarParameterValue(TEXT("EmissiveStrength"), static_cast<float>(H.Heat.Gain) * HeatBase[I]);
		}
		if (RimBase[I] > 0.0f) { M->SetScalarParameterValue(TEXT("RimStrength"), RimBase[I] * static_cast<float>(H.bActive ? 1.0 : 0.0)); }
	}
}

void UGTHypersonicFxComponent::UpdatePlasma(const GTArcade::FHyperOutput& H, const FFrame& F)
{
	if (!Plasma) { return; }
	const float Level = static_cast<float>(H.Plasma);
	const bool bShow = Level > 0.01f && Visual->IsVisible() && Visual->IsAuthoredModelActive();
	Plasma->SetVisibility(bShow, false);
	if (!bShow) { return; }
	const FVector CamLocal = Visual->GetComponentTransform().InverseTransformPosition(F.CameraWorld);   // cm, aircraft frame
	constexpr int32 Stations = 34, Ring = 14;
	TArray<FGTCueVertex> V;
	TArray<uint32> I;
	V.Reserve(Stations * (Ring + 1));
	I.Reserve((Stations - 1) * Ring * 6);
	const float T = Clock;
	const FLinearColor Nose(0.45f, 0.62f, 1.0f), Mid(0.62f, 0.35f, 1.0f), Edge(1.0f, 0.46f, 0.14f);
	for (int32 S = 0; S < Stations; ++S)
	{
		const float U = static_cast<float>(S) / (Stations - 1);
		const float X = 11.7f - 18.3f * FMath::Pow(U, 1.4f);
		const float W = PlanformHalfWidthM(X);
		const float Back = FMath::Clamp((11.0f - X) / 17.0f, 0.0f, 1.0f);
		const float Ry = FMath::Max(W + 0.12f + 0.35f * Back, 0.06f);
		const float Rz = 0.14f + 0.20f * FMath::Clamp(W / 1.8f, 0.0f, 1.0f) + 0.08f * Back;
		const float Zc = CentreZM(X);
		const FLinearColor Base = Back < 0.35f ? FMath::Lerp(Nose, Mid, Back / 0.35f) : FMath::Lerp(Mid, Edge, FMath::Clamp((Back - 0.35f) / 0.65f, 0.0f, 1.0f));
		const float LengthFade = FMath::Lerp(1.0f, 0.55f, Back) * (1.0f - HyperSmooth01(0.85, 1.0, Back));
		for (int32 R = 0; R <= Ring; ++R)
		{
			const float A = 2.0f * PI * R / Ring;
			const float Ca = FMath::Cos(A), Sa = FMath::Sin(A);
			const FVector3f P(X * 100.0f, Ry * Ca * 100.0f, (Zc + Rz * Sa) * 100.0f);
			const FVector3f N = FVector3f(0.35f, Ca / Ry, Sa / Rz).GetSafeNormal();
			const FVector3f ToCam = (FVector3f(CamLocal) - P).GetSafeNormal();
			const float Fresnel = FMath::Pow(1.0f - FMath::Abs(FVector3f::DotProduct(N, ToCam)), 1.6f) * 0.85f + 0.12f;
			const float Noise = 0.62f + 0.38f * FMath::Sin(X * 4.2f + A * 3.0f - T * 19.0f) * FMath::Sin(A * 5.0f + T * 13.0f + X * 1.3f);
			AddVert(V, P, Col(Base, Level * 0.9f * Fresnel * Noise * LengthFade));
		}
	}
	for (int32 S = 0; S + 1 < Stations; ++S)
	{
		for (int32 R = 0; R < Ring; ++R)
		{
			const uint32 A0 = S * (Ring + 1) + R, A1 = A0 + 1, B0 = A0 + (Ring + 1), B1 = B0 + 1;
			I.Append({A0, B0, B1, A0, B1, A1});
		}
	}
	Plasma->SetMesh(MoveTemp(V), MoveTemp(I));
}

void UGTHypersonicFxComponent::UpdateBoom(const GTArcade::FHyperOutput& H, const FFrame& F)
{
	if (!Boom) { return; }
	if (!bHaveSeenBoom) { bHaveSeenBoom = true; SeenBoom = H.BoomCount; }
	if (H.BoomCount != SeenBoom) { SeenBoom = H.BoomCount; BoomAge = 0.0f; }
	BoomAge += F.Dt;
	constexpr float Life = 1.9f;
	const bool bShow = BoomAge < Life && Visual->IsVisible();
	Boom->SetVisibility(bShow, false);
	if (!bShow) { return; }
	const float T = BoomAge / Life;
	TArray<FGTCueVertex> V;
	TArray<uint32> I;
	// The shock ring: leaves the nose and slides aft along the jet while it grows, fading as it goes (the camera sits behind, so it sweeps over the tail and past the lens).
	{
		constexpr int32 Seg = 56;
		const float Grow = FMath::Pow(FMath::Min(T * 1.4f, 1.0f), 0.65f);
		const float Radius = 2.5f + 55.0f * Grow;
		const float Half = 0.5f + 1.8f * Grow;
		const float X = 9.0f - 55.0f * FMath::Min(T * 1.2f, 1.0f);
		const float A = 0.85f * FMath::Pow(1.0f - T, 1.6f);
		const uint32 Base = V.Num();
		for (int32 S = 0; S <= Seg; ++S)
		{
			const float An = 2.0f * PI * S / Seg;
			const float Cy = FMath::Cos(An), Sz = FMath::Sin(An);
			AddVert(V, FVector3f((X + 0.4f * Half) * 100.0f, (Radius - Half) * Cy * 100.0f, ((Radius - Half) * Sz - 0.1f) * 100.0f), Col(FLinearColor(0.8f, 0.92f, 1.0f), 0.0f));
			AddVert(V, FVector3f(X * 100.0f, Radius * Cy * 100.0f, (Radius * Sz - 0.1f) * 100.0f), Col(FLinearColor(0.9f, 0.97f, 1.0f), A));
			AddVert(V, FVector3f((X - 0.4f * Half) * 100.0f, (Radius + Half) * Cy * 100.0f, ((Radius + Half) * Sz - 0.1f) * 100.0f), Col(FLinearColor(0.8f, 0.92f, 1.0f), 0.0f));
		}
		for (int32 S = 0; S < Seg; ++S)
		{
			const uint32 A0 = Base + S * 3, B0 = A0 + 3;
			I.Append({A0, B0, B0 + 1, A0, B0 + 1, A0 + 1, A0 + 1, B0 + 1, B0 + 2, A0 + 1, B0 + 2, A0 + 2});
		}
	}
	// The vapour cone: a Prandtl-Glauert style cone from the nose, opening aft, blooming and thinning.
	{
		constexpr int32 Rings = 12, Seg = 24;
		const uint32 Base = V.Num();
		const float Env = FMath::Pow(1.0f - T, 1.3f) * HyperSmooth01(0.0, 0.08, T);
		const float Len = 60.0f * FMath::Min(0.35f + T * 1.5f, 1.0f);
		for (int32 R = 0; R <= Rings; ++R)
		{
			const float U = static_cast<float>(R) / Rings;
			const float X = 11.0f - Len * U;
			const float Rad = 0.3f + U * Len * 0.62f * (0.8f + 0.5f * T);
			const float A = 0.30f * Env * FMath::Sin(PI * FMath::Pow(U, 0.6f)) ;
			for (int32 S = 0; S <= Seg; ++S)
			{
				const float An = 2.0f * PI * S / Seg;
				const float Wisp1 = 0.55f + 0.45f * FMath::Sin(An * 3.0f + X * 0.4f - Clock * 9.0f) * FMath::Sin(An * 2.0f + Clock * 5.0f);
				AddVert(V, FVector3f(X * 100.0f, Rad * FMath::Cos(An) * 100.0f, (Rad * FMath::Sin(An) - 0.3f) * 100.0f), Col(FLinearColor(0.88f, 0.95f, 1.0f), A * Wisp1));
			}
		}
		for (int32 R = 0; R < Rings; ++R)
		{
			for (int32 S = 0; S < Seg; ++S)
			{
				const uint32 A0 = Base + R * (Seg + 1) + S, B0 = A0 + (Seg + 1);
				I.Append({A0, B0, B0 + 1, A0, B0 + 1, A0 + 1});
			}
		}
	}
	Boom->SetMesh(MoveTemp(V), MoveTemp(I));
}

void UGTHypersonicFxComponent::UpdateTrails(const GTArcade::FHyperOutput& H, const FFrame& F)
{
	if (!VortexTrail || !DustTrail) { return; }
	const bool bWantVortex = H.Vortex > 0.01, bWantDust = H.Dust > 0.01 && F.bGround;
	// Age and cull the samples, then take a new one while a trail is wanted.
	for (FTrailSample& S : History) { S.Age += F.Dt; }
	while (History.Num() > 0 && History.Last().Age > 1.7f) { History.Pop(); }
	if (bWantVortex || bWantDust)
	{
		const FTransform& X = Visual->GetComponentTransform();
		FTrailSample S;
		S.Left = X.TransformPosition(FVector(-700.0, -455.0, -25.0));
		S.Right = X.TransformPosition(FVector(-700.0, 455.0, -25.0));
		S.Up = X.GetUnitAxis(EAxis::Z);
		S.Ground = F.bGround ? F.GroundWorld : X.GetLocation();
		if (History.Num() == 0 || FVector::DistSquared(History[0].Right, S.Right) > 400.0) { History.Insert(S, 0); }
	}
	else if (History.Num() > 0 && History[0].Age > 1.7f) { History.Reset(); }

	const FVector Origin = Visual->GetComponentLocation();
	const bool bShowV = bWantVortex && History.Num() > 1, bShowD = bWantDust && History.Num() > 1;
	VortexTrail->SetVisibility(bShowV, false);
	DustTrail->SetVisibility(bShowD, false);
	if (bShowV)
	{
		VortexTrail->SetWorldLocation(Origin);
		TArray<FGTCueVertex> V;
		TArray<uint32> I;
		const float Strength = static_cast<float>(H.Vortex);
		for (int32 Tip = 0; Tip < 2; ++Tip)
		{
			const uint32 Base = V.Num();
			for (const FTrailSample& S : History)
			{
				const FVector C = (Tip == 0 ? S.Left : S.Right) - Origin;
				const FVector Side = (S.Right - S.Left).GetSafeNormal();
				const float Age = S.Age;
				const float W = 14.0f + 60.0f * Age;
				const float A = Strength * 0.6f * FMath::Pow(FMath::Max(1.0f - Age / 1.7f, 0.0f), 1.4f) * HyperSmooth01(0.0, 0.12, Age);
				const FColor Cc = Col(FLinearColor(0.93f, 0.97f, 1.0f), A);
				AddVert(V, FVector3f(C + S.Up * W), Cc);
				AddVert(V, FVector3f(C - S.Up * W), Cc);
				AddVert(V, FVector3f(C + Side * W), Cc);
				AddVert(V, FVector3f(C - Side * W), Cc);
			}
			for (int32 K = 0; K + 1 < History.Num(); ++K)
			{
				const uint32 A0 = Base + K * 4, B0 = A0 + 4;
				I.Append({A0, B0, B0 + 1, A0, B0 + 1, A0 + 1, A0 + 2, B0 + 2, B0 + 3, A0 + 2, B0 + 3, A0 + 3});
			}
		}
		VortexTrail->SetMesh(MoveTemp(V), MoveTemp(I));
	}
	if (bShowD)
	{
		DustTrail->SetWorldLocation(Origin);
		TArray<FGTCueVertex> V;
		TArray<uint32> I;
		const float Strength = static_cast<float>(H.Dust);
		for (const FTrailSample& S : History)
		{
			FVector Side = (S.Right - S.Left);
			Side.Z = 0.0;
			Side = Side.GetSafeNormal();
			const float Age = S.Age;
			const float Width = 600.0f + 2400.0f * Age;
			const float Height = 60.0f + 500.0f * FMath::Pow(Age, 0.7f);
			const float A = Strength * 0.55f * FMath::Pow(FMath::Max(1.0f - Age / 1.7f, 0.0f), 1.2f) * HyperSmooth01(0.0, 0.15, Age);
			const float Wob = 0.75f + 0.25f * FMath::Sin(Age * 9.0f + S.Ground.X * 0.003f + Clock * 3.0f);
			const FVector G = S.Ground - Origin;
			const FLinearColor Dust(0.66f, 0.55f, 0.42f);
			AddVert(V, FVector3f(G - Side * Width), Col(Dust, 0.0f));
			AddVert(V, FVector3f(G + FVector(0.0, 0.0, Height * Wob)), Col(Dust, A));
			AddVert(V, FVector3f(G + Side * Width), Col(Dust, 0.0f));
		}
		for (int32 K = 0; K + 1 < History.Num(); ++K)
		{
			const uint32 A0 = K * 3, B0 = A0 + 3;
			I.Append({A0, B0, B0 + 1, A0, B0 + 1, A0 + 1, A0 + 1, B0 + 1, B0 + 2, A0 + 1, B0 + 2, A0 + 2});
		}
		DustTrail->SetMesh(MoveTemp(V), MoveTemp(I));
	}
}

void UGTHypersonicFxComponent::UpdateVaporSheet(const GTArcade::FHyperOutput& H, const FFrame& F)
{
	if (!Sheet) { return; }
	const float Level = static_cast<float>(H.VaporSheet);
	const bool bShow = Level > 0.01f && Visual->IsVisible();
	Sheet->SetVisibility(bShow, false);
	if (!bShow) { return; }
	constexpr int32 Nx = 12, Ny = 5;
	TArray<FGTCueVertex> V;
	TArray<uint32> I;
	for (int32 Side = -1; Side <= 1; Side += 2)
	{
		const uint32 Base = V.Num();
		for (int32 Xi = 0; Xi <= Nx; ++Xi)
		{
			const float U = static_cast<float>(Xi) / Nx;
			const float X = 2.0f - 8.8f * U;                       // from the wing root leading edge back past the tip
			const float Wl = PlanformHalfWidthM(X) - 0.15f;
			for (int32 Yi = 0; Yi <= Ny; ++Yi)
			{
				const float Yv = static_cast<float>(Yi) / Ny;
				const float Y = FMath::Lerp(0.75f, FMath::Max(Wl, 0.9f), Yv);
				const float Lift = 0.12f + 0.22f * U + 0.10f * Wisp(X, Y, Clock);
				const float Edge = FMath::Sin(PI * Yv) * (1.0f - HyperSmooth01(0.55, 1.0, U)) * HyperSmooth01(0.0, 0.18, U);
				const float A = Level * 0.5f * Edge * Wisp(Y * 1.7f, X * 0.6f, Clock);
				AddVert(V, FVector3f(X * 100.0f, Side * Y * 100.0f, (CentreZM(X) + 0.2f + Lift) * 100.0f), Col(FLinearColor(0.92f, 0.96f, 1.0f), A));
			}
		}
		for (int32 Xi = 0; Xi < Nx; ++Xi)
		{
			for (int32 Yi = 0; Yi < Ny; ++Yi)
			{
				const uint32 A0 = Base + Xi * (Ny + 1) + Yi, B0 = A0 + (Ny + 1);
				I.Append({A0, B0, B0 + 1, A0, B0 + 1, A0 + 1});
			}
		}
	}
	Sheet->SetMesh(MoveTemp(V), MoveTemp(I));
}

void UGTHypersonicFxComponent::UpdateHaze(const GTArcade::FHyperOutput& H, const FFrame& F)
{
	if (HazePlanes.Num() == 0 || !HazeMaterial) { return; }
	const bool bShow = H.Haze > 0.02 && Visual->IsVisible() && Visual->IsAuthoredModelActive();
	const float Len = static_cast<float>(H.HazeLengthM) * 100.0f;
	for (int32 Side = 0; Side < 2; ++Side)
	{
		UStaticMeshComponent* P = HazePlanes[Side];
		if (!P) { continue; }
		P->SetVisibility(bShow, false);
		if (!bShow) { continue; }
		const float Width = FMath::Lerp(260.0f, 130.0f, HyperSmooth01(0.0f, 1.0f, static_cast<float>(H.Mach / 6.0)));
		P->SetRelativeLocation(FVector(-917.0f - Len * 0.5f - 40.0f, (Side == 0 ? 60.0f : -60.0f), -30.0f));
		P->SetRelativeScale3D(FVector(Len / 100.0f, Width / 100.0f, 1.0f));
	}
	if (bShow) { HazeMaterial->SetScalarParameterValue(TEXT("Strength"), static_cast<float>(H.Haze)); }
}
