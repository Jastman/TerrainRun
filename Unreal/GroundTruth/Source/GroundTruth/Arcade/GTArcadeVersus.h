#pragma once

// TERRAIN RUN ARCADE: VERSUS BATTLE rules (Docs/GroundTruth/ARCADE_VERSUS.md). Pure C++, header-only, no Unreal types; tested in GroundTruthTests/Test_ArcadeVersus.cpp.
// Two pilots fly the same mission on one screen, each sees the other as a ghost. Score = gate points + a FIRST bonus for clearing a gate before the other pilot + cash pickups.
// Best of three rounds. Sabotage pickups (Squeeze / Jam / Cloak) are taken by one pilot and land on the OTHER. All values are UNTUNED and never flown.

#include <algorithm>
#include <cmath>
#include <vector>

#include "Scoring/GTGates.h"

namespace GTArcade
{
	namespace Versus
	{
		inline constexpr int kRoundsToWin = 2;
		inline constexpr int kMaxRounds = 3;
		inline constexpr int kFirstBonus = 100;
		inline constexpr double kSqueezeScale = 0.7;     // the victim's gate radius factor while Squeeze is on
		inline constexpr int kSqueezeGates = 3;          // ...for this many of their next gates
		inline constexpr double kSqueezeSeconds = 8.0;
		inline constexpr double kJamSeconds = 5.0;
		inline constexpr double kCloakSeconds = 6.0;
		inline constexpr double kMinRadiusM = 8.0;       // same floor as GateSize::kMinRadiusM
		inline constexpr double kSabotagePickupRadiusM = 16.0;
		inline constexpr double kSabotageOffsetM = 22.0;

		enum class ESabotage : int { Squeeze = 0, Jam = 1, Cloak = 2 };
		inline const char* SabotageName(ESabotage K)
		{
			switch (K) { case ESabotage::Squeeze: return "SQUEEZE"; case ESabotage::Jam: return "JAM"; default: return "CLOAK"; }
		}

		/** What is done TO a pilot. Cloak on a pilot's effects means: that pilot cannot see the other pilot's ghost. */
		struct FEffects
		{
			double SqueezeLeftS = 0.0;
			int SqueezeGatesLeft = 0;
			double JamLeftS = 0.0;
			double CloakLeftS = 0.0;
			bool Squeezed() const { return SqueezeLeftS > 0.0 && SqueezeGatesLeft > 0; }
			bool Jammed() const { return JamLeftS > 0.0; }
			bool Cloaked() const { return CloakLeftS > 0.0; }
		};

		struct FPlayer
		{
			int Gates = 0;        // gates PASSED this round (scored)
			int Resolved = 0;     // gates passed or missed
			std::vector<char> Done;   // per gate: this pilot has dealt with it
			int GatePoints = 0;
			int CashPoints = 0;
			int FirstBonuses = 0;
			int SabotageTaken = 0;
			double LastGateT = 0.0;
			bool bFinished = false;
			FEffects Fx;
			int Score() const { return GatePoints + CashPoints + FirstBonuses * kFirstBonus; }
		};

		struct FRound
		{
			FPlayer P[2];
			std::vector<int> FirstBy;   // per gate: who cleared it first (-1 nobody yet)
			double ElapsedS = 0.0;
			int GateCount = 0;
			int Winner = -1;            // set by Finish(): 0, 1 or -1 for a dead heat
			bool bOver = false;

			void Reset(int Gates)
			{
				*this = FRound();
				GateCount = Gates;
				FirstBy.assign(static_cast<size_t>(std::max(0, Gates)), -1);
				P[0].Done.assign(static_cast<size_t>(std::max(0, Gates)), 0);
				P[1].Done.assign(static_cast<size_t>(std::max(0, Gates)), 0);
			}
		};

		/** Pilot Who PASSED gate Index (0-based) at time T for Points (the gate's own tier-scaled points). A gate counts once per pilot (a repeat is ignored); order does not matter
		 *  (a missed gate is resolved by OnMiss). Returns true if this pilot was FIRST through it (the bonus is added). */
		inline bool OnGate(FRound& R, int Who, int Index, int Points, double T)
		{
			if (Who < 0 || Who > 1 || Index < 0 || Index >= R.GateCount || R.bOver) { return false; }
			FPlayer& P = R.P[Who];
			if (P.Done[static_cast<size_t>(Index)]) { return false; }
			P.Done[static_cast<size_t>(Index)] = 1;
			++P.Gates;
			++P.Resolved;
			P.GatePoints += Points;
			P.LastGateT = T;
			if (P.Fx.SqueezeGatesLeft > 0) { --P.Fx.SqueezeGatesLeft; }
			bool bFirst = false;
			if (R.FirstBy[static_cast<size_t>(Index)] < 0) { R.FirstBy[static_cast<size_t>(Index)] = Who; ++P.FirstBonuses; bFirst = true; }
			if (P.Resolved >= R.GateCount) { P.bFinished = true; }
			return bFirst;
		}

