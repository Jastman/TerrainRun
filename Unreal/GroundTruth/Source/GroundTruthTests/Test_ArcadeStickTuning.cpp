// TERRAIN RUN ARCADE (Jake, 2026-12-08): the digital 8-way stick's feel: ease-in on pitch and roll, auto-level on neutral, roll feeding the rudder, and the session's INVERT PITCH flag.
// All of it applies only with the cabinet input profile on (FGTRawInput::bArcadeProfile) AND the mapper's bArcadeTuning; the booth and every older test are unchanged.
#include <cmath>

#include "Arcade/GTArcadeStickTuning.h"
#include "Flow/GTInputLayer.h"
#include "GTTestHarness.h"
#include "GTTestSupport.h"

namespace
{
	constexpr double kSTDt = 1.0 / 120.0;
	using C = EGTControl;
	namespace ST = GTArcade::StickTuning;

	FGTRawInput STCab(std::initializer_list<EGTControl> Down = {})
	{
		FGTRawInput Raw;
		Raw.bArcadeProfile = true;
		for (const EGTControl Control : Down) { Raw.Set(Control, true); }
		return Raw;
	}

	FGTPilotInput STFly(FGTFlightInputMapper& M, const FGTRawInput& Raw, bool bFixedWing, double Seconds)
	{
		FGTPilotInput In;
		const int Frames = static_cast<int>(std::lround(Seconds / kSTDt));
		for (int I = 0; I < Frames; ++I) { In = M.Update(Raw, bFixedWing, kSTDt); }
		return In;
	}

	FGTFlightInputMapper STTuned()
	{
		FGTFlightInputMapper M;
		M.bArcadeTuning = true;
		return M;
	}
}

GT_TEST(arcade_stick_ease_in_curve_is_30_percent_for_0_2_s_then_smooth_to_100_percent_over_0_4_s)
{
	GT_CHECK_NEAR(ST::EaseInAuthority(0.0), 0.30, 1e-12);
	GT_CHECK_NEAR(ST::EaseInAuthority(0.20), 0.30, 1e-12);
	GT_CHECK_NEAR(ST::EaseInAuthority(0.40), 0.30 + 0.70 * 0.5, 1e-12);      // the middle of the ramp (smoothstep 0.5)
	GT_CHECK_NEAR(ST::EaseInAuthority(0.60), 1.0, 1e-12);
	GT_CHECK_NEAR(ST::EaseInAuthority(30.0), 1.0, 1e-12);
	double Previous = 0.0;
	for (double T = 0.0; T <= 0.8; T += 0.005)
	{
		const double A = ST::EaseInAuthority(T);
		GT_CHECK(A >= Previous - 1e-12 && A >= 0.30 - 1e-12 && A <= 1.0 + 1e-12);   // never down, never outside 30..100%
		Previous = A;
	}
	// The axis memory: the first frame of a push is 30%; letting go or flipping the side starts again; released reads 1 (nothing to scale).
	ST::FAxisEase E;
	GT_CHECK_NEAR(E.Update(1, kSTDt), 0.30, 1e-12);
	for (int I = 0; I < 120; ++I) { E.Update(1, kSTDt); }                    // a second held
	GT_CHECK_NEAR(E.Update(1, kSTDt), 1.0, 1e-12);
	GT_CHECK_NEAR(E.Update(0, kSTDt), 1.0, 1e-12);
	GT_CHECK_NEAR(E.Update(1, kSTDt), 0.30, 1e-12);                          // pushed again: back to 30%
	for (int I = 0; I < 120; ++I) { E.Update(1, kSTDt); }
	GT_CHECK_NEAR(E.Update(-1, kSTDt), 0.30, 1e-12);                         // straight to the other side: also from the start
	GT_INFO("ease-in: authority at 0 / 0.2 / 0.3 / 0.4 / 0.5 / 0.6 s = %.3f %.3f %.3f %.3f %.3f %.3f", ST::EaseInAuthority(0), ST::EaseInAuthority(0.2), ST::EaseInAuthority(0.3), ST::EaseInAuthority(0.4), ST::EaseInAuthority(0.5), ST::EaseInAuthority(0.6));
}

