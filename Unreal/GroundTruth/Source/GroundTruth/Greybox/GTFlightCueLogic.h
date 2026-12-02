#pragma once

// Flight cues (2026-11-10, gt-hud): the plain-C++ rules behind the radar warning, the lock timer, the "how to get out" advice, the gate pips, the
// next-gate rule and the gate-pass burst. Header only, no Unreal types, so the HUD (UI/GTUILogic), the world actors (GTRadarCueActor,
// GTGateRingsActor), the flow director's snapshot fill and the tests all use the same numbers. Everything about the radar is fictional and
// illustrative: the floor is a synthetic surface and these rules only describe it.
//
// Sign convention (as everywhere): HiddenMarginM is floor minus aircraft, POSITIVE MEANS HIDDEN. Seen is the negative side.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "Flight/GTQueries.h"

namespace GTCue
{
	// ---- radar lock state -----------------------------------------------------------------------------------------------------
	/** Clear: hidden and the lock timer is empty. Seen: above the floor, the timer is rising. Fading: hidden again but the timer has not emptied.
	 *  Locked: the timer reached its limit (the run ends). */
	enum class ELockState : uint8_t { Clear, Seen, Fading, Locked };

	inline ELockState LockStateOf(bool bFloorKnown, bool bSeen, double TimerSeconds, double LimitSeconds, bool bLatched)
	{
		if (bLatched || (LimitSeconds > 0.0 && TimerSeconds >= LimitSeconds - 1.e-9)) { return ELockState::Locked; }
		if (bFloorKnown && bSeen) { return ELockState::Seen; }
		if (TimerSeconds > 0.05) { return ELockState::Fading; }
		return ELockState::Clear;
	}

	/** Lock timer as 0..1 of its limit (the ring's fill). A non-positive limit gives 0. */
	inline double LockFraction(double TimerSeconds, double LimitSeconds)
	{
		if (!(LimitSeconds > 0.0) || !(TimerSeconds > 0.0)) { return 0.0; }
		return std::min(1.0, TimerSeconds / LimitSeconds);
	}

	/** Seconds left until the lock completes if the aircraft stays seen (the number inside the ring). */
	inline double LockRemainingSeconds(double TimerSeconds, double LimitSeconds)
	{
		if (!(LimitSeconds > 0.0)) { return 0.0; }
		return std::max(0.0, LimitSeconds - std::max(0.0, TimerSeconds));
	}

	// ---- how to get out -------------------------------------------------------------------------------------------------------
	/** Metres to descend to be hidden: the margin the aircraft is above the floor plus a small cushion, rounded up. 0 when hidden or no floor. */
	inline int DescendNeededM(bool bFloorKnown, double HiddenMarginM, double CushionM = 2.0)
	{
		if (!bFloorKnown || !(HiddenMarginM < 0.0)) { return 0; }
		return static_cast<int>(std::ceil(-HiddenMarginM + CushionM));
	}

	/** Cover ahead: how far along the heading the aircraft, holding this altitude, would first be hidden (the floor rises above it). */
	struct FCoverAhead
	{
		bool bFound = false;
		double DistanceM = 0.0;
	};

	inline FCoverAhead FindCoverAhead(const IGTFloorQuery& Floor, double EastM, double NorthM, double AltitudeM, double HeadingRadians,
		double MaxRangeM = 600.0, double StepM = 20.0, double CushionM = 1.0)
	{
		FCoverAhead Out;
		if (!(StepM > 0.0)) { return Out; }
		const double SinH = std::sin(HeadingRadians), CosH = std::cos(HeadingRadians);
		for (double D = StepM; D <= MaxRangeM + 1.e-9; D += StepM)
		{
			double FloorM = 0.0;
			if (!Floor.GetFloorHeightM(EastM + SinH * D, NorthM + CosH * D, FloorM)) { break; }
			if (FloorM >= AltitudeM + CushionM) { Out.bFound = true; Out.DistanceM = D; return Out; }
		}
		return Out;
	}

	/** The compact warning's words. Title is the red heading, Action the big line, Sub the small line under it. Empty Title means draw nothing. */
	struct FRadarWarning
	{
		std::string Title;
		std::string Action;
		std::string Sub;
		bool bSeen = false;
		bool bCanDescend = true;
		int DescendM = 0;
	};

