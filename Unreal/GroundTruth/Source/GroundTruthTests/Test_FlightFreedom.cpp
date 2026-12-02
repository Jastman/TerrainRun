// 2026-12-02 (Jake, Windows: "flying halcyon ... limited in how much you can pitch it up and down ... limits on left/right too; should be able to go left/right
// and pull back on the thumbstick for deeper left/right turns"). What the pitch and turn sticks can do on the fixed wings, and that nothing else moved.
// Fictional, illustrative handling: none of it models a real aircraft. Mechanics only; how it feels at the pad is Jake's call.
#include "GTTestHarness.h"
#include "GTTestSupport.h"
#include "Flow/GTInputLayer.h"

using namespace GTTest;

namespace
{
	struct FManeuver
	{
		double PeakPathUpDeg = 0.0, PeakPathDownDeg = 0.0, PeakG = 0.0, MinSpeedMps = 1e9, PeakStall = 0.0, PeakAoA = 0.0, AltitudeChangeM = 0.0;
		double PeakPathRateDegPerSec = 0.0, TurnDegPerSec = 0.0, EndSpeedMps = 0.0;
		bool bFinite = true;
	};

	double PathDeg(const FGTVec3& V) { const double S = V.Size(); return S > 1.0 ? GT::RadToDeg(std::asin(GT::Clamp(V.Z / S, -1.0, 1.0))) : 0.0; }

	/** The player's path (absolute throttle): settle 4 s at the throttle, hold Right and Climb (stick pull + / push -) for RollInSeconds + MeasureSeconds. */
	FManeuver Fly(EGTAircraftId Id, double Climb, double Right, double Throttle, double MeasureSeconds, double RollInSeconds = 0.0, const FGTAircraftSpec* SpecOverride = nullptr)
	{
		FFlatGround Ground(0.0);
		FGTFlightRun Run;
		Run.Start(OpenAirMission(Id, 6000.0), &Ground, nullptr, 0, false, SpecOverride);
		FGTPilotInput In;
		In.bAbsoluteThrottle = true;
		In.Forward = Throttle;
		for (int K = 0; K < 120 * 4; ++K) { Run.StepTick(In); }
		const double Alt0 = Run.GetAltitudeM();
		In.Climb = Climb;
		In.Right = Right;
		for (int K = 0; K < static_cast<int>(RollInSeconds * 120.0); ++K) { Run.StepTick(In); }
		FManeuver R;
		double PrevPath = PathDeg(Run.GetVelocityMps()), PrevTrack = TrackOf(Run.GetVelocityMps()), Turned = 0.0;
		const int Ticks = static_cast<int>(MeasureSeconds * 120.0);
		for (int K = 0; K < Ticks; ++K)
		{
			Run.StepTick(In);
			const double P = PathDeg(Run.GetVelocityMps());
			R.PeakPathUpDeg = std::max(R.PeakPathUpDeg, P);
			R.PeakPathDownDeg = std::max(R.PeakPathDownDeg, -P);
			R.PeakPathRateDegPerSec = std::max(R.PeakPathRateDegPerSec, std::fabs(P - PrevPath) * 120.0);
			PrevPath = P;
			const double T = TrackOf(Run.GetVelocityMps());
			Turned += std::fabs(GT::UnwindRadians(T - PrevTrack)); PrevTrack = T;
			R.PeakG = std::max(R.PeakG, Run.GetLoadFactor());
			R.MinSpeedMps = std::min(R.MinSpeedMps, Run.GetSpeedMps());
			R.PeakStall = std::max(R.PeakStall, Run.GetModel().GetLastStall());
			R.PeakAoA = std::max(R.PeakAoA, std::fabs(Run.GetModel().GetLastAngleOfAttack()));
			R.bFinite = R.bFinite && !Run.GetPositionM().ContainsNaN() && Run.IsRunning();
		}
		R.AltitudeChangeM = Run.GetAltitudeM() - Alt0;
		R.TurnDegPerSec = GT::RadToDeg(Turned) / std::max(1e-9, MeasureSeconds);
		R.EndSpeedMps = Run.GetSpeedMps();
		return R;
	}
}

