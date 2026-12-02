#include "Brief/GTBriefHoloActor.h"

#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Cesium3DTileset.h"
#include "CesiumGeoreference.h"
#include "CesiumSunSky.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SceneComponent.h"
#include "Engine/GameViewportClient.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Widgets/Images/SImage.h"
#include "Brushes/SlateImageBrush.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/ExponentialHeightFog.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Engine/StaticMesh.h"
#include "Components/VolumetricCloudComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GroundTruth.h"
#include "Greybox/GTCueMeshComponent.h"
#include "Greybox/GTGateRingsActor.h"
#include "Greybox/GTGeoMapper.h"
#include "Greybox/GTRelayCompoundActor.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Radar/GTCoverageRaster.h"

namespace
{
	constexpr int64 GTCesiumWorldTerrainAssetId = 1;   // Google tiles (picture only) are a different asset and never used here
	const TCHAR* GTHoloTerrainMaterial = TEXT("/Game/GroundTruth/Materials/M_GT_BriefHoloTerrain.M_GT_BriefHoloTerrain");
	const TCHAR* GTHoloBackdropMaterial = TEXT("/Game/GroundTruth/Materials/M_GT_BriefBackdrop.M_GT_BriefBackdrop");
	const TCHAR* GTHoloCollection = TEXT("/Game/GroundTruth/Materials/MPC_GT_BriefHolo.MPC_GT_BriefHolo");
	constexpr int32 GTRingSegments = 40;
	constexpr double GTCm = 100.0;

	FColor Col(float R, float G, float B, float A)
	{
		const auto C = [](float V) { return static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(V * 255.0f), 0, 255)); };
		return FColor(C(R), C(G), C(B), C(A));
	}

	/** While the static meshes are built, markers and rings are cut at the slab's footprint (component-local frame), so nothing hangs in the air beside the terrain. */
	struct FClip { bool bOn = false; FVector2D Min = FVector2D::ZeroVector, Max = FVector2D::ZeroVector; FVector Origin = FVector::ZeroVector; };
	FClip GClip;
	bool ClipOut(const FVector& Local)
	{
		if (!GClip.bOn) { return false; }
		const FVector W = Local + GClip.Origin;
		return W.X < GClip.Min.X || W.X > GClip.Max.X || W.Y < GClip.Min.Y || W.Y > GClip.Max.Y;
	}

	/** One dynamic triangle mesh under construction (positions component-local, centimetres). */
	struct FBuilder
	{
		TArray<FGTCueVertex> Vertices;
		TArray<uint32> Indices;

		uint32 Add(const FVector& P, const FColor& C)
		{
			FGTCueVertex V;
			V.Position = FVector3f(P);
			V.Color = C;
			Vertices.Add(V);
			return static_cast<uint32>(Vertices.Num() - 1);
		}
		void Tri(uint32 A, uint32 B, uint32 C) { Indices.Add(A); Indices.Add(B); Indices.Add(C); }
		/** A and B are one edge, C and D the matching opposite edge. */
		void Quad(uint32 A, uint32 B, uint32 C, uint32 D) { Tri(A, B, C); Tri(C, B, D); }
		void Flush(UGTCueMeshComponent* Mesh)
		{
			if (!Mesh) { return; }
			if (Vertices.IsEmpty()) { Mesh->ClearMesh(); return; }
			Mesh->SetMesh(MoveTemp(Vertices), MoveTemp(Indices));
		}
	};

	/** A glowing line: a three-vertex cross section (clear edge, bright centre, clear edge) along the points, horizontal or vertical. */
	void Ribbon(FBuilder& B, const TArray<FVector>& P, const TArray<FColor>& C, double HalfWidthCm, bool bVertical, bool bTaper = false)
	{
		const int32 N = P.Num();
		if (N < 2 || C.Num() != N) { return; }
		uint32 Prev[3] = {0, 0, 0};
		for (int32 I = 0; I < N; ++I)
		{
			const FVector T = (P[FMath::Min(I + 1, N - 1)] - P[FMath::Max(I - 1, 0)]).GetSafeNormal();
			FVector Side = bVertical ? FVector::UpVector : FVector::CrossProduct(T, FVector::UpVector).GetSafeNormal();
			if (Side.IsNearlyZero()) { Side = FVector::RightVector; }
			const FColor Edge(C[I].R, C[I].G, C[I].B, 0);
			const double Half = bTaper ? HalfWidthCm * FMath::Max(0.04, static_cast<double>(I) / (N - 1)) : HalfWidthCm;   // a taper: a point at the tail, full width at the head
			const uint32 L = B.Add(P[I] - Side * Half, Edge);
			const uint32 M = B.Add(P[I], C[I]);
			const uint32 R = B.Add(P[I] + Side * Half, Edge);
			if (I > 0) { B.Quad(Prev[0], Prev[1], L, M); B.Quad(Prev[1], Prev[2], M, R); }
			Prev[0] = L; Prev[1] = M; Prev[2] = R;
		}
	}

	void Ribbon2(FBuilder& B, const FVector& A, const FVector& Z, const FColor& CA, const FColor& CZ, double HalfWidthCm, bool bVertical)
	{
		Ribbon(B, TArray<FVector>({A, Z}), TArray<FColor>({CA, CZ}), HalfWidthCm, bVertical);
	}

	/** A ring in the plane spanned by U and V (unit vectors) with soft edges. */
	void Ring(FBuilder& B, const FVector& Centre, const FVector& U, const FVector& V, double RadiusCm, double WidthCm, const FColor& Colour)
	{
		const FColor Clear(Colour.R, Colour.G, Colour.B, 0);
		const auto Point = [&](double Radial, double Angle) { return Centre + (U * FMath::Cos(Angle) + V * FMath::Sin(Angle)) * Radial; };
		for (int32 K = 0; K < GTRingSegments; ++K)
		{
			const double A0 = 2.0 * PI * K / GTRingSegments, A1 = 2.0 * PI * (K + 1) / GTRingSegments;
			if (ClipOut(Point(RadiusCm + WidthCm, A0)) || ClipOut(Point(RadiusCm + WidthCm, A1))) { continue; }
			const uint32 F = B.Add(Point(RadiusCm - WidthCm, A0), Clear);
			B.Add(Point(RadiusCm - WidthCm, A1), Clear);
			B.Add(Point(RadiusCm, A0), Colour);
			B.Add(Point(RadiusCm, A1), Colour);
			B.Add(Point(RadiusCm + WidthCm, A0), Clear);
			B.Add(Point(RadiusCm + WidthCm, A1), Clear);
			B.Indices.Append({F, F + 1, F + 2, F + 2, F + 1, F + 3, F + 2, F + 3, F + 4, F + 4, F + 3, F + 5});
		}
	}

	/** A filled translucent disc (a fan), so an upright ring reads as a gate even when it is seen at a shallow angle. */
	void Disc(FBuilder& B, const FVector& Centre, const FVector& U, const FVector& V, double RadiusCm, const FColor& Inner, const FColor& Outer)
	{
		const uint32 C0 = B.Add(Centre, Inner);
		uint32 Prev = 0;
		for (int32 K = 0; K <= GTRingSegments; ++K)
		{
			const double A = 2.0 * PI * K / GTRingSegments;
			const uint32 P = B.Add(Centre + (U * FMath::Cos(A) + V * FMath::Sin(A)) * RadiusCm, Outer);
			if (K > 0) { B.Tri(C0, Prev, P); }
			Prev = P;
		}
	}

	/** One bar of a label glyph: a soft-edged strip facing the camera (Side is across the strip, from the view direction). */
	void Bar(FBuilder& B, const FVector& A, const FVector& Z, const FVector& ViewDir, double HalfWidthCm, const FColor& Colour)
	{
		const FVector T = (Z - A).GetSafeNormal();
		const FVector Side = FVector::CrossProduct(T, ViewDir).GetSafeNormal();
		if (Side.IsNearlyZero()) { return; }
		const FColor Edge(Colour.R, Colour.G, Colour.B, 0);
		const uint32 L0 = B.Add(A - Side * HalfWidthCm, Edge), M0 = B.Add(A, Colour), R0 = B.Add(A + Side * HalfWidthCm, Edge);
		const uint32 L1 = B.Add(Z - Side * HalfWidthCm, Edge), M1 = B.Add(Z, Colour), R1 = B.Add(Z + Side * HalfWidthCm, Edge);
		B.Quad(L0, M0, L1, M1);
		B.Quad(M0, R0, M1, R1);
	}

	/** A small holographic aircraft (fuselage, swept wings, tailplane, fin): translucent faces with glowing edges, Len the nose-to-tail length in cm. Fwd/Side/Up are its unit axes. */
	void Aircraft(FBuilder& B, const FVector& C, const FVector& Fwd, const FVector& Side, const FVector& Up, double Len)
	{
		const auto P = [&](double X, double Y, double Z) { return C + (Fwd * X + Side * Y + Up * Z) * Len; };
		const FColor FaceTop = Col(0.04f, 0.26f, 0.80f, 0.60f), FaceBot = Col(0.02f, 0.12f, 0.45f, 0.50f), FaceWing = Col(0.05f, 0.30f, 0.90f, 0.42f);
		const FColor EdgeC = Col(0.12f, 0.50f, 1.0f, 1.0f);
		const auto Face = [&](const FVector& A, const FVector& Bp, const FVector& Cp, const FColor& Colr)
		{
			const uint32 I0 = B.Add(A, Colr), I1 = B.Add(Bp, Colr), I2 = B.Add(Cp, Colr);
			B.Tri(I0, I1, I2); B.Tri(I0, I2, I1);   // both windings: the material may be single sided
		};
		const auto Edge = [&](const FVector& A, const FVector& Z)
		{
			Ribbon2(B, A, Z, EdgeC, EdgeC, 0.05 * Len, false);
			Ribbon2(B, A, Z, EdgeC, EdgeC, 0.05 * Len, true);
		};
		const FVector Nose = P(0.50, 0, 0.00), Tail = P(-0.50, 0, 0.02);
		const FVector Top = P(0.12, 0, 0.075), Bot = P(0.12, 0, -0.055), SL = P(0.12, -0.065, 0.0), SR = P(0.12, 0.065, 0.0);
		// Fuselage: nose to a ring of four points, then back to the tail.
		Face(Nose, Top, SR, FaceTop); Face(Nose, SR, Bot, FaceBot); Face(Nose, Bot, SL, FaceBot); Face(Nose, SL, Top, FaceTop);
		Face(Tail, Top, SR, FaceTop); Face(Tail, SR, Bot, FaceBot); Face(Tail, Bot, SL, FaceBot); Face(Tail, SL, Top, FaceTop);
		Edge(Nose, Top); Edge(Nose, SR); Edge(Nose, SL); Edge(Nose, Bot); Edge(Top, Tail); Edge(SR, Tail); Edge(SL, Tail); Edge(Bot, Tail);
		for (int32 K = 0; K < 2; ++K)
		{
			const double Sg = K == 0 ? 1.0 : -1.0;
			// Main wing: swept back, with a trailing edge.
			const FVector RF = P(0.14, Sg * 0.06, 0.0), RB = P(-0.10, Sg * 0.06, 0.0), TF = P(-0.16, Sg * 0.56, 0.015), TB = P(-0.30, Sg * 0.56, 0.015);
			Face(RF, TF, RB, FaceWing); Face(RB, TF, TB, FaceWing);
			Edge(RF, TF); Edge(TF, TB); Edge(TB, RB); Edge(RB, RF);
			// Tailplane.
			const FVector HF = P(-0.36, Sg * 0.03, 0.02), HB = P(-0.50, Sg * 0.03, 0.02), UF = P(-0.47, Sg * 0.22, 0.02), UB = P(-0.56, Sg * 0.22, 0.02);
			Face(HF, UF, HB, FaceWing); Face(HB, UF, UB, FaceWing);
			Edge(HF, UF); Edge(UF, UB); Edge(UB, HB);
		}
		// Fin.
		const FVector FinF = P(-0.30, 0, 0.05), FinB = P(-0.50, 0, 0.04), FinT = P(-0.55, 0, 0.26);
		Face(FinF, FinB, FinT, FaceTop);
		Edge(FinF, FinT); Edge(FinT, FinB);
	}

	/** A number as seven-segment digits centred on Centre, in the plane of Right/Up (the camera's), Height tall. */
	[[maybe_unused]] void Number(FBuilder& B, int32 Value, const FVector& Centre, const FVector& Right, const FVector& Up, const FVector& ViewDir, double HeightCm, const FColor& Colour)
	{
		// segments: 0 top, 1 top right, 2 bottom right, 3 bottom, 4 bottom left, 5 top left, 6 middle
		static const uint8 Masks[10] = {0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F};
		const FString Text = FString::FromInt(FMath::Clamp(Value, 0, 99));
		const double W = 0.55 * HeightCm, H = 0.5 * HeightCm, Gap = 0.30 * HeightCm;
		const double Total = Text.Len() * W + (Text.Len() - 1) * Gap;
		double X = -0.5 * Total;
		const double Bw = 0.075 * HeightCm;
		for (int32 I = 0; I < Text.Len(); ++I)
		{
			const int32 D = Text[I] - TCHAR('0');
			const auto P = [&](double Px, double Py) { return Centre + Right * (X + Px) + Up * Py; };
			const FVector TL = P(0, H), TR = P(W, H), ML = P(0, 0), MR = P(W, 0), BL = P(0, -H), BR = P(W, -H);
			const FVector Seg[7][2] = {{TL, TR}, {TR, MR}, {MR, BR}, {BL, BR}, {ML, BL}, {TL, ML}, {ML, MR}};
			for (int32 K = 0; K < 7; ++K) { if (Masks[D] & (1 << K)) { Bar(B, Seg[K][0], Seg[K][1], ViewDir, Bw, Colour); } }
			X += W + Gap;
		}
	}

	double Niceish(double RawM)
	{
		static const double Steps[] = {5.0, 10.0, 20.0, 25.0, 50.0, 100.0, 200.0};
		for (double S : Steps) { if (S >= RawM) { return S; } }
		return 200.0;
	}
}

