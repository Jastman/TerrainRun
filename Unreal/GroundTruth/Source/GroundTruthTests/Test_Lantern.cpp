// LANTERN (6 kg survey hexacopter) on the fixed-step path. It may hover and strafe; it must be fixed-step deterministic.
// All aircraft behaviour is fictional and illustrative.
#include "GTTestHarness.h"
#include "GTTestSupport.h"

using namespace GTTest;

namespace
{
	struct FHandling { double HoverDriftM = 0.0, SecondsTo90 = -1.0, PeakAccel = 0.0, StopSeconds = -1.0, StopDistanceM = 0.0, YawLagSeconds = 0.0, PeakTiltDeg = 0.0, ClimbMps = 0.0; };

	FHandling MeasureHandling(const FGTAircraftSpec* Override, EGTAircraftId Id)
	{
		FHandling H;
		FFlatGround Ground(0.0);
		const FGTAircraftSpec& Spec = Override ? *Override : GTGetAircraftSpec(Id);
		{
			FGTFlightRun Run;
			Run.Start(OpenAirMission(Id, 30.0), &Ground, nullptr, 0, false, Override);
			FGTPilotInput In;
			for (int K = 0; K < 120 * 10; ++K) { Run.StepTick(In); }
			H.HoverDriftM = (Run.GetPositionM() - FGTVec3(0, 0, 30)).Size();
			In.Forward = 1.0;
			double Prev = 0.0;
			for (int K = 0; K < 120 * 12; ++K)
			{
				Run.StepTick(In);
				const double V = Run.GetSpeedMps();
				if (K > 12) { H.PeakAccel = std::max(H.PeakAccel, (V - Prev) * 120.0); }
				Prev = V;
				H.PeakTiltDeg = std::max(H.PeakTiltDeg, BankDegrees(Run.GetModel()));
				if (H.SecondsTo90 < 0.0 && V >= 0.9 * Spec.MaxSpeedMps) { H.SecondsTo90 = (K + 1) / 120.0; }
			}
			In.Forward = 0.0;
			const double Y0 = Run.GetPositionM().Y;
			for (int K = 0; K < 120 * 10; ++K) { Run.StepTick(In); if (H.StopSeconds < 0.0 && Run.GetSpeedMps() < 0.5) { H.StopSeconds = (K + 1) / 120.0; } }
			H.StopDistanceM = Run.GetPositionM().Y - Y0;
		}
		{
			// Yaw lag: time for the nose to catch up with the commanded heading at full yaw stick (steady state lag / rate).
			FGTFlightRun Run;
			Run.Start(OpenAirMission(Id, 30.0), &Ground, nullptr, 0, false, Override);
			FGTPilotInput In;
			In.Yaw = 1.0;
			for (int K = 0; K < 120 * 3; ++K) { Run.StepTick(In); }
			const FGTVec3 F = Run.GetModel().Attitude.GetForwardVector();
			const double Lag = std::fabs(GT::UnwindRadians(Run.GetPilot().HeadingRadians - std::atan2(F.X, F.Y)));
			H.YawLagSeconds = Lag / GT::DegToRad(Spec.TurnRateDegPerSec);
		}
		{
			FGTFlightRun Run;
			Run.Start(OpenAirMission(Id, 30.0), &Ground, nullptr, 0, false, Override);
			FGTPilotInput In;
			In.Climb = 1.0;
			for (int K = 0; K < 120 * 6; ++K) { Run.StepTick(In); H.ClimbMps = std::max(H.ClimbMps, Run.GetVelocityMps().Z); }
		}
		return H;
	}
}