// Before: full stick topped out at about 29 degrees of flight path at cruise (80 m/s of climb is 29 degrees at 165 m/s, and 19 at boost) and bent the path at 19 deg/s.
GT_TEST(freedom_halcyon_full_pitch_stick_reaches_about_70_degrees_up_and_down_at_cruise_and_boost)
{
	const FGTAircraftSpec& S = GTGetAircraftSpec(EGTAircraftId::Halcyon);
	for (const double Throttle : {0.0, 1.0})
	{
		const FManeuver Up = Fly(EGTAircraftId::Halcyon, 1.0, 0.0, Throttle, 6.0);
		const FManeuver Down = Fly(EGTAircraftId::Halcyon, -1.0, 0.0, Throttle, 6.0);
		GT_INFO("throttle %+.0f, 6 s of full stick: pull path +%.1f deg (%.1f deg/s, %.2f G, min speed %.0f m/s, AoA %.2f), push path -%.1f deg (%.1f deg/s, %.2f G)",
			Throttle, Up.PeakPathUpDeg, Up.PeakPathRateDegPerSec, Up.PeakG, Up.MinSpeedMps, Up.PeakAoA, Down.PeakPathDownDeg, Down.PeakPathRateDegPerSec, Down.PeakG);
		GT_CHECK(Up.PeakPathUpDeg > 60.0 && Up.PeakPathUpDeg < 75.0);        // was 29
		GT_CHECK(Down.PeakPathDownDeg > 60.0 && Down.PeakPathDownDeg < 75.0);   // was 29 (19 at boost)
		GT_CHECK(Up.PeakPathRateDegPerSec > 20.0 && Down.PeakPathRateDegPerSec > 20.0);   // was about 19
		// Physics still bounds it: the wing's 8.5 G cap, no stall, no deep speed loss, never a reverse.
		GT_CHECK(Up.PeakG <= 8.5 + 1.e-6 && Down.PeakG <= 8.5 + 1.e-6);
		GT_CHECK(Up.PeakStall < 1.e-9 && Down.PeakStall < 1.e-9);
		GT_CHECK(Up.PeakAoA < 0.28 && Down.PeakAoA < 0.28);
		GT_CHECK(Up.MinSpeedMps > 0.8 * S.CruiseSpeedMps);
		GT_CHECK(Up.bFinite && Down.bFinite);
	}
	// At the slow throttle (120 m/s) the energy rule still holds a long climb back, but a dive is not held back.
	const FManeuver SlowUp = Fly(EGTAircraftId::Halcyon, 1.0, 0.0, -1.0, 6.0);
	const FManeuver SlowDown = Fly(EGTAircraftId::Halcyon, -1.0, 0.0, -1.0, 6.0);
	GT_INFO("slow throttle: pull path +%.1f deg (min speed %.0f m/s, AoA %.2f), push path -%.1f deg", SlowUp.PeakPathUpDeg, SlowUp.MinSpeedMps, SlowUp.PeakAoA, SlowDown.PeakPathDownDeg);
	GT_CHECK(SlowUp.PeakPathUpDeg > 40.0);
	GT_CHECK(SlowDown.PeakPathDownDeg > 60.0);
	GT_CHECK(SlowUp.MinSpeedMps > S.MinSpeedMps && SlowUp.PeakStall < 0.6 && SlowUp.bFinite);
}

// The stick's full range follows the speed on the wing that asks for it; every other aircraft keeps its fixed rate.
GT_TEST(freedom_full_stick_is_a_path_angle_on_halcyon_and_a_fixed_rate_on_petrel_and_lantern)
{
	const FGTAircraftSpec& H = GTGetAircraftSpec(EGTAircraftId::Halcyon);
	GT_CHECK_NEAR(H.StickVerticalLimitMps(165.0), 0.94 * 165.0, 1e-9);
	GT_CHECK_NEAR(H.StickVerticalLimitMps(240.0), 0.94 * 240.0, 1e-9);
	GT_CHECK(H.StickVerticalLimitMps(10.0) >= H.MaxClimbMps);
	GT_CHECK(H.StickVerticalLimitMps(1000.0) <= H.Params.MaxClimbRate + 1e-9);
	GT_CHECK_NEAR(H.AssistClimbMps(), 80.0, 1e-9);   // the autopilot, the assists and the close-and-hidden term keep 80 m/s
	for (const EGTAircraftId Id : {EGTAircraftId::Petrel, EGTAircraftId::Lantern, EGTAircraftId::Moth})
	{
		const FGTAircraftSpec& S = GTGetAircraftSpec(Id);
		GT_CHECK_NEAR(S.StickPathSine, 0.0, 0.0);
		GT_CHECK_NEAR(S.Params.PullExtraLoadFactor, 0.0, 0.0);
		GT_CHECK_NEAR(S.StickVerticalLimitMps(20.0), S.MaxClimbMps, 1e-12);
		GT_CHECK_NEAR(S.StickVerticalLimitMps(240.0), S.MaxClimbMps, 1e-12);
	}
}