AGTBriefHoloActor::AGTBriefHoloActor()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;
	SetCanBeDamaged(false);
	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(SceneRoot);
	StaticCues = CreateDefaultSubobject<UGTCueMeshComponent>(TEXT("StaticCues"));
	StaticCues->SetupAttachment(SceneRoot);
	CoverageCues = CreateDefaultSubobject<UGTCueMeshComponent>(TEXT("CoverageCues"));
	CoverageCues->SetupAttachment(SceneRoot);
	DynamicCues = CreateDefaultSubobject<UGTCueMeshComponent>(TEXT("DynamicCues"));
	DynamicCues->SetupAttachment(SceneRoot);
	Dome = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Dome"));
	Dome->SetupAttachment(SceneRoot);
	Dome->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Dome->SetCastShadow(false);
	Dome->SetVisibility(false);
}

void AGTBriefHoloActor::EndPlay(const EEndPlayReason::Type Reason)
{
	RestoreWorld();
	EndFreeze();
	if (Tileset) { Tileset->Destroy(); Tileset = nullptr; }
	Super::EndPlay(Reason);
}

bool AGTBriefHoloActor::Build(const FGTMissionBrief& Brief, const std::vector<FGTGate>& Gates, const FGTGeoMapper& Mapper, const IGTGroundQuery& Ground)
{
	UWorld* World = GetWorld();
	if (!World || !Mapper.HasGeoreference() || Brief.Route.size() < 2) { return false; }
	RestoreWorld();
	bBuilt = false;
	if (Tileset) { Tileset->Destroy(); Tileset = nullptr; }

	UMaterialInterface* TerrainMat = LoadObject<UMaterialInterface>(nullptr, GTHoloTerrainMaterial);
	UMaterialInterface* BackdropMat = LoadObject<UMaterialInterface>(nullptr, GTHoloBackdropMaterial);
	UMaterialInterface* CueBase = UGTCueMeshComponent::LoadCueMaterial();
	Collection = LoadObject<UMaterialParameterCollection>(nullptr, GTHoloCollection);
	if (!TerrainMat || !BackdropMat || !CueBase || !Collection)
	{
		UE_LOG(LogGroundTruth, Warning, TEXT("GTBRIEFHOLO not built: missing asset (terrain %d, backdrop %d, cue %d, collection %d); run Scripts/brief_make_materials.py in the editor. The old Brief stays."),
			TerrainMat != nullptr, BackdropMat != nullptr, CueBase != nullptr, Collection != nullptr);
		return false;
	}
	ACesium3DTileset* Source = nullptr;
	for (TActorIterator<ACesium3DTileset> It(World); It; ++It)
	{
		if (*It != Tileset && It->GetTilesetSource() == ETilesetSource::FromCesiumIon && It->GetIonAssetID() == GTCesiumWorldTerrainAssetId) { Source = *It; break; }
	}
	if (!Source)
	{
		UE_LOG(LogGroundTruth, Warning, TEXT("GTBRIEFHOLO not built: no Cesium World Terrain tileset (ion asset 1) in the level to copy. The old Brief stays."));
		return false;
	}

	// ---- The slab: the route, the relay, the start and the goal, with a margin, a minimum aspect, inside the baked raster.
	double MinE = 1e18, MaxE = -1e18, MinN = 1e18, MaxN = -1e18;
	const auto Grow = [&](double E, double N) { MinE = FMath::Min(MinE, E); MaxE = FMath::Max(MaxE, E); MinN = FMath::Min(MinN, N); MaxN = FMath::Max(MaxN, N); };
	for (const FGTMapPoint& P : Brief.Route) { Grow(P.EastM, P.NorthM); }
	Grow(Brief.Relay.EastM, Brief.Relay.NorthM);
	Grow(Brief.Start.EastM, Brief.Start.NorthM);
	Grow(Brief.Goal.EastM, Brief.Goal.NorthM);
	const double Long = FMath::Max(MaxE - MinE, MaxN - MinN);
	const double Margin = FMath::Max(0.10 * Long, 120.0);   // 2026-11-13 r6: a tighter crop round the route so the valley fills the frame
	MinE -= Margin; MaxE += Margin; MinN -= Margin; MaxN += Margin;
	const double MinSide = 0.6 * FMath::Max(MaxE - MinE, MaxN - MinN);
	if (MaxE - MinE < MinSide) { const double C = 0.5 * (MinE + MaxE); MinE = C - 0.5 * MinSide; MaxE = C + 0.5 * MinSide; }
	if (MaxN - MinN < MinSide) { const double C = 0.5 * (MinN + MaxN); MinN = C - 0.5 * MinSide; MaxN = C + 0.5 * MinSide; }
	MinE = FMath::Max(MinE, Brief.MapMinEastM); MaxE = FMath::Min(MaxE, Brief.MapMaxEastM);
	MinN = FMath::Max(MinN, Brief.MapMinNorthM); MaxN = FMath::Min(MaxN, Brief.MapMaxNorthM);
	if (!(MaxE - MinE > 100.0 && MaxN - MinN > 100.0)) { return false; }
	FrameSpanM = FMath::Max(MaxE - MinE, MaxN - MinN);
	SlabMinE = MinE; SlabMaxE = MaxE; SlabMinN = MinN; SlabMaxN = MaxN;
	DroneSizeCm = FMath::Clamp(FrameSpanM * 0.04, 30.0, 110.0) * GTCm;   // r6: a marker unit of ~60 m; the gates use their real radius   // 2026-11-13: sized for the wall: the slab is ~0.4 px per metre on screen

	// Heights: the slab's lowest and highest terrain in world centimetres (the baked raster, through the georeference like everything else).
	double MinZ = 1e18, MaxZ = -1e18, GroundCentre = 0.0;
	FVector2D WMin(1e18, 1e18), WMax(-1e18, -1e18);
	for (int32 Iy = 0; Iy <= 24; ++Iy)
	{
		for (int32 Ix = 0; Ix <= 24; ++Ix)
		{
			const double E = MinE + (MaxE - MinE) * Ix / 24.0, N = MinN + (MaxN - MinN) * Iy / 24.0;
			double G = 0.0;
			if (!Ground.GetGroundHeightM(E, N, G)) { continue; }
			const FVector W = Mapper.CoreToWorld(FGTVec3(E, N, G));
			MinZ = FMath::Min(MinZ, W.Z); MaxZ = FMath::Max(MaxZ, W.Z);
			if (Ix == 12 && Iy == 12) { GroundCentre = G; }
		}
	}
	if (!(MaxZ > MinZ)) { return false; }
	for (int32 K = 0; K < 4; ++K)
	{
		double G = GroundCentre;
		const double E = (K & 1) ? MaxE : MinE, N = (K & 2) ? MaxN : MinN;
		Ground.GetGroundHeightM(E, N, G);
		const FVector W = Mapper.CoreToWorld(FGTVec3(E, N, G));
		WMin.X = FMath::Min(WMin.X, W.X); WMin.Y = FMath::Min(WMin.Y, W.Y); WMax.X = FMath::Max(WMax.X, W.X); WMax.Y = FMath::Max(WMax.Y, W.Y);
	}
	SlabMin = WMin; SlabMax = WMax;
	BaseZ = MinZ - 0.05 * (MaxZ - MinZ) - 10.0 * GTCm;
	RangeZ = MaxZ - BaseZ;
	ContourCm = Niceish(RangeZ / GTCm / 14.0) * GTCm;
	Origin = FVector(0.5 * (WMin.X + WMax.X), 0.5 * (WMin.Y + WMax.Y), BaseZ);
	FrameCentreCore = FVector(0.5 * (MinE + MaxE), 0.5 * (MinN + MaxN), GroundCentre);
	SetActorLocation(Origin);

	// ---- The terrain clone: same asset, own material, no overlays (nothing to colour), no physics.
	{
		FTransform T = FTransform::Identity;
		Tileset = World->SpawnActorDeferred<ACesium3DTileset>(ACesium3DTileset::StaticClass(), T, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!Tileset) { return false; }
		Tileset->Tags.Add(FName(TEXT("gt:brief-holo")));
		Tileset->SetTilesetSource(ETilesetSource::FromCesiumIon);
		Tileset->SetIonAssetID(Source->GetIonAssetID());
		Tileset->SetIonAccessToken(Source->GetIonAccessToken());
		Tileset->SetCesiumIonServer(Source->GetCesiumIonServer());
		Tileset->SetGeoreference(TSoftObjectPtr<ACesiumGeoreference>(Source->ResolveGeoreference()));
		Tileset->SetMaterial(TerrainMat);
		Tileset->SetCreatePhysicsMeshes(false);
		Tileset->SetMaximumScreenSpaceError(4.0);
		Tileset->MaximumCachedBytes = 192LL * 1024 * 1024;
		Tileset->ShowCreditsOnScreen = false;
		Tileset->FinishSpawning(T);
		Tileset->SetActorHiddenInGame(true);
	}

	// ---- The dome (sky and the floor grid come from its material) and the cue material.
	if (UStaticMesh* Sphere = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere")))
	{
		Dome->SetStaticMesh(Sphere);
		Dome->SetMaterial(0, BackdropMat);
		Dome->SetWorldScale3D(FVector(6.0 * FrameSpanM * GTCm / 50.0));
		Dome->SetWorldLocation(Origin);
	}
	CueMid = UMaterialInstanceDynamic::Create(CueBase, this);
	if (CueMid) { CueMid->SetScalarParameterValue(TEXT("Boost"), 0.0f); }
	for (UGTCueMeshComponent* C : {StaticCues.Get(), CoverageCues.Get(), DynamicCues.Get()})
	{
		C->SetCueMaterial(CueMid ? static_cast<UMaterialInterface*>(CueMid) : CueBase);
		C->SetWorldLocation(Origin);
		C->SetVisibility(false);
	}

	BuildStatic(Brief, Gates, Mapper, Ground);
	PushCollection(0.0f, 0.0f);
	bBuilt = true;
	UE_LOG(LogGroundTruth, Display, TEXT("GTBRIEFHOLO built: slab %.0f x %.0f m, terrain %.0f..%.0f m (world), contour %.0f m, route %d pts / %.0f m, gates %d, coverage verts %d, radar %d"),
		MaxE - MinE, MaxN - MinN, (MinZ - 0.0) / GTCm, MaxZ / GTCm, ContourCm / GTCm, Path.Num(), PathLengthM, static_cast<int32>(Gates.size()), CoverageCues->GetVertexCount(), bHasRadar ? 1 : 0);
	return true;
}

void AGTBriefHoloActor::BuildStatic(const FGTMissionBrief& Brief, const std::vector<FGTGate>& Gates, const FGTGeoMapper& Mapper, const IGTGroundQuery& Ground)
{
	const double RMinE = SlabMinE, RMaxE = SlabMaxE, RMinN = SlabMinN, RMaxN = SlabMaxN;
	const auto GroundAt = [&](double E, double N) { double G = FrameCentreCore.Z; Ground.GetGroundHeightM(E, N, G); return G; };
	const auto WorldAt = [&](double E, double N, double LiftM) { return Mapper.CoreToWorld(FGTVec3(E, N, GroundAt(E, N) + LiftM)); };
	const auto Inside = [&](double E, double N) { return E >= RMinE && E <= RMaxE && N >= RMinN && N <= RMaxN; };
	const double DroneM = DroneSizeCm / GTCm;
	const FColor Cyan = Col(0.25f, 0.85f, 1.0f, 0.9f);
	const FColor CyanSoft = Col(0.15f, 0.65f, 1.0f, 0.5f);
	FBuilder S;

	// ---- Skirt: four walls from the cut edge down to the base, a base outline and four corner posts.
	{
		const int32 Steps = 72;
		const FVector2D Corner[4] = {FVector2D(RMinE, RMinN), FVector2D(RMaxE, RMinN), FVector2D(RMaxE, RMaxN), FVector2D(RMinE, RMaxN)};
		TArray<FVector> BaseLoop;
		for (int32 Side = 0; Side < 4; ++Side)
		{
			const FVector2D A = Corner[Side], B = Corner[(Side + 1) % 4];
			TArray<FVector> Top, Bottom;
			TArray<FColor> TopC, BottomC;
			for (int32 K = 0; K <= Steps; ++K)
			{
				const double T = static_cast<double>(K) / Steps;
				const double E = FMath::Lerp(A.X, B.X, T), N = FMath::Lerp(A.Y, B.Y, T);
				FVector W = WorldAt(E, N, -3.0);
				Top.Add(ToLocal(W));
				W.Z = BaseZ;
				Bottom.Add(ToLocal(W));
				TopC.Add(Col(0.12f, 0.50f, 0.80f, 0.30f));
				BottomC.Add(Col(0.05f, 0.22f, 0.55f, 0.0f));
				if (K < Steps) { BaseLoop.Add(ToLocal(W)); }
			}
			for (int32 K = 0; K < Steps; ++K)
			{
				const uint32 A0 = S.Add(Top[K], TopC[K]), A1 = S.Add(Top[K + 1], TopC[K + 1]), B0 = S.Add(Bottom[K], BottomC[K]), B1 = S.Add(Bottom[K + 1], BottomC[K + 1]);
				S.Quad(A0, A1, B0, B1);
			}
			// Corner post: from the base to the top, bright.
			Ribbon2(S, Bottom[0], Top[0], Col(0.3f, 0.75f, 0.95f, 0.55f), Col(0.3f, 0.75f, 0.95f, 0.55f), DroneSizeCm * 0.03, false);
		}
		{
			const FVector LoopStart = BaseLoop[0];
			BaseLoop.Add(LoopStart);
		}
		TArray<FColor> LoopC;
		LoopC.Init(Col(0.3f, 0.75f, 0.95f, 0.55f), BaseLoop.Num());
		Ribbon(S, BaseLoop, LoopC, DroneSizeCm * 0.04, false);
		// The base plate: a faint filled rectangle.
		const uint32 P0 = S.Add(BaseLoop[0], Col(0.05f, 0.25f, 0.5f, 0.07f)), P1 = S.Add(BaseLoop[Steps], Col(0.05f, 0.25f, 0.5f, 0.07f));
		const uint32 P2 = S.Add(BaseLoop[3 * Steps], Col(0.05f, 0.25f, 0.5f, 0.07f)), P3 = S.Add(BaseLoop[2 * Steps], Col(0.05f, 0.25f, 0.5f, 0.07f));
		S.Quad(P0, P1, P2, P3);
	}

	// ---- The route, resampled evenly, draped on the ground, and the flight path (the drone's) rising and falling through the gates.
	{
		TArray<FVector2D> Poly;
		for (const FGTMapPoint& P : Brief.Route) { Poly.Add(FVector2D(P.EastM, P.NorthM)); }
		TArray<double> Cum;
		Cum.Add(0.0);
		for (int32 I = 1; I < Poly.Num(); ++I) { Cum.Add(Cum.Last() + FVector2D::Distance(Poly[I], Poly[I - 1])); }
		const double Total = Cum.Last();
		const double StepM = FMath::Clamp(FrameSpanM / 260.0, 6.0, 40.0);
		TArray<FVector2D> Samples;
		int32 Seg = 0;
		for (double D = 0.0; D < Total + 0.5 * StepM; D += StepM)
		{
			const double DD = FMath::Min(D, Total);
			while (Seg + 2 < Poly.Num() && Cum[Seg + 1] < DD) { ++Seg; }
			const double L = FMath::Max(Cum[Seg + 1] - Cum[Seg], 1e-6);
			Samples.Add(FMath::Lerp(Poly[Seg], Poly[Seg + 1], FMath::Clamp((DD - Cum[Seg]) / L, 0.0, 1.0)));
			if (DD >= Total) { break; }
		}
		// Heights: default 30 m above ground at the ends, the gates' own heights in between.
		struct FKnot { int32 Index; double Agl; };
		TArray<FKnot> Knots;
		Knots.Add({0, 30.0});
		for (const FGTGate& G : Gates)
		{
			int32 Best = 0;
			double BestD = 1e18;
			for (int32 I = 0; I < Samples.Num(); ++I)
			{
				const double D = FVector2D::DistSquared(Samples[I], FVector2D(G.CentreM.X, G.CentreM.Y));
				if (D < BestD) { BestD = D; Best = I; }
			}
			Knots.Add({Best, FMath::Clamp(G.CentreM.Z - GroundAt(G.CentreM.X, G.CentreM.Y), 12.0, 90.0)});
		}
		Knots.Add({Samples.Num() - 1, 30.0});
		Knots.Sort([](const FKnot& A, const FKnot& B) { return A.Index < B.Index; });
		Path.Reset();
		TArray<FVector> RouteLocal, CurtainTop, CurtainBottom;
		TArray<FColor> RouteC, CurtainTopC, CurtainBottomC;
		double Dist = 0.0;
		for (int32 I = 0; I < Samples.Num(); ++I)
		{
			double Agl = Knots[0].Agl;
			for (int32 K = 0; K + 1 < Knots.Num(); ++K)
			{
				if (I >= Knots[K].Index && I <= Knots[K + 1].Index)
				{
					const double Span = FMath::Max(Knots[K + 1].Index - Knots[K].Index, 1);
					Agl = FMath::Lerp(Knots[K].Agl, Knots[K + 1].Agl, FMath::SmoothStep(0.0, 1.0, (I - Knots[K].Index) / Span));
					break;
				}
			}
			const double G = GroundAt(Samples[I].X, Samples[I].Y);
			FPathPoint P;
			P.World = Mapper.CoreToWorld(FGTVec3(Samples[I].X, Samples[I].Y, G + Agl));
			P.Ground = Mapper.CoreToWorld(FGTVec3(Samples[I].X, Samples[I].Y, G + 6.0));
			P.Core = FVector(Samples[I].X, Samples[I].Y, G + Agl);
			if (I > 0) { Dist += FVector::Distance(P.World, Path.Last().World) / GTCm; }
			P.DistanceM = Dist;
			Path.Add(P);
			RouteLocal.Add(ToLocal(P.Ground));
			RouteC.Add(Col(1.0f, 0.58f, 0.10f, 0.95f));   // orange, as the Brief legend says
			CurtainTop.Add(ToLocal(P.World));
			CurtainBottom.Add(ToLocal(P.Ground));
			CurtainTopC.Add(Col(0.2f, 0.7f, 1.0f, 0.10f));
			CurtainBottomC.Add(Col(0.2f, 0.7f, 1.0f, 0.0f));
		}
		for (int32 I = 0; I < Path.Num(); ++I)
		{
			Path[I].Forward = (Path[FMath::Min(I + 1, Path.Num() - 1)].World - Path[FMath::Max(I - 1, 0)].World).GetSafeNormal();
		}
		PathLengthM = Dist;
		DroneSpeedMps = FMath::Clamp(PathLengthM / 11.0, 25.0, 450.0);
		TrailLengthM = FMath::Min(0.30 * PathLengthM, 520.0);
		Ribbon(S, RouteLocal, RouteC, DroneSizeCm * 0.05, false);
		for (int32 I = 0; I + 1 < CurtainTop.Num(); ++I)
		{
			const uint32 A0 = S.Add(CurtainTop[I], CurtainTopC[I]), A1 = S.Add(CurtainTop[I + 1], CurtainTopC[I + 1]);
			const uint32 B0 = S.Add(CurtainBottom[I], CurtainBottomC[I]), B1 = S.Add(CurtainBottom[I + 1], CurtainBottomC[I + 1]);
			S.Quad(A0, A1, B0, B1);
		}
		// The flight line itself, thin.
		TArray<FColor> FlightC;
		FlightC.Init(Col(0.35f, 0.8f, 1.0f, 0.5f), CurtainTop.Num());
		Ribbon(S, CurtainTop, FlightC, DroneSizeCm * 0.025, false);
	}

	// ---- Gates: upright rings across the flight direction, with a soft outer ring, a faint disc and a number above (drawn in BuildDynamic, facing the camera).
	GClip.bOn = true; GClip.Min = SlabMin; GClip.Max = SlabMax; GClip.Origin = Origin;
	GateLabelPos.Reset();
	for (const FGTGate& G : Gates)
	{
		FGTVec3 Forward(G.Forward.X, G.Forward.Y, 0.0);
		Forward = Forward.GetSafeNormal(1.e-6, FGTVec3(0.0, 1.0, 0.0));
		FVector Centre;
		FQuat Frame;
		Mapper.CoreFrameToWorld(G.CentreM, Forward, FGTVec3::Up(), Centre, Frame);
		const FVector Right = Frame.RotateVector(FVector::RightVector), Up = Frame.RotateVector(FVector::UpVector);
		const double R = FMath::Max(G.RadiusM * 2.2 * GTCm, 0.3 * DroneSizeCm);   // r6: sized to the valley (the real radius, a little exaggerated), not to the aircraft
		const FVector C = ToLocal(Centre);
		Disc(S, C, Right, Up, R, Col(1.0f, 0.55f, 0.12f, 0.03f), Col(1.0f, 0.55f, 0.12f, 0.15f));
		Ring(S, C, Right, Up, R, FMath::Max(0.14 * R, 120.0), Col(1.0f, 0.62f, 0.14f, 1.0f));
		Ring(S, C, Right, Up, R * 1.25, 0.2 * R, Col(1.0f, 0.45f, 0.08f, 0.40f));
		GateLabelPos.Add(C + FVector(0.0, 0.0, R * 1.0 + R * 1.2));
		const FVector Foot = ToLocal(WorldAt(G.CentreM.X, G.CentreM.Y, 6.0));
		Ribbon2(S, C - Up * R, Foot, Col(0.3f, 0.85f, 1.0f, 0.35f), Col(0.3f, 0.85f, 1.0f, 0.0f), DroneSizeCm * 0.015, false);
	}

	// ---- Start and relay markers.
	{
		const FVector StartW = ToLocal(WorldAt(Brief.Start.EastM, Brief.Start.NorthM, 6.0));
		Ring(S, StartW, FVector::ForwardVector, FVector::RightVector, DroneSizeCm * 0.35, DroneSizeCm * 0.035, Col(0.3f, 0.7f, 1.0f, 0.8f));
		const FVector RelayW = ToLocal(WorldAt(Brief.Relay.EastM, Brief.Relay.NorthM, 6.0));
		// Rings draped on the terrain point by point (a flat ring floated off the ground on a slope and showed as a stray arc below the slab); points outside the slab are skipped.
		const auto Draped = [&](double RadiusCm, double WidthCm, const FColor& Colour)
		{
			TArray<FVector> Run;
			TArray<FColor> RunC;
			const auto Flush = [&]() { if (Run.Num() >= 2) { Ribbon(S, Run, RunC, WidthCm, false); } Run.Reset(); RunC.Reset(); };
			for (int32 I = 0; I <= 48; ++I)
			{
				const double A = 2.0 * PI * I / 48.0;
				const double E = Brief.Relay.EastM + FMath::Cos(A) * RadiusCm / GTCm, N = Brief.Relay.NorthM + FMath::Sin(A) * RadiusCm / GTCm;
				if (E < SlabMinE || E > SlabMaxE || N < SlabMinN || N > SlabMaxN) { Flush(); continue; }
				Run.Add(ToLocal(WorldAt(E, N, 6.0)));
				RunC.Add(Colour);
			}
			Flush();
		};
		Draped(DroneSizeCm * 0.9, DroneSizeCm * 0.03, Col(0.35f, 0.75f, 1.0f, 0.9f));
		Draped(DroneSizeCm * 0.4, DroneSizeCm * 0.025, Col(0.35f, 0.75f, 1.0f, 0.8f));
		const FVector Top = RelayW + FVector(0.0, 0.0, DroneSizeCm * 1.8);
		Ribbon2(S, RelayW, Top, Col(0.9f, 1.0f, 1.0f, 0.9f), Col(0.9f, 1.0f, 1.0f, 0.0f), DroneSizeCm * 0.03, true);
		Ribbon2(S, RelayW, Top, Col(0.9f, 1.0f, 1.0f, 0.9f), Col(0.9f, 1.0f, 1.0f, 0.0f), DroneSizeCm * 0.03, false);
	}

	// ---- Radar: pylon, range rings (a third, two thirds and all of the range) and the polar ground grid the sweep wedge reads.
	bHasRadar = Brief.bHasRadar && Brief.RadarMaxRangeM > 50.0;
	PolarGrid.Reset();
	PolarValid.Reset();
	RadarRangeM = 0.0;
	if (bHasRadar)
	{
		const double Re = Brief.Radar.EastM, Rn = Brief.Radar.NorthM;
		const FVector RadarW = ToLocal(WorldAt(Re, Rn, 6.0));
		const FColor Red = Col(1.0f, 0.25f, 0.18f, 0.9f);
		Ring(S, RadarW, FVector::ForwardVector, FVector::RightVector, DroneSizeCm * 0.8, DroneSizeCm * 0.04, Red);
		Ribbon2(S, RadarW, RadarW + FVector(0.0, 0.0, DroneSizeCm * 1.8), Red, Col(1.0f, 0.25f, 0.18f, 0.0f), DroneSizeCm * 0.03, true);
		Ribbon2(S, RadarW, RadarW + FVector(0.0, 0.0, DroneSizeCm * 1.8), Red, Col(1.0f, 0.25f, 0.18f, 0.0f), DroneSizeCm * 0.03, false);
		const double Rmax = Brief.RadarMaxRangeM;
		// The farthest slab corner from the radar bounds what can be seen.
		double Far = 0.0;
		for (int32 K = 0; K < 4; ++K) { Far = FMath::Max(Far, FVector2D::Distance(FVector2D(Re, Rn), FVector2D((K & 1) ? RMaxE : RMinE, (K & 2) ? RMaxN : RMinN))); }
		RadarRangeM = FMath::Min(Rmax, Far);
		for (int32 Third = 1; Third <= 3; ++Third)
		{
			const double Radius = Rmax * Third / 3.0;
			if (Radius > Far * 1.02) { break; }
			TArray<FVector> Loop;
			TArray<FColor> LoopC;
			const auto Flush = [&]()
			{
				if (Loop.Num() >= 2) { Ribbon(S, Loop, LoopC, DroneSizeCm * 0.04, false); }
				Loop.Reset(); LoopC.Reset();
			};
			for (int32 K = 0; K <= 120; ++K)
			{
				const double A = 2.0 * PI * K / 120.0;
				const double E = Re + Radius * FMath::Cos(A), N = Rn + Radius * FMath::Sin(A);
				if (!Inside(E, N)) { Flush(); continue; }
				Loop.Add(ToLocal(WorldAt(E, N, 6.0)));
				LoopC.Add(Col(1.0f, 0.3f, 0.2f, Third == 3 ? 0.6f : 0.32f));
			}
			Flush();
		}
		PolarGrid.SetNum(PolarColumns * (PolarRings + 1));
		PolarValid.SetNumZeroed(PolarColumns * (PolarRings + 1));
		for (int32 C = 0; C < PolarColumns; ++C)
		{
			const double A = 2.0 * PI * C / PolarColumns;
			for (int32 R = 0; R <= PolarRings; ++R)
			{
				const double D = RadarRangeM * R / PolarRings;
				const double E = Re + D * FMath::Cos(A), N = Rn + D * FMath::Sin(A);
				const int32 Index = C * (PolarRings + 1) + R;
				if (!Inside(E, N)) { continue; }
				PolarGrid[Index] = WorldAt(E, N, 5.0);
				PolarValid[Index] = 1;
			}
		}
	}
	(void)DroneM; (void)Cyan; (void)CyanSoft;
	GClip.bOn = false;
	S.Flush(StaticCues);

	// ---- Coverage cells: the radar sees a flight above the shaded height; the lower the floor, the redder.
	{
		FBuilder Cv;
		const FGTCoverageRaster& R = Brief.Coverage;
		if (R.IsValid())
		{
			for (int32 Row = 0; Row < R.Rows; ++Row)
			{
				for (int32 Col0 = 0; Col0 < R.Columns; ++Col0)
				{
					const uint8 Level = R.Level[static_cast<size_t>(Row) * R.Columns + Col0];
					if (Level == 0) { continue; }
					const double E0 = R.MinEastM + Col0 * R.CellSizeM, N0 = R.MinNorthM + Row * R.CellSizeM, E1 = E0 + R.CellSizeM, N1 = N0 + R.CellSizeM;
					if (!Inside(0.5 * (E0 + E1), 0.5 * (N0 + N1))) { continue; }
					const FColor C = Level >= 2 ? Col(1.0f, 0.12f, 0.08f, 0.20f) : Col(1.0f, 0.45f, 0.1f, 0.12f);
					const uint32 A = Cv.Add(ToLocal(WorldAt(E0, N0, 7.0)), C), B = Cv.Add(ToLocal(WorldAt(E1, N0, 7.0)), C);
					const uint32 D = Cv.Add(ToLocal(WorldAt(E0, N1, 7.0)), C), E = Cv.Add(ToLocal(WorldAt(E1, N1, 7.0)), C);
					Cv.Quad(A, B, D, E);
				}
			}
		}
		Cv.Flush(CoverageCues);
	}
}

bool AGTBriefHoloActor::SampleDrone(double DistanceM, FVector& OutWorld, FVector& OutForward) const
{
	if (Path.Num() < 2) { return false; }
	DistanceM = FMath::Clamp(DistanceM, 0.0, PathLengthM);
	int32 I = 0;
	while (I + 2 < Path.Num() && Path[I + 1].DistanceM < DistanceM) { ++I; }
	const double L = FMath::Max(Path[I + 1].DistanceM - Path[I].DistanceM, 1e-6);
	const double T = FMath::Clamp((DistanceM - Path[I].DistanceM) / L, 0.0, 1.0);
	OutWorld = FMath::Lerp(Path[I].World, Path[I + 1].World, T);
	OutForward = FMath::Lerp(Path[I].Forward, Path[I + 1].Forward, T).GetSafeNormal();
	return true;
}

FVector AGTBriefHoloActor::SampleCore(double DistanceM) const
{
	if (Path.Num() < 2) { return Path.Num() == 1 ? Path[0].Core : FVector::ZeroVector; }
	DistanceM = FMath::Clamp(DistanceM, 0.0, PathLengthM);
	int32 I = 0;
	while (I + 2 < Path.Num() && Path[I + 1].DistanceM < DistanceM) { ++I; }
	const double L = FMath::Max(Path[I + 1].DistanceM - Path[I].DistanceM, 1e-6);
	return FMath::Lerp(Path[I].Core, Path[I + 1].Core, FMath::Clamp((DistanceM - Path[I].DistanceM) / L, 0.0, 1.0));
}

void AGTBriefHoloActor::DroneClock(double Seconds, double& OutDroneDist, double& OutCamDist, bool& bOutDroneVisible) const
{
	const double FlyS = PathLengthM / FMath::Max(DroneSpeedMps, 1.0), HoldS = 1.2, ReturnS = 3.4, Cycle = FlyS + HoldS + ReturnS;
	const double Phase = FMath::Fmod(FMath::Max(Seconds, 0.0) + 3.0, Cycle);   // starts 3 s in so stills show the drone mid-route with a trail
	if (Phase < FlyS) { OutDroneDist = OutCamDist = Phase * DroneSpeedMps; bOutDroneVisible = true; }
	else if (Phase < FlyS + HoldS) { OutDroneDist = OutCamDist = PathLengthM; bOutDroneVisible = true; }
	else
	{
		OutDroneDist = 0.0;
		bOutDroneVisible = false;
		OutCamDist = PathLengthM * (1.0 - FMath::SmoothStep(0.0, 1.0, (Phase - FlyS - HoldS) / ReturnS));
	}
}

bool AGTBriefHoloActor::GetBriefCamera(FVector& OutFocusCore, double& OutHeadingRad) const
{
	if (!bBuilt || Path.Num() < 2) { return false; }
	double DroneDist = 0.0, CamDist = 0.0;
	bool bVisible = false;
	DroneClock(DroneClockSeconds, DroneDist, CamDist, bVisible);
	OutFocusCore = SampleCore(CamDist + 60.0);
	const FVector A = SampleCore(CamDist - 180.0), B = SampleCore(CamDist + 420.0);   // a long window: the heading changes slowly through the bends
	OutHeadingRad = FMath::Atan2(B.Y - A.Y, B.X - A.X);
	return true;
}

void AGTBriefHoloActor::BuildDynamic(double Seconds, double Reveal)
{
	(void)Reveal;
	FBuilder D;
	const FColor Blue = Col(0.0f, 0.10f, 0.80f, 1.0f);
	const FColor BlueSoft = Col(0.2f, 0.55f, 1.0f, 0.45f);
	double Dist = 0.0, CamDist = 0.0;
	bool bDroneOn = false;
	DroneClock(Seconds, Dist, CamDist, bDroneOn);

	FVector P, F;
	if (bDroneOn && SampleDrone(Dist, P, F))
	{
		const double S = DroneSizeCm;
		FVector Fh(F.X, F.Y, 0.0);
		Fh = Fh.GetSafeNormal();
		if (Fh.IsNearlyZero()) { Fh = FVector::ForwardVector; }
		const FVector Side = FVector::CrossProduct(Fh, FVector::UpVector).GetSafeNormal();
		const FVector C = ToLocal(P);
		// r6: a small translucent holographic aircraft along the 3D flight direction, with a soft halo and a thin beacon line.
		FVector Fwd = F.GetSafeNormal();
		if (Fwd.IsNearlyZero()) { Fwd = Fh; }
		FVector SideA = FVector::CrossProduct(Fwd, FVector::UpVector).GetSafeNormal();
		if (SideA.IsNearlyZero()) { SideA = Side; }
		const FVector UpA = FVector::CrossProduct(SideA, Fwd).GetSafeNormal();
		Aircraft(D, C, Fwd, SideA, UpA, S * 1.15);
		Ring(D, C, FVector::ForwardVector, FVector::RightVector, S * 0.8, S * 0.03, Col(0.10f, 0.40f, 1.0f, 0.5f));
		Ribbon2(D, C, C + FVector(0.0, 0.0, S * 2.6), Col(0.05f, 0.25f, 1.0f, 0.8f), Col(0.05f, 0.25f, 1.0f, 0.0f), S * 0.035, true);
		Ribbon2(D, C, C + FVector(0.0, 0.0, S * 2.6), Col(0.05f, 0.25f, 1.0f, 0.8f), Col(0.05f, 0.25f, 1.0f, 0.0f), S * 0.035, false);
		FVector Under = P;
		Under.Z = P.Z - FMath::Max(P.Z - BaseZ, 0.0);
		// The ground under the drone: the nearest path point's ground, by distance.
		int32 Near = 0;
		while (Near + 1 < Path.Num() && Path[Near + 1].DistanceM < Dist) { ++Near; }
		Under = Path[Near].Ground;
		Ribbon2(D, C, ToLocal(Under), Col(0.3f, 0.7f, 1.0f, 0.6f), Col(0.3f, 0.7f, 1.0f, 0.0f), S * 0.025, true);
		Ring(D, ToLocal(Under), FVector::ForwardVector, FVector::RightVector, S * 0.45, S * 0.04, Col(0.25f, 0.6f, 1.0f, 0.5f));

		// Trail: the path just flown, fading behind.
		TArray<FVector> Trail;
		TArray<FColor> TrailC;
		const double From = FMath::Max(0.0, Dist - TrailLengthM);
		const int32 N = 48;
		for (int32 K = 0; K <= N; ++K)
		{
			FVector TP, TF;
			const double Dd = FMath::Lerp(From, Dist, static_cast<double>(K) / N);
			if (!SampleDrone(Dd, TP, TF)) { continue; }
			const float A = FMath::Pow(static_cast<float>(K) / N, 1.6f);
			Trail.Add(ToLocal(TP));
			TrailC.Add(Col(0.05f, 0.38f, 1.0f, 0.95f * A));
		}
		Ribbon(D, Trail, TrailC, S * 0.10, false, true);
		Ribbon(D, Trail, TrailC, S * 0.10, true, true);
		// The route flown so far, brightened on the ground.
		TArray<FVector> Done;
		TArray<FColor> DoneC;
		for (int32 I = 0; I <= Near; ++I) { Done.Add(ToLocal(Path[I].Ground)); DoneC.Add(Col(0.08f, 0.30f, 0.95f, 0.8f)); }
		Ribbon(D, Done, DoneC, S * 0.06, false);
	}

	// (r7: the gates are no longer numbered, Jake's call.)

	// Radar sweep wedge, draped on the ground, drawn only with the coverage toggle.
	if (bHasRadar && bCoverageVisible && PolarGrid.Num() > 0)
	{
		const double Head = FMath::Fmod(Seconds * 1.1 + 100.0, 2.0 * PI);
		const double Step = 2.0 * PI / PolarColumns;
		const int32 HeadCol = static_cast<int32>(Head / Step);
		const int32 Width = 14;
		for (int32 W = 0; W < Width; ++W)
		{
			const int32 C0 = ((HeadCol - W) % PolarColumns + PolarColumns) % PolarColumns, C1 = ((HeadCol - W - 1) % PolarColumns + PolarColumns) % PolarColumns;
			const float A0 = 0.5f * (1.0f - static_cast<float>(W) / Width), A1 = 0.5f * (1.0f - static_cast<float>(W + 1) / Width);
			for (int32 R = 0; R < PolarRings; ++R)
			{
				const int32 I00 = C0 * (PolarRings + 1) + R, I01 = C0 * (PolarRings + 1) + R + 1, I10 = C1 * (PolarRings + 1) + R, I11 = C1 * (PolarRings + 1) + R + 1;
				if (!(PolarValid[I00] && PolarValid[I01] && PolarValid[I10] && PolarValid[I11])) { continue; }
				const float Fade = 0.35f + 0.65f * static_cast<float>(R) / PolarRings;
				const uint32 A = D.Add(ToLocal(PolarGrid[I00]), Col(1.0f, 0.3f, 0.2f, A0 * Fade)), B = D.Add(ToLocal(PolarGrid[I01]), Col(1.0f, 0.3f, 0.2f, A0 * Fade));
				const uint32 Cc = D.Add(ToLocal(PolarGrid[I10]), Col(1.0f, 0.3f, 0.2f, A1 * Fade)), E = D.Add(ToLocal(PolarGrid[I11]), Col(1.0f, 0.3f, 0.2f, A1 * Fade));
				D.Quad(A, B, Cc, E);
			}
		}
	}
	(void)BlueSoft;
	D.Flush(DynamicCues);
}

void AGTBriefHoloActor::PushCollection(float Reveal, float SweepV)
{
	UWorld* World = GetWorld();
	if (!World || !Collection) { return; }
	if (UMaterialParameterCollectionInstance* Inst = World->GetParameterCollectionInstance(Collection))
	{
		Inst->SetVectorParameterValue(TEXT("SlabBox"), FLinearColor(static_cast<float>(SlabMin.X), static_cast<float>(SlabMin.Y), static_cast<float>(SlabMax.X), static_cast<float>(SlabMax.Y)));
		Inst->SetVectorParameterValue(TEXT("SlabZ"), FLinearColor(static_cast<float>(BaseZ), static_cast<float>(RangeZ), static_cast<float>(ContourCm), Reveal));
		Inst->SetVectorParameterValue(TEXT("Sweep"), FLinearColor(SweepV, 0.05f, 0.0f, 0.0f));
	}
}

void AGTBriefHoloActor::HideWorld()
{
	UWorld* World = GetWorld();
	if (!World) { return; }
	HiddenByUs.Reset();
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		AActor* A = *It;
		if (A == this || A == Tileset.Get() || A->IsHidden()) { continue; }
		const bool bHide = A->IsA<ACesium3DTileset>() || A->IsA<ACesiumSunSky>() || A->IsA<AExponentialHeightFog>() || A->IsA<ASkyAtmosphere>() || A->IsA<AVolumetricCloud>()
			|| A->IsA<AGTRelayCompoundActor>() || A->IsA<AGTGateRingsActor>() || A->ActorHasTag(FName(TEXT("gt:floor")));
		if (!bHide) { continue; }
		A->SetActorHiddenInGame(true);
		HiddenByUs.Add(A);
	}
}

