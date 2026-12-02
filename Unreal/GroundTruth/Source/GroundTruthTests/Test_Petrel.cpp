// PETREL (fixed-wing survey aircraft), the hero aircraft: tests of the fixed-step core and its envelope.
// All aircraft behaviour is fictional and illustrative.
#include "GTTestHarness.h"
#include "GTTestSupport.h"

using namespace GTTest;

GT_TEST(petrel_spec_matches_old_model_constants)
{
	const FGTAircraftSpec& S = GTGetAircraftSpec(EGTAircraftId::Petrel);
	GT_CHECK(S.IsFixedWing());
	GT_CHECK_NEAR(S.MinSpeedMps, 17.0, 1e-9);
	GT_CHECK_NEAR(S.CruiseSpeedMps, 28.0, 1e-9);      // 25 until 2026-11-09; 28 for the valley run (SKILL_CONTENT.md 6.6)
	GT_CHECK_NEAR(S.MaxSpeedMps, 38.0, 1e-9);
	// [Gemini GEM-R2] Upgraded PETREL roll authority: 55 deg bank (0.96 rad) and 42 deg/s turn authority.
	GT_CHECK_NEAR(S.TurnRateDegPerSec, 42.0, 1e-9);
	GT_CHECK_NEAR(S.Params.MaxBankRadians, 0.96, 1e-9);
	GT_INFO("estimated cruise turn radius %.1f m, estimated rate %.1f deg/s", S.EstimatedTurnRadiusM(), S.EstimatedTurnRateDegPerSec());
	GT_CHECK_RANGE(S.EstimatedTurnRadiusM(), 50.0, 62.0);
	const double LimitDeg = GT::RadToDeg(S.Params.MaxBankRadians);
	const double Bank74 = GT::RadToDeg(std::atan(S.CruiseSpeedMps * S.CruiseSpeedMps / (GT::Gravity * 74.0)));
	const double Bank80 = GT::RadToDeg(std::atan(S.CruiseSpeedMps * S.CruiseSpeedMps / (GT::Gravity * 80.0)));
	GT_INFO("bank needed at %.0f m/s: 74 m bend %.1f deg, 80 m bend %.1f deg, limit %.1f deg (%.2f G at the limit)", S.CruiseSpeedMps, Bank74, Bank80, LimitDeg, 1.0 / std::cos(S.Params.MaxBankRadians));
	GT_CHECK_NEAR(LimitDeg, 55.0, 0.05);
	GT_CHECK(Bank74 < LimitDeg && Bank74 > 46.5);
	GT_CHECK(Bank80 < Bank74);
}

GT_TEST(petrel_level_cruise_is_steady)
{
	FFlatGround Ground(0.0);
	FGTFlightRun Run;
	Run.Start(OpenAirMission(EGTAircraftId::Petrel, 500.0), &Ground, nullptr);
	const double Alt0 = Run.GetAltitudeM();
	FGTPilotInput In;
	double MaxAltDev = 0.0, MinSpeed = 1e9, MaxSpeed = 0.0;
	for (int K = 0; K < 120 * 30; ++K)
	{
		Run.StepTick(In);
		MaxAltDev = std::max(MaxAltDev, std::fabs(Run.GetAltitudeM() - Alt0));
		MinSpeed = std::min(MinSpeed, Run.GetSpeedMps());
		MaxSpeed = std::max(MaxSpeed, Run.GetSpeedMps());
	}
	GT_INFO("30 s level: altitude deviation %.2f m, speed %.2f to %.2f m/s", MaxAltDev, MinSpeed, MaxSpeed);
	GT_CHECK(MaxAltDev < 3.0);
	GT_CHECK_RANGE(MinSpeed, 27.0, 29.0);
	GT_CHECK_RANGE(MaxSpeed, 27.0, 29.0);
}

