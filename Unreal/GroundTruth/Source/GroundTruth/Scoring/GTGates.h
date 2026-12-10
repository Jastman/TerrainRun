#pragma once

// Optional gates on the best line (2026-11-09, SKILL_CONTENT.md 6.3, FLIGHT.md "Gates"). Plain C++, header-only, no Unreal types.
//
// A gate is a sphere-like target: a centre in the flight core's frame (local ENU metres, Z absolute elevation, the same frame as the route and the
// rasters) and a radius (PETREL 18 m). A tick's path segment PASSES a gate when the closest approach of the segment to the centre is within the
// radius (the old project's SegmentPassesGate, ported), so a fast aircraft cannot tunnel through a gate between two ticks. The pass is scored
// with the closest approach over the whole pass (it is held until the aircraft stops closing on the centre), not the rim distance at entry.
//
// Rules (all deterministic, functions of the flown path and the radar's seen flag only):
//  - Gates are OPTIONAL. Missing one never ends a run and never changes the flight; it only costs points. A mission without gates scores as before.
//  - Each gate counts once: a second pass through a passed gate is ignored (no farming).
//  - Order: gates are listed in route order. Passing gate k closes every earlier gate that is still open as MISSED (it was skipped).
//  - A gate is also MISSED when the path crosses its plane (the plane through the centre normal to forward_unit, going forward) outside the
//    radius but within MissWindowRadii radii of the centre: the pilot flew past it.
//  - Points: PassPoints plus up to PrecisionMaxPoints for precision (full within BullseyeFraction of the radius, falling linearly to zero at
//    the rim), times the streak multiplier. The streak counts gates passed in a row; a missed gate or any tick SEEN by the radar resets it
//    ("any exposure resets the streak"). Multiplier = min(MaxMultiplier, 1 + MultiplierPerStreak * gates already in the streak).
// All numbers are DRAFT, data, and illustrative.

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "Flight/GTMath.h"

struct FGTGate
{
	std::string Id;
	/** Along-route position, lateral offset (positive to the right of the route) and height above ground, as authored; informational. */
	double SM = 0.0;
	double OffsetM = 0.0;
	double HeightAglM = 0.0;
	double RadiusM = 18.0;
	/** ARCADE gate size tier (Arcade/GTArcadeGateSize.h): a factor on the points of this gate (a tight gate pays more). 1 (always, outside the arcade) changes nothing. */
	double PointScale = 1.0;
	/** Centre in the flight core's frame (absolute Z). */
	FGTVec3 CentreM;
	/** Unit vector of the intended direction of flight through the gate. */
	FGTVec3 Forward = FGTVec3(0.0, 1.0, 0.0);
};

namespace GTGateConstants
{
	constexpr int PassPoints = 500;
	constexpr int PrecisionMaxPoints = 250;
	constexpr double BullseyeFraction = 0.25;
	constexpr double MultiplierPerStreak = 0.5;
	constexpr double MaxMultiplier = 3.0;
	constexpr double MissWindowRadii = 3.0;
}

/** True when the segment From-To comes within Radius of Centre (closest approach, 3D). OutMissM gets that closest distance. */
inline bool GTSegmentPassesGate(const FGTVec3& From, const FGTVec3& To, const FGTVec3& Centre, double Radius, double* OutMissM = nullptr, double* OutT = nullptr)
{
	const FGTVec3 Segment = To - From;
	const double Length2 = Segment.SizeSquared();
	const double T = Length2 > 1.e-12 ? GT::Clamp((Centre - From).Dot(Segment) / Length2, 0.0, 1.0) : 0.0;
	const double Miss = ((From + Segment * T) - Centre).Size();
	if (OutMissM) { *OutMissM = Miss; }
	if (OutT) { *OutT = T; }
	return Miss <= Radius;
}

/** Precision of a pass, 0..1: 1 within the bullseye, 0 at the rim. */
inline double GTGatePrecision(double MissM, double RadiusM)
{
	if (!(RadiusM > 0.0)) { return 0.0; }
	const double Inner = GTGateConstants::BullseyeFraction * RadiusM;
	if (MissM <= Inner) { return 1.0; }
	return GT::Clamp(1.0 - (MissM - Inner) / std::max(1.e-9, RadiusM - Inner), 0.0, 1.0);
}