// Jake: "go left/right and pull back on the thumbstick for deeper left/right turns". A bank rolls the lift vector sideways; pulling is more lift along it.
GT_TEST(freedom_halcyon_pulling_in_a_bank_turns_tighter_than_the_bank_alone_without_stalling)
{
	const FGTAircraftSpec& S = GTGetAircraftSpec(EGTAircraftId::Halcyon);
	for (const double Stick : {0.4, 0.7, 1.0})
	{
		const FManeuver None = Fly(EGTAircraftId::Halcyon, 0.0, Stick, 0.0, 6.0, 3.0);
		const FManeuver Half = Fly(EGTAircraftId::Halcyon, 0.5, Stick, 0.0, 6.0, 3.0);
		const FManeuver Full = Fly(EGTAircraftId::Halcyon, 1.0, Stick, 0.0, 6.0, 3.0);
		GT_INFO("right %.1f: turn %.1f deg/s with no pull, %.1f with half, %.1f with full (%.2f G, AoA %.2f, speed %.0f m/s, climb %+.0f m)",
			Stick, None.TurnDegPerSec, Half.TurnDegPerSec, Full.TurnDegPerSec, Full.PeakG, Full.PeakAoA, Full.EndSpeedMps, Full.AltitudeChangeM);
		GT_CHECK(Half.TurnDegPerSec >= None.TurnDegPerSec);
		GT_CHECK(Full.TurnDegPerSec >= 0.95 * None.TurnDegPerSec);
		if (Stick < 0.9) { GT_CHECK(Full.TurnDegPerSec > 3.0 * None.TurnDegPerSec); }    // 5.5 deg/s became 27 at right 0.7
		else { GT_CHECK(Full.TurnDegPerSec > 28.0); }                                     // full bank is already at the wing's 8.5 G; the pull may only add
		GT_CHECK(Full.PeakAoA < 0.28 && Full.PeakStall < 1.e-9);                          // below stall onset (0.28)
		GT_CHECK(Full.PeakG <= S.Params.PullMaxLoadFactor + 1.e-6);                      // the pulled load cap
		GT_CHECK(Full.EndSpeedMps > 0.6 * S.CruiseSpeedMps && Full.bFinite);             // bleeds speed, never into the stall
	}
	// With no pull the full-stick turn is what it was (halcyon_1 pins the same): 29 deg/s, 8.5 G.
	const FManeuver Plain = Fly(EGTAircraftId::Halcyon, 0.0, 1.0, 0.0, 6.0, 3.0);
	GT_CHECK_RANGE(Plain.TurnDegPerSec, 27.0, 31.0);
	GT_CHECK(Plain.PeakG <= 8.5 + 1.e-6);
}

// Only the player's path pulls: the scripted pilots and the autopilot (no absolute throttle) fly exactly as before.
GT_TEST(freedom_the_pull_in_a_bank_is_the_players_path_only)
{
	FGTAircraftSpec NoPull = GTGetAircraftSpec(EGTAircraftId::Halcyon);
	NoPull.Params.PullExtraLoadFactor = 0.0;
	NoPull.Params.PullMaxLoadFactor = 0.0;
	FFlatGround Ground(0.0);
	FGTFlightRun A, B;
	A.Start(OpenAirMission(EGTAircraftId::Halcyon, 6000.0), &Ground, nullptr);
	B.Start(OpenAirMission(EGTAircraftId::Halcyon, 6000.0), &Ground, nullptr, 0, false, &NoPull);
	FGTPilotInput In;   // bAbsoluteThrottle false: the route pilot's and the tests' nudge semantics
	In.Right = 0.7; In.Climb = 1.0;
	for (int K = 0; K < 120 * 8; ++K) { A.StepTick(In); B.StepTick(In); }
	GT_CHECK_NEAR(A.GetPositionM().X, B.GetPositionM().X, 1e-9);
	GT_CHECK_NEAR(A.GetPositionM().Y, B.GetPositionM().Y, 1e-9);
	GT_CHECK_NEAR(A.GetPositionM().Z, B.GetPositionM().Z, 1e-9);
}

