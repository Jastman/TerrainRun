#pragma once

// Corridor model for canyon missions (WS5, gt-flow; core code, plain C++, header-only). A corridor is OUR data, baked by gt-radar from
// the same ground raster as the radar floor (Docs/GroundTruth/RADAR_FLOOR.md 15.6): a centreline in the mission's local ENU frame and
// per-station half widths and wall heights. Collision, the wall-proximity cues and the soft wall assist are built from it, never from
// streamed meshes and never from Google geometry. A mission without a corridor block runs exactly as before.
//
// Conventions: along the centreline the arc length s grows toward the goal. LEFT and RIGHT are those of someone travelling along the
// centreline. LateralM is positive to the right of the centreline. A wall on a side blocks an aircraft whose height above ground is
// below that wall's height (wall_left_m, wall_right_m, metres above the station's ground).
//
// Cues (docs 15.4), as seconds of travel at the current speed, with hysteresis:
//   Warning at 2.4 s, Alert at 1.2 s, NearMiss at 0.5 s; a level clears when the time rises 25 percent above its threshold and a level
//   is held for at least 0.3 s. A near miss is counted when the aircraft reached the NearMiss level on a side and then got back to 1.5 s
//   from that wall without touching it. A wall contact is counted separately.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

#include "Flight/GTMath.h"
#include "Flight/GTMission.h"

struct FGTCorridorStation
{
	double SM = 0.0;
	double GroundM = 0.0;
	double HalfLeftM = 0.0;
	double HalfRightM = 0.0;
	/** Wall heights above the station's ground. */
	double WallLeftM = 0.0;
	double WallRightM = 0.0;
	double RadiusM = 0.0;     // centreline bend radius (informational)
};

struct FGTCorridorAssistConfig
{
	double WarnSeconds = 2.4;
	double AlertSeconds = 1.2;
	double NearMissSeconds = 0.5;
	/** Contact response: the velocity component into the wall comes back at this fraction, and the speed loses this fraction. */
	double Restitution = 0.3;
	double SpeedLoss = 0.15;
};

class FGTCorridor
{
public:
	struct FQuery
	{
		bool bValid = false;
		double SM = 0.0;
		/** Positive to the right of the centreline. */
		double LateralM = 0.0;
		double ProjectionE = 0.0, ProjectionN = 0.0;
		double TangentE = 0.0, TangentN = 1.0;
		double GroundM = 0.0;
		double HalfLeftM = 0.0, HalfRightM = 0.0, WallLeftM = 0.0, WallRightM = 0.0;
		/** Distance from the aircraft to the left and right wall (negative when past it). */
		double LeftClearanceM = 0.0, RightClearanceM = 0.0;
		/** Right-hand unit normal of the centreline (the direction of positive lateral offset). */
		double RightE() const { return TangentN; }
		double RightN() const { return -TangentE; }
		double WidthM() const { return HalfLeftM + HalfRightM; }
		/** Lateral offset from the middle of the lane (between the walls), positive to the right. */
		double LaneOffsetM() const { return LateralM - 0.5 * (HalfRightM - HalfLeftM); }
	};

	FGTCorridorAssistConfig Assist;
	double AglRefM = 0.0;

	bool IsValid() const { return bValid; }
	double GetLengthM() const { return Arc.empty() ? 0.0 : Arc.back(); }
	const std::vector<FGTRoutePoint>& GetCentreline() const { return Centreline; }
	const std::vector<FGTCorridorStation>& GetStations() const { return Stations; }

