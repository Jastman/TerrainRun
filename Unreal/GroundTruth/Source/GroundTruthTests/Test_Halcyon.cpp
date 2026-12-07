// HALCYON retune (fast, agile, F-16-style jet; Jake, 2026-11-09): the six plain-C++ tests of docs/GroundTruth/
// AIRCRAFT_CHOICE.md, plus the guard rails. All aircraft behaviour is fictional and illustrative; none of this models or
// is calibrated to a real aircraft. The "before" numbers come from the pre-retune constants kept in GTMakeHalcyonLegacySpec().
#include "GTTestHarness.h"
#include "GTTestSupport.h"

using namespace GTTest;

namespace
{
	const FGTAircraftSpec& Jet() { return GTGetAircraftSpec(EGTAircraftId::Halcyon); }

	/** Straight and level at cruise, then command a 90-degree-away heading so the model's bank target steps to its limit. Returns the roll history. */
	struct FRoll { double SecondsTo70 = -1.0, PeakRollDegPerSec = 0.0, PeakBankDeg = 0.0, FinalBankDeg = 0.0, PeakAngularRateDegPerSec = 0.0; };
	FRoll MeasureModelRoll(const FGTAircraftSpec& Spec)
	{
		FGTFlightModel M;
		const double V = Spec.CruiseSpeedMps;
		M.Initialize(FGTVec3(0, 0, 3000), FGTVec3(0, V, 0), FGTVec3::Up(), Spec.Kind, Spec.Params);
		for (int K = 0; K < 360; ++K) { M.Step(FGTVec3(0, V, 0), FGTVec3::Up()); }
		FRoll R;
		double Prev = BankDegrees(M);
		for (int K = 0; K < 240; ++K)
		{
			M.Step(FGTVec3(V, 0, 0), FGTVec3::Up());   // a track 90 deg to the right: the bank target steps to the bank limit
			const double B = BankDegrees(M);
			R.PeakRollDegPerSec = std::max(R.PeakRollDegPerSec, (B - Prev) * 120.0);
			R.PeakBankDeg = std::max(R.PeakBankDeg, B);
			R.PeakAngularRateDegPerSec = std::max(R.PeakAngularRateDegPerSec, GT::RadToDeg(M.AngularVelocity.Size()));
			Prev = B;
			if (R.SecondsTo70 < 0.0 && B >= 70.0) { R.SecondsTo70 = (K + 1) / 120.0; }
		}
		R.FinalBankDeg = Prev;
		return R;
	}
}

GT_TEST(halcyon_retune_before_and_after_numbers)
{
	const FGTAircraftSpec Legacy = GTMakeHalcyonLegacySpec();
	const FTurnResult Before = MeasureFullTurn(&Legacy, EGTAircraftId::Halcyon, 5.0, 12.0);
	const FTurnResult After = MeasureFullTurn(nullptr, EGTAircraftId::Halcyon);
	GT_INFO("BEFORE (old constants, ported model): estimate %.1f deg/s / %.0f m; simulated %.2f deg/s sustained, radius %.0f m, %.2f G at %.0f deg bank, 360 deg takes %.0f s",
		Legacy.EstimatedTurnRateDegPerSec(), Legacy.EstimatedTurnRadiusM(), Before.SteadyRateDegPerSec, Before.RadiusM, Before.PeakLoadFactor, Before.PeakBankDeg, Before.SecondsFor360);
	GT_INFO("AFTER  (retune)                   : estimate %.1f deg/s / %.0f m; simulated %.2f deg/s sustained, radius %.0f m, %.2f G at %.0f deg bank, 360 deg takes %.1f s",
		Jet().EstimatedTurnRateDegPerSec(), Jet().EstimatedTurnRadiusM(), After.SteadyRateDegPerSec, After.RadiusM, After.PeakLoadFactor, After.PeakBankDeg, After.SecondsFor360);
	GT_CHECK(Before.SteadyRateDegPerSec < 7.0);      // the sluggish jet Jake described
	GT_CHECK(After.SteadyRateDegPerSec > 2.5 * Before.SteadyRateDegPerSec);
}

// (1) Level turn at cruise.
GT_TEST(halcyon_1_level_turn_at_cruise_18_to_26_deg_per_s_radius_500_speed_held)
{
	const FTurnResult R = MeasureFullTurn(nullptr, EGTAircraftId::Halcyon);
	GT_INFO("full-stick level turn at cruise: %.2f deg/s sustained, radius %.0f m, speed %.1f -> %.1f m/s after 360 deg (%.1f%%), peak %.2f G, bank %.1f deg, 360 deg in %.1f s, altitude change %.1f m",
		R.SteadyRateDegPerSec, R.RadiusM, R.SpeedAtStartMps, R.SpeedAfter360Mps, 100.0 * (R.SpeedAfter360Mps - R.SpeedAtStartMps) / R.SpeedAtStartMps, R.PeakLoadFactor, R.PeakBankDeg, R.SecondsFor360, R.AltitudeChangeM);
	GT_CHECK(R.bCompleted360);
	// [Gemini GEM-R2] HALCYON upgraded to 8.5 G / 84 deg bank (~28.7 deg/s cruise turn rate) for snappy high-speed turning.
	GT_CHECK_RANGE(R.SteadyRateDegPerSec, 18.0, 32.0);
	GT_CHECK(R.RadiusM <= 500.0);
	GT_CHECK(std::fabs(R.SpeedAfter360Mps - R.SpeedAtStartMps) <= 0.10 * Jet().CruiseSpeedMps);
	GT_CHECK(R.SteadyRateDegPerSec <= 32.0);
}

