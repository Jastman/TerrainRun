#pragma once

// TERRAIN RUN ARCADE: GATE SIZE (Jake, 2026-12-07: "gates that change sizes for less/more points"). Pure C++ (no Unreal types), tested in GroundTruthTests/Test_ArcadeGateSize.cpp. UNTUNED, never flown.
//
// Two things, both applied once when an arcade mission loads (never the booth, never Free Fly):
//  1. A BASE scale on every gate radius from the aircraft class (EASY multirotors fly bigger gates than the HARD jets: arcade players can score). The player's Easy / Normal / Hard
//     choice is NOT here: Arcade/GTArcadeDifficulty.h already scales the radius (ApplyGateDifficulty), so this stacks on top of it.
//  2. A per-gate SIZE TIER on top: Wide (bigger, worth less), Standard, Tight (smaller, worth more). The tier of gate k is a fixed function of k and the gate count, so it is the same
//     on every run: the first and the last gate are always Standard (the last one leads into the finale). The tier's point factor rides on FGTGate::PointScale.
// The gate's centre, order and forward never change, only its radius, so the route, the par and the ghosts are untouched.

#include <algorithm>
#include <cmath>
#include <vector>

#include "Flight/GTAircraft.h"
#include "Scoring/GTGates.h"

namespace GTArcade
{
	namespace GateSize
	{
		enum class EClass : int { Easy = 0, Medium = 1, Hard = 2 };
		enum class ETier : int { Wide = 0, Standard = 1, Tight = 2 };

		inline constexpr double kClassScale[3] = { 1.6, 1.25, 1.0 };
		inline constexpr double kTierRadiusScale[3] = { 1.3, 1.0, 0.7 };
		inline constexpr double kTierPointScale[3] = { 0.75, 1.0, 1.75 };
		/** A gate never ends up smaller or larger than this, metres (a tight gate on a HARD jet still has to be flyable; a wide one must not swallow its neighbour). */
		inline constexpr double kMinRadiusM = 8.0;
		inline constexpr double kMaxRadiusM = 60.0;

		/** The aircraft's class, as the mission list labels it (GTUI::DifficultyOf): the multirotors are EASY, PETREL is MEDIUM, HALCYON and NIGHTJAR (ANTIPODE) are HARD. */
		inline EClass ClassOf(EGTAircraftId Aircraft)
		{
			switch (Aircraft)
			{
			case EGTAircraftId::Lantern: case EGTAircraftId::Moth: case EGTAircraftId::Wren: return EClass::Easy;
			case EGTAircraftId::Halcyon: case EGTAircraftId::Nightjar: return EClass::Hard;
			default: return EClass::Medium;
			}
		}

		/** The arcade cabinet's switch: the pawn sets it (from the cabinet profile) before it loads a mission; the loader applies the sizes only while it is on. Off (the booth, the tests): untouched. Game thread only. */
		inline bool& LoadEnabled() { static bool bOn = false; return bOn; }

		inline double BaseScale(EClass Class) { return kClassScale[static_cast<int>(Class)]; }

		/** The tier of gate Index of Count: a fixed repeating pattern; the first and the last gate (and any mission under 4 gates) are Standard. */
		inline ETier TierFor(int Index, int Count)
		{
			if (Count < 4 || Index <= 0 || Index >= Count - 1) { return ETier::Standard; }
			static constexpr ETier kPattern[7] = { ETier::Wide, ETier::Tight, ETier::Standard, ETier::Wide, ETier::Standard, ETier::Tight, ETier::Wide };
			return kPattern[(Index - 1) % 7];
		}

		inline double RadiusFor(double RadiusM, EClass Class, ETier Tier)
		{
			return std::clamp(RadiusM * BaseScale(Class) * kTierRadiusScale[static_cast<int>(Tier)], kMinRadiusM, kMaxRadiusM);
		}

		/** Rescales the gates in place. Call it once on a freshly loaded mission (it scales from the radius it finds). Returns how many gates changed size. */
		inline int Apply(std::vector<FGTGate>& Gates, EClass Class)
		{
			int Changed = 0;
			const int Count = static_cast<int>(Gates.size());
			for (int I = 0; I < Count; ++I)
			{
				FGTGate& G = Gates[static_cast<size_t>(I)];
				const ETier T = TierFor(I, Count);
				const double R = RadiusFor(G.RadiusM, Class, T);
				if (std::fabs(R - G.RadiusM) > 1.e-9) { ++Changed; }
				G.RadiusM = R;
				G.PointScale = kTierPointScale[static_cast<int>(T)];
			}
			return Changed;
		}
	}
}
