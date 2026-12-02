#include "Greybox/GTRelayCompoundActor.h"

#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Greybox/GTCueMeshComponent.h"
#include "Greybox/GTGeoMapper.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

namespace
{
	TAutoConsoleVariable<float> GTCVarGhostAlpha(TEXT("gt.Ghost.Alpha"), 0.07f, TEXT("Ground Truth: opacity (0..1) of the translucent placeholder boxes drawn over a captured scene during the Scan and the Debrief. Tune by eye."), ECVF_Default);
}

AGTRelayCompoundActor::AGTRelayCompoundActor()
{
	PrimaryActorTick.bCanEverTick = false;
	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);
}

UStaticMeshComponent* AGTRelayCompoundActor::AddShape(const TCHAR* MeshPath, const FVector& Location, const FQuat& Rotation, const FVector& ScaleMeters)
{
	UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, MeshPath);
	if (!Mesh) { return nullptr; }
	UStaticMeshComponent* Shape = NewObject<UStaticMeshComponent>(this);
	Shape->SetStaticMesh(Mesh);
	Shape->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Shape->SetGenerateOverlapEvents(false);
	Shape->SetMobility(EComponentMobility::Movable);
	Shape->SetupAttachment(Root);
	Shape->RegisterComponent();
	Shape->SetWorldLocationAndRotation(Location, Rotation);
	Shape->SetWorldScale3D(ScaleMeters);
	Shapes.Add(Shape);
	return Shape;
}

void AGTRelayCompoundActor::Build(const FGTRelayCompound& Compound, const FGTGeoMapper& Mapper)
{
	UMaterialInterface* BaseMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	{
		FVector CenterLocation;
		FQuat CenterRotation;
		Mapper.CoreFrameToWorld(FGTVec3(Compound.CenterEastM, Compound.CenterNorthM, Compound.CenterGroundM), FGTVec3(0.0, 1.0, 0.0), FGTVec3::Up(), CenterLocation, CenterRotation);
		SetActorLocation(CenterLocation);
	}
	for (const FGTRelayPart& Part : Compound.Parts)
	{
		const double S = FMath::Sin(Part.HeadingRadians);
		const double K = FMath::Cos(Part.HeadingRadians);
		// The part's x axis is the compound's x axis: to the right of the heading (east at heading 0).
		const FGTVec3 XAxis(K, -S, 0.0);
		FVector Location;
		FQuat Rotation;
		Mapper.CoreFrameToWorld(FGTVec3(Part.EastM, Part.NorthM, Part.GroundM + 0.5 * Part.HeightM), XAxis, FGTVec3::Up(), Location, Rotation);
		const bool bRound = Part.Shape == EGTPartShape::Round; // an upright cylinder: SizeXM is its diameter
			UStaticMeshComponent* Body = AddShape(bRound ? TEXT("/Engine/BasicShapes/Cylinder.Cylinder") : TEXT("/Engine/BasicShapes/Cube.Cube"), Location, Rotation, FVector(Part.SizeXM, Part.SizeYM, Part.HeightM));
			GhostBoxes.Add({Location, Rotation, FVector(Part.SizeXM, Part.SizeYM, Part.HeightM) * 50.0, bRound, PartMaterials.Num(), -1});
		UMaterialInstanceDynamic* Material = BaseMaterial ? UMaterialInstanceDynamic::Create(BaseMaterial, this) : nullptr;
		if (Body && Material) { Body->SetMaterial(0, Material); }
		if (Part.Shape == EGTPartShape::Mast)
		{
			MastPartIndex = PartMaterials.Num();
			// Each component is its own shape with its own material, placed in the compound frame from the mast's footprint centre.
			for (const FGTRelayComponent& Comp : Compound.MastComponents)
			{
				FVector KLocation;
				FQuat KRotation;
				Mapper.CoreFrameToWorld(FGTVec3(Part.EastM + Comp.SideM * K + Comp.AlongM * S, Part.NorthM - Comp.SideM * S + Comp.AlongM * K, Part.GroundM + Comp.UpM), XAxis, FGTVec3::Up(), KLocation, KRotation);
				const FQuat Tilt(FVector::RightVector, FMath::DegreesToRadians(Comp.PitchDegrees));
				const bool bDisc = Comp.Shape == EGTComponentShape::Disc;
				UStaticMeshComponent* Piece = AddShape(bDisc ? TEXT("/Engine/BasicShapes/Cylinder.Cylinder") : TEXT("/Engine/BasicShapes/Cube.Cube"), KLocation, KRotation * Tilt, FVector(Comp.SizeXM, Comp.SizeYM, Comp.SizeZM));
				UMaterialInstanceDynamic* PieceMaterial = BaseMaterial ? UMaterialInstanceDynamic::Create(BaseMaterial, this) : nullptr;
				if (Piece && PieceMaterial) { Piece->SetMaterial(0, PieceMaterial); }
				GhostBoxes.Add({KLocation, KRotation * Tilt, FVector(Comp.SizeXM, Comp.SizeYM, Comp.SizeZM) * 50.0, bDisc, -1, ComponentMaterials.Num()});
				ComponentMaterials.Add(PieceMaterial);
				ComponentLocations.Add(KLocation);
				ComponentRotations.Add(KRotation * Tilt);
				ComponentHalfCm.Add(FVector(Comp.SizeXM, Comp.SizeYM, Comp.SizeZM) * 50.0);
			}
		}
		if (Material) { PartMaterials.Add(Material); }
	}
}