GT_TEST(petrel_full_stick_turn_is_bank_limited_and_holds_speed)
{
	const FTurnResult R = MeasureFullTurn(nullptr, EGTAircraftId::Petrel);
	GT_INFO("full turn: %.1f deg/s sustained, radius %.1f m, 360 deg in %.1f s, speed %.2f -> %.2f m/s, peak %.2f G at %.1f deg bank, altitude change %.1f m",
		R.SteadyRateDegPerSec, R.RadiusM, R.SecondsFor360, R.SpeedAtStartMps, R.SpeedAfter360Mps, R.PeakLoadFactor, R.PeakBankDeg, R.AltitudeChangeM);
	GT_CHECK(R.bCompleted360);
	GT_CHECK_RANGE(R.SteadyRateDegPerSec, 22.0, 40.0);
	GT_CHECK_RANGE(R.RadiusM, 42.0, 75.0);
	GT_CHECK(std::fabs(R.SpeedAfter360Mps - R.SpeedAtStartMps) < 0.1 * R.SpeedAtStartMps);
	GT_CHECK(R.MinSpeedMps > GTGetAircraftSpec(EGTAircraftId::Petrel).MinSpeedMps - 2.0);
	GT_CHECK(R.PeakBankDeg < 57.0);   // 0.96 rad (55 deg) bank limit
	GT_CHECK(std::fabs(R.AltitudeChangeM) < 25.0);
}

GT_TEST(petrel_climb_release_settles_without_porpoising)
{
	// [Gemini GEM-R2] Releasing a climb or dive command on PETREL must settle smoothly without overshoot/porpoising.
	FFlatGround Ground(0.0);
	FGTFlightRun Run;
	Run.Start(OpenAirMission(EGTAircraftId::Petrel, 500.0), &Ground, nullptr);
	FGTPilotInput In;
	for (int K = 0; K < 120 * 2; ++K) { Run.StepTick(In); }
	In.Climb = 1.0;
	for (int K = 0; K < 120 * 2; ++K) { Run.StepTick(In); }
	In.Climb = 0.0;
	double PeakAlt = -1e9, SettledAlt = 0.0, MinVzAfterRelease = 1e9;
	for (int K = 0; K < 120 * 6; ++K)
	{
		Run.StepTick(In);
		PeakAlt = std::max(PeakAlt, Run.GetAltitudeM());
		MinVzAfterRelease = std::min(MinVzAfterRelease, Run.GetVelocityMps().Z);
	}
	SettledAlt = Run.GetAltitudeM();
	GT_INFO("PETREL climb release: peak %.2f m, settled %.2f m (drop %.2f m), min Vz %.2f m/s", PeakAlt, SettledAlt, PeakAlt - SettledAlt, MinVzAfterRelease);
	GT_CHECK(PeakAlt - SettledAlt < 2.0);
	GT_CHECK(MinVzAfterRelease > -2.5);
}

GT_TEST(petrel_never_hovers_strafes_reverses_or_drops_below_minimum_airspeed)
{
	// Abuse every control at random for 120 s, including holding throttle at minimum and hard turns both ways.
	FFlatGround Ground(0.0);
	FGTFlightRun Run;
	Run.Start(OpenAirMission(EGTAircraftId::Petrel, 800.0), &Ground, nullptr);
	const FGTAircraftSpec& S = Run.GetSpec();
	FGTRandom Random;
	Random.Seed(99);
	FGTPilotInput In;
	double MinSpeed = 1e9, MinForward = 1e9, MaxSideslip = 0.0, MaxHorizontalFromVertical = 0.0;
	for (int K = 0; K < 120 * 120; ++K)
	{
		if (K % 90 == 0) { In.Forward = (Random.Uniform() < 0.4) ? -1.0 : Random.Uniform() * 2.0 - 1.0; In.Right = Random.Uniform() * 2.0 - 1.0; In.Climb = Random.Uniform() * 2.0 - 1.0; In.Yaw = Random.Uniform() < 0.2 ? 1.0 : 0.0; }
		Run.StepTick(In);
		const FGTVec3 V = Run.GetVelocityMps();
		const FGTVec3 Nose = Run.GetModel().Attitude.GetForwardVector();
		const FGTVec3 Side = Run.GetModel().Attitude.GetSideVector();
		MinSpeed = std::min(MinSpeed, V.Size());
		MinForward = std::min(MinForward, V.Dot(Nose));
		MaxSideslip = std::max(MaxSideslip, std::fabs(std::atan2(V.Dot(Side), std::max(0.1, V.Dot(Nose)))));
		MaxHorizontalFromVertical = std::max(MaxHorizontalFromVertical, std::fabs(V.Z));
	}
	GT_INFO("120 s of random stick: min speed %.1f m/s (stall %.1f, setpoint floor %.1f), min speed along the nose %.1f m/s, max sideslip %.1f deg, max |vertical| %.1f m/s",
		MinSpeed, Run.GetModel().GetStallSpeedMps(), S.MinSpeedMps, MinForward, GT::RadToDeg(MaxSideslip), MaxHorizontalFromVertical);
	GT_CHECK(Run.IsRunning());
	GT_CHECK(MinSpeed > Run.GetModel().GetStallSpeedMps());       // never below stall: no hover
	GT_CHECK(MinSpeed > 0.8 * S.MinSpeedMps);
	GT_CHECK(MinForward > 0.8 * S.MinSpeedMps);                    // no reverse flight
	GT_CHECK(GT::RadToDeg(MaxSideslip) < 12.0);                    // no strafing
	GT_CHECK(MaxHorizontalFromVertical <= S.MaxClimbMps * 1.3);    // no unrestricted climb or dive
}