		/** Pilot Who missed gate Index: no points, no bonus, but it is dealt with (the pilot can still finish the course). */
		inline void OnMiss(FRound& R, int Who, int Index)
		{
			if (Who < 0 || Who > 1 || Index < 0 || Index >= R.GateCount || R.bOver) { return; }
			FPlayer& P = R.P[Who];
			if (P.Done[static_cast<size_t>(Index)]) { return; }
			P.Done[static_cast<size_t>(Index)] = 1;
			++P.Resolved;
			if (P.Fx.SqueezeGatesLeft > 0) { --P.Fx.SqueezeGatesLeft; }
			if (P.Resolved >= R.GateCount) { P.bFinished = true; }
		}

		inline void OnCash(FRound& R, int Who, int Points) { if (Who >= 0 && Who <= 1 && !R.bOver) { R.P[Who].CashPoints += Points; } }

		/** A pilot is out of the round without finishing (crash, timeout): they keep their score, and the round can end. */
		inline void MarkDone(FRound& R, int Who) { if (Who >= 0 && Who <= 1) { R.P[Who].bFinished = true; } }

		/** Taker flew through a sabotage pickup: the effect lands on the other pilot. Re-taking refreshes the timer, it never stacks. */
		inline void OnSabotage(FRound& R, int Taker, ESabotage Kind)
		{
			if (Taker < 0 || Taker > 1 || R.bOver) { return; }
			++R.P[Taker].SabotageTaken;
			FEffects& Fx = R.P[1 - Taker].Fx;
			switch (Kind)
			{
			case ESabotage::Squeeze: Fx.SqueezeLeftS = kSqueezeSeconds; Fx.SqueezeGatesLeft = kSqueezeGates; break;
			case ESabotage::Jam: Fx.JamLeftS = kJamSeconds; break;
			case ESabotage::Cloak: Fx.CloakLeftS = kCloakSeconds; break;
			}
		}

		inline void Tick(FRound& R, double Dt)
		{
			if (R.bOver) { return; }
			Dt = std::max(0.0, Dt);
			R.ElapsedS += Dt;
			for (FPlayer& P : R.P)
			{
				P.Fx.SqueezeLeftS = std::max(0.0, P.Fx.SqueezeLeftS - Dt);
				P.Fx.JamLeftS = std::max(0.0, P.Fx.JamLeftS - Dt);
				P.Fx.CloakLeftS = std::max(0.0, P.Fx.CloakLeftS - Dt);
				if (P.Fx.SqueezeLeftS <= 0.0) { P.Fx.SqueezeGatesLeft = 0; }
			}
		}

		/** The radius pilot Who is judged against for a gate: Squeeze shrinks it (never below the floor, never larger than Base). */
		inline double EffectiveGateRadius(const FRound& R, int Who, double BaseM)
		{
			if (Who < 0 || Who > 1 || !R.P[Who].Fx.Squeezed()) { return BaseM; }
			return std::min(BaseM, std::max(kMinRadiusM, BaseM * kSqueezeScale));
		}

		/** Points for a pass at MissM from the gate centre: Squeeze judges the pilot against the smaller radius, and a pass outside it pays nothing (the gate is still dealt with). */
		inline int PassPoints(const FRound& R, int Who, double MissM, double BaseRadiusM, int BasePoints)
		{
			return MissM <= EffectiveGateRadius(R, Who, BaseRadiusM) ? BasePoints : 0;
		}

		inline bool GhostVisibleTo(const FRound& R, int Viewer) { return Viewer >= 0 && Viewer <= 1 && !R.P[Viewer].Fx.Cloaked(); }
		inline bool HudJammed(const FRound& R, int Who) { return Who >= 0 && Who <= 1 && R.P[Who].Fx.Jammed(); }

		/** Round winner: higher score; a tie goes to the pilot with more gates, then the earlier last gate; otherwise -1 (dead heat, no pip). */
		inline int DecideWinner(const FRound& R)
		{
			const FPlayer& A = R.P[0];
			const FPlayer& B = R.P[1];
			if (A.Score() != B.Score()) { return A.Score() > B.Score() ? 0 : 1; }
			if (A.Gates != B.Gates) { return A.Gates > B.Gates ? 0 : 1; }
			if (A.Gates > 0 && std::fabs(A.LastGateT - B.LastGateT) > 1e-9) { return A.LastGateT < B.LastGateT ? 0 : 1; }
			return -1;
		}

