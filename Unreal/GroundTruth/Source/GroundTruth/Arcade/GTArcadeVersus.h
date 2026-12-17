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
		inline constexpr int kRoundsToWin = 2;          // the best-of-three option (FMatch::Start(Gates, 2)); the default battle is a single round
		inline constexpr int kMaxRounds = 3;
		inline constexpr int kLives = 3;                // each pilot
		inline constexpr int kCrashPenalty = 150;       // points lost per crash
		inline constexpr double kRespawnDelayS = 2.0;   // down time after a crash
		inline constexpr double kInvulnS = 2.0;         // blinking invulnerability after the respawn
		inline constexpr double kRespawnMinAglM = 40.0; // never respawn lower than this above the ground
		inline constexpr double kDuckGain = 0.5;        // music level while paused
		inline constexpr double kDuckPerSecond = 1.25;  // fade speed (full range in 0.8 s)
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
			int Lives = kLives;
			int Crashes = 0;
			bool bDown = false;            // crashed, waiting to respawn
			double RespawnLeftS = 0.0;
			double InvulnLeftS = 0.0;
			int LastGatePassed = -1;       // index of the last gate this pilot passed (the respawn point); -1 = the start
			bool bRespawnNow = false;      // set by Tick when the wait ends; the engine takes it with TakeRespawn
			int Score() const { return std::max(0, GatePoints + CashPoints + FirstBonuses * kFirstBonus - Crashes * kCrashPenalty); }
		};

		struct FRound
		{
			FPlayer P[2];
			std::vector<int> FirstBy;   // per gate: who cleared it first (-1 nobody yet)
			double ElapsedS = 0.0;
			int GateCount = 0;
			int Winner = -1;            // set by Finish(): 0, 1 or -1 for a dead heat
			bool bOver = false;
			bool bElimination = false;  // won because the other pilot lost every life
			bool bSuddenDeath = false;  // level on points at the end: the first gate through wins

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
			P.LastGatePassed = std::max(P.LastGatePassed, Index);
			if (R.bSuddenDeath) { R.Winner = Who; R.bOver = true; }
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
				P.InvulnLeftS = std::max(0.0, P.InvulnLeftS - Dt);
				if (P.bDown && P.Lives > 0)
				{
					P.RespawnLeftS -= Dt;
					if (P.RespawnLeftS <= 0.0) { P.bDown = false; P.RespawnLeftS = 0.0; P.InvulnLeftS = kInvulnS; P.bRespawnNow = true; }
				}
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

		/** The mission is over for both. Higher score wins. Level on score: sudden death (the next gate any pilot passes wins) unless bForce, which settles it with DecideWinner's tie-breaks (an engine that cannot fly on). */
		inline void Finish(FRound& R, bool bForce = true)
		{
			if (R.bOver) { return; }
			if (!bForce && R.P[0].Score() == R.P[1].Score()) { R.bSuddenDeath = true; return; }
			R.Winner = DecideWinner(R);
			R.bOver = true;
		}

		enum class ECrash : int { Ignored = 0, LifeLost = 1, Eliminated = 2 };
		/** Pilot Who crashed. Ignored while invulnerable, already down, finished or the round is over. A life is lost and 150 points; the last life ends the round at once, the other pilot wins. */
		inline ECrash OnCrash(FRound& R, int Who)
		{
			if (Who < 0 || Who > 1 || R.bOver) { return ECrash::Ignored; }
			FPlayer& P = R.P[Who];
			if (P.bDown || P.InvulnLeftS > 0.0 || P.bFinished || P.Lives <= 0) { return ECrash::Ignored; }
			--P.Lives;
			++P.Crashes;
			P.bDown = true;
			P.RespawnLeftS = kRespawnDelayS;
			if (P.Lives <= 0)
			{
				R.Winner = 1 - Who; R.bOver = true; R.bElimination = true;
				return ECrash::Eliminated;
			}
			return ECrash::LifeLost;
		}

		/** True once when pilot Who's wait is over: the engine puts the aircraft back (see RespawnPoint) and the blinking invulnerability has begun. */
		inline bool TakeRespawn(FRound& R, int Who)
		{
			if (Who < 0 || Who > 1 || !R.P[Who].bRespawnNow) { return false; }
			R.P[Who].bRespawnNow = false;
			return true;
		}

		inline FGTVec3 StartRight(double HeadingRadians)
		{
			return FGTVec3(std::cos(HeadingRadians), -std::sin(HeadingRadians), 0.0);
		}

		inline double StartSpacingM(double HullRadiusM)
		{
			return std::clamp(4.0 * HullRadiusM, 8.0, 20.0);
		}

		/** Where a pilot comes back: the last gate passed (its centre, along its forward) or the start, never below MinAglM above the ground. */
		struct FRespawnPoint { FGTVec3 PosM; FGTVec3 Forward; bool bAtStart = true; };
		inline FRespawnPoint RespawnPoint(const std::vector<FGTGate>& Gates, int LastGatePassed, const FGTVec3& StartPos, const FGTVec3& StartForward, double GroundM, double MinAglM = kRespawnMinAglM)
		{
			FRespawnPoint Out;
			Out.PosM = StartPos;
			Out.Forward = StartForward;
			if (LastGatePassed >= 0 && LastGatePassed < static_cast<int>(Gates.size()))
			{
				Out.PosM = Gates[static_cast<size_t>(LastGatePassed)].CentreM;
				Out.Forward = Gates[static_cast<size_t>(LastGatePassed)].Forward;
				Out.bAtStart = false;
			}
			Out.Forward = FGTVec3(Out.Forward.X, Out.Forward.Y, 0.0).GetSafeNormal(1.e-9, FGTVec3(0.0, 1.0, 0.0));
			Out.PosM.Z = std::max(Out.PosM.Z, GroundM + MinAglM);
			return Out;
		}

		/** The blinking: drawn or not this instant while invulnerable (4 blinks a second). */
		inline bool BlinkVisible(const FPlayer& P) { return P.InvulnLeftS <= 0.0 || static_cast<int>(P.InvulnLeftS * 8.0) % 2 == 0; }

		// ---- pause ----------------------------------------------------------------------------------------------------------------
		enum class EPauseItem : int { Resume = 0, InvertPitch = 1, Restart = 2, Exit = 3 };
		inline constexpr int kPauseItems = 4;
		enum class EPauseAction : int { None = 0, Resumed, InvertToggled, Restart, Exit };
		/** Either pilot's START pauses, with the panel's PAUSE button the same; everything freezes (SimScale 0) while the screens and the music stay live. Each pilot has their own cursor. */
		struct FPause
		{
			bool bPaused = false;
			int PausedBy = -1;
			int Cursor[2] = {0, 0};
			bool bInvertPitch[2] = {false, false};
			double SimScale() const { return bPaused ? 0.0 : 1.0; }
			void Pause(int Who) { if (!bPaused && Who >= 0 && Who <= 1) { bPaused = true; PausedBy = Who; Cursor[0] = Cursor[1] = 0; } }
			/** START while paused resumes, so the same button toggles. */
			EPauseAction StartPressed(int Who) { if (bPaused) { bPaused = false; PausedBy = -1; return EPauseAction::Resumed; } Pause(Who); return EPauseAction::None; }
			void Move(int Who, int Delta) { if (bPaused && Who >= 0 && Who <= 1) { Cursor[Who] = ((Cursor[Who] + Delta) % kPauseItems + kPauseItems) % kPauseItems; } }
			EPauseAction Confirm(int Who)
			{
				if (!bPaused || Who < 0 || Who > 1) { return EPauseAction::None; }
				switch (static_cast<EPauseItem>(Cursor[Who]))
				{
				case EPauseItem::Resume: bPaused = false; PausedBy = -1; return EPauseAction::Resumed;
				case EPauseItem::InvertPitch: bInvertPitch[Who] = !bInvertPitch[Who]; return EPauseAction::InvertToggled;
				case EPauseItem::Restart: bPaused = false; PausedBy = -1; return EPauseAction::Restart;
				default: bPaused = false; PausedBy = -1; return EPauseAction::Exit;
				}
			}
		};
		/** One step of the music duck: Current moves toward kDuckGain while paused and back to 1, smoothly. */
		inline double StepDuck(double Current, bool bPaused, double Dt)
		{
			const double Target = bPaused ? kDuckGain : 1.0;
			const double Step = kDuckPerSecond * std::max(0.0, Dt);
			return Current < Target ? std::min(Target, Current + Step) : std::max(Target, Current - Step);
		}

		struct FMatch
		{
			int Wins[2] = {0, 0};
			int RoundsPlayed = 0;
			int Winner = -1;       // match winner once bOver (-1 with bOver = level after three rounds)
			bool bOver = false;
			FRound Round;
			int GateCount = 0;

			int NeededWins = 1;
			int MaxRounds = 1;
			/** RoundsToWin 1 (default) = a single battle with a rematch; 2 = best of three. */
			void Start(int Gates, int RoundsToWin = 1) { *this = FMatch(); GateCount = Gates; NeededWins = std::max(1, RoundsToWin); MaxRounds = 2 * NeededWins - 1; Round.Reset(Gates); }
			int RoundNumber() const { return RoundsPlayed + 1; }
			/** The round is over: credit the win and either end the match or open the next round. Returns true if a next round opened. */
			bool EndRound()
			{
				if (bOver) { return false; }
				Finish(Round);
				LastRound = Round;
				++RoundsPlayed;
				if (Round.Winner >= 0) { ++Wins[Round.Winner]; }
				if (Wins[0] >= NeededWins || Wins[1] >= NeededWins) { bOver = true; Winner = Wins[0] > Wins[1] ? 0 : 1; return false; }
				if (RoundsPlayed >= MaxRounds) { bOver = true; Winner = Wins[0] == Wins[1] ? -1 : (Wins[0] > Wins[1] ? 0 : 1); return false; }
				Round.Reset(GateCount);
				return true;
			}
			/** Start = rematch: the same mission and aircraft, the record cleared. */
			void Rematch() { Start(GateCount, NeededWins); }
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
			int Lives[2] = {3, 3};
			bool bDown[2] = {false, false};
			bool bBlinkOff[2] = {false, false};
			bool bElimination = false;
			bool bPaused = false;
			int PausedBy = -1;
			int PauseCursor[2] = {0, 0};
			bool bInvert[2] = {false, false};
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
			int Crashes[2] = {0, 0};             // crashes so far this round (the HUD shows the penalty they cost: the score itself never goes below 0)
			bool bSplit = false;                 // two side-by-side views are on screen (Fly, both pilots)
			std::vector<float> RouteXY;          // the route's gate centres, east and north in metres, pairs (the shared minimap)
			float PilotXY[2][2] = {{0.0f, 0.0f}, {0.0f, 0.0f}};
			float PilotHeadingDeg[2] = {0.0f, 0.0f};   // clockwise from north
			double SplitViewAspect = 0.0;        // width over height of one of the two views (about 0.89 on a 16:9 screen); 0 = not split
			bool bWinCam = false;                // the results screen's orbit camera is on the winner
			double WinPos[3] = {0.0, 0.0, 0.0};  // the winner's position (flight core frame, metres)
			double WinSizeM = 2.0;               // the winner's airframe length
			int LaunchWho = -1;                  // the countdown cinematic: whose camera is on screen (0 pilot 1, 1 pilot 2, 2 both), -1 none
			double WipeT = 1.0;                  // the split wipe at GO: 0 = the whole screen is pilot 1's, 1 = settled into two halves
			int CourseGates = 0;                 // gates in this race (the course is cut to about two minutes: CourseGateCap)
			/** In view Who: where the OTHER pilot's aircraft is on that view (-1..1 from the view's centre, +Y up; behind the camera: X = +-2), its distance, and whether it is on screen at all. */
			bool bTag[2] = {false, false};
			float TagX[2] = {0.0f, 0.0f};
			float TagY[2] = {0.0f, 0.0f};
			float TagDistM[2] = {0.0f, 0.0f};
			/** Pilot 2's engine for the audio (pilot 1's comes from the pawn): thrust, speed fraction and boost look 0..1, and whether it is running. */
			bool bRivalEngine = false;
			float RivalThrust = 0.0f;
			float RivalSpeed = 0.0f;
			float RivalBoost = 0.0f;
		};
		inline FStatus& StatusRef() { static FStatus S; return S; }
		/** One split view is tall (about 8:9), not 16:9: the horizontal field of view that keeps the vertical one of the 16:9 view (widened by Widen) at that aspect. */
		inline double SplitHorizontalFov(double Fov16x9Deg, double ViewAspect, double Widen = 1.3)
		{
			const double Half = Fov16x9Deg * 0.5 * 3.14159265358979 / 180.0;
			const double TanV = std::tan(Half) / (16.0 / 9.0) * Widen;
			return 2.0 * std::atan(TanV * std::max(0.2, ViewAspect)) * 180.0 / 3.14159265358979;
		}
		/** The results screen's camera: a slow orbit round the winner, a little above, drifting in and out. T is seconds since the results screen opened. Returns false when there is no winner to show. */
		inline bool WinCamPose(const FStatus& S, double T, FGTVec3& Eye, FGTVec3& Aim)
		{
			if (!S.bWinCam) { return false; }
			const double Size = std::max(0.3, S.WinSizeM);
			const double Radius = std::max(2.0, Size * (3.2 + 0.5 * std::sin(T * 0.45)));
			const double Angle = 0.9 + T * 0.55;
			Aim = FGTVec3(S.WinPos[0], S.WinPos[1], S.WinPos[2]);
			Eye = Aim + FGTVec3(std::cos(Angle) * Radius, std::sin(Angle) * Radius, Size * (0.55 + 0.25 * std::sin(T * 0.3)));
			return true;
		}
		/** A race is cut to about two minutes at the aircraft's cruise speed (Jake, 2026-12-15: "races feel way too long"): the number of the course's gates to keep. Start is where both pilots begin. */
		inline constexpr double kCourseTargetS = 105.0;
		inline constexpr int kCourseMinGates = 6;
		inline int CourseGateCap(const std::vector<FGTGate>& Gates, const FGTVec3& Start, double CruiseSpeedMps, double TargetS = kCourseTargetS, int MinGates = kCourseMinGates)
		{
			const int N = static_cast<int>(Gates.size());
			if (N <= MinGates || CruiseSpeedMps < 0.1) { return N; }
			double Len = 0.0;
			FGTVec3 Prev = Start;
			int Keep = 0;
			for (int I = 0; I < N; ++I)
			{
				Len += (Gates[static_cast<size_t>(I)].CentreM - Prev).Size();
				Prev = Gates[static_cast<size_t>(I)].CentreM;
				if (Len / CruiseSpeedMps > TargetS) { break; }
				Keep = I + 1;
			}
			return std::min(N, std::max(MinGates, Keep));
		}
		/** The seconds a course of Gates gates takes at cruise speed (the audit and the log). */
		inline double CourseSeconds(const std::vector<FGTGate>& Gates, int Count, const FGTVec3& Start, double CruiseSpeedMps)
		{
			double Len = 0.0;
			FGTVec3 Prev = Start;
			for (int I = 0; I < Count && I < static_cast<int>(Gates.size()); ++I) { Len += (Gates[static_cast<size_t>(I)].CentreM - Prev).Size(); Prev = Gates[static_cast<size_t>(I)].CentreM; }
			return CruiseSpeedMps > 0.1 ? Len / CruiseSpeedMps : 0.0;
		}
		/** Where a point is on a view (the tag over the other pilot): NDC over the view itself, as the HUD's next-gate marker. */
		struct FTagPoint { bool bOnScreen = false; float X = 0.0f; float Y = 0.0f; float DistM = 0.0f; };
		inline FTagPoint ProjectTag(const FGTVec3& CamPos, const FGTVec3& Fwd, const FGTVec3& UpHint, double HFovDeg, double ViewAspect, const FGTVec3& Pt)
		{
			FTagPoint T;
			FGTVec3 Right(Fwd.Y * UpHint.Z - Fwd.Z * UpHint.Y, Fwd.Z * UpHint.X - Fwd.X * UpHint.Z, Fwd.X * UpHint.Y - Fwd.Y * UpHint.X);
			const double RL = std::sqrt(Right.X * Right.X + Right.Y * Right.Y + Right.Z * Right.Z);
			if (RL < 1.0e-6) { return T; }
			Right = FGTVec3(Right.X / RL, Right.Y / RL, Right.Z / RL);
			const FGTVec3 Up(Right.Y * Fwd.Z - Right.Z * Fwd.Y, Right.Z * Fwd.X - Right.X * Fwd.Z, Right.X * Fwd.Y - Right.Y * Fwd.X);
			const FGTVec3 Rel = Pt - CamPos;
			const double Depth = Rel.X * Fwd.X + Rel.Y * Fwd.Y + Rel.Z * Fwd.Z;
			const double Side = Rel.X * Right.X + Rel.Y * Right.Y + Rel.Z * Right.Z;
			const double Upm = Rel.X * Up.X + Rel.Y * Up.Y + Rel.Z * Up.Z;
			const double TanH = std::tan(0.5 * HFovDeg * 3.14159265358979 / 180.0);
			T.DistM = static_cast<float>(std::sqrt(Rel.X * Rel.X + Rel.Y * Rel.Y + Rel.Z * Rel.Z));
			if (Depth > 1.0 && TanH > 1.0e-6)
			{
				T.X = static_cast<float>((Side / Depth) / TanH);
				T.Y = static_cast<float>((Upm / Depth) * ViewAspect / TanH);
				T.bOnScreen = std::fabs(T.X) <= 1.0f && std::fabs(T.Y) <= 1.0f;
			}
			else { T.X = Side >= 0.0 ? 2.0f : -2.0f; T.Y = Upm >= 0.0 ? 0.6f : -0.6f; }
			return T;
		}
		/** The music level the pause ducks (read by Audio/GTAudioSubsystem as a factor on the music gain); 1 outside a pause. */
		inline double& MusicDuckRef() { static double G = 1.0; return G; }
	}
}
