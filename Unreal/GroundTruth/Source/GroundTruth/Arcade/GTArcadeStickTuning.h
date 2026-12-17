#pragma once

// TERRAIN RUN ARCADE: the feel of the cabinet's DIGITAL 8-way stick in flight, as pure C++ (no Unreal types), tested in GroundTruthTests/Test_ArcadeStickTuning.cpp.
// UNTUNED: chosen on paper (Jake's brief, 2026-12-08), never felt at the stick. Every number is a constant below.
//
//   1. EASE-IN. The stick is on or off, so a tap would otherwise be a full command. Pitch and roll each start at 30% authority for the first 0.20 s of a deflection, then rise
//      smoothly (smoothstep) to 100% over the next 0.40 s. Letting go (or flipping to the other side) starts the count again. The authority scales what the ramped key path aims at.
//   2. AUTO-LEVEL. With left and right released the roll command is gone within 0.05 s (the profile alone: 0.125 s), so the bank returns to the horizon at the airframe's own roll response.
//   3. COORDINATED YAW. A fixed wing's roll command also feeds the rudder, so a bank turns the nose with it (no rudder button needed).
//   4. INVERT PITCH. A session flag per player, set on the Brief screen with the cabinet's button 3 and cleared when the session returns to the Wall.
//
// The mapper (Flow/GTInputLayer.h, FGTFlightInputMapper::bArcadeTuning) applies 1 to 3; it is off by default, so the booth and every older test are unchanged.

#include <algorithm>
#include <cmath>
#include "Arcade/GTArcadeProfile.h"

namespace GTArcade
{
	namespace StickTuning
	{
		/** Ease-in: authority at the start of a deflection, how long it stays there, and how long the rise to 100% takes after that. */
		inline constexpr double kEaseInStartAuthority = 0.30;
		inline constexpr double kEaseInHoldSeconds = 0.20;
		inline constexpr double kEaseInRampSeconds = 0.40;
		/** Auto-level: the roll command's release rate (stick units per second; the profile's 8 gives 0.125 s to centre, this 0.05 s), so the bank target is gone the moment left and right are
		 *  released and the airframe rolls back on its own response. (A faster return of the pilot's heading lead, tried at x3, made the bank come back SLOWER in the PETREL test, so it is not used.) */
		inline constexpr double kRollReleasePerSecond = 20.0;
		/** Coordinated yaw: rudder command (-1..1) per unit of roll command (fixed wing only). */
		inline constexpr double kYawPerRoll = 0.35;

		/** Authority 0.3 .. 1 after a deflection has been held this many seconds (0 = just pushed). */
		inline double EaseInAuthority(double HeldSeconds)
		{
			if (!(HeldSeconds > kEaseInHoldSeconds)) { return kEaseInStartAuthority; }
			const double T = (HeldSeconds - kEaseInHoldSeconds) / kEaseInRampSeconds;
			if (T >= 1.0) { return 1.0; }
			return kEaseInStartAuthority + (1.0 - kEaseInStartAuthority) * (T * T * (3.0 - 2.0 * T));
		}

		/** One axis' memory: which way the stick has been held and for how long. */
		struct FAxisEase
		{
			int Direction = 0;           // -1, 0 (released), +1
			double HeldSeconds = 0.0;

			void Reset() { Direction = 0; HeldSeconds = 0.0; }

			/** NewDirection: the sign of the digital deflection this frame. Returns the authority to apply to the target (1 while released: there is nothing to scale). */
			double Update(int NewDirection, double DeltaSeconds)
			{
				if (NewDirection != Direction) { Direction = NewDirection; HeldSeconds = 0.0; }
				else if (Direction != 0) { HeldSeconds += DeltaSeconds > 0.0 ? DeltaSeconds : 0.0; }
				return Direction == 0 ? 1.0 : EaseInAuthority(HeldSeconds);
			}
		};

		inline int SignOf(double V) { return V > 0.0 ? 1 : (V < 0.0 ? -1 : 0); }
	}

	/** INVERT PITCH (Brief screen, button 3): per player, for the session. Game thread only. */
	inline bool& InvertPitchSession(int Player)
	{
		static bool bInvert[2] = {false, false};
		return bInvert[Player == 1 ? 1 : 0];
	}
	inline void ResetSessionStickSettings() { InvertPitchSession(0) = false; InvertPitchSession(1) = false; }

	/** Shared by the briefing and fixed-wing digital input. Either side in solo (-1) flies with P1's setting. */
	inline bool PullBackClimbs(int Player) { return Profile().bYokePitch != InvertPitchSession(Player); }
}