	/** Builds the corridor; false with Error on bad data. Stations are sorted by arc length. */
	bool Build(const std::vector<FGTRoutePoint>& InCentreline, std::vector<FGTCorridorStation> InStations, std::string& Error)
	{
		bValid = false;
		Error.clear();
		if (InCentreline.size() < 2) { Error = "corridor centreline needs at least two points"; return false; }
		if (InStations.size() < 2) { Error = "corridor needs at least two stations"; return false; }
		std::sort(InStations.begin(), InStations.end(), [](const FGTCorridorStation& A, const FGTCorridorStation& B) { return A.SM < B.SM; });
		for (const FGTCorridorStation& S : InStations)
		{
			if (!std::isfinite(S.SM) || !std::isfinite(S.GroundM) || !std::isfinite(S.HalfLeftM) || !std::isfinite(S.HalfRightM) || !std::isfinite(S.WallLeftM) || !std::isfinite(S.WallRightM) ||
				!(S.HalfLeftM > 0.0) || !(S.HalfRightM > 0.0) || S.WallLeftM < 0.0 || S.WallRightM < 0.0)
			{
				Error = "a corridor station has a non-finite value, a half width that is not positive, or a negative wall height";
				return false;
			}
		}
		for (size_t I = 1; I < InStations.size(); ++I)
		{
			if (!(InStations[I].SM > InStations[I - 1].SM)) { Error = "corridor stations must have strictly increasing s_m"; return false; }
		}
		Centreline = InCentreline;
		Arc.assign(1, 0.0);
		for (size_t I = 1; I < Centreline.size(); ++I)
		{
			const double L = std::hypot(Centreline[I].EastM - Centreline[I - 1].EastM, Centreline[I].NorthM - Centreline[I - 1].NorthM);
			if (!std::isfinite(L)) { Error = "corridor centreline has a non-finite point"; return false; }
			Arc.push_back(Arc.back() + L);
		}
		if (!(Arc.back() > 1.0)) { Error = "corridor centreline is shorter than 1 m"; return false; }
		Stations = std::move(InStations);
		bValid = true;
		return true;
	}

	/** Interpolated station at arc length S (clamped to the first and last). */
	FGTCorridorStation StationAt(double S) const
	{
		if (Stations.empty()) { return FGTCorridorStation(); }
		if (S <= Stations.front().SM) { return Stations.front(); }
		if (S >= Stations.back().SM) { return Stations.back(); }
		size_t Hi = 1;
		while (Hi < Stations.size() && Stations[Hi].SM < S) { ++Hi; }
		const FGTCorridorStation &A = Stations[Hi - 1], &B = Stations[Hi];
		const double T = (S - A.SM) / (B.SM - A.SM);
		FGTCorridorStation R;
		R.SM = S;
		R.GroundM = GT::Lerp(A.GroundM, B.GroundM, T);
		R.HalfLeftM = GT::Lerp(A.HalfLeftM, B.HalfLeftM, T);
		R.HalfRightM = GT::Lerp(A.HalfRightM, B.HalfRightM, T);
		R.WallLeftM = GT::Lerp(A.WallLeftM, B.WallLeftM, T);
		R.WallRightM = GT::Lerp(A.WallRightM, B.WallRightM, T);
		R.RadiusM = GT::Lerp(A.RadiusM, B.RadiusM, T);
		return R;
	}

	/** Projects a position onto the centreline and reads the clearances there. */
	FQuery Query(double East, double North) const
	{
		FQuery Q;
		if (!bValid) { return Q; }
		double BestD2 = std::numeric_limits<double>::max();
		size_t BestSeg = 0;
		double BestT = 0.0;
		for (size_t I = 0; I + 1 < Centreline.size(); ++I)
		{
			const double Ax = Centreline[I].EastM, Ay = Centreline[I].NorthM;
			const double Dx = Centreline[I + 1].EastM - Ax, Dy = Centreline[I + 1].NorthM - Ay;
			const double L2 = Dx * Dx + Dy * Dy;
			const double T = L2 > 1.e-12 ? GT::Clamp(((East - Ax) * Dx + (North - Ay) * Dy) / L2, 0.0, 1.0) : 0.0;
			const double Px = Ax + Dx * T - East, Py = Ay + Dy * T - North;
			const double D2 = Px * Px + Py * Py;
			if (D2 < BestD2) { BestD2 = D2; BestSeg = I; BestT = T; }
		}
		const FGTRoutePoint &A = Centreline[BestSeg], &B = Centreline[BestSeg + 1];
		const double Dx = B.EastM - A.EastM, Dy = B.NorthM - A.NorthM;
		const double L = std::hypot(Dx, Dy);
		Q.TangentE = L > 1.e-9 ? Dx / L : 0.0;
		Q.TangentN = L > 1.e-9 ? Dy / L : 1.0;
		Q.ProjectionE = A.EastM + Dx * BestT;
		Q.ProjectionN = A.NorthM + Dy * BestT;
		Q.SM = Arc[BestSeg] + L * BestT;
		Q.LateralM = (East - Q.ProjectionE) * Q.RightE() + (North - Q.ProjectionN) * Q.RightN();
		const FGTCorridorStation S = StationAt(Q.SM);
		Q.GroundM = S.GroundM;
		Q.HalfLeftM = S.HalfLeftM; Q.HalfRightM = S.HalfRightM;
		Q.WallLeftM = S.WallLeftM; Q.WallRightM = S.WallRightM;
		Q.LeftClearanceM = Q.HalfLeftM + Q.LateralM;
		Q.RightClearanceM = Q.HalfRightM - Q.LateralM;
		Q.bValid = true;
		return Q;
	}