	/** MinAglM: the height the ground guard keeps (descending below it is not possible; 0 when unknown). CoverDistanceM is rounded to 10 m in the words. */
	inline FRadarWarning BuildRadarWarning(bool bFloorKnown, bool bSeen, double HiddenMarginM, bool bAglKnown, double AglM, double MinAglM,
		bool bCoverAhead, double CoverAheadM, double LockTimerSeconds, double LockLimitSeconds, bool bLatched)
	{
		FRadarWarning W;
		const ELockState State = LockStateOf(bFloorKnown, bSeen, LockTimerSeconds, LockLimitSeconds, bLatched);
		if (State == ELockState::Clear) { return W; }
		if (State == ELockState::Locked) { W.Title = "RADAR LOCK"; W.bSeen = bSeen; return W; }
		if (State == ELockState::Fading)
		{
			W.Title = "LOCK FADING";
			W.Action = "STAY HIDDEN";
			return W;
		}
		W.bSeen = true;
		W.Title = "SEEN BY RADAR";
		W.DescendM = DescendNeededM(bFloorKnown, HiddenMarginM);
		W.bCanDescend = !bAglKnown || (AglM - static_cast<double>(W.DescendM)) >= MinAglM;
		const int CoverM = static_cast<int>(std::lround(CoverAheadM / 10.0)) * 10;
		const std::string CoverText = std::to_string(std::max(10, CoverM)) + " M";
		if (W.bCanDescend)
		{
			W.Action = "DESCEND " + std::to_string(W.DescendM) + " M";
			W.Sub = bCoverAhead ? "OR COVER IN " + CoverText : "TO BREAK LOCK";
		}
		else
		{
			W.Action = bCoverAhead ? "FLY FOR COVER" : "TURN AWAY";
			W.Sub = bCoverAhead ? "COVER IN " + CoverText : "TOO LOW TO DESCEND";
		}
		return W;
	}

	/** Bearing of a point from the aircraft relative to its heading, degrees in -180..180 (0 straight ahead, +90 to the right). */
	inline double RelativeBearingDegrees(double HeadingDegrees, double FromEastM, double FromNorthM, double ToEastM, double ToNorthM)
	{
		const double Dx = ToEastM - FromEastM, Dy = ToNorthM - FromNorthM;
		if (std::fabs(Dx) < 1.e-9 && std::fabs(Dy) < 1.e-9) { return 0.0; }
		const double Absolute = std::atan2(Dx, Dy) * 180.0 / 3.14159265358979323846;
		double Rel = std::fmod(Absolute - HeadingDegrees, 360.0);
		if (Rel > 180.0) { Rel -= 360.0; }
		if (Rel < -180.0) { Rel += 360.0; }
		return Rel;
	}

	// ---- gates: pips, next gate, streak tiers, burst -----------------------------------------------------------------------------
	/** Gate state codes carried by the snapshot (FGTLiveFlight::GateStates). */
	inline constexpr uint8_t kGateOpen = 0;
	inline constexpr uint8_t kGatePassed = 1;
	inline constexpr uint8_t kGateMissed = 2;

	enum class EPip : uint8_t { Upcoming, Current, Passed, Missed };

	/** The first open gate (the next one to fly), or -1. */
	inline int NextOpenGate(const std::vector<uint8_t>& States)
	{
		for (size_t I = 0; I < States.size(); ++I) { if (States[I] == kGateOpen) { return static_cast<int>(I); } }
		return -1;
	}

	/** The open gate after the next one (the dim hint), or -1. */
	inline int HintGate(const std::vector<uint8_t>& States)
	{
		bool bSkippedNext = false;
		for (size_t I = 0; I < States.size(); ++I)
		{
			if (States[I] != kGateOpen) { continue; }
			if (!bSkippedNext) { bSkippedNext = true; continue; }
			return static_cast<int>(I);
		}
		return -1;
	}