		inline bool BothFinished(const FRound& R) { return R.P[0].bFinished && R.P[1].bFinished; }

		inline void Finish(FRound& R)
		{
			if (R.bOver) { return; }
			R.Winner = DecideWinner(R);
			R.bOver = true;
		}

		struct FMatch
		{
			int Wins[2] = {0, 0};
			int RoundsPlayed = 0;
			int Winner = -1;       // match winner once bOver (-1 with bOver = level after three rounds)
			bool bOver = false;
			FRound Round;
			int GateCount = 0;

			void Start(int Gates) { *this = FMatch(); GateCount = Gates; Round.Reset(Gates); }
			int RoundNumber() const { return RoundsPlayed + 1; }
			/** The round is over: credit the win and either end the match or open the next round. Returns true if a next round opened. */
			bool EndRound()
			{
				if (bOver) { return false; }
				Finish(Round);
				LastRound = Round;
				++RoundsPlayed;
				if (Round.Winner >= 0) { ++Wins[Round.Winner]; }
				if (Wins[0] >= kRoundsToWin || Wins[1] >= kRoundsToWin) { bOver = true; Winner = Wins[0] > Wins[1] ? 0 : 1; return false; }
				if (RoundsPlayed >= kMaxRounds) { bOver = true; Winner = Wins[0] == Wins[1] ? -1 : (Wins[0] > Wins[1] ? 0 : 1); return false; }
				Round.Reset(GateCount);
				return true;
			}
			/** Start = rematch: the same mission and aircraft, the record cleared. */
			void Rematch() { Start(GateCount); }
			FRound LastRound;
		};

		/** Sabotage pickups sit in the gaps the self power-ups leave free (gaps 2-3, 4-5, ...), beside the line, alternating sides, kinds cycling Squeeze, Jam, Cloak. */
		struct FPickup { ESabotage Kind = ESabotage::Squeeze; FGTVec3 CentreM; };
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
				FPickup P;
				P.Kind = static_cast<ESabotage>(N % 3);
				P.CentreM = (A + B) * 0.5 + Right * (((N % 2 == 0) ? -1.0 : 1.0) * kSabotageOffsetM);
				Out.push_back(P);
				++N;
			}
			return Out;
		}

		/** One shared tracker: a pickup is taken once, by whoever reaches it first. Tick returns the kind taken this tick (as int) or -1. */
		class FPickupTracker
		{
		public:
			void Reset(size_t Count) { Taken.assign(Count, false); }
			int Tick(const std::vector<FPickup>& Pickups, const FGTVec3& From, const FGTVec3& To)
			{
				if (Taken.size() != Pickups.size()) { return -1; }
				for (size_t I = 0; I < Pickups.size(); ++I)
				{
					if (Taken[I] || !GTSegmentPassesGate(From, To, Pickups[I].CentreM, kSabotagePickupRadiusM)) { continue; }
					Taken[I] = true;
					return static_cast<int>(Pickups[I].Kind);
				}
				return -1;
			}
			bool IsTaken(size_t I) const { return I < Taken.size() && Taken[I]; }
		private:
			std::vector<bool> Taken;
		};

		/** What the screens draw: filled each frame by UGTArcadeVersusSubsystem, read by the HUD. Plain data. */
		struct FStatus
		{
			bool bActive = false;            // a Versus run is on screen (the Fly state of a Versus session)
			bool bMatchLive = false;
			int RoundNumber = 1;
			int Wins[2] = {0, 0};
			int Score[2] = {0, 0};
			int Gates[2] = {0, 0};
			int GateTotal = 0;
			bool bFinished[2] = {false, false};
			bool bJammed[2] = {false, false};
			bool bSqueezed[2] = {false, false};
			bool bCloaked[2] = {false, false};   // that pilot cannot see the other
			double EffectLeftS[2] = {0.0, 0.0};
			bool bRivalVisible = false;          // pilot 2 is drawn on screen
			double RivalDistanceM = 0.0;
			bool bRivalAhead = false;
			bool bRoundOver = false;
			int RoundWinner = -1;
			bool bMatchOver = false;
			int MatchWinner = -1;
			int LastTakenBy = -1;                // the last sabotage taken: who took it and what (a toast)
			int LastTakenKind = -1;
			double LastTakenAgeS = 99.0;
			double ElapsedS = 0.0;
		};
		inline FStatus& StatusRef() { static FStatus S; return S; }
	}
}
