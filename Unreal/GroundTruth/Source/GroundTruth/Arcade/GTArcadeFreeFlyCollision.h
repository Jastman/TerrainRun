#pragma once

// TERRAIN RUN ARCADE, Free Fly: the aircraft cannot pass through the real terrain or a building; a hit is a CRASH. Plain C++, header-only, no Unreal types; tested in
// GroundTruthTests/Test_ArcadeFreeFlyCollision.cpp.
//
// WHAT COLLIDES: Cesium World Terrain (the real surface) and Cesium OSM Buildings (ion 96188, building footprints and heights), loaded but never drawn in Free Fly, with their physics
// meshes on. Google Photorealistic 3D Tiles stay picture only and are never asked. The engine side (Greybox/GTFreeFlyObstacles.cpp) implements IObstacle with a sphere sweep against
// those two layers; FHeightFieldObstacle below is the same contract over a height query (the tests' stand-in, and a fallback where a layer gives a height but no mesh).
//
// WHY A SWEEP: the flight core steps at 120 Hz inside one frame, and a jet at ANTIPODE's 3 km/s covers 50 m a frame (25 m a tick): a point test would tunnel through a tower or a ridge. The check
// is a segment from where the aircraft was at the start of the frame to where it is now, swept with the hull's sphere.
//
// FAIRNESS: the picture (Google) can sit a few metres above or below the real surface, so the sphere is the hull MINUS a tolerance (never below kMinRadiusM), and nothing counts during a short
// grace period after the launch or the restart.

#include <algorithm>
#include <cmath>

#include "Arcade/GTArcadeLocations.h"
#include "Flight/GTMath.h"
#include "Flight/GTQueries.h"

namespace GTArcade
{
	namespace FFCollision
	{
		/** Seconds after the run starts (the launch or a restart) in which nothing is a collision. */
		inline constexpr double kGraceSeconds = 3.0;
		/** The hull's sphere is shrunk by this much: the Google picture is not the surface the collision uses, so a graze of the picture is forgiven. */
		inline constexpr double kToleranceM = 1.5;
		/** The smallest sphere swept, metres. */
		inline constexpr double kMinRadiusM = 0.5;

		inline double EffectiveRadiusM(double HullRadiusM) { return std::max(kMinRadiusM, HullRadiusM - kToleranceM); }

		inline bool InGrace(double SecondsSinceStart) { return SecondsSinceStart < kGraceSeconds; }

		/** The world's obstacles as one query. A segment A to B swept with a sphere of Radius: true with the fraction OutT (0 at A, 1 at B) of the first contact, and bOutWall when it is a side
		 *  contact (a building face, a cliff) rather than a surface below the aircraft. */
		class IObstacle
		{
		public:
			virtual ~IObstacle() = default;
			virtual bool SegmentHit(const FGTVec3& A, const FGTVec3& B, double Radius, double& OutT, bool& bOutWall) const = 0;
		};

		/** Sweep down from above the skyline: a horizontal sweep from inside a closed mesh could miss its roof. No launch grace or hull shrink here. */
		inline bool CopterCorridorClear(const IObstacle& World, const FGTVec3& Start, double HeadingRadians, double HullRadiusM, double ProbeTopM)
		{
			if (ProbeTopM <= Start.Z) { return false; }
			const FGTVec3 Above(Start.X, Start.Y, ProbeTopM);
			const FGTVec3 Ahead = Start + 25.0 * FGTVec3(std::sin(HeadingRadians), std::cos(HeadingRadians), 0.0);
			const double Radius = std::max(4.0, HullRadiusM);
			double T = 0.0;
			bool bWall = false;
			return !World.SegmentHit(Above, Start, Radius, T, bWall) && !World.SegmentHit(Start, Ahead, Radius, T, bWall);
		}

		/** Obstacles from heights (terrain plus building tops, absolute metres, X east Y north Z up): marched along the segment in steps no longer than the sphere's radius (so a
		 *  tower wider than the sphere cannot be skipped). The sphere touches when its centre is under the height plus Radius. */
		class FHeightFieldObstacle final : public IObstacle
		{
		public:
			explicit FHeightFieldObstacle(const IGTGroundQuery* InHeights) : Heights(InHeights) {}
			bool SegmentHit(const FGTVec3& A, const FGTVec3& B, double Radius, double& OutT, bool& bOutWall) const override
			{
				if (!Heights) { return false; }
				const FGTVec3 D = B - A;
				const double Length = D.Size();
				const double Step = std::max(0.5, Radius);
				const int N = std::max(1, static_cast<int>(std::ceil(Length / Step)));
				double PrevHeight = 0.0;
				bool bHavePrev = false;
				for (int I = 0; I <= N; ++I)
				{
					const double T = static_cast<double>(I) / static_cast<double>(N);
					const FGTVec3 P = A + D * T;
					double H = 0.0;
					if (!Heights->GetGroundHeightM(P.X, P.Y, H)) { bHavePrev = false; continue; }
					if (P.Z - Radius < H)
					{
						OutT = T;
						// A wall (a building face, a cliff) when the surface under the sample before this one was lower than this column's by more than the radius: the sphere came in from the side.
						bOutWall = bHavePrev && H - PrevHeight > Radius;
						return true;
					}
					PrevHeight = H;
					bHavePrev = true;
				}
				return false;
			}
		private:
			const IGTGroundQuery* Heights;
		};

		struct FDecision
		{
			bool bCrash = false;
			double T = 0.0;          // fraction along the segment of the contact
			FGTVec3 Point;           // where
			bool bWall = false;
		};

		/** One frame's check: the aircraft went from A to B, SecondsSinceStart into the run, hull radius HullRadiusM, speed SpeedMps; MinCrashSpeedMps is the aircraft's own (a multirotor
		 *  that touches down gently settles instead of crashing). */
		inline FDecision Evaluate(const IObstacle& World, const FGTVec3& A, const FGTVec3& B, double HullRadiusM, double SecondsSinceStart, double SpeedMps, double MinCrashSpeedMps)
		{
			FDecision Out;
			if (InGrace(SecondsSinceStart) || SpeedMps < MinCrashSpeedMps) { return Out; }
			double T = 0.0;
			bool bWall = false;
			if (!World.SegmentHit(A, B, EffectiveRadiusM(HullRadiusM), T, bWall)) { return Out; }
			Out.bCrash = true;
			Out.T = T;
			Out.Point = A + (B - A) * T;
			Out.bWall = bWall;
			return Out;
		}

		/** The nominal start from the place table, never the crash position. The runtime keeps the collision-checked start or its skyline fallback in the mission for retries. */
		struct FRestart
		{
			double LatDeg = 0.0;
			double LonDeg = 0.0;
			double HeightM = 0.0;
			double HeadingDeg = 0.0;
			double AboveGroundM = 0.0;
		};

		inline FRestart SafeRestart(const FLocation& PlaceIn, bool bFixedWing, double CruiseSpeedMps)
		{
			const EStartClass Class = StartClassOf(bFixedWing, CruiseSpeedMps);
			const FLocation Place = PlaceFor(PlaceIn, Class);
			FRestart R;
			R.LatDeg = Place.LatDeg;
			R.LonDeg = Place.LonDeg;
			R.HeadingDeg = Place.HeadingDeg;
			R.HeightM = StartHeightM(Place, Class);
			R.AboveGroundM = R.HeightM - Place.GroundM;
			return R;
		}
	}
}