	/** One pip per gate: passed ones filled, the next one highlighted, later ones hollow, missed ones marked. */
	inline std::vector<EPip> GatePips(const std::vector<uint8_t>& States)
	{
		std::vector<EPip> Out(States.size(), EPip::Upcoming);
		const int Next = NextOpenGate(States);
		for (size_t I = 0; I < States.size(); ++I)
		{
			if (States[I] == kGatePassed) { Out[I] = EPip::Passed; }
			else if (States[I] == kGateMissed) { Out[I] = EPip::Missed; }
			else if (static_cast<int>(I) == Next) { Out[I] = EPip::Current; }
		}
		return Out;
	}

	/** Streak tier from the number of gates passed in a row: 0 below two, 1 at 2, 2 at 3 and 4, 3 at 5 or more (the steps are x2, x3, x5). */
	inline int StreakTier(int Streak)
	{
		if (Streak >= 5) { return 3; }
		if (Streak >= 3) { return 2; }
		if (Streak >= 2) { return 1; }
		return 0;
	}

	/** Streak count at which a tier starts (0, 2, 3, 5). */
	inline int StreakTierStart(int Tier)
	{
		static const int Starts[4] = {0, 2, 3, 5};
		return Starts[std::max(0, std::min(3, Tier))];
	}

	struct FRgb
	{
		float R = 1.0f, G = 1.0f, B = 1.0f;
	};

	/** The colour of the NEXT ring by the streak tier: amber, then brighter gold, then pale gold, then near white (linear). */
	inline FRgb NextRingColour(int Tier)
	{
		// 2026-11-29 (Jake: the rings wash out the view): the streak tiers stay amber to gold and never go near white (tier 3 was 1.0, 0.95, 0.75, a cream that read as a white haze).
		static const FRgb Table[4] = {{1.0f, 0.55f, 0.05f}, {1.0f, 0.68f, 0.12f}, {1.0f, 0.78f, 0.22f}, {1.0f, 0.86f, 0.34f}};
		return Table[std::max(0, std::min(3, Tier))];
	}

	// ---- finale lead-in (2026-12-02, Jake: players were surprised by the 4-input scan after the last gate) ------------------------
	// The last two gates shift toward the finale's green and the last gate carries four pips that light as you close on it, so "something different is next" is
	// in the picture before it starts. Nothing here says WHAT to press.

	/** The finale's green (linear), the same as the scan portal and the dome. */
	inline FRgb FinaleGreen() { return FRgb{0.20f, 1.0f, 0.65f}; }

	/** How far a gate's colour is blended toward the finale green: 0 for every gate but the last two, 0.25 for the second to last, 0.55 for the last. */
	inline float FinaleGreenBlend(int GateIndex, int GateCount)
	{
		if (GateCount < 2 || GateIndex < 0 || GateIndex >= GateCount) { return 0.0f; }
		const int FromEnd = GateCount - 1 - GateIndex;
		return FromEnd == 0 ? 0.55f : (FromEnd == 1 ? 0.25f : 0.0f);
	}

	/** A colour moved Blend (0..1) of the way toward the finale green. */
	inline FRgb BlendTowardFinaleGreen(const FRgb& C, float Blend)
	{
		const float T = std::max(0.0f, std::min(1.0f, Blend));
		const FRgb G = FinaleGreen();
		return FRgb{C.R + (G.R - C.R) * T, C.G + (G.G - C.G) * T, C.B + (G.B - C.B) * T};
	}

	inline constexpr int kFinalGatePips = 4;

	/** How many of the last gate's four pips are lit at this distance (metres from the gate's centre) for a gate of this radius: none beyond 6.5 radii, one more
	 *  each 1.5 radii closer, all four inside 2 radii. Always 0..4 and never fewer when closer. */
	inline int FinalGatePipsLit(double DistanceM, double GateRadiusM)
	{
		if (!(GateRadiusM > 0.0) || !(DistanceM >= 0.0)) { return 0; }
		const double Rel = DistanceM / GateRadiusM;
		int Lit = 0;
		for (int K = 0; K < kFinalGatePips; ++K) { if (Rel <= 6.5 - 1.5 * static_cast<double>(K)) { ++Lit; } }
		return Lit;
	}