void AGTBriefHoloActor::RestoreWorld()
{
	for (const TWeakObjectPtr<AActor>& A : HiddenByUs)
	{
		if (AActor* Actor = A.Get()) { Actor->SetActorHiddenInGame(false); }
	}
	if (!HiddenByUs.IsEmpty()) { UE_LOG(LogGroundTruth, Display, TEXT("GTBRIEFHOLO world restored (%d actor(s))"), HiddenByUs.Num()); }
	HiddenByUs.Reset();
}

void AGTBriefHoloActor::SetCoverageVisible(bool bVisible)
{
	bCoverageVisible = bVisible;
}

void AGTBriefHoloActor::SetPrewarm(bool bPrewarm)
{
	// Prewarm is disabled (2026-11-18): un-hiding the holo terrain before its slab is revealed painted pale flat quads over the real world, both during the
	// Drop and at the start of the Brief glide. The tileset loads while hidden and is shown by Tick() when the dome comes up.
	if (!bBuilt || bShown || !Tileset || bPrewarm) { return; }
	if (!Tileset->IsHidden()) { Tileset->SetActorHiddenInGame(true); }
}

void AGTBriefHoloActor::SetShown(bool bWantShown)
{
	if (bWantShown == bShown) { return; }
	if (!bBuilt && bWantShown) { return; }
	bShown = bWantShown;
	if (bShown)
	{
		// Staged (2026-11-18): the real world stays on screen for kGlideSeconds while the hologram terrain loads unseen (slab reveal 0), so the dive carries on
		// into the Brief camera instead of cutting to a dark, half-loaded hologram. Tick() then hides the world and starts the reveal.
		ShownSeconds = 0.0;
		RevealStartSeconds = -1.0;
		bLoggedReveal = false;
		bWorldHidden = false;
		LastProgress = -1.0f;
		LastProgressChangeSeconds = 0.0;
		EndFreeze();
		DroneClockSeconds = -1.6;   // the Brief camera holds at the route start until the swap (a stale clock from the last visit would move it)
		PushCollection(0.0f, 0.0f);
		// The tileset stays hidden during the glide (hidden tilesets still load): shown at reveal 0 it painted pale flat quads over the real terrain.
		UE_LOG(LogGroundTruth, Display, TEXT("GTBRIEFHOLO shown (glide %.1f s over the real world)"), kGlideSeconds);
	}
	else
	{
		// Hologram -> real world: freeze the hologram frame first (before anything is hidden), restore the world under it and fade the frozen frame out.
		const bool bWasHologram = bWorldHidden;
		EndFreeze();
		if (bWasHologram) { BeginFreeze(kCrossfadeOutSeconds); }
		if (Tileset) { Tileset->SetActorHiddenInGame(true); }
		Dome->SetVisibility(false);
		StaticCues->SetVisibility(false);
		CoverageCues->SetVisibility(false);
		DynamicCues->SetVisibility(false);
		PushCollection(0.0f, 0.0f);
		RestoreWorld();
		bWorldHidden = false;
		if (UWorld* W = GetWorld()) { ExposureFastUntil = W->GetTimeSeconds() + 3.0; SetExposureFast(true); }   // the bright world after the dark hologram must not blow out while the eye adapts
	}
}