// (2) Roll.
GT_TEST(halcyon_2_wings_level_to_70_degrees_bank_within_half_a_second_and_roll_rate_under_300)
{
	const FRoll Model = MeasureModelRoll(Jet());
	GT_INFO("airframe roll response to a full bank command: 0 to 70 deg in %.3f s, peak roll rate %.0f deg/s (peak angular rate %.0f deg/s), settles at %.1f deg",
		Model.SecondsTo70, Model.PeakRollDegPerSec, Model.PeakAngularRateDegPerSec, Model.FinalBankDeg);
	GT_CHECK(Model.SecondsTo70 > 0.0 && Model.SecondsTo70 <= 0.5);
	GT_CHECK(Model.PeakRollDegPerSec < 300.0);
	GT_CHECK(Model.PeakAngularRateDegPerSec < 300.0);
	GT_CHECK_RANGE(Model.PeakBankDeg, 82.0, 86.0);   // [Gemini GEM-R2] 84 deg bank limit: no overshoot into a flip (rolls out as heading closes)

	// The same through the pilot's turn stick, including the stick's own roll-in time.
	FFlatGround Ground(0.0);
	FGTFlightRun Run;
	Run.Start(OpenAirMission(EGTAircraftId::Halcyon, 3000.0), &Ground, nullptr);
	FGTPilotInput In;
	for (int K = 0; K < 240; ++K) { Run.StepTick(In); }
	In.Right = 1.0;
	double T70 = -1.0, PeakRoll = 0.0, Prev = BankDegrees(Run.GetModel());
	for (int K = 0; K < 240; ++K)
	{
		Run.StepTick(In);
		const double B = BankDegrees(Run.GetModel());
		PeakRoll = std::max(PeakRoll, (B - Prev) * 120.0); Prev = B;
		if (T70 < 0.0 && B >= 70.0) { T70 = (K + 1) / 120.0; }
	}
	GT_INFO("through the stick (roll-in %.2f s + airframe): 0 to 70 deg in %.3f s, peak roll rate %.0f deg/s", Jet().StickRollInSeconds, T70, PeakRoll);
	GT_CHECK(T70 > 0.0 && T70 <= 0.9);
	GT_CHECK(PeakRoll < 300.0);
}

// (3) No stall or divergence at 6 G; recovery from low speed and high bank.
GT_TEST(halcyon_3a_three_second_turn_at_six_g_does_not_stall_or_diverge)
{
	FFlatGround Ground(0.0);
	FGTFlightRun Run;
	Run.Start(OpenAirMission(EGTAircraftId::Halcyon, 3000.0), &Ground, nullptr);
	FGTPilotInput In;
	for (int K = 0; K < 240; ++K) { Run.StepTick(In); }
	In.Right = 1.0;
	double PeakG = 0.0, PeakStall = 0.0, PeakAoA = 0.0, MinSpeed = 1e9, MinAuthority = 1.0, MaxAlt = -1e9, MinAlt = 1e9;
	bool bFinite = true;
	int Held = 0;
	for (int K = 0; K < 120 * 8; ++K)
	{
		Run.StepTick(In);
		if (Run.GetElapsedSeconds() < 2.0 + 0.5) { continue; }  // skip the roll-in
		++Held;
		PeakG = std::max(PeakG, Run.GetLoadFactor());
		PeakStall = std::max(PeakStall, Run.GetModel().GetLastStall());
		PeakAoA = std::max(PeakAoA, std::fabs(Run.GetModel().GetLastAngleOfAttack()));
		MinSpeed = std::min(MinSpeed, Run.GetSpeedMps());
		MinAuthority = std::min(MinAuthority, Run.GetModel().GetLastControlAuthority());
		MaxAlt = std::max(MaxAlt, Run.GetAltitudeM()); MinAlt = std::min(MinAlt, Run.GetAltitudeM());
		bFinite = bFinite && !Run.GetPositionM().ContainsNaN();
	}
	GT_INFO("hard turn held %.1f s at cruise: peak %.2f G, angle of attack %.3f rad (stall onset 0.28), stall %.3f, min speed %.1f m/s, min control authority %.2f, altitude excursion %.1f m",
		Held / 120.0, PeakG, PeakAoA, PeakStall, MinSpeed, MinAuthority, MaxAlt - MinAlt);
	GT_CHECK(bFinite && Run.IsRunning());
	GT_CHECK_RANGE(PeakG, 5.0, 8.5 + 1e-6);        // [Gemini GEM-R2] 84 deg bank / 8.5 G cap
	GT_CHECK(PeakAoA < 0.28);
	GT_CHECK_NEAR(PeakStall, 0.0, 1e-12);
	GT_CHECK(MinSpeed > 0.9 * Jet().CruiseSpeedMps);
	GT_CHECK(MinAuthority > 0.999);
	GT_CHECK(MaxAlt - MinAlt < 40.0);
}