	/** True while the visitor is on the last stretch to the finale: with gates, the next open gate is the last one (or none is open); without gates, the relay is within
	 *  400 m. Never when the clock is stopped or the aircraft crashed, and never while the relay is farther than 2.5 km (a long approach is not a stand-by yet).
	 *  The HUD turns this into "STANDBY TO ACQUIRE" and the radio line. */
	inline bool AcquireStandby(bool bGates, int GatesTotal, int NextGateIndex, double DistanceToGoalM, bool bClockRunning, bool bCrashed)
	{
		if (!bClockRunning || bCrashed) { return false; }
		if (DistanceToGoalM > 2500.0) { return false; }
		if (bGates && GatesTotal > 0) { return NextGateIndex < 0 || NextGateIndex >= GatesTotal - 1; }
		return DistanceToGoalM > 0.0 && DistanceToGoalM <= 400.0;
	}

	/** Colour of a burst ring: cyan at tier 0, white-cyan, gold, then white-gold. */
	inline FRgb BurstColour(int Tier)
	{
		static const FRgb Table[4] = {{0.10f, 0.85f, 0.95f}, {0.55f, 0.95f, 1.0f}, {1.0f, 0.80f, 0.30f}, {1.0f, 0.97f, 0.85f}};
		return Table[std::max(0, std::min(3, Tier))];
	}

	/** Expanding rings in a burst: one at tier 0, then 2, 3 and 4. */
	inline int BurstRingCount(int Tier) { return 1 + std::max(0, std::min(3, Tier)); }
	/** Brightness multiplier of a burst (1 at tier 0, up to 2.5). */
	inline float BurstIntensity(int Tier) { return 1.0f + 0.5f * static_cast<float>(std::max(0, std::min(3, Tier))); }
	inline constexpr double kBurstSeconds = 0.9;

	struct FBurstFrame
	{
		float RadiusScale = 0.2f;   // times the gate radius: the ring starts small around the aircraft and opens to about 1.2 radii
		float Alpha = 0.0f;         // 0 before the ring starts and after it ends
	};

	/** One expanding ring of the burst at Age seconds after the pass; ring K starts K * 0.09 s later. The burst is centred where the aircraft passed (the chase camera is
	 *  only a few tens of metres behind, so a ring at the full gate radius would sit off the edges of the picture): it opens from 0.2 to 1.2 gate radii. */
	inline FBurstFrame BurstFrame(double AgeSeconds, int RingIndex)
	{
		FBurstFrame F;
		const double T = (AgeSeconds - 0.09 * RingIndex) / kBurstSeconds;
		if (!(T >= 0.0) || T >= 1.0) { return F; }
		const double Ease = 1.0 - (1.0 - T) * (1.0 - T) * (1.0 - T);      // fast out, slow settle
		F.RadiusScale = static_cast<float>(0.2 + 1.0 * Ease);
		F.Alpha = static_cast<float>((1.0 - T) * (1.0 - T));
		return F;
	}

	/** How much of a passed gate shows from the camera's view: 0 while it is in front of the camera, rising to 1 when it is clearly behind
	 *  (LookBackDot = dot of the camera's forward vector with the unit direction to the gate: negative behind), and 0 beyond FadeDistanceM. */
	inline float LookBackAlpha(double LookBackDot, double DistanceM, double FadeStartM = 250.0, double FadeEndM = 700.0)
	{
		const double Back = std::max(0.0, std::min(1.0, (-0.05 - LookBackDot) / 0.45));
		const double Smooth = Back * Back * (3.0 - 2.0 * Back);
		double Far = 1.0;
		if (DistanceM > FadeStartM) { Far = std::max(0.0, 1.0 - (DistanceM - FadeStartM) / std::max(1.0, FadeEndM - FadeStartM)); }
		return static_cast<float>(Smooth * Far);
	}

	/** The alpha a gate ring is drawn with in flight. rank: 0 the next open gate, 1 the open gate after it (dim hint), larger: not drawn.
	 *  Passed gates use the look-back alpha (at most 0.55) and a short afterglow of the pass; missed gates are not drawn. */
	inline float GateAlpha(uint8_t State, int OpenRank, float LookBack, double SecondsSincePass)
	{
		if (State == kGateMissed) { return 0.0f; }
		if (State == kGatePassed)
		{
			const double Glow = SecondsSincePass >= 0.0 && SecondsSincePass < 1.2 ? 1.0 - SecondsSincePass / 1.2 : 0.0;
			return std::max(0.55f * LookBack, static_cast<float>(0.8 * Glow));
		}
		if (OpenRank == 0) { return 1.0f; }
		if (OpenRank == 1) { return 0.30f; }
		return 0.0f;
	}