bool AGTRelayCompoundActor::SetBodyMode(EGTBodyMode Mode)
{
	if (Mode == BodyMode) { return false; }
	BodyMode = Mode;
	for (UStaticMeshComponent* Shape : Shapes)
	{
		if (Shape) { Shape->SetVisibility(Mode == EGTBodyMode::Solid, false); }
	}
	if (Mode == EGTBodyMode::Ghost) { RebuildGhost(); }
	else if (GhostMesh) { GhostMesh->ClearMesh(); }
	return true;
}

void AGTRelayCompoundActor::EnsureCueMesh(TObjectPtr<UGTCueMeshComponent>& Mesh)
{
	if (Mesh) { return; }
	Mesh = NewObject<UGTCueMeshComponent>(this);
	Mesh->SetupAttachment(Root);
	Mesh->RegisterComponent();
	if (UMaterialInterface* Material = UGTCueMeshComponent::LoadCueMaterial()) { Mesh->SetCueMaterial(Material); }
}

void AGTRelayCompoundActor::RebuildGhost()
{
	if (GhostBoxes.IsEmpty() || PartGhostColours.IsEmpty()) { return; } // ApplyLens has not run yet: nothing to wear
	EnsureCueMesh(GhostMesh);
	const FVector Origin = GetActorLocation();
	TArray<FGTCueVertex> Verts;
	TArray<uint32> Tris;
	auto AddTri = [&Verts, &Tris](const FVector3f& A, const FVector3f& B, const FVector3f& C, const FColor& Color)
	{
		const uint32 Base = static_cast<uint32>(Verts.Num());
		for (const FVector3f* P : {&A, &B, &C}) { FGTCueVertex V; V.Position = *P; V.Color = Color; Verts.Add(V); }
		const uint32 Face[3] = {Base, Base + 1, Base + 2};
		Tris.Append(Face, 3);
	};
	auto AddQuad = [&AddTri](const FVector3f& A, const FVector3f& B, const FVector3f& C, const FVector3f& D, const FColor& Color)
	{
		AddTri(A, B, C, Color);
		AddTri(A, C, D, Color);
	};
	for (const FGTGhostBox& Box : GhostBoxes)
	{
		const FLinearColor* Wear = Box.PartIndex >= 0 ? (PartGhostColours.IsValidIndex(Box.PartIndex) ? &PartGhostColours[Box.PartIndex] : nullptr)
		                                              : (ComponentGhostColours.IsValidIndex(Box.ComponentIndex) ? &ComponentGhostColours[Box.ComponentIndex] : nullptr);
		if (!Wear || Wear->A <= 0.0f) { continue; }
		const FVector Offset = Box.Center - Origin;
		// A point of the unit box (-1..1 on each axis) in the component's local space.
		auto P = [&Box, &Offset](double X, double Y, double Z) { return FVector3f(Offset + Box.Rotation.RotateVector(FVector(X * Box.HalfCm.X, Y * Box.HalfCm.Y, Z * Box.HalfCm.Z))); };
		// The material is unlit, so a little shading is baked into the colour: tops brightest, undersides darkest.
		auto Shade = [Wear](float S) { return FLinearColor(Wear->R * S, Wear->G * S, Wear->B * S, Wear->A).ToFColor(false); };
		if (!Box.bCylinder)
		{
			AddQuad(P(1, -1, -1), P(1, 1, -1), P(1, 1, 1), P(1, -1, 1), Shade(0.85f));
			AddQuad(P(-1, 1, -1), P(-1, -1, -1), P(-1, -1, 1), P(-1, 1, 1), Shade(0.85f));
			AddQuad(P(1, 1, -1), P(-1, 1, -1), P(-1, 1, 1), P(1, 1, 1), Shade(0.7f));
			AddQuad(P(-1, -1, -1), P(1, -1, -1), P(1, -1, 1), P(-1, -1, 1), Shade(0.7f));
			AddQuad(P(-1, -1, 1), P(1, -1, 1), P(1, 1, 1), P(-1, 1, 1), Shade(1.0f));
			AddQuad(P(-1, 1, -1), P(1, 1, -1), P(1, -1, -1), P(-1, -1, -1), Shade(0.5f));
			// Bright thin edges (outline look): the fill stays faint, the shape still reads.
			const FLinearColor EdgeLinear(FMath::Min(Wear->R * 1.5f + 0.1f, 1.0f), FMath::Min(Wear->G * 1.5f + 0.1f, 1.0f), FMath::Min(Wear->B * 1.5f + 0.1f, 1.0f), FMath::Clamp(Wear->A * 5.0f, 0.35f, 0.8f));
			const FColor EdgeColor = EdgeLinear.ToFColor(false);
			const double Thick = FMath::Clamp(FMath::Min3(Box.HalfCm.X, Box.HalfCm.Y, Box.HalfCm.Z) * 0.05, 6.0, 25.0);
			const double HalfAx[3] = {Box.HalfCm.X, Box.HalfCm.Y, Box.HalfCm.Z};
			static const uint32 BeamFaces[36] = {0,1,3, 0,3,2, 4,6,7, 4,7,5, 0,4,5, 0,5,1, 2,3,7, 2,7,6, 0,2,6, 0,6,4, 1,5,7, 1,7,3};
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				for (int32 Combo = 0; Combo < 4; ++Combo)
				{
					double Lo[3], Hi[3];
					for (int32 D = 0; D < 3; ++D)
					{
						if (D == Axis) { Lo[D] = -HalfAx[D]; Hi[D] = HalfAx[D]; continue; }
						const int32 Bit = (D == (Axis + 1) % 3) ? (Combo & 1) : ((Combo >> 1) & 1);
						const double EdgeAt = Bit ? HalfAx[D] : -HalfAx[D];
						Lo[D] = EdgeAt - Thick; Hi[D] = EdgeAt + Thick;
					}
					const uint32 Base = static_cast<uint32>(Verts.Num());
					for (int32 Corner = 0; Corner < 8; ++Corner)
					{
						FGTCueVertex V;
						V.Position = FVector3f(Offset + Box.Rotation.RotateVector(FVector((Corner & 1) ? Hi[0] : Lo[0], (Corner & 2) ? Hi[1] : Lo[1], (Corner & 4) ? Hi[2] : Lo[2])));
						V.Color = EdgeColor;
						Verts.Add(V);
					}
					for (int32 F = 0; F < 36; ++F) { Tris.Add(Base + BeamFaces[F]); }
				}
			}
		}
		else
		{
			constexpr int32 Segments = 16;
			for (int32 I = 0; I < Segments; ++I)
			{
				const double A0 = 2.0 * UE_DOUBLE_PI * I / Segments;
				const double A1 = 2.0 * UE_DOUBLE_PI * (I + 1) / Segments;
				const double C0 = FMath::Cos(A0), S0 = FMath::Sin(A0), C1 = FMath::Cos(A1), S1 = FMath::Sin(A1);
				AddQuad(P(C0, S0, -1), P(C1, S1, -1), P(C1, S1, 1), P(C0, S0, 1), Shade(0.75f));
				AddTri(P(0, 0, 1), P(C0, S0, 1), P(C1, S1, 1), Shade(1.0f));
				AddTri(P(0, 0, -1), P(C1, S1, -1), P(C0, S0, -1), Shade(0.5f));
			}
		}
	}
	GhostMesh->SetMesh(MoveTemp(Verts), MoveTemp(Tris));
}

