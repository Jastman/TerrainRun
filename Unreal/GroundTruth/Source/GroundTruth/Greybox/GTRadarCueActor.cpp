#include "Greybox/GTRadarCueActor.h"

#include "Camera/PlayerCameraManager.h"
#include "Engine/World.h"
#include "GroundTruth.h"
#include "Greybox/GTCueMeshComponent.h"
#include "Greybox/GTFlightCueLogic.h"
#include "Greybox/GTFlightCuesSubsystem.h"
#include "Greybox/GTGreyboxPawn.h"
#include "HAL/IConsoleManager.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInterface.h"

namespace
{
	TAutoConsoleVariable<int32> GTCVarCuePatch(TEXT("gt.Cue.RadarPatch"), 1, TEXT("Ground Truth: 1 = draw the cover line (where the radar floor meets the aircraft's height) ahead of the aircraft in flight, 0 = off."), ECVF_Default);
	TAutoConsoleVariable<int32> GTCVarCueBeacon(TEXT("gt.Cue.RadarBeacon"), 1, TEXT("Ground Truth: 1 = draw the radar site marker and the sight line from the radar to the aircraft in flight, 0 = off."), ECVF_Default);

	// 2026-11-18 (calm radar cue): the filled sheet, grid, rings and sweeping beam are gone. Three things remain, in the HUD's colours (cyan = hidden,
	// red = seen): the COVER LINE (a low curtain standing on the floor where it meets the aircraft's height, sampled over a 29 x 29 grid ahead of the
	// aircraft), the SIGHT LINE (radar to aircraft, cut at the ridge when hidden) and a steady dim marker at the radar site.
	constexpr double GTGridCellM = 28.0;
	constexpr int32 GTGridHalfCells = 14;
	constexpr double GTGridAheadM = 250.0;
	const FColor GTSeenColour(255, 74, 87);      // HUD red 0xFF4A57
	const FColor GTHiddenColour(63, 224, 210);   // HUD cyan 0x3FE0D2

	float Smooth01(double T) { T = FMath::Clamp(T, 0.0, 1.0); return static_cast<float>(T * T * (3.0 - 2.0 * T)); }

	FColor Lerp(const FColor& A, const FColor& B, float T, float Alpha)
	{
		const auto Mix = [T](uint8 X, uint8 Y) { return static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(FMath::Lerp(static_cast<float>(X), static_cast<float>(Y), T)), 0, 255)); };
		return FColor(Mix(A.R, B.R), Mix(A.G, B.G), Mix(A.B, B.B), static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(Alpha * 255.0f), 0, 255)));
	}
}

AGTRadarCueActor::AGTRadarCueActor()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;
	Mesh = CreateDefaultSubobject<UGTCueMeshComponent>(TEXT("CueMesh"));
	SetRootComponent(Mesh);
}

void AGTRadarCueActor::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	UGTFlightCuesSubsystem* Cues = GetWorld() ? GetWorld()->GetSubsystem<UGTFlightCuesSubsystem>() : nullptr;
	const AGTGreyboxPawn* Pawn = Cues ? Cues->GetPawn() : nullptr;
	if (!Pawn || !Pawn->HasMission() || !Cues->IsFlying() || !Pawn->GetMapper().HasGeoreference() || !Pawn->GetFloorQuery())
	{
		Mesh->ClearMesh();
		return;
	}
	if (!Material && !bMaterialTried)
	{
		bMaterialTried = true;
		Material = UGTCueMeshComponent::LoadCueMaterial();
		if (Material) { Mesh->SetCueMaterial(Material); }
		else { UE_LOG(LogGroundTruth, Warning, TEXT("Cues: /Game/GroundTruth/Materials/M_GT_RadarCueBand is missing (run Scripts/hud_make_cue_material.py in the editor); the in-world radar cue is not drawn.")); }
	}
	if (!Material) { return; }
	BuildCue(*Pawn);
}