enum class EGTGateState : uint8_t { Open, Passed, Missed };

struct FGTGateEvent
{
	int Index = -1;
	bool bPassed = false;          // false: missed
	double TimeSeconds = 0.0;
	double MissM = 0.0;            // closest approach (pass) or the distance at the plane crossing (miss)
	double Precision = 0.0;
	double Multiplier = 1.0;
	int Points = 0;
	bool bBullseye = false;
};

class FGTGateTracker
{
public:
	/** Starts a run over these gates (the tracker keeps only their count; pass the same list to Tick). */
	void Reset(const std::vector<FGTGate>& Gates)
	{
		States.assign(Gates.size(), EGTGateState::Open);
		PendingMissM.assign(Gates.size(), -1.0);
		Passed = Missed = Streak = BestStreak = Bullseyes = LinePoints = 0;
		LinePointsExact = 0.0;
		PrecisionSum = 0.0;
		LastEvent = FGTGateEvent();
		bHasEvent = false;
	}

	int GetTotal() const { return static_cast<int>(States.size()); }
	bool HasGates() const { return !States.empty(); }
	/** First gate that is still open, or -1. */
	int GetNextOpen() const
	{
		for (size_t I = 0; I < States.size(); ++I) { if (States[I] == EGTGateState::Open) { return static_cast<int>(I); } }
		return -1;
	}
	double GetMeanPrecision() const { return Passed > 0 ? PrecisionSum / Passed : 0.0; }
	/** Multiplier the NEXT pass would earn. */
	double GetCurrentMultiplier() const { return std::min(GTGateConstants::MaxMultiplier, 1.0 + GTGateConstants::MultiplierPerStreak * Streak); }
	/** The most recent pass or miss (for the HUD flash); false before the first. */
	bool GetLastEvent(FGTGateEvent& Out) const { if (bHasEvent) { Out = LastEvent; } return bHasEvent; }
	const std::vector<EGTGateState>& GetStates() const { return States; }

	/** One fixed tick: the aircraft moved From to To and ended the tick at TimeSeconds; bSeen is the radar's seen flag at To. */
	void Tick(const std::vector<FGTGate>& Gates, const FGTVec3& From, const FGTVec3& To, double TimeSeconds, bool bSeen)
	{
		if (States.empty() || Gates.size() != States.size()) { return; }
		if (bSeen) { Streak = 0; }
		for (size_t I = 0; I < States.size(); ++I)
		{
			if (States[I] != EGTGateState::Open) { continue; }
			FGTGate Wide;
			const FGTGate* GP = &Gates[I];
			if (RadiusScale != 1.0) { Wide = Gates[I]; Wide.RadiusM *= RadiusScale; GP = &Wide; }
			const FGTGate& G = *GP;
			double Miss = 0.0, T = 0.0;
			const bool bInside = GTSegmentPassesGate(From, To, G.CentreM, G.RadiusM, &Miss, &T);
			if (bInside || PendingMissM[I] >= 0.0)
			{
				// The pass is scored at the closest approach: while the segment's nearest point is its end (still closing on the centre), hold the
				// pass pending; once the nearest point is inside the segment (or the aircraft has left the gate) the closest approach is known.
				const double Best = bInside ? (PendingMissM[I] >= 0.0 ? std::min(PendingMissM[I], Miss) : Miss) : PendingMissM[I];
				if (bInside && T >= 1.0 - 1.e-9) { PendingMissM[I] = Best; continue; }
				PendingMissM[I] = -1.0;
				// Earlier gates still open were skipped.
				for (size_t K = 0; K < I; ++K) { if (States[K] == EGTGateState::Open) { MarkMissed(static_cast<int>(K), TimeSeconds, -1.0); } }
				MarkPassed(G, static_cast<int>(I), TimeSeconds, Best);
				continue;
			}
			// Flew past it: the segment crosses the gate plane forward, outside the radius but near enough to be this gate.
			const double D0 = (From - G.CentreM).Dot(G.Forward);
			const double D1 = (To - G.CentreM).Dot(G.Forward);
			if (D0 < 0.0 && D1 >= 0.0)
			{
				const double At = D0 / (D0 - D1);
				const FGTVec3 Cross = From + (To - From) * At;
				const double Off = (Cross - G.CentreM).Size();
				if (Off > G.RadiusM && Off <= GTGateConstants::MissWindowRadii * G.RadiusM) { MarkMissed(static_cast<int>(I), TimeSeconds, Off); }
			}
		}
	}