GT_TEST(arcade_stick_a_tap_is_gentle_and_a_hold_still_reaches_full_bank_and_pitch)
{
	const FGTRawInput Right = STCab({C::ArcP1Right});
	const FGTRawInput Back = STCab({C::ArcP1Down});
	// Roll: with the tuning the first 0.20 s never exceeds 30% (untuned the 4 per second attack would already be at 80%).
	FGTFlightInputMapper M = STTuned();
	FGTFlightInputMapper Plain;
	double Peak = 0.0;
	for (int I = 0; I < 24; ++I) { Peak = std::max(Peak, M.Update(Right, true, kSTDt).Right); }   // 0.2 s
	GT_CHECK_MSG(Peak <= 0.30 + 1e-9, "tuned bank after 0.2 s: %.3f", Peak);
	GT_CHECK(STFly(Plain, Right, true, 0.2).Right > 0.7);
	// Slower than untuned all the way up, and full after the ease-in has finished.
	GT_CHECK(STFly(M, Right, true, 0.3).Right < 0.95);
	GT_CHECK_NEAR(STFly(M, Right, true, 1.0).Right, 1.0, 1e-9);
	// Pitch the same way (yoke: back = climb).
	FGTFlightInputMapper P = STTuned();
	double PeakClimb = 0.0;
	for (int I = 0; I < 24; ++I) { PeakClimb = std::max(PeakClimb, P.Update(Back, true, kSTDt).Climb); }
	GT_CHECK_MSG(PeakClimb <= 0.30 + 1e-9, "tuned pitch after 0.2 s: %.3f", PeakClimb);
	GT_CHECK_NEAR(STFly(P, Back, true, 1.5).Climb, 1.0, 1e-9);
	// Releasing resets: let go, push again and the first frames are gentle again.
	STFly(M, STCab(), true, 0.5);
	double Again = 0.0;
	for (int I = 0; I < 24; ++I) { Again = std::max(Again, M.Update(Right, true, kSTDt).Right); }
	GT_CHECK_MSG(Again <= 0.30 + 1e-9, "after a release the bank is gentle again: %.3f", Again);
	// The multirotor's strafe and forward ease in too.
	FGTFlightInputMapper D = STTuned();
	double PeakStrafe = 0.0;
	for (int I = 0; I < 24; ++I) { PeakStrafe = std::max(PeakStrafe, D.Update(Right, false, kSTDt).Right); }
	GT_CHECK_MSG(PeakStrafe <= 0.30 + 1e-9, "tuned strafe after 0.2 s: %.3f", PeakStrafe);
	GT_CHECK_NEAR(STFly(D, Right, false, 1.0).Right, 1.0, 1e-9);
}

GT_TEST(arcade_stick_tuning_is_arcade_only_the_booth_and_the_default_mapper_are_untouched)
{
	// bArcadeTuning set but the cabinet profile off (the booth's keys): exactly the old ramp.
	FGTFlightInputMapper Booth;
	Booth.bArcadeTuning = true;
	FGTRawInput Keys;
	Keys.Set(C::KeyD, true);
	FGTFlightInputMapper Old;
	for (int I = 0; I < 40; ++I) { GT_CHECK_NEAR(Booth.Update(Keys, true, kSTDt).Right, Old.Update(Keys, true, kSTDt).Right, 1e-12); }
	GT_CHECK_NEAR(Booth.Update(Keys, true, kSTDt).Yaw, 0.0, 1e-12);
	// The cabinet profile on but the mapper not asked (every older test): no ease-in either.
	FGTFlightInputMapper Default;
	GT_CHECK(Default.Update(STCab({C::ArcP1Right}), true, kSTDt).Right > 0.0);
	GT_CHECK_NEAR(STFly(Default, STCab({C::ArcP1Right}), true, 0.2).Right, 4.0 * 0.2, 0.05);   // the profile's attack of 4 per second, no 30% cap
}

GT_TEST(arcade_stick_neutral_levels_fast_and_roll_feeds_the_rudder)
{
	const FGTRawInput Right = STCab({C::ArcP1Right});
	FGTFlightInputMapper M = STTuned();
	FGTFlightInputMapper Plain;
	STFly(M, Right, true, 1.0);
	STFly(Plain, Right, true, 1.0);
	// Coordinated yaw: a held roll adds yaw (rudder) of kYawPerRoll per unit; neutral adds none.
	const FGTPilotInput Held = M.Update(Right, true, kSTDt);
	GT_CHECK_NEAR(Held.Right, 1.0, 1e-9);
	GT_CHECK_NEAR(Held.Yaw, ST::kYawPerRoll, 1e-9);
	GT_CHECK_NEAR(Plain.Update(Right, true, kSTDt).Yaw, 0.0, 1e-12);
	// The left side gives the opposite yaw.
	FGTFlightInputMapper L = STTuned();
	GT_CHECK_NEAR(STFly(L, STCab({C::ArcP1Left}), true, 1.0).Yaw, -ST::kYawPerRoll, 1e-9);
	// Auto-level: the roll command is gone within 0.06 s of letting go (the untuned profile needs 0.125 s), and the pilot is asked to level the bank faster.
	const FGTPilotInput Tuned = STFly(M, STCab(), true, 0.06);
	const FGTPilotInput Slow = STFly(Plain, STCab(), true, 0.06);
	GT_CHECK_NEAR(Tuned.Right, 0.0, 1e-9);
	GT_CHECK(Slow.Right > 0.3);
	GT_CHECK_NEAR(Tuned.Yaw, 0.0, 1e-9);                                       // no roll left, no rudder left
	// A multirotor gets no coupling (its stick left and right is a strafe, the Left / Right buttons turn).
	FGTFlightInputMapper D = STTuned();
	GT_CHECK_NEAR(STFly(D, Right, false, 1.0).Yaw, 0.0, 1e-12);
}