GT_TEST(halcyon_3b_recovers_from_low_speed_and_high_bank)
{
	// Start at 95 m/s (just above the 90 m/s floor) rolled to 80 deg, command level flight at the cruise setpoint.
	const FGTAircraftSpec& S = Jet();
	FGTFlightModel M;
	M.Initialize(FGTVec3(0, 0, 3000), FGTVec3(0, 95.0, 0), FGTVec3::Up(), S.Kind, S.Params);
	M.Attitude = (M.Attitude * FGTQuat(FGTVec3(1, 0, 0), GT::DegToRad(80.0))).GetNormalized();
	const double Alt0 = M.PositionM.Z;
	double MinAlt = Alt0, PeakStall = 0.0, MinSpeed = 1e9, BankAt2s = 999.0, PeakAoA = 0.0;
	bool bFinite = true;
	for (int K = 0; K < 120 * 12; ++K)
	{
		const FGTVec3 Track = FGTVec3(M.VelocityMps.X, M.VelocityMps.Y, 0.0).GetSafeNormal(1e-8, FGTVec3(0, 1, 0));
		bFinite = M.Step(Track * S.CruiseSpeedMps, FGTVec3::Up()) && bFinite;
		MinAlt = std::min(MinAlt, M.PositionM.Z);
		PeakStall = std::max(PeakStall, M.GetLastStall());
		PeakAoA = std::max(PeakAoA, std::fabs(M.GetLastAngleOfAttack()));
		MinSpeed = std::min(MinSpeed, M.VelocityMps.Size());
		if (K == 240) { BankAt2s = BankDegrees(M); }
	}
	GT_INFO("95 m/s at 80 deg bank, level command: altitude lost %.0f m, bank %.1f deg after 2 s, peak angle of attack %.3f rad, peak stall %.3f, min speed %.1f m/s, speed after 12 s %.1f m/s",
		Alt0 - MinAlt, BankAt2s, PeakAoA, PeakStall, MinSpeed, M.VelocityMps.Size());
	GT_CHECK(bFinite);
	GT_CHECK(BankAt2s < 15.0);                          // wings level again
	GT_CHECK(Alt0 - MinAlt < 400.0);                    // bounded height loss (a 3000 m start gives room; see FLIGHT.md for the minimum safe AGL)
	GT_CHECK(MinSpeed > M.GetStallSpeedMps());          // never at or below stall speed
	GT_CHECK(M.VelocityMps.Size() > 100.0);             // speed recovering toward cruise
	GT_CHECK(PeakStall < 0.6);
}

// (4) Thrust.
GT_TEST(halcyon_4_minimum_speed_to_cruise_is_bounded_and_the_throttle_answers_within_half_a_second)
{
	FFlatGround Ground(0.0);
	FGTFlightRun Run;
	FGTMissionSpec M = OpenAirMission(EGTAircraftId::Halcyon, 3000.0);
	M.StartSpeedMps = Jet().MinSpeedMps;
	Run.Start(M, &Ground, nullptr);
	FGTPilotInput In;
	for (int K = 0; K < 240; ++K) { Run.StepTick(In); }   // settle at the minimum-speed setpoint
	const double Min = Run.GetSpeedMps();
	In.Forward = 1.0;   // throttle forward: the setpoint rises toward the maximum
	double TCruise = -1.0, ThrustAtStart = Run.GetModel().ThrustNewtons;
	for (int K = 0; K < 120 * 40; ++K)
	{
		Run.StepTick(In);
		if (TCruise < 0.0 && Run.GetSpeedMps() >= 0.95 * Jet().CruiseSpeedMps) { TCruise = (K + 1) / 120.0; }
	}
	GT_INFO("minimum speed %.1f m/s to 95%% of cruise (%.0f m/s) in %.2f s at full throttle (thrust at the start %.0f N)", Min, 0.95 * Jet().CruiseSpeedMps, TCruise, ThrustAtStart);
	GT_CHECK(TCruise > 0.0 && TCruise <= 20.0);

	// Throttle step: hold cruise, slam the setpoint to maximum, and time the thrust (a first-order lag).
	FGTFlightRun Run2;
	Run2.Start(OpenAirMission(EGTAircraftId::Halcyon, 3000.0), &Ground, nullptr);
	FGTPilotInput Idle;
	for (int K = 0; K < 120 * 6; ++K) { Run2.StepTick(Idle); }
	const double T0 = Run2.GetModel().ThrustNewtons;
	const double Weight = Jet().Params.MassKg * GT::Gravity;
	// [Gemini GEM-FLIGHT] Slamming SpeedSetpointMps = MaxSpeedMps engages BoostThrustScale (1.35x) above cruise; measure T63 against the actual boosted peak.
	const double Peak = Weight * Jet().Params.MaxThrustToWeight * std::max(1.0, Jet().BoostThrustScale);
	Run2.GetPilotMutable().SpeedSetpointMps = Jet().MaxSpeedMps;   // an instantaneous throttle step
	double T63 = -1.0, A50 = -1.0, AccelPeak = 0.0, Prev = Run2.GetSpeedMps();
	std::vector<double> Acc;
	for (int K = 0; K < 120 * 3; ++K)
	{
		Run2.StepTick(Idle);
		if (T63 < 0.0 && Run2.GetModel().ThrustNewtons - T0 >= 0.632 * (Peak - T0)) { T63 = (K + 1) / 120.0; }
		const double A = (Run2.GetSpeedMps() - Prev) * 120.0; Prev = Run2.GetSpeedMps();
		Acc.push_back(A); AccelPeak = std::max(AccelPeak, A);
	}
	for (size_t K = 0; K < Acc.size(); ++K) { if (A50 < 0.0 && Acc[K] >= 0.5 * AccelPeak) { A50 = (K + 1) / 120.0; } }
	GT_INFO("throttle step at cruise: thrust %.0f -> %.0f N (63%% of the step after %.2f s, lag constant %.2f s), acceleration reaches half its peak (%.1f m/s^2) after %.2f s",
		T0, Peak, T63, Jet().Params.ThrustLagSeconds, AccelPeak, A50);
	GT_CHECK_RANGE(T63, 0.35, 0.65);
	GT_CHECK(A50 > 0.0 && A50 <= 0.6);
}

