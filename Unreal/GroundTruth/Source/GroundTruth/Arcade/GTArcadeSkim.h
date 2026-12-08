#pragma once

// TERRAIN RUN ARCADE: TERRAIN SKIM, the reward for flying low (Jake's brief, 2026-12-08). Pure C++ (no Unreal types), tested in GroundTruthTests/Test_ArcadeSkim.cpp. UNTUNED, never flown.
//
// The input is ONE distance in metres: the smaller of the height above the real ground (the run's ground query: terrain or the offline raster, never picture-only Google tiles) and, in a
// mission with corridor data, the distance to the nearest corridor wall (the real structures). Under kFullEffectM the effect is full, it fades linearly to nothing by kFadeOutM.
// The skim LEVEL (0..1) rises with the effect over kRiseSeconds of continuous skimming and falls over kDecaySeconds once the aircraft climbs away (a partial effect both builds and
// drains: it holds above 75% effect). Level then gives:
//   score multiplier  1 .. kMaxMultiplier   (on the gate points; never on the clock)
//   top speed         +0 .. kMaxSpeedGain
//   boost recharge    x1 .. x(1 + kRechargeBonus)
// Never during the launch grace period (the first kGraceSeconds of a run) and never in Free Fly (FGTMissionSpec::bSkim is set false there).

#include <algorithm>
#include <cmath>
#include <limits>

namespace GTArcade
{
	namespace Skim
	{
		inline constexpr double kFullEffectM = 20.0;
		inline constexpr double kFadeOutM = 25.0;
		inline constexpr double kRiseSeconds = 6.0;
		inline constexpr double kDecaySeconds = 2.0;
		inline constexpr double kMaxMultiplier = 3.0;
		inline constexpr double kMaxSpeedGain = 0.08;
		inline constexpr double kRechargeBonus = 1.5;
		inline constexpr double kGraceSeconds = 3.0;
		/** The chip shows while the level is at least this much (a flicker guard). */
		inline constexpr double kChipLevel = 0.02;

		/** 0..1 for a proximity distance in metres. Negative (underground) or not finite reads 0: a bad measurement never pays. */
		inline double Effect(double DistanceM)
		{
			if (!(DistanceM >= 0.0)) { return 0.0; }
			if (DistanceM <= kFullEffectM) { return 1.0; }
			if (DistanceM >= kFadeOutM) { return 0.0; }
			return (kFadeOutM - DistanceM) / (kFadeOutM - kFullEffectM);
		}

		/** The proximity distance: the smaller of the known measures (infinity when none is known). A wall clearance below zero (past it) is not a measure. */
		inline double ProximityM(bool bAglKnown, double AglM, bool bWallKnown, double WallClearanceM)
		{
			double D = std::numeric_limits<double>::infinity();
			if (bAglKnown) { D = AglM; }
			if (bWallKnown && WallClearanceM >= 0.0) { D = std::min(D, WallClearanceM); }
			return D;
		}

		struct FState
		{
			double Level = 0.0;   // 0..1

			void Reset() { Level = 0.0; }

			/** One step. bEnabled false (grace, Free Fly, off): the level is zero at once. */
			void Tick(double DeltaSeconds, double EffectNow, bool bEnabled)
			{
				if (!bEnabled) { Level = 0.0; return; }
				const double E = std::clamp(EffectNow, 0.0, 1.0);
				const double Dt = DeltaSeconds > 0.0 ? DeltaSeconds : 0.0;
				Level = std::clamp(Level + Dt * (E / kRiseSeconds - (1.0 - E) / kDecaySeconds), 0.0, 1.0);
			}

			bool IsActive() const { return Level >= kChipLevel; }
			double Multiplier() const { return 1.0 + (kMaxMultiplier - 1.0) * Level; }
			double SpeedScale() const { return 1.0 + kMaxSpeedGain * Level; }
			double RechargeScale() const { return 1.0 + kRechargeBonus * Level; }
		};
	}
}