	// ---- the local radar-floor patch --------------------------------------------------------------------------------------------
	/** Opacity of a patch vertex: it fades with the horizontal distance from the aircraft (full inside InnerM, zero at OuterM) and with the height
	 *  gap between the aircraft and the floor there (full within NearM, zero at FarM), so the surface only shows close to the aircraft. */
	inline float PatchAlpha(double HorizontalM, double HeightGapM, double InnerM = 60.0, double OuterM = 260.0, double NearM = 45.0, double FarM = 160.0)
	{
		const auto Smooth = [](double T) { T = std::max(0.0, std::min(1.0, T)); return T * T * (3.0 - 2.0 * T); };
		const double H = Smooth(1.0 - (HorizontalM - InnerM) / std::max(1.0, OuterM - InnerM));
		const double V = Smooth(1.0 - (std::fabs(HeightGapM) - NearM) / std::max(1.0, FarM - NearM));
		return static_cast<float>(H * V);
	}

	/** Opacity factor of a patch vertex by its distance from the camera: nothing within NearM, full beyond FarM. The chase camera sits behind the aircraft, close to the
	 *  floor sheet when the aircraft is near the floor, and a sheet at arm's length would veil the whole picture. */
	inline float CameraProximityFade(double DistanceM, double NearM = 35.0, double FarM = 130.0)
	{
		const double T = std::max(0.0, std::min(1.0, (DistanceM - NearM) / std::max(1.0, FarM - NearM)));
		return static_cast<float>(T * T * (3.0 - 2.0 * T));
	}

	/** Seen blend of a patch vertex: 1 where the aircraft's altitude is above the floor there (seen from here), 0 where the floor is above it
	 *  (hidden), a soft step over +-SoftM so the contour line where the floor meets the aircraft's height is visible. */
	inline float PatchSeenBlend(double AircraftAltitudeM, double FloorM, double SoftM = 5.0)
	{
		const double T = (AircraftAltitudeM - FloorM) / std::max(0.1, SoftM);
		const double C = std::max(-1.0, std::min(1.0, T));
		return static_cast<float>(0.5 + 0.5 * C);
	}

	// ---- calm radar cue (2026-11-18, Jake: the sheet read as a messy wash) ------------------------------------------------------------
	// The world shows two things only: the COVER LINE (where the radar floor meets the aircraft's height, draped over the terrain ahead: terrain above
	// the line hides you) and, when it matters, the SIGHT LINE from the radar to the aircraft. Both appear only when the margin is small; with a
	// comfortable hidden margin the world stays clean and the HUD gauge says it all.

	/** 1 when seen or when hidden by FullBelowM or less, fading to 0 at GoneAtM of hidden margin; 0 when the floor is unknown. */
	inline float ExposureGate(bool bFloorKnown, double HiddenMarginM, double FullBelowM = 20.0, double GoneAtM = 40.0)
	{
		if (!bFloorKnown) { return 0.0f; }
		if (HiddenMarginM <= FullBelowM) { return 1.0f; }
		const double T = std::max(0.0, std::min(1.0, (HiddenMarginM - FullBelowM) / std::max(1.0, GoneAtM - FullBelowM)));
		return static_cast<float>(1.0 - T * T * (3.0 - 2.0 * T));
	}

	/** One piece of the cover line, in east/north metres. */
	struct FContourSegment
	{
		double AE = 0.0, AN = 0.0, BE = 0.0, BN = 0.0;
	};