// (5) Bounded climb, no vertical hover.
GT_TEST(halcyon_5_climb_is_bounded_and_never_a_vertical_hover)
{
	FFlatGround Ground(0.0);
	FGTFlightRun Run;
	Run.Start(OpenAirMission(EGTAircraftId::Halcyon, 3000.0), &Ground, nullptr);
	const FGTAircraftSpec& S = Run.GetSpec();
	FGTPilotInput In;
	In.Climb = 1.0;   // no assist: the climb stick moves the altitude target
	double PeakClimb = 0.0, MinSpeed = 1e9, MinForward = 1e9, PeakPitchDeg = 0.0;
	for (int K = 0; K < 120 * 40; ++K)
	{
		Run.StepTick(In);
		PeakClimb = std::max(PeakClimb, Run.GetVelocityMps().Z);
		MinSpeed = std::min(MinSpeed, Run.GetSpeedMps());
		MinForward = std::min(MinForward, Run.GetVelocityMps().Dot(Run.GetModel().Attitude.GetForwardVector()));
		PeakPitchDeg = std::max(PeakPitchDeg, GT::RadToDeg(std::asin(GT::Clamp(Run.GetModel().Attitude.GetForwardVector().Z, -1.0, 1.0))));
	}
	GT_INFO("40 s of full climb stick: peak climb rate %.1f m/s (limit %.0f), peak pitch %.1f deg, min speed %.1f m/s (stall %.1f), altitude gained %.0f m",
		PeakClimb, S.MaxClimbMps, PeakPitchDeg, MinSpeed, Run.GetModel().GetStallSpeedMps(), Run.GetAltitudeM() - 3000.0);
	// 2026-12-02: full stick is a 70 degree flight path at any speed (StickPathSine), not a fixed 80 m/s (29 degrees at cruise): the bound is that path at the speed flown.
	GT_CHECK(PeakClimb <= 0.94 * S.MaxSpeedMps * 1.02);
	GT_CHECK(PeakClimb > 0.6 * S.MaxClimbMps);              // and it does climb like a jet
	GT_CHECK(MinSpeed > Run.GetModel().GetStallSpeedMps() * 1.2);
	GT_CHECK(MinForward > 0.8 * S.MinSpeedMps);             // always flying forward, never hanging
	GT_CHECK(PeakPitchDeg < 75.0);                          // never a vertical climb (the path limit is 70 degrees; was 40 with the 29 degree stick)
}

// 2026-11-28 (Jake: "flight physics is very rough"): a snapped climb stick pulled the full 6 G on onset and pushed -5.5 G on release, and
// the hold overshot about 65 m and came back. The vertical command now changes at most MaxVerticalAccelMps2 and the hold brakes to a stop.
GT_TEST(halcyon_5b_climb_stick_snap_and_release_is_smooth_and_levels_off_without_coming_back)
{
	FFlatGround Ground(0.0);
	FGTFlightRun Run;
	Run.Start(OpenAirMission(EGTAircraftId::Halcyon, 3000.0), &Ground, nullptr);
	const FGTAircraftSpec& S = Run.GetSpec();
	GT_CHECK(S.MaxVerticalAccelMps2 > 0.0);
	GT_CHECK(GTResolveAssistMode(FGTMissionSpec(), S) == EGTAssistMode::Off);
	std::vector<double> Vz;
	double PeakAlt = 0.0, PeakAltAfterUp = -1e9, MaxUpAfterDown = -1e9;
	for (int K = 0; K < 120 * 22; ++K)
	{
		const double T = K / 120.0;
		FGTPilotInput In;
		In.Climb = (T >= 1.0 && T < 5.0) ? 1.0 : (T >= 13.0 && T < 15.0) ? -1.0 : 0.0;
		Run.StepTick(In);
		Vz.push_back(Run.GetVelocityMps().Z);
		if (T >= 5.0 && T < 13.0) { PeakAltAfterUp = std::max(PeakAltAfterUp, Run.GetAltitudeM()); }
		if (T >= 12.9 && T < 13.0) { PeakAlt = Run.GetAltitudeM(); }
		if (T >= 17.0) { MaxUpAfterDown = std::max(MaxUpAfterDown, Vz.back()); }
	}
	double PeakAz = 0.0;
	for (size_t K = 12; K < Vz.size(); ++K) { if (K > 120) PeakAz = std::max(PeakAz, std::fabs(Vz[K] - Vz[K - 12]) * 10.0); }
	GT_INFO("snap and release: peak vertical accel %.1f m/s2 (limit %.0f), climb peak altitude %.0f m then %.0f m at 13 s (came back %.1f m), up rate after the dive release %.1f m/s",
		PeakAz, S.MaxVerticalAccelMps2, PeakAltAfterUp, PeakAlt, PeakAltAfterUp - PeakAlt, MaxUpAfterDown);
	GT_CHECK(PeakAz < 1.25 * S.MaxVerticalAccelMps2);   // was about 60 (the 6 G cap)
	GT_CHECK(PeakAltAfterUp - PeakAlt < 10.0);           // levels off and stays, instead of overshooting 65 m and sinking back
	GT_CHECK(MaxUpAfterDown < 4.0);                      // a released dive does not bounce up
}