	/** True when the left (right) wall stands in the aircraft's way at this height: its height above the ground exceeds the aircraft's. */
	static bool LeftBlocks(const FQuery& Q, double AltitudeM) { return AltitudeM - Q.GroundM < Q.WallLeftM; }
	static bool RightBlocks(const FQuery& Q, double AltitudeM) { return AltitudeM - Q.GroundM < Q.WallRightM; }

	/**
	 * Seconds until the aircraft reaches a wall at its current lateral speed (infinity when it is not closing on a blocking wall).
	 * VelE and VelN are the aircraft's horizontal velocity.
	 */
	static double TimeToWallSeconds(const FQuery& Q, double AltitudeM, double VelE, double VelN)
	{
		const double Inf = std::numeric_limits<double>::infinity();
		if (!Q.bValid) { return Inf; }
		const double LateralSpeed = VelE * Q.RightE() + VelN * Q.RightN();    // positive toward the right wall
		double T = Inf;
		if (LateralSpeed > 1.e-6 && RightBlocks(Q, AltitudeM)) { T = std::min(T, std::max(0.0, Q.RightClearanceM) / LateralSpeed); }
		if (LateralSpeed < -1.e-6 && LeftBlocks(Q, AltitudeM)) { T = std::min(T, std::max(0.0, Q.LeftClearanceM) / -LateralSpeed); }
		return T;
	}

private:
	bool bValid = false;
	std::vector<FGTRoutePoint> Centreline;
	std::vector<double> Arc;
	std::vector<FGTCorridorStation> Stations;
};

// ---------------------------------------------------------------------------------------------------------------------
// Wall contact
// ---------------------------------------------------------------------------------------------------------------------

struct FGTWallContact
{
	bool bContact = false;
	int Side = 0;                      // -1 left wall, +1 right wall
	double NormalE = 0.0, NormalN = 0.0;   // unit normal pointing back into the corridor
	double PenetrationM = 0.0;         // how far inside the contact radius the aircraft is
};

/** A contact when the aircraft's centre is within ContactRadiusM of a wall that blocks at its height. */
inline FGTWallContact GTDetectWallContact(const FGTCorridor::FQuery& Q, double AltitudeM, double ContactRadiusM)
{
	FGTWallContact C;
	if (!Q.bValid) { return C; }
	const bool bRight = FGTCorridor::RightBlocks(Q, AltitudeM) && Q.RightClearanceM < ContactRadiusM;
	const bool bLeft = FGTCorridor::LeftBlocks(Q, AltitudeM) && Q.LeftClearanceM < ContactRadiusM;
	if (!bRight && !bLeft) { return C; }
	C.bContact = true;
	const bool bUseRight = bRight && (!bLeft || Q.RightClearanceM <= Q.LeftClearanceM);
	if (bUseRight) { C.Side = 1; C.NormalE = -Q.RightE(); C.NormalN = -Q.RightN(); C.PenetrationM = ContactRadiusM - Q.RightClearanceM; }
	else { C.Side = -1; C.NormalE = Q.RightE(); C.NormalN = Q.RightN(); C.PenetrationM = ContactRadiusM - Q.LeftClearanceM; }
	return C;
}

// ---------------------------------------------------------------------------------------------------------------------
// Cue levels
// ---------------------------------------------------------------------------------------------------------------------

enum class EGTWallCue : uint8_t { None = 0, Warning = 1, Alert = 2, NearMiss = 3 };

inline const char* GTWallCueName(EGTWallCue C)
{
	switch (C)
	{
	case EGTWallCue::None: return "None";
	case EGTWallCue::Warning: return "Warning";
	case EGTWallCue::Alert: return "Alert";
	case EGTWallCue::NearMiss: return "NearMiss";
	}
	return "?";
}

struct FGTWallCueState
{
	bool bValid = false;
	EGTWallCue Left = EGTWallCue::None;
	EGTWallCue Right = EGTWallCue::None;
	EGTWallCue Worst = EGTWallCue::None;
	/** Clearance to each wall in metres, and in seconds of travel at the current speed; both are infinite for a wall that does not block at this height. */
	double LeftClearanceM = std::numeric_limits<double>::infinity();
	double RightClearanceM = std::numeric_limits<double>::infinity();
	double LeftSeconds = std::numeric_limits<double>::infinity();
	double RightSeconds = std::numeric_limits<double>::infinity();
	/** Seconds to a wall at the current LATERAL speed (infinity when not closing). */
	double TimeToWallSeconds = std::numeric_limits<double>::infinity();
	int NearMisses = 0;
	int WallContacts = 0;
	double WidthM = 0.0;
};

