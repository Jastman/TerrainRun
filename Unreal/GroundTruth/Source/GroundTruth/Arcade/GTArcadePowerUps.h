#pragma once

// TERRAIN RUN ARCADE: POWER-UPS (Jake, 2026-12-07: "floating powerups/bonuses ... floating holographic 3d icons kinda like mario kart"). Pure C++ (no Unreal types), tested in
// GroundTruthTests/Test_ArcadePowerUps.cpp. UNTUNED, never flown. Four pickups:
//   BOOST   refills the boost bar to full at once (and unlocks it).
//   DOUBLE  gate points x2 for kDoubleSeconds (stacks with streak and skim; picking another restarts the timer, it does not add).
//   CASH    +kCashPoints straight onto the gate score.
//   WIDE    gates count kWideScale times wider for kWideSeconds (the pass test and the precision use the wider radius; the rings are not redrawn).
//
// API (for later pickups, e.g. the Versus sabotage ones). Everything is plain C++ here; the engine side only reads it.
//   Data:   FPickup {Kind, CentreM} lives in FGTMissionSpec::PowerUps (empty = off). Layout(Gates, Surface) builds the arcade's cleared pickup list.
//   Run:    FGTFlightRun owns one FTracker (GetPowerUps(), GetPickups()). Each fixed tick it calls Tracker.Tick(Pickups, From, To, Dt, Time), applies the PENDING effects the tracker
//           leaves (TakeBoostRefill(), TakeCashPoints()) and reads the timed ones (Multiplier() into FGTGateTracker::BonusMultiplier, WideScale() into RadiusScale).
//   HUD:    FGTFlowSnapshot::PowerUpDoubleSeconds / PowerUpWideSeconds / PowerUpToastKind (GetLastEvent, kToastSeconds); the chip is in UI/GTUIScreensFlight.cpp.
//   World:  AGTGateRingsActor::BuildPickups / ApplyPickups draws each unpicked pickup (colour by kind in AppendPickups).
//   To add a kind: (1) EKind + Name() + KindFor, (2) a case in FTracker::Tick (set a timer or a Pending field), (3) the effect where the run reads the tracker, (4) its colour in
//   AppendPickups, (5) a test. A SABOTAGE pickup would add a Pending field the run applies to the OTHER player's run (the tracker already says who took what via GetLastEvent).
// They sit along the line: one in every second gap between gates where the baked surface leaves room for the whole sphere.
// A pickup is collected by flying within kPickupRadiusM of it (segment test, so a fast aircraft cannot skip one); each counts once. They never touch the flight model, the radar, crashes or
// the ground: only the boost bar and the score. Off outside an arcade mission and in Free Fly (the mission carries an empty list there).

#include <algorithm>
#include <cmath>
#include <vector>

#include "Flight/GTMath.h"
#include "Flight/GTQueries.h"
#include "Scoring/GTGates.h"

namespace GTArcade
{
	namespace PowerUps
	{
		enum class EKind : int { Boost = 0, Double = 1, Cash = 2, Wide = 3 };

		inline constexpr double kPickupRadiusM = 9.0;
		inline constexpr double kSurfaceMarginM = 6.0;
		inline constexpr double kMaxLiftM = 25.0;
		inline constexpr double kDoubleSeconds = 12.0;
		inline constexpr int kCashPoints = 300;
		inline constexpr double kWideSeconds = 10.0;
		inline constexpr double kWideScale = 1.5;
		/** Sideways offset from the line, metres, alternating right and left. */
		inline constexpr double kOffsetM = 22.0;
		/** The HUD toast for a pickup shows this long. */
		inline constexpr double kToastSeconds = 2.5;

		inline const char* Name(EKind K)
		{
			switch (K) { case EKind::Boost: return "BOOST"; case EKind::Double: return "2X SCORE"; case EKind::Wide: return "WIDE GATES"; default: return "BONUS"; }
		}

		/** The one-line benefit the HUD toast shows under the name. */
		inline const char* Benefit(EKind K)
		{
			switch (K)
			{
			case EKind::Boost: return "BOOST BAR REFILLED";
			case EKind::Double: return "GATE POINTS x2 FOR 12 S";
			case EKind::Wide: return "GATES 1.5x WIDER FOR 10 S";
			default: return "+300 POINTS";
			}
		}