GT_TEST(lantern_spec_matches_old_model_constants)
{
	const FGTAircraftSpec& S = GTGetAircraftSpec(EGTAircraftId::Lantern);
	GT_CHECK(!S.IsFixedWing());
	GT_CHECK_NEAR(S.Params.MassKg, 6.0, 1e-9);
	GT_CHECK_NEAR(S.Params.ThrustLagSeconds, 0.12, 1e-9);
	GT_CHECK_NEAR(S.MaxSpeedMps, 14.0, 1e-9);
	GT_CHECK_NEAR(S.TurnRateDegPerSec, 80.0, 1e-9);
	// [Gemini GEM-FLIGHT] Responsive LANTERN tune adopted as default (35/12 attitude loop, 2.0 velocity response, 0.9 G lateral).
	GT_CHECK_NEAR(S.Params.AttitudeStiffness, 35.0, 1e-9);
	GT_CHECK_NEAR(S.Params.AttitudeDamping, 12.0, 1e-9);
	GT_CHECK_NEAR(S.Params.VelocityResponse, 2.0, 1e-9);
}

GT_TEST(lantern_hovers_and_strafes_and_reverses)
{
	// Multirotor privileges: hover with zero input, strafe sideways keeping the nose, fly backwards.
	FFlatGround Ground(0.0);
	FGTFlightRun Run;
	Run.Start(OpenAirMission(EGTAircraftId::Lantern, 30.0), &Ground, nullptr);
	FGTPilotInput In;
	for (int K = 0; K < 120 * 10; ++K) { Run.StepTick(In); }
	GT_CHECK((Run.GetPositionM() - FGTVec3(0, 0, 30)).Size() < 0.2);   // hover
	GT_CHECK(Run.GetSpeedMps() < 0.05);
	In.Right = 1.0;
	for (int K = 0; K < 120 * 6; ++K) { Run.StepTick(In); }
	const FGTVec3 V = Run.GetVelocityMps();
	const FGTVec3 Nose = Run.GetModel().Attitude.GetForwardVector();
	GT_INFO("strafe: velocity east %.2f north %.2f m/s, nose north component %.3f", V.X, V.Y, Nose.Y);
	GT_CHECK(V.X > 12.0);               // moves sideways at about full speed
	GT_CHECK(std::fabs(V.Y) < 1.0);
	GT_CHECK(Nose.Y > 0.95);            // while keeping its nose
	In = FGTPilotInput();
	In.Forward = -1.0;
	for (int K = 0; K < 120 * 8; ++K) { Run.StepTick(In); }
	GT_CHECK(Run.GetVelocityMps().Y < -10.0);   // reverse flight is allowed for the multirotor
}

GT_TEST(lantern_envelope_is_bounded)
{
	FFlatGround Ground(0.0);
	FGTFlightRun Run;
	Run.Start(OpenAirMission(EGTAircraftId::Lantern, 60.0), &Ground, nullptr);
	const FGTAircraftSpec& S = Run.GetSpec();
	FGTRandom Random;
	Random.Seed(5);
	FGTPilotInput In;
	double MaxHSpeed = 0.0, MaxUp = 0.0, MaxDown = 0.0;
	for (int K = 0; K < 120 * 60; ++K)
	{
		if (K % 60 == 0) { In.Forward = Random.Uniform() * 2 - 1; In.Right = Random.Uniform() * 2 - 1; In.Yaw = Random.Uniform() * 2 - 1; In.Climb = Random.Uniform() * 2 - 1; }
		Run.StepTick(In);
		const FGTVec3 V = Run.GetVelocityMps();
		MaxHSpeed = std::max(MaxHSpeed, V.Size2D());
		MaxUp = std::max(MaxUp, V.Z);
		MaxDown = std::max(MaxDown, -V.Z);
	}
	GT_INFO("60 s of random stick: horizontal speed peak %.2f m/s (max %.0f), climb %.2f m/s, descent %.2f m/s (limit %.1f)", MaxHSpeed, S.MaxSpeedMps, MaxUp, MaxDown, S.MaxClimbMps);
	GT_CHECK(MaxHSpeed <= S.MaxSpeedMps * 1.15);
	GT_CHECK(MaxUp <= S.MaxClimbMps * 1.15);
	GT_CHECK(MaxDown <= S.MaxClimbMps * 1.15);
	GT_CHECK(Run.IsRunning());
}