class FGTWallCueTracker
{
public:
	FGTCorridorAssistConfig Config;
	/** Speed used to turn metres into seconds when the aircraft is slow (a hovering multirotor): a wall 5 m away is 0.8 s at 6 m/s. */
	double MinSpeedForCuesMps = 6.0;
	double ClearRatio = 1.25;
	double HoldSeconds = 0.3;
	double NearMissClearSeconds = 1.5;

	void Reset()
	{
		State = FGTWallCueState();
		for (int I = 0; I < 2; ++I) { Hold[I] = 0.0; bNearMissPending[I] = false; Level[I] = EGTWallCue::None; }
	}

	/** One tick. SpeedMps is the horizontal speed; contact is true on a tick with a wall contact. */
	const FGTWallCueState& Update(double Dt, const FGTCorridor::FQuery& Q, double AltitudeM, double VelE, double VelN, bool bContact, int ContactSide = 0)
	{
		State.bValid = Q.bValid;
		if (!Q.bValid) { return State; }
		const double Inf = std::numeric_limits<double>::infinity();
		const double Speed = std::max(std::hypot(VelE, VelN), MinSpeedForCuesMps);
		State.WidthM = Q.WidthM();
		State.LeftClearanceM = FGTCorridor::LeftBlocks(Q, AltitudeM) ? Q.LeftClearanceM : Inf;
		State.RightClearanceM = FGTCorridor::RightBlocks(Q, AltitudeM) ? Q.RightClearanceM : Inf;
		State.LeftSeconds = State.LeftClearanceM / Speed;
		State.RightSeconds = State.RightClearanceM / Speed;
		State.TimeToWallSeconds = FGTCorridor::TimeToWallSeconds(Q, AltitudeM, VelE, VelN);
		const double Seconds[2] = {State.LeftSeconds, State.RightSeconds};
		for (int Side = 0; Side < 2; ++Side)
		{
			Hold[Side] += Dt;
			const EGTWallCue Wanted = LevelFor(Seconds[Side]);
			if (Wanted > Level[Side])
			{
				Level[Side] = Wanted;                    // escalate at once
				Hold[Side] = 0.0;
				if (Wanted == EGTWallCue::NearMiss) { bNearMissPending[Side] = true; }
			}
			else if (Wanted < Level[Side] && Hold[Side] >= HoldSeconds)
			{
				// De-escalate one level at a time, only when the time is clear of the current level's threshold by the hysteresis ratio.
				if (Seconds[Side] > Threshold(Level[Side]) * ClearRatio) { Level[Side] = static_cast<EGTWallCue>(static_cast<int>(Level[Side]) - 1); Hold[Side] = 0.0; }
			}
			if (bNearMissPending[Side] && Seconds[Side] >= NearMissClearSeconds)
			{
				bNearMissPending[Side] = false;
				++State.NearMisses;                      // reached the near-miss level and got back out without touching
			}
		}
		if (bContact)
		{
			++State.WallContacts;
			const int Side = ContactSide < 0 ? 0 : 1;   // ContactSide -1 is the left wall
			bNearMissPending[Side] = false;
			bNearMissPending[1 - Side] = false;
			Level[Side] = EGTWallCue::NearMiss;
			Hold[Side] = 0.0;
		}
		State.Left = Level[0];
		State.Right = Level[1];
		State.Worst = std::max(Level[0], Level[1]);
		return State;
	}

	const FGTWallCueState& GetState() const { return State; }

private:
	double Threshold(EGTWallCue C) const
	{
		switch (C)
		{
		case EGTWallCue::Warning: return Config.WarnSeconds;
		case EGTWallCue::Alert: return Config.AlertSeconds;
		case EGTWallCue::NearMiss: return Config.NearMissSeconds;
		case EGTWallCue::None: break;
		}
		return std::numeric_limits<double>::infinity();
	}
	EGTWallCue LevelFor(double Seconds) const
	{
		if (Seconds <= Config.NearMissSeconds) { return EGTWallCue::NearMiss; }
		if (Seconds <= Config.AlertSeconds) { return EGTWallCue::Alert; }
		if (Seconds <= Config.WarnSeconds) { return EGTWallCue::Warning; }
		return EGTWallCue::None;
	}