GT_TEST(arcade_stick_a_tuned_petrel_banks_with_yaw_and_comes_back_level_when_the_stick_is_released)
{
	using namespace GTTest;
	// PETREL in open air flown through the tuned mapper: 3 s of stick right (bank builds, the rudder is fed), then the stick released. Each tuned run is compared with the untuned mapper.
	struct FResult { double BankHeld = 0.0, BankAfter = 0.0, TurnedDeg = 0.0; };
	auto Fly = [](bool bTuned)
	{
		FFlatGround Ground(0.0);
		FGTFlightRun Run;
		Run.Start(OpenAirMission(EGTAircraftId::Petrel, 400.0), &Ground, nullptr, 1);
		FGTFlightInputMapper M;
		M.bArcadeTuning = bTuned;
		const double Heading0 = Run.GetTrackRadians();
		FResult R;
		auto Bank = [&]() { return GT::RadToDeg(std::asin(GT::Clamp(Run.GetRenderAttitude().GetSideVector().Z, -1.0, 1.0))); };
		for (int I = 0; I < 360; ++I) { FGTPilotInput In = M.Update(STCab({C::ArcP1Right}), true, kSTDt); In.bAbsoluteThrottle = true; Run.StepTick(In); }
		R.BankHeld = Bank();
		R.TurnedDeg = GT::RadToDeg(GT::UnwindRadians(Run.GetTrackRadians() - Heading0));
		for (int I = 0; I < 240; ++I) { FGTPilotInput In = M.Update(STCab(), true, kSTDt); In.bAbsoluteThrottle = true; Run.StepTick(In); }
		R.BankAfter = Bank();
		return R;
	};
	const FResult Plain = Fly(false);
	const FResult Tuned = Fly(true);
	GT_INFO("PETREL 3 s stick right: bank %.1f deg, turned %.1f deg untuned vs bank %.1f deg, turned %.1f deg tuned (rudder fed); 2 s after release: %.2f vs %.2f deg", Plain.BankHeld, Plain.TurnedDeg, Tuned.BankHeld, Tuned.TurnedDeg, Plain.BankAfter, Tuned.BankAfter);
	GT_CHECK(std::fabs(Tuned.BankHeld) > 20.0);                          // it still banks hard once the ease-in is over
	GT_CHECK(std::fabs(Tuned.BankAfter) < 1.0);                          // and is level again 2 s after the release
	GT_CHECK(std::fabs(Tuned.TurnedDeg) > 30.0);                         // it turned
}

GT_TEST(arcade_stick_invert_pitch_is_per_player_for_the_session_and_resets)
{
	GTArcade::ResetSessionStickSettings();
	GT_CHECK(!GTArcade::InvertPitchSession(0) && !GTArcade::InvertPitchSession(1));
	GTArcade::InvertPitchSession(0) = true;
	GT_CHECK(GTArcade::InvertPitchSession(0));
	GT_CHECK(!GTArcade::InvertPitchSession(1));                                 // the other player is untouched
	// What the pawn does with it: the key-path pitch inverts (yoke: back climbs; inverted, back dives).
	FGTFlightInputMapper M = STTuned();
	M.bInvertKeyPitch = GTArcade::InvertPitchSession(0);
	GT_CHECK_NEAR(STFly(M, STCab({C::ArcP1Down}), true, 1.5).Climb, -1.0, 1e-9);
	GTArcade::ResetSessionStickSettings();                                      // back at the Wall
	GT_CHECK(!GTArcade::InvertPitchSession(0));
	FGTFlightInputMapper N = STTuned();
	N.bInvertKeyPitch = GTArcade::InvertPitchSession(0);
	GT_CHECK_NEAR(STFly(N, STCab({C::ArcP1Down}), true, 1.5).Climb, 1.0, 1e-9);
}