GT_TEST(lantern_is_fixed_step_deterministic_at_any_frame_rate)
{
	// The old multirotor Racer integrated velocity at frame dt, so frame rate changed the flight. Now the same stick
	// schedule (a function of sim time) gives bit-identical state at 30, 60, 144 fps, irregular frames and hitches.
	struct FScripted final : IGTInputSource
	{
		FGTPilotInput GetInput(const FGTFlightRun& Run) override
		{
			const double T = Run.GetElapsedSeconds();
			FGTPilotInput In;
			In.Forward = std::sin(T * 0.9);
			In.Right = 0.6 * std::sin(T * 1.7 + 1.0);
			In.Yaw = 0.8 * std::sin(T * 0.5);
			In.Climb = 0.4 * std::sin(T * 0.3);
			return In;
		}
	};
	FFlatGround Ground(0.0);
	const double Fps30[] = {1.0 / 30.0}, Fps144[] = {1.0 / 144.0}, Jitter[] = {0.011, 0.023, 0.016, 0.040, 0.007, 0.019}, Hitch[] = {1.0 / 60.0, 0.5};
	struct { const char* Name; const double* F; int N; } Cases[] = {{"30 fps", Fps30, 1}, {"144 fps", Fps144, 1}, {"jittered", Jitter, 6}, {"hitching", Hitch, 2}};
	FGTVec3 RefPos, RefVel; FGTQuat RefAtt;
	{
		FGTFlightRun Run;
		FScripted S;
		Run.Start(OpenAirMission(EGTAircraftId::Lantern, 80.0), &Ground, nullptr);
		while (Run.GetTickIndex() < 120 * 20) { Run.StepTick(S.GetInput(Run)); }
		RefPos = Run.GetPositionM(); RefVel = Run.GetVelocityMps(); RefAtt = Run.GetModel().Attitude;
		GT_INFO("reference after 20 s: position %.6f %.6f %.6f", RefPos.X, RefPos.Y, RefPos.Z);
	}
	for (const auto& C : Cases)
	{
		FGTFlightRun Run;
		FScripted S;
		Run.Start(OpenAirMission(EGTAircraftId::Lantern, 80.0), &Ground, nullptr);
		int I = 0;
		while (Run.GetTickIndex() < 120 * 20)
		{
			// Advance in whole frames; stop mid-frame at exactly 20 s by stepping ticks once close.
			if (Run.GetTickIndex() + 120 < 120 * 20) { Run.Advance(C.F[I++ % C.N], S); }
			else { Run.StepTick(S.GetInput(Run)); }
		}
		const bool bSame = Run.GetPositionM().X == RefPos.X && Run.GetPositionM().Y == RefPos.Y && Run.GetPositionM().Z == RefPos.Z
			&& Run.GetVelocityMps().X == RefVel.X && Run.GetModel().Attitude.W == RefAtt.W;
		GT_INFO("%-9s -> bit-identical to the fixed-tick run: %s", C.Name, bSame ? "yes" : "NO");
		GT_CHECK(bSame);
	}
}