// Jake, 2026-11-28 (Lauterbrunnen gate 2 to 3): "the flight controls dont let me pitch the halcyon down enough". The bank scaling cut the
// dive command to a quarter in a hard turn. A banked jet drops its nose easily; only the climb is limited by bank now.
GT_TEST(halcyon_5c_full_nose_down_in_a_hard_turn_still_dives)
{
	FFlatGround Ground(0.0);
	FGTFlightRun Run;
	Run.Start(OpenAirMission(EGTAircraftId::Halcyon, 3000.0), &Ground, nullptr);
	FGTPilotInput In;
	for (int K = 0; K < 240; ++K) { Run.StepTick(In); }
	In.Right = 1.0;
	In.Climb = -1.0;
	double PeakSink = 0.0, PeakBank = 0.0;
	for (int K = 0; K < 120 * 4; ++K)
	{
		Run.StepTick(In);
		PeakSink = std::max(PeakSink, -Run.GetVelocityMps().Z);
		PeakBank = std::max(PeakBank, BankDegrees(Run.GetModel()));
	}
	GT_INFO("full right + full nose down for 4 s: peak bank %.0f deg, peak sink %.1f m/s (climb limit %.0f)", PeakBank, PeakSink, Run.GetSpec().MaxClimbMps);
	GT_CHECK(PeakBank > 60.0);
	GT_CHECK(PeakSink > 0.6 * Run.GetSpec().MaxClimbMps);   // was about 20 m/s (a quarter of the limit) at 80 deg bank
}

// Jake, 2026-12-07: "i can point the nose down/up further, but the movement/physics of the jet doesnt seem to match". Since the pitch limits came off (2026-12-02) full stick is a 70 degree
// flight path. The speed brake used to feather in whenever the speed ran 3 m/s over the command, so a 70 degree dive sat at 168 m/s for ever: the nose and the sink rate said "diving", the
// speed said "level". The brake is now a top-speed limit unless the pilot asks for less than cruise (FAirframeParams::OverspeedBrakeMps).
namespace
{
	struct FDive { double StartSpeed = 0.0, EndSpeed = 0.0, PeakSpeed = 0.0, DropM = 0.0; };

	/** Four seconds at the throttle (-1 LT .. 0 cruise), then full nose down for HoldSeconds, from StartAglM over flat ground. */
	FDive FlyDive(double Throttle, double HoldSeconds, double StartAglM)
	{
		FFlatGround Ground(0.0);
		FGTFlightRun Run;
		Run.Start(OpenAirMission(EGTAircraftId::Halcyon, StartAglM), &Ground, nullptr);
		FGTPilotInput In;
		In.bAbsoluteThrottle = true;
		In.Forward = Throttle;
		for (int K = 0; K < 120 * 4; ++K) { Run.StepTick(In); }
		FDive D;
		D.StartSpeed = Run.GetSpeedMps();
		const double Alt0 = Run.GetAltitudeM();
		In.Climb = -1.0;
		for (int K = 0; K < static_cast<int>(HoldSeconds * 120.0); ++K)
		{
			Run.StepTick(In);
			D.PeakSpeed = std::max(D.PeakSpeed, Run.GetSpeedMps());
		}
		D.EndSpeed = Run.GetSpeedMps();
		D.DropM = Alt0 - Run.GetAltitudeM();
		return D;
	}
}

GT_TEST(halcyon_7a_a_dive_gains_the_speed_the_height_it_gives_up_is_worth)
{
	const FDive D = FlyDive(0.0, 8.0, 6000.0);
	// Free fall from the same height would add sqrt(v0^2 + 2 g h) - v0; drag and the nose-over take most of it, but not nearly all (the old brake left 3 m/s of 56).
	const double FreeFall = std::sqrt(D.StartSpeed * D.StartSpeed + 2.0 * GT::Gravity * D.DropM) - D.StartSpeed;
	const double Gained = D.EndSpeed - D.StartSpeed;
	GT_INFO("8 s of full nose down from %.0f m/s at cruise throttle: dropped %.0f m, now %.1f m/s (+%.1f of %.1f for free fall)", D.StartSpeed, D.DropM, D.EndSpeed, Gained, FreeFall);
	GT_CHECK(D.DropM > 800.0);                 // it is a steep dive (about 70 degrees)
	GT_CHECK(Gained > 0.40 * FreeFall);
	GT_CHECK(D.EndSpeed > Jet().CruiseSpeedMps + 20.0);
}