bool AGTBriefHoloActor::BeginFreeze(double FadeSeconds)
{
	UWorld* World = GetWorld();
	UGameViewportClient* VC = World ? World->GetGameViewport() : nullptr;
	APlayerCameraManager* PCM = UGameplayStatics::GetPlayerCameraManager(this, 0);
	if (!VC || !PCM || !FSlateApplication::IsInitialized()) { return false; }
	FVector2D Size = FVector2D::ZeroVector;
	VC->GetViewportSize(Size);
	const int32 W = FMath::Clamp(FMath::RoundToInt(Size.X), 64, 3840);
	const int32 H = FMath::Clamp(FMath::RoundToInt(Size.Y), 64, 2160);
	if (!FreezeRT || FreezeRT->SizeX != W || FreezeRT->SizeY != H)
	{
		FreezeRT = NewObject<UTextureRenderTarget2D>(this);
		FreezeRT->RenderTargetFormat = RTF_RGBA8;
		FreezeRT->ClearColor = FLinearColor::Black;
		FreezeRT->bAutoGenerateMips = false;
		FreezeRT->InitAutoFormat(W, H);
		FreezeRT->UpdateResourceImmediate(true);
	}
	if (!FreezeCapture)
	{
		FreezeCapture = NewObject<USceneCaptureComponent2D>(this, TEXT("FreezeCapture"));
		FreezeCapture->bCaptureEveryFrame = false;
		FreezeCapture->bCaptureOnMovement = false;
		FreezeCapture->bAlwaysPersistRenderingState = true;
		FreezeCapture->CaptureSource = SCS_FinalColorLDR;
		FreezeCapture->SetupAttachment(GetRootComponent());
		FreezeCapture->RegisterComponent();
	}
	const FMinimalViewInfo& POV = PCM->GetCameraCacheView();
	FreezeCapture->TextureTarget = FreezeRT;
	FreezeCapture->FOVAngle = POV.FOV;
	FreezeCapture->SetWorldLocationAndRotation(POV.Location, POV.Rotation);
	FreezeCapture->CaptureScene();

	if (!FreezeBrush.IsValid()) { FreezeBrush = MakeShared<FSlateBrush>(); }
	FreezeBrush->SetResourceObject(FreezeRT);
	FreezeBrush->ImageSize = FVector2D(W, H);
	FreezeBrush->DrawAs = ESlateBrushDrawType::Image;
	if (!FreezeImage.IsValid()) { FreezeImage = SNew(SImage).Image(FreezeBrush.Get()).Visibility(EVisibility::HitTestInvisible); }
	FreezeImage->SetColorAndOpacity(FLinearColor::White);
	if (FreezeViewport.Get() != VC)
	{
		if (UGameViewportClient* Old = FreezeViewport.Get()) { Old->RemoveViewportWidgetContent(FreezeImage.ToSharedRef()); }
		VC->AddViewportWidgetContent(FreezeImage.ToSharedRef(), 50);   // under the UI (100)
		FreezeViewport = VC;
	}
	FreezeFadeSeconds = FMath::Max(0.05, FadeSeconds);
	FreezeAge = 0.0;
	UE_LOG(LogGroundTruth, Display, TEXT("GTBRIEFHOLO frozen frame up (%dx%d), cross-fade %.1f s"), W, H, FreezeFadeSeconds);
	return true;
}