void AGTRelayCompoundActor::ApplyLens(EGTLens Lens, const std::vector<FGTStructureInfo>& Infos, int PickedIndex, float Pulse, int ActiveComponent)
{
	const float GhostAlpha = FMath::Clamp(GTCVarGhostAlpha.GetValueOnGameThread(), 0.02f, 1.0f);
	const float PulseA = FMath::Clamp(Pulse, 0.0f, 1.0f);
	PartGhostColours.SetNumZeroed(PartMaterials.Num());
	ComponentGhostColours.SetNumZeroed(ComponentMaterials.Num());
	for (int32 Index = 0; Index < PartMaterials.Num() && static_cast<size_t>(Index) < Infos.size(); ++Index)
	{
		UMaterialInstanceDynamic* Material = PartMaterials[Index];
		if (!Material) { continue; }
		const FGTColor3 C = GTStructureColor(Lens, Infos[static_cast<size_t>(Index)]);
		FLinearColor Color(C.R, C.G, C.B);
		const bool bReadingComponents = ActiveComponent >= 0 && Index == MastPartIndex;
		if (Index == PickedIndex && !bReadingComponents) { Color = FMath::Lerp(Color, FLinearColor::White, FMath::Clamp(Pulse, 0.0f, 1.0f) * 0.7f); }
		// While the scan reads the mast's components, the mast itself recedes so the active component stands out.
		if (bReadingComponents) { Color *= 0.12f; }
		Material->SetVectorParameterValue(TEXT("Color"), Color);
		// The ghost wears the same colour: the picked structure glows brighter, the mast recedes while its components are read.
		float Opacity = GhostAlpha * 0.6f;   // unpicked boxes: faint hints, the captured scene is the picture
		if (Index == PickedIndex && !bReadingComponents) { Opacity = GhostAlpha * (1.0f + 0.5f * PulseA); }
		if (ActiveComponent >= 0 && Index != PickedIndex) { Opacity *= 0.5f; }   // reading a component: everything else steps back
		if (bReadingComponents) { Opacity = GhostAlpha * 0.3f; }
		PartGhostColours[Index] = FLinearColor(Color.R, Color.G, Color.B, FMath::Min(Opacity, 0.95f));
		if (Index == MastPartIndex)
		{
			// The components wear the mast's colour, dimmed; the active one goes amber (a pulse toward white keeps it alive on screen).
			for (int32 K = 0; K < ComponentMaterials.Num(); ++K)
			{
				if (!ComponentMaterials[K]) { continue; }
				FLinearColor KColor = FLinearColor(C.R, C.G, C.B);
				float KOpacity = GhostAlpha;
				if (ActiveComponent >= 0)
				{
					const bool bActive = K == ActiveComponent;
					KColor = bActive ? FMath::Lerp(FLinearColor(1.0f, 0.62f, 0.05f), FLinearColor::White, FMath::Clamp(Pulse, 0.0f, 1.0f) * 0.35f) : KColor * 0.1f;
					KOpacity = bActive ? GhostAlpha * (2.0f + 0.8f * PulseA) : GhostAlpha * 0.5f;
				}
				ComponentMaterials[K]->SetVectorParameterValue(TEXT("Color"), KColor);
				ComponentGhostColours[K] = FLinearColor(KColor.R, KColor.G, KColor.B, FMath::Min(KOpacity, 0.95f));
			}
			EnsureCueMesh(GlowMesh);
			if (ActiveComponent >= 0 && ComponentLocations.IsValidIndex(ActiveComponent) && ComponentRotations.IsValidIndex(ActiveComponent) && ComponentHalfCm.IsValidIndex(ActiveComponent))
			{
				// A slightly larger amber box around the active component, local to the component's centre.
				GlowMesh->SetWorldLocationAndRotation(ComponentLocations[ActiveComponent], FQuat::Identity);
				const FVector Half = ComponentHalfCm[ActiveComponent] * 1.12 + FVector(20.0);
				const FQuat Rot = ComponentRotations[ActiveComponent];
				const uint8 Alpha = static_cast<uint8>(FMath::Clamp(200.0f + 55.0f * Pulse, 0.0f, 255.0f));
				TArray<FGTCueVertex> Verts;
				TArray<uint32> Tris;
				static const uint32 Faces[36] = {0,1,3, 0,3,2, 4,6,7, 4,7,5, 0,4,5, 0,5,1, 2,3,7, 2,7,6, 0,2,6, 0,6,4, 1,5,7, 1,7,3};
				// A wire frame (12 thin beams), not a solid slab: the part it marks stays visible through it.
				const double T = FMath::Clamp(Half.GetMin() * 0.12, 20.0, 80.0);
				for (int32 Axis = 0; Axis < 3; ++Axis)
				{
					for (int32 Combo = 0; Combo < 4; ++Combo)
					{
						FVector Lo, Hi;
						for (int32 D = 0; D < 3; ++D)
						{
							if (D == Axis) { Lo[D] = -Half[D]; Hi[D] = Half[D]; continue; }
							const int32 Bit = (D == (Axis + 1) % 3) ? (Combo & 1) : ((Combo >> 1) & 1);
							const double EdgeAt = Bit ? Half[D] : -Half[D];
							Lo[D] = EdgeAt - T; Hi[D] = EdgeAt + T;
						}
						const uint32 Base = static_cast<uint32>(Verts.Num());
						for (int32 Corner = 0; Corner < 8; ++Corner)
						{
							FGTCueVertex V;
							V.Position = FVector3f(Rot.RotateVector(FVector((Corner & 1) ? Hi.X : Lo.X, (Corner & 2) ? Hi.Y : Lo.Y, (Corner & 4) ? Hi.Z : Lo.Z)));
							V.Color = FColor(255, 150, 12, Alpha);
							Verts.Add(V);
						}
						for (int32 F = 0; F < 36; ++F) { Tris.Add(Base + Faces[F]); }
					}
				}
				GlowMesh->SetMesh(MoveTemp(Verts), MoveTemp(Tris));
			}
			else { GlowMesh->ClearMesh(); }
		}
	}
	if (BodyMode == EGTBodyMode::Ghost) { RebuildGhost(); }
}