void AGTRadarCueActor::BuildCue(const AGTGreyboxPawn& Pawn)
{
	const FGTFlightRun& Run = Pawn.GetRun();
	const IGTFloorQuery* Floor = Pawn.GetFloorQuery();
	const FGTGeoMapper& Mapper = Pawn.GetMapper();
	const FGTVec3 Aircraft = Run.GetRenderPosition();
	const FGTVec3 Camera = Pawn.GetLastCameraPose().PositionM;
	const FGTRadarSample& Radar = Run.GetRadar();
	const bool bLine = GTCVarCuePatch.GetValueOnGameThread() != 0;
	const bool bRadarCue = GTCVarCueBeacon.GetValueOnGameThread() != 0 && Pawn.GetMission() && Pawn.GetMission()->bHasRadar;

	// How much the world cue shows: everything when seen or nearly seen, fading to nothing with a comfortable hidden margin (the HUD gauge says it then).
	const float Gate = GTCue::ExposureGate(Radar.bFloorKnown, Radar.HiddenMarginM);
	const bool bSeenNow = Radar.bFloorKnown && Radar.bSeen;
	// 0 = hidden (cyan), 1 = seen (red); smooth through a few metres of margin so the colour does not flicker at the floor.
	const float SeenBlend = Radar.bFloorKnown ? GTCue::PatchSeenBlend(Aircraft.Z, Radar.FloorM) : 0.0f;

	// Core frame (E, N, Z metres) to the world: the mapping is affine over a few kilometres (the curvature error at 2 km is about 0.3 m), so four
	// samples give the origin and the three axes in centimetres per metre.
	double Fx = Aircraft.X - Camera.X, Fy = Aircraft.Y - Camera.Y;
	const double FLen = std::hypot(Fx, Fy);
	if (FLen > 1.0) { Fx /= FLen; Fy /= FLen; } else { Fx = 0.0; Fy = 1.0; }
	const double E0 = std::round((Aircraft.X + Fx * GTGridAheadM) / GTGridCellM) * GTGridCellM;
	const double N0 = std::round((Aircraft.Y + Fy * GTGridAheadM) / GTGridCellM) * GTGridCellM;
	const double Z0 = Aircraft.Z;
	const FVector W0 = Mapper.CoreToWorld(FGTVec3(E0, N0, Z0));
	const FVector AxisE = (Mapper.CoreToWorld(FGTVec3(E0 + 100.0, N0, Z0)) - W0) / 100.0;
	const FVector AxisN = (Mapper.CoreToWorld(FGTVec3(E0, N0 + 100.0, Z0)) - W0) / 100.0;
	const FVector AxisU = (Mapper.CoreToWorld(FGTVec3(E0, N0, Z0 + 100.0)) - W0) / 100.0;
	const auto Local = [&](double E, double N, double Z) { return FVector3f(AxisE * (E - E0) + AxisN * (N - N0) + AxisU * (Z - Z0)); };
	Mesh->SetWorldLocation(W0);

	TArray<FGTCueVertex> Vertices;
	TArray<uint32> Indices;
	const auto AddV = [&](double E, double N, double Z, const FColor& C) { FGTCueVertex V; V.Position = Local(E, N, Z); V.Color = C; return static_cast<uint32>(Vertices.Add(V)); };
	const auto Dist3 = [&](double E, double N, double Z) { return std::sqrt(FMath::Square(E - Camera.X) + FMath::Square(N - Camera.Y) + FMath::Square(Z - Camera.Z)); };

	// ---- cover line: the zero crossing of (floor - aircraft height) over the grid ahead. Terrain on the high side of the line hides the aircraft.
	if (bLine && Gate > 0.01f)
	{
		const int32 Side = 2 * GTGridHalfCells + 1;
		std::vector<double> Field(static_cast<size_t>(Side) * Side, 0.0);
		std::vector<uint8> Valid(static_cast<size_t>(Side) * Side, 0);
		for (int32 Row = 0; Row < Side; ++Row)
		{
			for (int32 Column = 0; Column < Side; ++Column)
			{
				double FloorM = 0.0;
				const double E = E0 + (Column - GTGridHalfCells) * GTGridCellM;
				const double N = N0 + (Row - GTGridHalfCells) * GTGridCellM;
				if (Floor->GetFloorHeightM(E, N, FloorM))
				{
					Field[Row * Side + Column] = FloorM - Aircraft.Z;
					Valid[Row * Side + Column] = 1;
				}
			}
		}
		std::vector<GTCue::FContourSegment> Segments;
		GTCue::ContourSegments(Field, Valid, Side, E0 - GTGridHalfCells * GTGridCellM, N0 - GTGridHalfCells * GTGridCellM, GTGridCellM, Segments);

		const auto PointAlpha = [&](double E, double N, double Z)
		{
			const double Horizontal = std::hypot(E - Aircraft.X, N - Aircraft.Y);
			const float Reach = Smooth01(1.0 - (Horizontal - 300.0) / 300.0);
			return FMath::Min(1.0f, 1.0f * Gate * Reach * GTCue::CameraProximityFade(Dist3(E, N, Z), 60.0, 220.0));
		};
		// The curtain is a wide, thin-alpha panel seen against bright sky, where the HUD's pale cyan turns whitish after the material boost: use deeper tones of the same two hues.
		const FColor Base = Lerp(FColor(0, 175, 230), FColor(255, 35, 55), SeenBlend, 1.0f);
		for (const GTCue::FContourSegment& S : Segments)
		{
			double ZA = 0.0, ZB = 0.0;
			if (!Floor->GetFloorHeightM(S.AE, S.AN, ZA) || !Floor->GetFloorHeightM(S.BE, S.BN, ZB)) { continue; }
			const float AlphaA = PointAlpha(S.AE, S.AN, ZA), AlphaB = PointAlpha(S.BE, S.BN, ZB);
			if (AlphaA + AlphaB < 0.01f) { continue; }
			if (std::hypot(S.BE - S.AE, S.BN - S.AN) < 0.01) { continue; }
			// A low curtain standing on the cover edge: its foot is lifted 10 m off the floor (the material fades anything within 4 m of the terrain, and the
			// cover edge is where the floor meets the terrain), full strength at the foot and thinning toward the top. Height grows with distance.
			const double HeightA = FMath::Clamp(Dist3(S.AE, S.AN, ZA) * 0.07, 15.0, 55.0);
			const double HeightB = FMath::Clamp(Dist3(S.BE, S.BN, ZB) * 0.07, 15.0, 55.0);
			const FColor CA(Base.R, Base.G, Base.B, static_cast<uint8>(AlphaA * 255.0f));
			const FColor CB(Base.R, Base.G, Base.B, static_cast<uint8>(AlphaB * 255.0f));
			const FColor TA(Base.R, Base.G, Base.B, static_cast<uint8>(AlphaA * 0.12f * 255.0f));
			const FColor TB(Base.R, Base.G, Base.B, static_cast<uint8>(AlphaB * 0.12f * 255.0f));
			const uint32 First = AddV(S.AE, S.AN, ZA + 10.0, CA);
			AddV(S.BE, S.BN, ZB + 10.0, CB);
			AddV(S.AE, S.AN, ZA + 10.0 + HeightA, TA);
			AddV(S.BE, S.BN, ZB + 10.0 + HeightB, TB);
			Indices.Append({First, First + 2, First + 1, First + 1, First + 2, First + 3});
			// A thin bright rail along the foot gives the edge a crisp line; the faint skirt above it only shows which side is cover.
			const double RailA = FMath::Clamp(Dist3(S.AE, S.AN, ZA) * 0.02, 5.0, 14.0);
			const double RailB = FMath::Clamp(Dist3(S.BE, S.BN, ZB) * 0.02, 5.0, 14.0);
			const FColor RailColour = Base;
			const FColor RA(RailColour.R, RailColour.G, RailColour.B, static_cast<uint8>(AlphaA * 255.0f));
			const FColor RB(RailColour.R, RailColour.G, RailColour.B, static_cast<uint8>(AlphaB * 255.0f));
			const uint32 RailFirst = AddV(S.AE, S.AN, ZA + 10.0, RA);
			AddV(S.BE, S.BN, ZB + 10.0, RB);
			AddV(S.AE, S.AN, ZA + 10.0 + RailA, RA);
			AddV(S.BE, S.BN, ZB + 10.0 + RailB, RB);
			Indices.Append({RailFirst, RailFirst + 2, RailFirst + 1, RailFirst + 1, RailFirst + 2, RailFirst + 3});
		}
	}

	if (bRadarCue)
	{
		const FGTGreyboxMission& Mission = *Pawn.GetMission();
		const double RE = Mission.RadarEastM, RN = Mission.RadarNorthM;
		double BaseM = 0.0;
		const bool bBase = (Pawn.GetGroundQuery() && Pawn.GetGroundQuery()->GetGroundHeightM(RE, RN, BaseM)) || Floor->GetFloorHeightM(RE, RN, BaseM);
		if (bBase)
		{
			// ---- radar site: a steady, dim column (two crossed strips, opaque at the foot, clear at the top). No rings, no sweeping beam.
			const double Distance = std::hypot(RE - Aircraft.X, RN - Aircraft.Y);
			const double Half = FMath::Clamp(Distance * 0.008, 5.0, 28.0);
			const double Height = FMath::Clamp(Distance * 0.15, 80.0, 260.0);
			const FColor Foot(GTSeenColour.R, GTSeenColour.G, GTSeenColour.B, 210);
			const FColor Top(GTSeenColour.R, GTSeenColour.G, GTSeenColour.B, 0);
			for (int32 Strip = 0; Strip < 2; ++Strip)
			{
				const double Dx = Strip == 0 ? Half : 0.0, Dy = Strip == 0 ? 0.0 : Half;
				const uint32 First = AddV(RE - Dx, RN - Dy, BaseM, Foot);
				AddV(RE + Dx, RN + Dy, BaseM, Foot);
				AddV(RE - Dx, RN - Dy, BaseM + Height, Top);
				AddV(RE + Dx, RN + Dy, BaseM + Height, Top);
				Indices.Append({First, First + 2, First + 1, First + 1, First + 2, First + 3});
			}

			// ---- sight line: from the antenna to the aircraft; when hidden it stops where the floor blocks the view. Shown only while the margin is small.
			if (Gate > 0.01f && Distance > 60.0)
			{
				const double AntennaZ = BaseM + 8.0;
				const GTCue::FSightLine Sight = GTCue::SightLineEnd(*Floor, bSeenNow, RE, RN, AntennaZ, Aircraft.X, Aircraft.Y, Aircraft.Z);
				if (Sight.bDraw)
				{
					const FColor Colour = bSeenNow ? GTSeenColour : GTHiddenColour;
					constexpr int32 Pieces = 24;
					const double DE = Aircraft.X - RE, DN = Aircraft.Y - RN, DZ = Aircraft.Z - AntennaZ;
					const double Len3 = std::sqrt(DE * DE + DN * DN + DZ * DZ);
					uint32 Prev = 0;
					for (int32 K = 0; K <= Pieces; ++K)
					{
						const double T = Sight.EndFraction * K / Pieces;
						const double E = RE + DE * T, N = RN + DN * T, Z = AntennaZ + DZ * T;
						// Camera-facing width: perpendicular to the line and to the direction to the camera.
						const double Cx = Camera.X - E, Cy = Camera.Y - N, Cz = Camera.Z - Z;
						double Sx = DN * Cz - DZ * Cy, Sy = DZ * Cx - DE * Cz, Sz = DE * Cy - DN * Cx;
						const double SLen = std::sqrt(Sx * Sx + Sy * Sy + Sz * Sz);
						if (SLen < 1e-6 || Len3 < 1.0) { continue; }
						const double Width = FMath::Clamp(Dist3(E, N, Z) * 0.018, 4.0, 22.0) / SLen;
						Sx *= Width; Sy *= Width; Sz *= Width;
						// Faint at the radar, firmer toward the aircraft; a soft end at the cut when the ridge blocks it.
						const float Rise = FMath::Lerp(0.75f, 1.0f, static_cast<float>(K) / Pieces);
						const float EndFade = bSeenNow ? 1.0f : Smooth01((Pieces - K) / 5.0 + 0.2);
						const float Alpha = Rise * Gate * EndFade * GTCue::CameraProximityFade(Dist3(E, N, Z), 8.0, 60.0);
						const FColor C(Colour.R, Colour.G, Colour.B, static_cast<uint8>(FMath::Clamp(Alpha, 0.0f, 1.0f) * 255.0f));
						const uint32 A = AddV(E - Sx, N - Sy, Z - Sz, C);
						AddV(E + Sx, N + Sy, Z + Sz, C);
						if (K > 0 && Prev + 3 < static_cast<uint32>(Vertices.Num()))
						{
							Indices.Append({Prev, A, Prev + 1, Prev + 1, A, A + 1});
						}
						Prev = A;
					}
				}
			}
		}
	}

	static double LastLogS = -10.0;
	if (GetWorld()->GetTimeSeconds() - LastLogS > 1.5)
	{
		LastLogS = GetWorld()->GetTimeSeconds();
		UE_LOG(LogGroundTruth, Verbose, TEXT("CueDebug: gate %.2f margin %.1f seen %d verts %d tris %d at %s"), Gate, Radar.HiddenMarginM, bSeenNow ? 1 : 0, Vertices.Num(), Indices.Num() / 3, *W0.ToString());
	}
	Mesh->SetMesh(MoveTemp(Vertices), MoveTemp(Indices));
}