void AGTBriefHoloActor::TickFreeze(float DeltaSeconds)
{
	if (FreezeAge < 0.0) { return; }
	FreezeAge += DeltaSeconds;
	const float T = FMath::Clamp(static_cast<float>(FreezeAge / FreezeFadeSeconds), 0.0f, 1.0f);
	if (T >= 1.0f) { EndFreeze(); return; }
	const float Alpha = 1.0f - T * T * (3.0f - 2.0f * T);   // smoothstep
	if (FreezeImage.IsValid()) { FreezeImage->SetColorAndOpacity(FLinearColor(1.0f, 1.0f, 1.0f, Alpha)); }
}

void AGTBriefHoloActor::EndFreeze()
{
	FreezeAge = -1.0;
	if (UGameViewportClient* VC = FreezeViewport.Get())
	{
		if (FreezeImage.IsValid()) { VC->RemoveViewportWidgetContent(FreezeImage.ToSharedRef()); }
	}
	FreezeViewport.Reset();
}

void AGTBriefHoloActor::SetExposureFast(bool bFast)
{
	if (bFast == bExposureFast) { return; }
	bExposureFast = bFast;
	const APawn* P = UGameplayStatics::GetPlayerPawn(this, 0);
	UCameraComponent* Cam = P ? P->FindComponentByClass<UCameraComponent>() : nullptr;
	if (!Cam) { return; }
	FPostProcessSettings& S = Cam->PostProcessSettings;
	S.bOverride_AutoExposureSpeedUp = bFast;
	S.bOverride_AutoExposureSpeedDown = bFast;
	S.AutoExposureSpeedUp = 30.0f;     // default 3 EV/s: the 8-9 EV step from the dark Brief to the day took ~3 s and the Launch frame was white
	S.AutoExposureSpeedDown = 30.0f;
}