		struct FPickup
		{
			EKind Kind = EKind::Boost;
			FGTVec3 CentreM;
		};

		inline bool TryPlace(FGTVec3& Centre, const FGTHeightGrid& Surface)
		{
			if (!Surface.IsValid() || !GT::IsFinite(Surface.CellSizeM) || !GT::IsFinite(Centre.Z)) { return false; }
			const double U = (Centre.X - Surface.OriginEastM) / Surface.CellSizeM;
			const double V = (Centre.Y - Surface.OriginNorthM) / Surface.CellSizeM;
			const double R = kPickupRadiusM / Surface.CellSizeM;
			if (!(U - R >= 0.0 && V - R >= 0.0 && U + R <= Surface.Columns - 1 && V + R <= Surface.Rows - 1)) { return false; }

			// Bilinear cells cannot exceed their highest corner. Bound the whole footprint, not just the centre or a few probes.
			double SafeZ = Centre.Z;
			for (int Row = static_cast<int>(std::floor(V - R)); Row <= static_cast<int>(std::ceil(V + R)); ++Row)
			{
				for (int Col = static_cast<int>(std::floor(U - R)); Col <= static_cast<int>(std::ceil(U + R)); ++Col)
				{
					const double H = Surface.At(Col, Row);
					if (!GT::IsFinite(H)) { return false; }
					SafeZ = std::max(SafeZ, H + kPickupRadiusM + kSurfaceMarginM);
				}
			}
			if (SafeZ - Centre.Z > kMaxLiftM) { return false; }
			Centre.Z = SafeZ;
			return true;
		}

		/** Kind of the n-th pickup of a mission: Boost, Double, Cash, Wide, Double, Boost, Wide, Cash, repeating. */
		inline EKind KindFor(int N)
		{
			static constexpr EKind kCycle[8] = { EKind::Boost, EKind::Double, EKind::Cash, EKind::Wide, EKind::Double, EKind::Boost, EKind::Wide, EKind::Cash };
			return kCycle[((N % 8) + 8) % 8];
		}

		/** One pickup in every second gap of the gates (gaps 1-2, 3-4 ... so the first gap is clear), offset sideways, alternating. Fewer than three gates: none. */
		inline std::vector<FPickup> Layout(const std::vector<FGTGate>& Gates, const FGTHeightGrid& Surface)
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
				const FGTVec3 Midpoint = (A + B) * 0.5;
				P.CentreM = Midpoint + Right * (Side * kOffsetM);
				if (TryPlace(P.CentreM, Surface)) { Out.push_back(P); }
				else
				{
					P.CentreM = Midpoint;
					if (TryPlace(P.CentreM, Surface)) { Out.push_back(P); }
				}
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
				WideLeftSeconds = 0.0;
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
			bool IsWideActive() const { return WideLeftSeconds > 0.0; }
			double GetWideLeftSeconds() const { return WideLeftSeconds; }
			/** Factor on every gate radius from pickups: kWideScale while WIDE runs, else 1. */
			double WideScale() const { return IsWideActive() ? kWideScale : 1.0; }
			bool GetLastEvent(FEvent& Out) const { if (bHasEvent) { Out = Last; } return bHasEvent; }

			/** One fixed tick: the aircraft moved From to To, the tick lasted Dt and ended at TimeSeconds. Effects that need the run (boost refill, cash) are left pending for the caller to take. */
			void Tick(const std::vector<FPickup>& Pickups, const FGTVec3& From, const FGTVec3& To, double Dt, double TimeSeconds)
			{
				DoubleLeftSeconds = std::max(0.0, DoubleLeftSeconds - std::max(0.0, Dt));
				WideLeftSeconds = std::max(0.0, WideLeftSeconds - std::max(0.0, Dt));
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
					case EKind::Wide: WideLeftSeconds = kWideSeconds; break;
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
			double WideLeftSeconds = 0.0;
			bool PendingBoostRefill = false;
			int PendingCashPoints = 0;
			bool bHasEvent = false;
			FEvent Last;
		};
	}
}