GT_TEST(petrel_no_instant_yaw)
{
	FFlatGround Ground(0.0);
	FGTFlightRun Run;
	Run.Start(OpenAirMission(EGTAircraftId::Petrel, 800.0), &Ground, nullptr);
	FGTPilotInput In;
	for (int K = 0; K < 240; ++K) { Run.StepTick(In); }
	In.Right = 1.0;
	const double Heading0 = TrackOf(Run.GetVelocityMps());
	double Heading100ms = 0.0;
	double MaxStepDeg = 0.0, Prev = Heading0;
	for (int K = 0; K < 120 * 6; ++K)
	{
		Run.StepTick(In);
		const double H = TrackOf(Run.GetVelocityMps());
		MaxStepDeg = std::max(MaxStepDeg, GT::RadToDeg(std::fabs(GT::UnwindRadians(H - Prev))));
		Prev = H;
		if (K == 11) { Heading100ms = GT::RadToDeg(std::fabs(GT::UnwindRadians(H - Heading0))); }
	}
	const double LimitDegPerSec = GTGetAircraftSpec(EGTAircraftId::Petrel).TurnRateDegPerSec;
	GT_INFO("after stick-hard-over: heading change in the first 0.1 s %.2f deg; largest single-tick change %.3f deg (limit rate %.0f deg/s = %.2f deg/tick)",
		Heading100ms, MaxStepDeg, LimitDegPerSec, LimitDegPerSec / 120.0);
	GT_CHECK(Heading100ms < 2.0);
	GT_CHECK(MaxStepDeg < LimitDegPerSec / 120.0 * 1.2);
}

GT_TEST(petrel_climb_is_bounded)
{
	FFlatGround Ground(0.0);
	FGTFlightRun Run;
	Run.Start(OpenAirMission(EGTAircraftId::Petrel, 300.0), &Ground, nullptr);
	const FGTAircraftSpec& S = Run.GetSpec();
	FGTPilotInput In;
	In.Climb = 1.0;
	In.Forward = 1.0;
	double MaxClimb = 0.0, MinSpeed = 1e9;
	for (int K = 0; K < 120 * 40; ++K)
	{
		Run.StepTick(In);
		MaxClimb = std::max(MaxClimb, Run.GetVelocityMps().Z);
		MinSpeed = std::min(MinSpeed, Run.GetSpeedMps());
	}
	GT_INFO("40 s of full climb stick: peak climb rate %.2f m/s (limit %.1f), min speed %.1f m/s", MaxClimb, S.MaxClimbMps, MinSpeed);
	GT_CHECK(MaxClimb <= S.MaxClimbMps * 1.15);
	GT_CHECK(MinSpeed > Run.GetModel().GetStallSpeedMps());
}

GT_TEST(petrel_throttle_answers_and_stays_in_envelope)
{
	FFlatGround Ground(0.0);
	FGTFlightRun Run;
	Run.Start(OpenAirMission(EGTAircraftId::Petrel, 800.0), &Ground, nullptr);
	const FGTAircraftSpec& S = Run.GetSpec();
	FGTPilotInput In;
	In.Forward = 1.0;
	for (int K = 0; K < 120 * 25; ++K) { Run.StepTick(In); }
	const double Fast = Run.GetSpeedMps();
	In.Forward = -1.0;
	for (int K = 0; K < 120 * 25; ++K) { Run.StepTick(In); }
	const double Slow = Run.GetSpeedMps();
	GT_INFO("full throttle for 25 s: %.1f m/s (max %.0f); throttle closed for 25 s: %.1f m/s (min %.0f)", Fast, S.MaxSpeedMps, Slow, S.MinSpeedMps);
	GT_CHECK(Fast > 0.9 * S.MaxSpeedMps);
	GT_CHECK(Fast < 1.1 * S.MaxSpeedMps);
	GT_CHECK(Slow > Run.GetModel().GetStallSpeedMps());
	GT_CHECK(Slow < 1.15 * S.MinSpeedMps);
}