	FGTWallCueState State;
	EGTWallCue Level[2] = {EGTWallCue::None, EGTWallCue::None};
	double Hold[2] = {0.0, 0.0};
	bool bNearMissPending[2] = {false, false};
};

// ---------------------------------------------------------------------------------------------------------------------
// Statistics and the "close and hidden" score term
// ---------------------------------------------------------------------------------------------------------------------

/**
 * "Close and hidden" (docs 15.4): seconds spent within CloseSeconds (1.6 s) of travel from a blocking wall while the radar margin says
 * HIDDEN, paid per second, with a streak multiplier. The streak grows while the aircraft stays close, hidden and not building a lock; it
 * resets on any lock build-up (seen, or a non-zero lock timer) and on a wall contact (a contact removes the streak, never the run), and
 * a gap of more than 0.5 s away from the wall also ends it. This pays the choice a corridor creates: hug the wall below the radar
 * ceiling instead of climbing out. DRAFT numbers, display only (the ranking stays completion, then exposure, then time):
 *   100 points per second, times a multiplier of 1.0 plus 0.5 per full 2 s of streak up to 3.0, capped at 3000 points in total.
 */
namespace GTCloseHiddenConstants
{
	constexpr double CloseSeconds = 1.6;
	constexpr double PointsPerSecond = 100.0;
	constexpr double StreakStepSeconds = 2.0;
	constexpr double MultiplierPerStep = 0.5;
	constexpr double MaxMultiplier = 3.0;
	constexpr int MaxPoints = 3000;
	constexpr double GapSeconds = 0.5;
}

struct FGTCorridorStats
{
	double WarningSeconds = 0.0;     // time with the worst cue at Warning or above
	double AlertSeconds = 0.0;       // Alert or above
	double NearMissSeconds = 0.0;
	int NearMisses = 0;
	int WallContacts = 0;
	double MinClearanceM = std::numeric_limits<double>::infinity();
	double CloseHiddenSeconds = 0.0;
	double StreakSeconds = 0.0;
	double BestStreakSeconds = 0.0;
	int ClosePoints = 0;

	double GapTimer = 0.0;
	double PointsExact = 0.0;

	void Tick(double Dt, const FGTWallCueState& Cues, bool bHidden, bool bLockBuilding, bool bContact)
	{
		if (!Cues.bValid) { return; }
		if (Cues.Worst >= EGTWallCue::Warning) { WarningSeconds += Dt; }
		if (Cues.Worst >= EGTWallCue::Alert) { AlertSeconds += Dt; }
		if (Cues.Worst == EGTWallCue::NearMiss) { NearMissSeconds += Dt; }
		NearMisses = Cues.NearMisses;
		WallContacts = Cues.WallContacts;
		MinClearanceM = std::min(MinClearanceM, std::min(Cues.LeftClearanceM, Cues.RightClearanceM));
		const double Nearest = std::min(Cues.LeftSeconds, Cues.RightSeconds);
		const bool bClose = Nearest <= GTCloseHiddenConstants::CloseSeconds;
		if (bContact || bLockBuilding) { StreakSeconds = 0.0; GapTimer = 0.0; return; }
		if (bClose && bHidden)
		{
			GapTimer = 0.0;
			CloseHiddenSeconds += Dt;
			StreakSeconds += Dt;
			BestStreakSeconds = std::max(BestStreakSeconds, StreakSeconds);
			const double Multiplier = std::min(GTCloseHiddenConstants::MaxMultiplier, 1.0 + GTCloseHiddenConstants::MultiplierPerStep * std::floor(StreakSeconds / GTCloseHiddenConstants::StreakStepSeconds));
			PointsExact = std::min(static_cast<double>(GTCloseHiddenConstants::MaxPoints), PointsExact + GTCloseHiddenConstants::PointsPerSecond * Multiplier * Dt);
			ClosePoints = static_cast<int>(PointsExact);
		}
		else
		{
			GapTimer += Dt;
			if (GapTimer > GTCloseHiddenConstants::GapSeconds) { StreakSeconds = 0.0; }
		}
	}
};

// Track flag bits for the cue levels (FGTTrackSample::Flags is a byte; bits 0 to 3 are Seen, FloorKnown, Locked, Contact).
namespace GTTrackWallFlags
{
	constexpr uint8_t Warning = 1 << 4;
	constexpr uint8_t Alert = 1 << 5;
	constexpr uint8_t NearMiss = 1 << 6;
	constexpr uint8_t WallContact = 1 << 7;
}
