#pragma once

// The live score feed (2026-12-02, Jake: "we don't show any indication anywhere of your current points score, how you're getting points, and the combo is
// nearly hidden ... make it clearer and more celebratory, and note when you lose points or combos"). Plain C++, header-only, no Unreal types, so it is tested
// without the editor.
//
// The flow director calls Update() once per frame with the gate tracker's numbers. The feed turns changes into short-lived POPS for the Fly HUD:
//   GatePass   points paid, bullseye or not, the combo multiplier now (what the NEXT gate pays) and how many gates in a row
//   GateMiss   a gate was missed or skipped: no points, and the combo (if any) that was lost
//   ComboLost  the combo ended without a gate miss: the radar saw the aircraft ("any exposure resets the streak", GTGates.h)
// It never invents points: every pop is a change in the tracker's own counters, and the HUD reads the banked total from the snapshot, not from here.
// A new run (the clock going back, or the counters going down) clears the feed.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

enum class EGTScorePopKind : uint8_t { GatePass, GateMiss, ComboLost };

struct FGTScorePop
{
	EGTScorePopKind Kind = EGTScorePopKind::GatePass;
	/** GatePass: the points that gate paid (precision and combo included). */
	int Points = 0;
	bool bBullseye = false;
	/** GatePass: the multiplier THIS pass earned. GateMiss and ComboLost: the multiplier that was lost. */
	double Multiplier = 1.0;
	/** GatePass: the multiplier the NEXT gate earns (the combo now). */
	double NextMultiplier = 1.0;
	/** GatePass: the gates passed in a row now. GateMiss and ComboLost: the streak that was lost (0 when there was none). */
	int Streak = 0;
	/** ComboLost: true when the radar ended it (the only cause besides a missed gate). */
	bool bBySeen = false;
	/** Seconds since it happened, filled by FGTScoreFeed::Active. */
	double AgeSeconds = 0.0;
};

struct FGTScoreFeedInput
{
	double NowSeconds = 0.0;
	int GatesPassed = 0;
	int GatesMissed = 0;
	/** The streak and the multiplier the next pass earns, now. */
	int Streak = 0;
	double Multiplier = 1.0;
	/** The last gate event, valid when GatesPassed went up. */
	int LastGatePoints = 0;
	bool bLastGateBullseye = false;
	double LastGateMultiplier = 1.0;
};

class FGTScoreFeed
{
public:
	/** How long a pass pop and a loss pop stay up. Losses stay a little longer: they must be read, and they are rarer. */
	static constexpr double PassSeconds = 1.9;
	static constexpr double LossSeconds = 2.6;
	static constexpr size_t MaxPops = 3;

	void Reset() { *this = FGTScoreFeed(); }

	void Update(const FGTScoreFeedInput& In)
	{
		const bool bRestart = !bInit || In.NowSeconds < LastNow - 1.e-9 || In.GatesPassed < PrevPassed || In.GatesMissed < PrevMissed;
		if (bRestart)
		{
			Reset();
			bInit = true;
		}
		else
		{
			const int NewPasses = In.GatesPassed - PrevPassed;
			const bool bMissed = In.GatesMissed > PrevMissed;
			if (bMissed)
			{
				// A missed (or skipped) gate: the combo it ended is the one that was running before this update.
				Push(Make(EGTScorePopKind::GateMiss, In.NowSeconds, 0, false, PrevMultiplier, 1.0, PrevStreak, false));
			}
			else if (PrevStreak >= 1 && (NewPasses == 0 ? In.Streak == 0 : (NewPasses == 1 && In.Streak != PrevStreak + 1)))
			{
				// The streak ended with no missed gate: the radar saw the aircraft (also when a gate was passed in the same frame).
				Push(Make(EGTScorePopKind::ComboLost, In.NowSeconds, 0, false, PrevMultiplier, 1.0, PrevStreak, true));
			}
			if (NewPasses > 0)
			{
				Push(Make(EGTScorePopKind::GatePass, In.NowSeconds, In.LastGatePoints, In.bLastGateBullseye, In.LastGateMultiplier, In.Multiplier, In.Streak, false));
			}
		}
		LastNow = In.NowSeconds;
		PrevPassed = In.GatesPassed;
		PrevMissed = In.GatesMissed;
		PrevStreak = In.Streak;
		PrevMultiplier = In.Multiplier;
		Prune(In.NowSeconds);
	}

	/** The pops still showing at NowSeconds, newest first, with their ages. */
	std::vector<FGTScorePop> Active(double NowSeconds) const
	{
		std::vector<FGTScorePop> Out;
		for (auto It = Pops.rbegin(); It != Pops.rend(); ++It)
		{
			const double Age = NowSeconds - It->Born;
			if (Age < 0.0 || Age > Lifetime(It->Pop.Kind)) { continue; }
			FGTScorePop Pop = It->Pop;
			Pop.AgeSeconds = Age;
			Out.push_back(Pop);
		}
		return Out;
	}

	static double Lifetime(EGTScorePopKind Kind) { return Kind == EGTScorePopKind::GatePass ? PassSeconds : LossSeconds; }

private:
	struct FEntry { FGTScorePop Pop; double Born = 0.0; };

	static FEntry Make(EGTScorePopKind Kind, double Now, int Points, bool bBullseye, double Multiplier, double NextMultiplier, int Streak, bool bBySeen)
	{
		FEntry E;
		E.Pop.Kind = Kind;
		E.Pop.Points = Points;
		E.Pop.bBullseye = bBullseye;
		E.Pop.Multiplier = Multiplier;
		E.Pop.NextMultiplier = NextMultiplier;
		E.Pop.Streak = Streak;
		E.Pop.bBySeen = bBySeen;
		E.Born = Now;
		return E;
	}

	void Push(const FEntry& E)
	{
		Pops.push_back(E);
		while (Pops.size() > MaxPops) { Pops.erase(Pops.begin()); }
	}

	void Prune(double Now)
	{
		Pops.erase(std::remove_if(Pops.begin(), Pops.end(), [Now](const FEntry& E) { return Now - E.Born > Lifetime(E.Pop.Kind); }), Pops.end());
	}

	std::vector<FEntry> Pops;
	bool bInit = false;
	double LastNow = 0.0;
	int PrevPassed = 0;
	int PrevMissed = 0;
	int PrevStreak = 0;
	double PrevMultiplier = 1.0;
};