	/** Marching squares over a Side x Side grid of (floor minus aircraft altitude) values (row-major, row = north, column = east; node (0, 0) at
	 *  OriginE/OriginN, CellM apart). The zero crossing is where the floor meets the aircraft's height. Cells with an invalid corner are skipped. */
	inline void ContourSegments(const std::vector<double>& Field, const std::vector<uint8_t>& Valid, int Side, double OriginE, double OriginN, double CellM,
		std::vector<FContourSegment>& Out)
	{
		Out.clear();
		if (Side < 2 || Field.size() < static_cast<size_t>(Side) * static_cast<size_t>(Side) || Valid.size() != Field.size()) { return; }
		struct P2 { double E, N; };
		for (int Row = 0; Row + 1 < Side; ++Row)
		{
			for (int Col = 0; Col + 1 < Side; ++Col)
			{
				const int Ia = Row * Side + Col, Ib = Ia + 1, Id = Ia + Side, Ic = Id + 1;
				if (!(Valid[Ia] && Valid[Ib] && Valid[Ic] && Valid[Id])) { continue; }
				const double Va = Field[Ia], Vb = Field[Ib], Vc = Field[Ic], Vd = Field[Id];
				const int Mask = (Va > 0.0 ? 1 : 0) | (Vb > 0.0 ? 2 : 0) | (Vc > 0.0 ? 4 : 0) | (Vd > 0.0 ? 8 : 0);
				if (Mask == 0 || Mask == 15) { continue; }
				const double E0 = OriginE + Col * CellM, N0 = OriginN + Row * CellM;
				const auto Cross = [](double V1, double V2) { return V1 / (V1 - V2); };
				const P2 AB{E0 + CellM * Cross(Va, Vb), N0};                 // bottom edge (south)
				const P2 BC{E0 + CellM, N0 + CellM * Cross(Vb, Vc)};         // right edge (east)
				const P2 CD{E0 + CellM * Cross(Vd, Vc), N0 + CellM};         // top edge (north)
				const P2 DA{E0, N0 + CellM * Cross(Va, Vd)};                 // left edge (west)
				const auto Add = [&Out](const P2& P, const P2& Q) { Out.push_back({P.E, P.N, Q.E, Q.N}); };
				switch (Mask)
				{
				case 1: case 14: Add(DA, AB); break;
				case 2: case 13: Add(AB, BC); break;
				case 3: case 12: Add(DA, BC); break;
				case 4: case 11: Add(BC, CD); break;
				case 6: case 9: Add(AB, CD); break;
				case 7: case 8: Add(DA, CD); break;
				case 5:
				{
					const bool bCentreHigh = (Va + Vb + Vc + Vd) > 0.0;
					if (bCentreHigh) { Add(AB, BC); Add(CD, DA); } else { Add(DA, AB); Add(BC, CD); }
					break;
				}
				case 10:
				{
					const bool bCentreHigh = (Va + Vb + Vc + Vd) > 0.0;
					if (bCentreHigh) { Add(DA, AB); Add(BC, CD); } else { Add(AB, BC); Add(CD, DA); }
					break;
				}
				default: break;
				}
			}
		}
	}

	/** Where the sight line from the radar to the aircraft is drawn up to, as a fraction 0..1 of the way from the radar. Seen: all the way (1), whatever
	 *  the floor does in between (the radar sees the aircraft by the floor rule, so the line is never cut short while seen). Hidden: up to the first
	 *  point where the floor surface is at or above the ray (the radar's view is blocked there); not drawn when the floor never blocks it. */
	struct FSightLine
	{
		bool bDraw = false;
		double EndFraction = 0.0;
	};

	inline FSightLine SightLineEnd(const IGTFloorQuery& Floor, bool bSeen, double RadarE, double RadarN, double RadarZ, double AircraftE, double AircraftN, double AircraftZ,
		int Steps = 48)
	{
		FSightLine Out;
		if (bSeen) { Out.bDraw = true; Out.EndFraction = 1.0; return Out; }
		const int N = std::max(2, Steps);
		double PrevT = 0.0;
		for (int I = 1; I <= N; ++I)
		{
			const double T = static_cast<double>(I) / N;
			double FloorM = 0.0;
			if (!Floor.GetFloorHeightM(RadarE + (AircraftE - RadarE) * T, RadarN + (AircraftN - RadarN) * T, FloorM)) { return Out; }
			const double RayZ = RadarZ + (AircraftZ - RadarZ) * T;
			if (FloorM >= RayZ)
			{
				Out.bDraw = I > 1 || T > 0.02;
				Out.EndFraction = 0.5 * (PrevT + T);
				return Out;
			}
			PrevT = T;
		}
		return Out;
	}
}