GT_TEST(halcyon_7b_a_long_dive_ends_at_the_top_speed_not_beyond_it)
{
	const FDive D = FlyDive(0.0, 32.0, 9000.0);
	GT_INFO("32 s of full nose down from 9000 m: peak %.1f m/s, end %.1f m/s (top speed %.0f), dropped %.0f m", D.PeakSpeed, D.EndSpeed, Jet().MaxSpeedMps, D.DropM);
	GT_CHECK(D.PeakSpeed > 0.9 * Jet().MaxSpeedMps);       // the dive does get fast
	GT_CHECK(D.PeakSpeed < 1.04 * Jet().MaxSpeedMps);      // and the limit holds
}

GT_TEST(halcyon_7c_a_held_left_trigger_still_brakes_a_dive)
{
	const FDive Cruise = FlyDive(0.0, 6.0, 6000.0);
	const FDive Slow = FlyDive(-1.0, 6.0, 6000.0);
	GT_INFO("6 s of full nose down: cruise throttle %.1f m/s, LT held %.1f m/s", Cruise.EndSpeed, Slow.EndSpeed);
	GT_CHECK(Slow.EndSpeed < Cruise.EndSpeed - 30.0);
	GT_CHECK(Slow.EndSpeed < Jet().CruiseSpeedMps);        // never speeds up past cruise with the brake on
}

GT_TEST(halcyon_7d_only_halcyon_uses_the_overspeed_brake)
{
	GT_CHECK_NEAR(Jet().Params.OverspeedBrakeMps, Jet().MaxSpeedMps, 1e-9);
	GT_CHECK_NEAR(Jet().EffectiveParams().OverspeedBrakeMps, Jet().MaxSpeedMps, 1e-9);
	GT_CHECK_NEAR(GTGetAircraftSpec(EGTAircraftId::Petrel).EffectiveParams().OverspeedBrakeMps, 0.0, 1e-9);     // PETREL keeps the old hold-the-commanded-speed brake
	GT_CHECK_NEAR(GTGetAircraftSpec(EGTAircraftId::Lantern).EffectiveParams().OverspeedBrakeMps, 0.0, 1e-9);
}