	int Passed = 0;
	int Missed = 0;
	int Streak = 0;
	int BestStreak = 0;
	int Bullseyes = 0;
	int LinePoints = 0;
	double LinePointsExact = 0.0;
	double PrecisionSum = 0.0;
	/** ARCADE terrain skim (Arcade/GTArcadeSkim.h): the extra multiplier on the points of a gate passed now, 1 .. 3. The run sets it every tick; 1 (always, outside the arcade) changes nothing. */
	double SkimMultiplier = 1.0;
	/** ARCADE power-up DOUBLE (Arcade/GTArcadePowerUps.h): the extra multiplier on the points of a gate passed now, 1 or 2. The run sets it every tick; 1 changes nothing. */
	double BonusMultiplier = 1.0;
	/** ARCADE power-up WIDE: factor on every gate radius for the pass test and the precision, 1 or 1.5. The run sets it every tick. */
	double RadiusScale = 1.0;
	/** ARCADE power-up CASH: points added straight onto the line score. */
	void AddBonusPoints(int Points)
	{
		if (Points <= 0) { return; }
		LinePointsExact += Points;
		LinePoints = static_cast<int>(std::lround(LinePointsExact));
	}

private:
	void MarkPassed(const FGTGate& G, int Index, double TimeSeconds, double MissM)
	{
		States[static_cast<size_t>(Index)] = EGTGateState::Passed;
		FGTGateEvent E;
		E.Index = Index;
		E.bPassed = true;
		E.TimeSeconds = TimeSeconds;
		E.MissM = MissM;
		E.Precision = GTGatePrecision(MissM, G.RadiusM);
		E.bBullseye = MissM <= GTGateConstants::BullseyeFraction * G.RadiusM;
		E.Multiplier = GetCurrentMultiplier();
		const double Exact = (GTGateConstants::PassPoints + GTGateConstants::PrecisionMaxPoints * E.Precision) * E.Multiplier * SkimMultiplier * BonusMultiplier * G.PointScale;
		E.Points = static_cast<int>(std::lround(Exact));
		LinePointsExact += Exact;
		LinePoints = static_cast<int>(std::lround(LinePointsExact));
		PrecisionSum += E.Precision;
		if (E.bBullseye) { ++Bullseyes; }
		++Passed;
		++Streak;
		BestStreak = std::max(BestStreak, Streak);
		LastEvent = E;
		bHasEvent = true;
	}

	void MarkMissed(int Index, double TimeSeconds, double OffM)
	{
		States[static_cast<size_t>(Index)] = EGTGateState::Missed;
		++Missed;
		Streak = 0;
		FGTGateEvent E;
		E.Index = Index;
		E.bPassed = false;
		E.TimeSeconds = TimeSeconds;
		E.MissM = OffM;
		LastEvent = E;
		bHasEvent = true;
	}

	std::vector<EGTGateState> States;
	/** Closest approach so far of a gate the aircraft is inside of and still closing on (-1: none). */
	std::vector<double> PendingMissM;
	FGTGateEvent LastEvent;
	bool bHasEvent = false;
};

/** The most the line term can pay for N gates (every gate a bullseye in one streak); the grade is measured against it. */
inline int GTMaxLinePoints(int GateCount)
{
	double Sum = 0.0;
	for (int I = 0; I < GateCount; ++I)
	{
		Sum += (GTGateConstants::PassPoints + GTGateConstants::PrecisionMaxPoints) * std::min(GTGateConstants::MaxMultiplier, 1.0 + GTGateConstants::MultiplierPerStreak * I);
	}
	return static_cast<int>(std::lround(Sum));
}