GT_TEST(lantern_handling_numbers_base_and_proposed_tune)
{
	const FHandling Base = MeasureHandling(nullptr, EGTAircraftId::Lantern);
	FGTAircraftSpec Tuned = GTMakeLanternResponsiveSpec();
	const FHandling Better = MeasureHandling(&Tuned, EGTAircraftId::Lantern);
	GT_INFO("BASE      hover drift %.3f m | 0 to 90%% of 14 m/s in %.2f s (peak %.1f m/s^2, tilt %.0f deg) | stop from full speed %.2f s / %.1f m | yaw lag %.2f s | climb %.1f m/s",
		Base.HoverDriftM, Base.SecondsTo90, Base.PeakAccel, Base.PeakTiltDeg, Base.StopSeconds, Base.StopDistanceM, Base.YawLagSeconds, Base.ClimbMps);
	GT_INFO("PROPOSED  hover drift %.3f m | 0 to 90%% of 14 m/s in %.2f s (peak %.1f m/s^2, tilt %.0f deg) | stop from full speed %.2f s / %.1f m | yaw lag %.2f s | climb %.1f m/s",
		Better.HoverDriftM, Better.SecondsTo90, Better.PeakAccel, Better.PeakTiltDeg, Better.StopSeconds, Better.StopDistanceM, Better.YawLagSeconds, Better.ClimbMps);
	// [Gemini GEM-FLIGHT] Responsive tune is now the default LANTERN spec, so Base already achieves fast accel/stop and matches Better.
	GT_CHECK(Base.HoverDriftM < 0.1);
	GT_CHECK_RANGE(Base.SecondsTo90, 1.0, 2.5);
	GT_CHECK_RANGE(Base.StopDistanceM, 6.0, 20.0);
	GT_CHECK(Base.YawLagSeconds < 0.6);
	GT_CHECK_NEAR(Better.SecondsTo90, Base.SecondsTo90, 1e-6);
	GT_CHECK_NEAR(Better.StopDistanceM, Base.StopDistanceM, 1e-6);
	GT_CHECK(Better.PeakTiltDeg < 55.0);
}

GT_TEST(lantern_neutral_climb_holds_altitude_during_turns)
{
	// [Gemini GEM-FLIGHT] Neutral climb stick latches AltHoldM and eliminates multirotor turning sink.
	FFlatGround Ground(0.0);
	FGTFlightRun Run;
	Run.Start(OpenAirMission(EGTAircraftId::Lantern, 30.0), &Ground, nullptr);
	FGTPilotInput In;
	In.Forward = 0.8;
	In.Yaw = 0.7;
	In.Climb = 0.0;
	double MinAlt = 1e9, MaxAlt = -1e9;
	for (int K = 0; K < 120 * 10; ++K)
	{
		Run.StepTick(In);
		MinAlt = std::min(MinAlt, Run.GetAltitudeM());
		MaxAlt = std::max(MaxAlt, Run.GetAltitudeM());
	}
	GT_INFO("LANTERN 10 s turning at neutral climb: altitude %.2f .. %.2f m (start 30.0 m)", MinAlt, MaxAlt);
	GT_CHECK(MinAlt > 29.0 && MaxAlt < 31.0);
}

GT_TEST(lantern_assist_holds_height_above_rising_ground_and_may_hover)
{
	// A 26 degree hill (slope 0.5) is steeper than the hex can climb at 8 m/s (4 m/s limit), so the assist does saturate here, and says so
	// (the check is that clearance still holds). A hill the hex flies into: the assist lifts the target ahead of time, within the climb limit, and the hex can stop
	// and hover over the crest.
	struct FHill final : IGTGroundQuery
	{
		bool GetGroundHeightM(double, double N, double& Out) const override { Out = N < 40.0 ? 0.0 : std::min(30.0, (N - 40.0) * 0.5); return true; }
	} Ground;
	FGTMissionSpec M = OpenAirMission(EGTAircraftId::Lantern, 9.0, true);
	FGTFlightRun Run;
	Run.Start(M, &Ground, nullptr);
	FGTPilotInput In;
	In.Forward = 0.6;
	double MinAgl = 1e9;
	for (int K = 0; K < 120 * 20; ++K) { Run.StepTick(In); double Agl; if (Run.GetAglM(Agl)) { MinAgl = std::min(MinAgl, Agl); } }
	GT_INFO("over a 30 m hill: min AGL %.1f m (min band %.0f m), contacts %d, saturated ticks %d, altitude %.1f m", MinAgl, Run.GetSpec().Assist.MinAglM, Run.GetContacts(), Run.GetAssist().SaturatedTicks, Run.GetAltitudeM());
	GT_CHECK(MinAgl >= Run.GetSpec().Assist.MinAglM * 0.7);
	GT_CHECK_EQ(Run.GetContacts(), 0);
	In = FGTPilotInput();
	for (int K = 0; K < 120 * 12; ++K) { Run.StepTick(In); }
	GT_CHECK(Run.GetSpeedMps() < 0.3);   // it hovers
	double Agl = 0.0;
	GT_CHECK(Run.GetAglM(Agl));
	GT_CHECK(Agl >= Run.GetSpec().Assist.MinAglM && Agl <= Run.GetSpec().Assist.MaxAglM);
}