void AGTBriefHoloActor::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	TickFreeze(DeltaSeconds);
	if (!bShown && bExposureFast && GetWorld() && GetWorld()->GetTimeSeconds() > ExposureFastUntil) { SetExposureFast(false); }
	if (!bBuilt || !bShown) { return; }
	ShownSeconds += DeltaSeconds;
	if (!bWorldHidden)
	{
		// Gliding, then holding at the Brief pose over the real world while the hologram terrain loads unseen. Swap once it is loaded (or stalled, or the cap passes).
		const double HoldSeconds = ShownSeconds - kGlideSeconds;
		if (HoldSeconds < kHoldMinSeconds) { return; }
		const float Progress = Tileset ? Tileset->GetLoadProgress() : 100.0f;
		if (Progress > LastProgress + 0.5f) { LastProgress = Progress; LastProgressChangeSeconds = ShownSeconds; }
		const bool bLoaded = Progress >= kSwapProgress;
		const bool bStalled = HoldSeconds >= 1.5 && ShownSeconds - LastProgressChangeSeconds >= 1.0;
		const bool bCap = HoldSeconds >= kHoldMaxSeconds;
		if (!bLoaded && !bStalled && !bCap) { return; }
		bWorldHidden = true;
		const bool bFroze = BeginFreeze(kCrossfadeSeconds);   // the real-world frame, captured before the world is hidden
		HideWorld();
		Dome->SetVisibility(true);
		if (Tileset) { Tileset->SetActorHiddenInGame(false); }
		RevealStartSeconds = ShownSeconds;
		if (!bLoggedReveal) { bLoggedReveal = true; UE_LOG(LogGroundTruth, Display, TEXT("GTBRIEFHOLO swap at %.1f s (%s%s%s, frozen frame %s): %d real-world actor(s) hidden, hologram terrain load %.0f%%"), ShownSeconds, bLoaded ? TEXT("loaded") : TEXT(""), bStalled ? TEXT("stalled") : TEXT(""), bCap ? TEXT("cap") : TEXT(""), bFroze ? TEXT("yes") : TEXT("NO"), HiddenByUs.Num(), Progress); }
	}
	const double Since = ShownSeconds - RevealStartSeconds;
	const float Reveal = static_cast<float>(FMath::Min(1.2, kRevealStart + Since / 1.4 * 1.2));
	PushCollection(Reveal, static_cast<float>(FMath::Fmod(ShownSeconds * 0.22, 1.0)));
	const float Ramp = FMath::Clamp((Reveal - 0.55f) / 0.6f, 0.0f, 1.0f);
	const bool bCues = Ramp > 0.0f;
	StaticCues->SetVisibility(bCues);
	CoverageCues->SetVisibility(bCues && bCoverageVisible);
	DynamicCues->SetVisibility(bCues);
	if (CueMid) { CueMid->SetScalarParameterValue(TEXT("Boost"), 1.8f * Ramp); }
	DroneClockSeconds = Since - 1.6;
	if (bCues) { BuildDynamic(DroneClockSeconds, Reveal); }
}