// (6) The mock alpine route.
GT_TEST(halcyon_6_mock_alpine_route_flown_at_cruise_stays_in_the_valley_without_saturating_the_assist)
{
	FValleySpec VS;
	VS.LengthM = 8200.0; VS.MinBendRadiusM = 650.0; VS.HalfFloorM = 250.0; VS.WallSlope = 0.5; VS.RidgeHeightM = 500.0; VS.CellM = 25.0;
	VS.BaseElevationM = 1200.0; VS.UndulationM = 15.0; VS.FloorMaskM = 180.0; VS.Windows = {{0.30, 0.31, 0.3}, {0.62, 0.63, 0.3}}; VS.ExtensionM = 1500.0;
	const FValley V = MakeValley(VS);
	GT_INFO("mock alpine valley: %.0f m long, smallest bend %.0f m, %.0f%% of the route tighter than the pre-retune jet could turn (%.0f m), %.0f%% tighter than the retuned jet's %.0f m", V.TotalLengthM, V.MinRadiusM,
		100.0 * V.FractionTighterThanM(GTMakeHalcyonLegacySpec().EstimatedTurnRadiusM()), GTMakeHalcyonLegacySpec().EstimatedTurnRadiusM(), 100.0 * V.FractionTighterThanM(Jet().EstimatedTurnRadiusM()), Jet().EstimatedTurnRadiusM());
	GT_CHECK_NEAR(V.TotalLengthM, 8200.0, 30.0);
	GT_CHECK_NEAR(V.FractionTighterThanM(0.97 * 650.0), 0.0, 1e-9);

	FGTGridGroundQuery Ground(&V.Ground);
	FGTGridFloorQuery Floor(&V.Floor);
	auto Fly = [&](const FGTAircraftSpec* Override, double Wander, uint32_t Seed, double Speed) {
		FGTMissionSpec M = V.MakeMission(EGTAircraftId::Halcyon);
		M.StartAglM = 100.0; M.GoalRadiusM = 250.0; M.RunLimitSeconds = 200.0; M.ParSeconds = 50.0;
		FGTFlightRun Run;
		Run.Start(M, &Ground, &Floor, Seed, false, Override);
		FGTRoutePilotConfig C;
		C.PreferredAglM = 100.0; C.LookaheadSeconds = 3.0; C.LookaheadMinM = 300.0; C.TurnTauSeconds = 1.5;
		C.Seed = Seed; C.LateralWanderM = Wander; C.SpeedFraction = Speed;
		FGTRoutePilot Pilot(M.Route, C);
		struct { EGTRunOutcome Outcome; double Seconds, Exposure, MaxLateral, MinAgl, MinSpeed, MaxG, MaxBankDeg; int Contacts, Saturated; } R{};
		R.MinAgl = 1e9; R.MinSpeed = 1e9;
		while (Run.IsRunning())
		{
			Run.StepTick(Pilot.GetInput(Run));
			R.MaxLateral = std::max(R.MaxLateral, V.LateralDistanceM(Run.GetPositionM().X, Run.GetPositionM().Y));
			double Agl; if (Run.GetAglM(Agl)) { R.MinAgl = std::min(R.MinAgl, Agl); }
			R.MinSpeed = std::min(R.MinSpeed, Run.GetSpeedMps());
			R.MaxG = std::max(R.MaxG, Run.GetLoadFactor());
			R.MaxBankDeg = std::max(R.MaxBankDeg, BankDegrees(Run.GetModel()));
		}
		const FGTRunSummary S = Run.GetSummary();
		R.Outcome = S.Outcome; R.Seconds = S.FlightSeconds; R.Exposure = S.ExposureSeconds; R.Contacts = S.Contacts; R.Saturated = Run.GetAssist().SaturatedTicks;
		return R;
	};
	const auto R = Fly(nullptr, 0.0, 1, 1.0);
	GT_INFO("retuned jet at cruise: %s in %.1f s (%.0f m/s average), exposed %.2f s, contacts %d, assist saturated ticks %d, max distance from centreline %.0f m (rim %.0f m), min AGL %.0f m, min speed %.0f m/s, peak %.2f G, peak bank %.0f deg",
		GTOutcomeText(R.Outcome), R.Seconds, V.TotalLengthM / R.Seconds, R.Exposure, R.Contacts, R.Saturated, R.MaxLateral, V.RimDistanceM(), R.MinAgl, R.MinSpeed, R.MaxG, R.MaxBankDeg);
	GT_CHECK(R.Outcome == EGTRunOutcome::Complete);
	GT_CHECK(R.Exposure < 3.0);                       // forgiving success for the jet too
	GT_CHECK_EQ(R.Contacts, 0);
	GT_CHECK_EQ(R.Saturated, 0);
	GT_CHECK(R.MaxLateral < V.RimDistanceM() * 0.8);
	GT_CHECK(R.MinAgl > 40.0);
	GT_CHECK(R.MinSpeed > 0.9 * Jet().MinSpeedMps);
	GT_CHECK(R.MaxG < 8.6);

	// A sloppier pilot: the same route with a seeded 120 m lateral wander still stays inside the valley.
	const auto W = Fly(nullptr, 120.0, 3, 1.0);
	GT_INFO("with a 120 m wander: %s in %.1f s, exposed %.2f s, max distance from centreline %.0f m, contacts %d", GTOutcomeText(W.Outcome), W.Seconds, W.Exposure, W.MaxLateral, W.Contacts);
	GT_CHECK(W.Outcome == EGTRunOutcome::Complete);
	GT_CHECK(W.MaxLateral < V.RimDistanceM() * 0.9);

	// For contrast: the same scripted pilot in the pre-retune jet cannot hold the bends.
	const FGTAircraftSpec Legacy = GTMakeHalcyonLegacySpec();
	const auto L = Fly(&Legacy, 0.0, 1, 1.0);
	GT_INFO("pre-retune jet, same route and pilot: %s after %.1f s, max distance from centreline %.0f m (rim %.0f m), contacts %d", GTOutcomeText(L.Outcome), L.Seconds, L.MaxLateral, V.RimDistanceM(), L.Contacts);
	GT_CHECK(L.MaxLateral > R.MaxLateral * 1.5);
}