// PETREL is untouched: full pull at cruise is still the 70 degree path, and the full-stick turn the same 22.8 deg/s class turn.
GT_TEST(freedom_petrel_pitch_and_turn_are_unchanged)
{
	const FManeuver Up = Fly(EGTAircraftId::Petrel, 1.0, 0.0, 0.0, 6.0);
	const FManeuver Down = Fly(EGTAircraftId::Petrel, -1.0, 0.0, 0.0, 6.0);
	const FManeuver Turn = Fly(EGTAircraftId::Petrel, 0.0, 1.0, 0.0, 6.0, 3.0);
	GT_INFO("PETREL: pull path +%.1f deg, push path -%.1f deg, full-stick turn %.1f deg/s %.2f G", Up.PeakPathUpDeg, Down.PeakPathDownDeg, Turn.TurnDegPerSec, Turn.PeakG);
	GT_CHECK_RANGE(Up.PeakPathUpDeg, 68.0, 72.5);
	GT_CHECK_RANGE(Down.PeakPathDownDeg, 69.0, 73.0);
	GT_CHECK_RANGE(Turn.TurnDegPerSec, 27.5, 29.5);
}

// A pad's stick is gated in a circle: a full diagonal reads about 0.71 on each axis, so full bank plus full pull was impossible on the pad.
GT_TEST(freedom_a_full_pad_diagonal_gives_full_bank_and_full_pull_on_the_fixed_wing)
{
	const float D = 0.70711f;
	FGTRawInput Raw;
	Raw.LeftX = D; Raw.LeftY = -D;     // right and back (pull); the player's pitch default is inverted: pull back climbs
	{
		FGTFlightInputMapper M;
		M.bInvertPitch = true;
		const FGTPilotInput In = M.Update(Raw, true, 0.016);
		GT_INFO("diagonal on the fixed wing: right %.3f, climb %.3f", In.Right, In.Climb);
		GT_CHECK(In.Right > 0.98 && In.Climb > 0.98);
	}
	{
		FGTFlightInputMapper M;
		M.bInvertPitch = true;
		M.bSquareFlightStick = false;
		const FGTPilotInput In = M.Update(Raw, true, 0.016);
		GT_CHECK(In.Right < 0.8 && In.Climb < 0.8);      // the old circle
	}
	{
		FGTFlightInputMapper M;
		const FGTPilotInput In = M.Update(Raw, false, 0.016);   // multirotor: unchanged
		GT_CHECK(std::fabs(In.Right) < 0.8 && std::fabs(In.Forward) < 0.8);
	}
	// A cardinal is the same with or without the square, and half a diagonal stays a diagonal.
	FGTRawInput Right; Right.LeftX = 1.0f;
	FGTRawInput Half; Half.LeftX = 0.4f; Half.LeftY = -0.4f;
	FGTFlightInputMapper Sq, Circle;
	Circle.bSquareFlightStick = false;
	Sq.bInvertPitch = Circle.bInvertPitch = true;
	GT_CHECK_NEAR(Sq.Update(Right, true, 0.016).Right, Circle.Update(Right, true, 0.016).Right, 1e-12);
	GT_CHECK_NEAR(Sq.Update(Right, true, 0.016).Climb, 0.0, 1e-12);
	const FGTPilotInput H = Sq.Update(Half, true, 0.016);
	GT_CHECK_NEAR(H.Right, H.Climb, 1e-9);
	GT_CHECK(H.Right > Circle.Update(Half, true, 0.016).Right);
}
