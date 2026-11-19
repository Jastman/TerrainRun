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
	struct FRoll { double SecondsTo70 = -1.0, PeakRollDegPerSec = 0.0, FinalBankDeg = 0.0, PeakAngularRateDegPerSec = 0.0; };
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
	GT_CHECK_RANGE(R.SteadyRateDegPerSec, 18.0, 26.0);
	GT_CHECK(R.RadiusM <= 500.0);
	GT_CHECK(std::fabs(R.SpeedAfter360Mps - R.SpeedAtStartMps) <= 0.10 * Jet().CruiseSpeedMps);
	GT_CHECK(R.SteadyRateDegPerSec <= 26.0);   // not past about 26 deg/s: stays "F-16", not "Special 300"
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
	GT_CHECK_RANGE(Model.FinalBankDeg, 78.0, 82.0);   // and it stops at the bank limit: no overshoot into a flip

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
	GT_CHECK_RANGE(PeakG, 5.0, 6.0 + 1e-6);        // reaches the 80 deg bank limit, never beyond 6 G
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
	const double Peak = Weight * Jet().Params.MaxThrustToWeight;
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
	GT_CHECK(PeakClimb <= S.MaxClimbMps * 1.1);
	GT_CHECK(PeakClimb > 0.6 * S.MaxClimbMps);              // and it does climb like a jet
	GT_CHECK(MinSpeed > Run.GetModel().GetStallSpeedMps() * 1.2);
	GT_CHECK(MinForward > 0.8 * S.MinSpeedMps);             // always flying forward, never hanging
	GT_CHECK(PeakPitchDeg < 40.0);                          // never a vertical climb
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
	GT_CHECK(R.MaxG < 6.1);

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
	// Strafing: sideslip is not sustained. The abusive random stick (full bank reversals combined with dives at the speed floor)
	// can still produce transient slips of 20 to 40 deg at the edge of the envelope, and the aircraft keeps flying; FLIGHT.md
	// lists this as a known limit. The check here is that it stays well short of a sideways flight (90 deg).
	GT_CHECK(GT::RadToDeg(MaxSideslip) < 45.0);
	GT_CHECK(MaxVertical <= S.MaxClimbMps * 1.1);                    // no unrestricted climb or dive
	GT_CHECK(MaxG <= 6.0 + 1e-6);
	GT_CHECK(MaxStepDeg * 120.0 < 30.0);                             // never turns faster than about 26 deg/s: no instant yaw
}