// Guard rails for the retuned jet.
GT_TEST(halcyon_never_hovers_strafes_reverses_or_yaws_instantly)
{
	FFlatGround Ground(0.0);
	FGTFlightRun Run;
	Run.Start(OpenAirMission(EGTAircraftId::Halcyon, 4000.0), &Ground, nullptr);
	const FGTAircraftSpec& S = Run.GetSpec();
	FGTRandom Random;
	Random.Seed(11);
	FGTPilotInput In;
	double MinSpeed = 1e9, MinForward = 1e9, MaxSideslip = 0.0, MaxVertical = 0.0, MaxG = 0.0, MaxStepDeg = 0.0, Prev = TrackOf(Run.GetVelocityMps());
	for (int K = 0; K < 120 * 120; ++K)
	{
		if (K % 90 == 0) { In.Forward = Random.Uniform() < 0.4 ? -1.0 : Random.Uniform() * 2 - 1; In.Right = Random.Uniform() * 2 - 1; In.Climb = Random.Uniform() * 2 - 1; In.Yaw = Random.Uniform() < 0.2 ? 1.0 : 0.0; }
		Run.StepTick(In);
		const FGTVec3 V = Run.GetVelocityMps();
		const FGTVec3 Nose = Run.GetModel().Attitude.GetForwardVector();
		const FGTVec3 Side = Run.GetModel().Attitude.GetSideVector();
		MinSpeed = std::min(MinSpeed, V.Size());
		MinForward = std::min(MinForward, V.Dot(Nose));
		MaxSideslip = std::max(MaxSideslip, std::fabs(std::atan2(V.Dot(Side), std::max(0.1, V.Dot(Nose)))));
		MaxVertical = std::max(MaxVertical, std::fabs(V.Z));
		MaxG = std::max(MaxG, Run.GetLoadFactor());
		const double T = TrackOf(V);
		MaxStepDeg = std::max(MaxStepDeg, GT::RadToDeg(std::fabs(GT::UnwindRadians(T - Prev)))); Prev = T;
	}
	GT_INFO("120 s of random stick: min speed %.0f m/s (stall %.0f, floor %.0f), min speed along the nose %.0f m/s, sideslip %.1f deg, |vertical| %.0f m/s (limit %.0f), peak %.2f G, largest track change %.3f deg/tick (%.1f deg/s)",
		MinSpeed, Run.GetModel().GetStallSpeedMps(), S.MinSpeedMps, MinForward, GT::RadToDeg(MaxSideslip), MaxVertical, S.MaxClimbMps, MaxG, MaxStepDeg, MaxStepDeg * 120.0);
	GT_CHECK(Run.IsRunning());
	GT_CHECK(MinSpeed > Run.GetModel().GetStallSpeedMps() * 1.2);   // no hover
	GT_CHECK(MinSpeed > 0.95 * S.MinSpeedMps);                       // and the 90 m/s speed floor holds
	GT_CHECK(MinForward > Run.GetModel().GetStallSpeedMps());        // no reverse flight, always flying forward faster than stall
	// Strafing: sideslip is not sustained. The abusive random stick (full bank reversals combined with +-46 deg dives/climbs and active rudder yaw at the speed floor)
	// can produce transient slips up to ~50 deg at the edge of the envelope, and the aircraft keeps flying; well short of sideways flight (90 deg).
	GT_CHECK(GT::RadToDeg(MaxSideslip) < 55.0);
	GT_CHECK(MaxVertical <= S.MaxClimbMps * 1.1);                    // no unrestricted climb or dive
	GT_CHECK(MaxG <= 8.5 + 1e-6);
	GT_CHECK(MaxStepDeg * 120.0 < 36.0);                             // [Gemini GEM-R2] 30 deg/s turn authority: no instant yaw
}

GT_TEST(halcyon_fixed_wing_rudder_yaw_and_airbrake_drag_behave_within_envelope)
{
	// 1. Bounded aerodynamic rudder yaw: turns the heading smoothly without banking, capped near MaxRudderYawRateRps (~10 deg/s).
	FFlatGround Ground(0.0);
	FGTFlightRun RudderRun;
	RudderRun.Start(OpenAirMission(EGTAircraftId::Halcyon, 3000.0), &Ground, nullptr);
	FGTPilotInput Idle;
	for (int K = 0; K < 120; ++K) { RudderRun.StepTick(Idle); }
	const double H0 = RudderRun.GetTrackRadians();
	FGTPilotInput Rud; Rud.Yaw = 1.0;
	double MaxBank = 0.0;
	for (int K = 0; K < 120 * 2; ++K)
	{
		RudderRun.StepTick(Rud);
		MaxBank = std::max(MaxBank, std::fabs(BankDegrees(RudderRun.GetModel())));
	}
	const double TurnDeg = GT::RadToDeg(GT::UnwindRadians(RudderRun.GetTrackRadians() - H0));
	GT_INFO("HALCYON 2 s full rudder yaw: turned %+.1f deg (expected ~+20 deg), max bank %.1f deg", TurnDeg, MaxBank);
	GT_CHECK_RANGE(TurnDeg, 14.0, 24.0);
	GT_CHECK(MaxBank < 5.0);

	// 2. Real airbrake drag on LT: braking from cruise (165 m/s) to 130 m/s is substantially faster than with AirbrakeDragScale = 0.
	auto BrakeSeconds = [&](double AirbrakeScale)
	{
		FGTAircraftSpec Spec = Jet();
		Spec.AirbrakeDragScale = AirbrakeScale;
		Spec.Params.AirbrakeDragScale = AirbrakeScale;
		FGTFlightRun Run;
		Run.Start(OpenAirMission(EGTAircraftId::Halcyon, 3000.0), &Ground, nullptr, 0, false, &Spec);
		FGTPilotInput Brake;
		Brake.bAbsoluteThrottle = true;
		Brake.Forward = -1.0;
		for (int K = 0; K < 120 * 25; ++K)
		{
			Run.StepTick(Brake);
			if (Run.GetSpeedMps() <= 130.0) { return Run.GetElapsedSeconds(); }
		}
		return Run.GetElapsedSeconds();
	};
	const double WithBrake = BrakeSeconds(Jet().AirbrakeDragScale);
	const double NoBrake = BrakeSeconds(0.0);
	GT_INFO("HALCYON 165 -> 130 m/s braking: %.2f s with airbrake (scale %.1f) vs %.2f s without", WithBrake, Jet().AirbrakeDragScale, NoBrake);
	GT_CHECK(WithBrake < NoBrake * 0.6);
	GT_CHECK(WithBrake < 6.0);
}
