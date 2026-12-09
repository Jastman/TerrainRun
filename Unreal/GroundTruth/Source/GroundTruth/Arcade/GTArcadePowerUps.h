#pragma once

// TERRAIN RUN ARCADE: POWER-UPS (Jake, 2026-12-07: "floating powerups/bonuses ... floating holographic 3d icons kinda like mario kart"). Pure C++ (no Unreal types), tested in
// GroundTruthTests/Test_ArcadePowerUps.cpp. UNTUNED, never flown. First version, three pickups:
//   BOOST   refills the boost bar to full at once (and unlocks it).
//   DOUBLE  gate points x2 for kDoubleSeconds (stacks with streak and skim; picking another restarts the timer, it does not add).
//   CASH    +kCashPoints straight onto the gate score.
// They sit along the line: one in every second gap between gates, a little off the line (a small detour, never a requirement), at the line's height there.
// A pickup is collected by flying within kPickupRadiusM of it (segment test, so a fast aircraft cannot skip one); each counts once. They never touch the flight model, the radar, crashes or
// the ground: only the boost bar and the score. Off outside an arcade mission and in Free Fly (the mission carries an empty list there).

#include <algorithm>
#include <cmath>
#include <vector>

#include "Flight/GTMath.h"
#include "Scoring/GTGates.h"

namespace GTArcade
{
	namespace PowerUps
	{
		enum class EKind : int { Boost = 0, Double = 1, Cash = 2 };

		inline constexpr double kPickupRadiusM = 16.0;
		inline constexpr double kDoubleSeconds = 12.0;
		inline constexpr int kCashPoints = 300;
		/** Sideways offset from the line, metres, alternating right and left. */
		inline constexpr double kOffsetM = 22.0;
		/** The HUD toast for a pickup shows this long. */
		inline constexpr double kToastSeconds = 2.5;

		inline const char* Name(EKind K)
		{
			switch (K) { case EKind::Boost: return "BOOST"; case EKind::Double: return "2X SCORE"; default: return "BONUS"; }
		}

		struct FPickup
		{
			EKind Kind = EKind::Boost;
			FGTVec3 CentreM;
		};

		/** Kind of the n-th pickup of a mission: Boost, Double, Cash, Double, Boost, Cash, repeating. */
		inline EKind KindFor(int N)
		{
			static constexpr EKind kCycle[6] = { EKind::Boost, EKind::Double, EKind::Cash, EKind::Double, EKind::Boost, EKind::Cash };
			return kCycle[((N % 6) + 6) % 6];
		}

		/** One pickup in every second gap of the gates (gaps 1-2, 3-4 ... so the first gap is clear), offset sideways, alternating. Fewer than three gates: none. */
		inline std::vector<FPickup> Layout(const std::vector<FGTGate>& Gates)
		{
			std::vector<FPickup> Out;
			int N = 0;
			for (size_t K = 1; K + 1 < Gates.size(); K += 2)
			{
				const FGTVec3 A = Gates[K].CentreM;
				const FGTVec3 B = Gates[K + 1].CentreM;
				const FGTVec3 Dir = (B - A).GetSafeNormal(1.e-9, Gates[K].Forward);
				const FGTVec3 Right = FGTVec3(Dir.X, Dir.Y, 0.0).GetSafeNormal(1.e-9, FGTVec3(0.0, 1.0, 0.0)).Cross(FGTVec3(0.0, 0.0, 1.0));
				const double Side = (N % 2 == 0) ? 1.0 : -1.0;
				FPickup P;
				P.Kind = KindFor(N);
				P.CentreM = (A + B) * 0.5 + Right * (Side * kOffsetM);
				Out.push_back(P);
				++N;
			}
			return Out;
		}

		struct FEvent
		{
			int Index = -1;
			EKind Kind = EKind::Boost;
			double TimeSeconds = 0.0;
		};

		class FTracker
		{
		public:
			void Reset(const std::vector<FPickup>& Pickups)
			{
				Taken.assign(Pickups.size(), false);
				Collected = 0;
				DoubleLeftSeconds = 0.0;
				PendingBoostRefill = false;
				PendingCashPoints = 0;
				bHasEvent = false;
				Last = FEvent();
			}

			int GetTotal() const { return static_cast<int>(Taken.size()); }
			bool IsTaken(size_t I) const { return I < Taken.size() && Taken[I]; }
			bool IsDoubleActive() const { return DoubleLeftSeconds > 0.0; }
			double GetDoubleLeftSeconds() const { return DoubleLeftSeconds; }
			/** Multiplier on the gate points from pickups: 2 while DOUBLE runs, else 1. */
			double Multiplier() const { return IsDoubleActive() ? 2.0 : 1.0; }
			bool GetLastEvent(FEvent& Out) const { if (bHasEvent) { Out = Last; } return bHasEvent; }

			/** One fixed tick: the aircraft moved From to To, the tick lasted Dt and ended at TimeSeconds. Effects that need the run (boost refill, cash) are left pending for the caller to take. */
			void Tick(const std::vector<FPickup>& Pickups, const FGTVec3& From, const FGTVec3& To, double Dt, double TimeSeconds)
			{
				DoubleLeftSeconds = std::max(0.0, DoubleLeftSeconds - std::max(0.0, Dt));
				if (Taken.size() != Pickups.size()) { return; }
				for (size_t I = 0; I < Pickups.size(); ++I)
				{
					if (Taken[I] || !GTSegmentPassesGate(From, To, Pickups[I].CentreM, kPickupRadiusM)) { continue; }
					Taken[I] = true;
					++Collected;
					switch (Pickups[I].Kind)
					{
					case EKind::Boost: PendingBoostRefill = true; break;
					case EKind::Double: DoubleLeftSeconds = kDoubleSeconds; break;
					case EKind::Cash: PendingCashPoints += kCashPoints; break;
					}
					Last.Index = static_cast<int>(I);
					Last.Kind = Pickups[I].Kind;
					Last.TimeSeconds = TimeSeconds;
					bHasEvent = true;
				}
			}

			/** Take (and clear) the effects the run applies. */
			bool TakeBoostRefill() { const bool B = PendingBoostRefill; PendingBoostRefill = false; return B; }
			int TakeCashPoints() { const int P = PendingCashPoints; PendingCashPoints = 0; return P; }

			int Collected = 0;

		private:
			std::vector<bool> Taken;
			double DoubleLeftSeconds = 0.0;
			bool PendingBoostRefill = false;
			int PendingCashPoints = 0;
			bool bHasEvent = false;
			FEvent Last;
		};
	}
}