GT_TEST(lantern_forgiving_success_on_a_canyon)
{
	FValleySpec S;
	S.LengthM = 700.0; S.MinBendRadiusM = 60.0; S.HalfFloorM = 25.0; S.WallSlope = 1.0; S.RidgeHeightM = 60.0; S.CellM = 2.5;
	S.BaseElevationM = 600.0; S.UndulationM = 2.0; S.FloorMaskM = 28.0; S.Windows = {{0.5, 0.52, 0.3}}; S.ExtensionM = 150.0;
	const FValley V = MakeValley(S);
	FGTGridGroundQuery Ground(&V.Ground);
	FGTGridFloorQuery Floor(&V.Floor);
	FGTMissionSpec M = V.MakeMission(EGTAircraftId::Lantern);
	M.StartAglM = 9.0; M.GoalRadiusM = 15.0; M.RunLimitSeconds = 150.0; M.ParSeconds = 50.0;
	FGTFlightRun Run;
	Run.Start(M, &Ground, &Floor);
	FGTRoutePilotConfig C;
	C.PreferredAglM = 9.0;
	C.SpeedFraction = 0.85;
	C.LookaheadSeconds = 1.5;
	C.LookaheadMinM = 12.0;
	FGTRoutePilot Pilot(M.Route, C);
	double MaxLateral = 0.0, MinAgl = 1e9;
	while (Run.IsRunning())
	{
		Run.StepTick(Pilot.GetInput(Run));
		MaxLateral = std::max(MaxLateral, V.LateralDistanceM(Run.GetPositionM().X, Run.GetPositionM().Y));
		double Agl; if (Run.GetAglM(Agl)) { MinAgl = std::min(MinAgl, Agl); }
	}
	const FGTRunSummary R = Run.GetSummary();
	GT_INFO("canyon %.0f m, min bend radius %.0f m: %s in %.1f s, exposed %.2f s, contacts %d, saturated ticks %d, min AGL %.1f m, max distance from centreline %.0f m (rim %.0f m)",
		V.TotalLengthM, V.MinRadiusM, GTOutcomeText(R.Outcome), R.FlightSeconds, R.ExposureSeconds, R.Contacts, Run.GetAssist().SaturatedTicks, MinAgl, MaxLateral, V.RimDistanceM());
	GT_CHECK(R.Outcome == EGTRunOutcome::Complete);
	GT_CHECK(R.ExposureSeconds < 3.0);
	GT_CHECK_EQ(R.Contacts, 0);
	GT_CHECK_EQ(Run.GetAssist().SaturatedTicks, 0);
	GT_CHECK(MaxLateral < V.RimDistanceM());
	// Budget check (a finding, see FLIGHT.md): the mission budget is 47 s, but a 14 m/s maximum covers only about 660 m in 47 s
	// even in a straight line, so 0.7 km needs about 50 s flat out and about 60 s to 70 s through bends.
	GT_INFO("straight-line floor for %.0f m at 14 m/s: %.1f s; flown with bends at 85%% speed: %.1f s (par given: %.0f s)", V.TotalLengthM, V.TotalLengthM / 14.0, R.FlightSeconds, M.ParSeconds);
	GT_CHECK(R.FlightSeconds < 80.0);
}
