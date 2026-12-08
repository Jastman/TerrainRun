// WREN, the Cesium camera quad (0.30 m, 0.3 kg): TERRAIN RUN ARCADE's fourth aircraft (2026-12-07). A multirotor, so it may hover, strafe and reverse (FLIGHT.md); it is
// quicker on the sticks than LANTERN, calmer than MOTH, and a slow bump only bounces. Also here: every aircraft id is complete in the plain-C++ registries and in the
// shipped data (so the next aircraft cannot be half added), the fixed wings still never hover, and the guest table that lets WREN fly LANTERN's Zion mission
// (Arcade/GTArcadeGuest.h). All aircraft behaviour is fictional and illustrative.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "Aircraft/GTAircraftVisualData.h"
#include "Arcade/GTArcadeGuest.h"
#include "Cameras/GTChaseCamera.h"
#include "Flight/GTFlightRun.h"
#include "Flight/GTRoutePilot.h"
#include "GTTestHarness.h"
#include "GTTestSupport.h"
#include "Greybox/GTGreyboxMission.h"
#include "UI/GTUILogic.h"

using namespace GTTest;

namespace
{
	std::string GTWRRoot()
	{
		std::string Here = __FILE__;
		const size_t Slash = Here.find_last_of('/');
		return (Slash == std::string::npos ? std::string(".") : Here.substr(0, Slash)) + "/../..";   // Unreal/GroundTruth
	}

	bool GTWRReadBytes(const std::string& Path, std::vector<uint8_t>& Out)
	{
		std::ifstream In(Path, std::ios::binary);
		if (!In) { return false; }
		Out.assign(std::istreambuf_iterator<char>(In), std::istreambuf_iterator<char>());
		return true;
	}

	/** Models and pictures are in Git LFS: a checkout without the LFS files has a small text pointer in place of each, which still shows the file belongs to the project. */
	bool GTWRIsLfsPointer(const std::vector<uint8_t>& Bytes)
	{
		const std::string Head = "version https://git-lfs";
		return Bytes.size() >= Head.size() && std::equal(Head.begin(), Head.end(), Bytes.begin(), [](char A, uint8_t B) { return static_cast<uint8_t>(A) == B; });
	}

	/** A text file of the project (path relative to Unreal/GroundTruth). */
	bool GTWRReadText(const std::string& Relative, std::string& Out)
	{
		std::vector<uint8_t> Bytes;
		if (!GTWRReadBytes(GTWRRoot() + "/" + Relative, Bytes)) { return false; }
		Out.assign(Bytes.begin(), Bytes.end());
		return true;
	}

	FGTReadProjectFile GTWRReader()
	{
		const std::string Root = GTWRRoot();
		return [Root](const std::string& Relative, std::vector<uint8_t>& Out) { return GTWRReadBytes(Root + "/" + Relative, Out); };
	}

	bool GTWRIsMultirotor(EGTAircraftId Id) { return Id == EGTAircraftId::Lantern || Id == EGTAircraftId::Moth || Id == EGTAircraftId::Wren; }

	struct FGTWRHandling
	{
		double HoverDriftM = 0.0, SecondsTo10 = -1.0, SecondsTo90 = -1.0, PeakTiltDeg = 0.0, PeakTiltRateDegPerSec = 0.0;
		double StopSeconds = -1.0, StopDistanceM = 0.0, BackslideMps = 0.0, YawLagSeconds = 0.0, ClimbMps = 0.0;
	};

	/** The same manoeuvres for any multirotor in open air: hover, full stick ahead, release, full yaw, full climb. */
	FGTWRHandling GTWRMeasure(EGTAircraftId Id)
	{
		FGTWRHandling H;
		FFlatGround Ground(0.0);
		const FGTAircraftSpec& Spec = GTGetAircraftSpec(Id);
		{
			FGTFlightRun Run;
			Run.Start(OpenAirMission(Id, 30.0), &Ground, nullptr);
			FGTPilotInput In;
			for (int K = 0; K < 120 * 10; ++K) { Run.StepTick(In); }
			H.HoverDriftM = (Run.GetPositionM() - FGTVec3(0, 0, 30)).Size();
			In.Forward = 1.0;
			for (int K = 0; K < 120 * 12; ++K)
			{
				Run.StepTick(In);
				const double V = Run.GetSpeedMps();
				H.PeakTiltDeg = std::max(H.PeakTiltDeg, BankDegrees(Run.GetModel()));
				H.PeakTiltRateDegPerSec = std::max(H.PeakTiltRateDegPerSec, GT::RadToDeg(Run.GetModel().AngularVelocity.Size()));
				if (H.SecondsTo10 < 0.0 && V >= 10.0) { H.SecondsTo10 = (K + 1) / 120.0; }
				if (H.SecondsTo90 < 0.0 && V >= 0.9 * Spec.MaxSpeedMps) { H.SecondsTo90 = (K + 1) / 120.0; }
			}
			In.Forward = 0.0;
			const double Y0 = Run.GetPositionM().Y;
			for (int K = 0; K < 120 * 10; ++K)
			{
				Run.StepTick(In);
				H.PeakTiltRateDegPerSec = std::max(H.PeakTiltRateDegPerSec, GT::RadToDeg(Run.GetModel().AngularVelocity.Size()));
				H.BackslideMps = std::max(H.BackslideMps, -Run.GetVelocityMps().Y);
				if (H.StopSeconds < 0.0 && Run.GetSpeedMps() < 0.5) { H.StopSeconds = (K + 1) / 120.0; }
			}
			H.StopDistanceM = Run.GetPositionM().Y - Y0;
		}
		{
			// Yaw lag: time for the nose to catch up with the commanded heading at full yaw stick (steady state lag / rate).
			FGTFlightRun Run;
			Run.Start(OpenAirMission(Id, 30.0), &Ground, nullptr);
			FGTPilotInput In;
			In.Yaw = 1.0;
			for (int K = 0; K < 120 * 3; ++K) { Run.StepTick(In); }
			const FGTVec3 F = Run.GetModel().Attitude.GetForwardVector();
			const double Lag = std::fabs(GT::UnwindRadians(Run.GetPilot().HeadingRadians - std::atan2(F.X, F.Y)));
			H.YawLagSeconds = Lag / GT::DegToRad(Spec.TurnRateDegPerSec);
		}
		{
			FGTFlightRun Run;
			Run.Start(OpenAirMission(Id, 30.0), &Ground, nullptr);
			FGTPilotInput In;
			In.Climb = 1.0;
			for (int K = 0; K < 120 * 6; ++K) { Run.StepTick(In); H.ClimbMps = std::max(H.ClimbMps, Run.GetVelocityMps().Z); }
		}
		return H;
	}

	/** Flat ground, then a 45 degree bank 3 m high across the way north (it starts 60 m north of the start). */
	struct FGTWRBank final : IGTGroundQuery
	{
		bool GetGroundHeightM(double, double N, double& Out) const override { Out = N < 60.0 ? 0.0 : std::min(3.0, N - 60.0); return true; }
	};

	struct FGTWRBump { bool bCrashed = false; bool bRunning = false; int Contacts = 0; double SpeedAtBankMps = 0.0; double CrashSpeedMps = 0.0; };

	/** Flies north one metre above the flat into the bank at a held speed, with crashes on (as the game has them, gt.Flight.Crash). */
	FGTWRBump GTWRFlyIntoBank(EGTAircraftId Id, double SpeedMps)
	{
		FGTWRBank Ground;
		FGTMissionSpec M = OpenAirMission(Id, 1.0);
		M.bCrashOnImpact = true;
		FGTFlightRun Run;
		Run.Start(M, &Ground, nullptr);
		FGTPilotInput In;
		In.Forward = SpeedMps / GTGetAircraftSpec(Id).MaxSpeedMps;
		FGTWRBump B;
		for (int K = 0; K < 120 * 25 && Run.IsRunning(); ++K)
		{
			if (Run.GetContacts() == 0 && Run.GetPositionM().Y < 60.0) { B.SpeedAtBankMps = Run.GetSpeedMps(); }
			Run.StepTick(In);
		}
		B.bCrashed = Run.GetOutcome() == EGTRunOutcome::Crashed;
		B.bRunning = Run.IsRunning();
		B.Contacts = Run.GetContacts();
		B.CrashSpeedMps = Run.GetCrash().SpeedMps;
		return B;
	}

	struct FGTWRFlown
	{
		EGTAircraftId Flown = EGTAircraftId::Count;
		EGTRunOutcome Outcome = EGTRunOutcome::None;
		double Seconds = 0.0, ExposureSeconds = 0.0, TopSpeedMps = 0.0, StartAglM = 0.0;
		int Contacts = 0, WallContacts = 0, GatesPassed = 0, GatesTotal = 0;
	};

	/** A loaded mission flown by the scripted route follower the way the game starts a run (Greybox/GTGreyboxPawn.cpp PrepareRun): crashes on, the corridor, the start-height rule. */
	FGTWRFlown GTWRFly(const FGTGreyboxMission& M, double HugM)
	{
		FGTGridGroundQuery Ground(&M.Ground);
		FGTGridFloorQuery Floor(&M.Floor);
		FGTMissionSpec Spec = M.Spec;
		Spec.bCrashOnImpact = true;
		GTAdjustStartHeight(Spec, Ground, Floor, 5.0, 0.6, nullptr);
		FGTFlightRun Run;
		Run.SetCorridor(M.bHasCorridor ? &M.Corridor : nullptr);
		Run.Start(Spec, &Ground, &Floor, 1, false, M.GetSpecOverride());
		FGTRoutePilotConfig C;
		C.PreferredAglM = HugM;
		FGTRoutePilot Pilot(Spec.Route, C);
		FGTWRFlown F;
		F.Flown = Run.GetSpec().Id;
		Run.GetAglM(F.StartAglM);
		for (int I = 0; I < 120 * 400 && Run.IsRunning(); ++I)
		{
			Run.StepTick(Pilot.GetInput(Run));
			F.TopSpeedMps = std::max(F.TopSpeedMps, Run.GetSpeedMps());
		}
		const FGTRunSummary S = Run.GetSummary();
		F.Outcome = Run.GetOutcome();
		F.Seconds = S.FlightSeconds;
		F.ExposureSeconds = S.ExposureSeconds;
		F.Contacts = S.Contacts;
		F.WallContacts = Run.GetCorridorStats().WallContacts;
		F.GatesPassed = S.GatesPassed;
		F.GatesTotal = S.GatesTotal;
		return F;
	}

	/** Stand-ins for the flow's Choose cards and globe pins: the guest helpers only read MissionId. */
	struct FGTWRRow { std::string MissionId; };
}

// ---------------------------------------------------------------------------------------------------------------------
// The flight model
// ---------------------------------------------------------------------------------------------------------------------

GT_TEST(wren_spec_is_a_small_light_forgiving_multirotor)
{
	const FGTAircraftSpec& S = GTGetAircraftSpec(EGTAircraftId::Wren);
	const FGTAircraftSpec& Lantern = GTGetAircraftSpec(EGTAircraftId::Lantern);
	const FGTAircraftSpec& Moth = GTGetAircraftSpec(EGTAircraftId::Moth);
	GT_CHECK(S.Id == EGTAircraftId::Wren && std::string(S.Name) == "WREN");
	GT_CHECK(!S.IsFixedWing());
	GT_CHECK_NEAR(S.Params.MassKg, 0.3, 1e-9);
	GT_CHECK_NEAR(S.MaxSpeedMps, 16.0, 1e-9);
	GT_CHECK_NEAR(S.MaxClimbMps, 5.0, 1e-9);
	GT_CHECK_NEAR(S.TurnRateDegPerSec, 120.0, 1e-9);
	GT_CHECK_NEAR(S.Params.VelocityResponse, 2.4, 1e-9);
	GT_CHECK_NEAR(S.Params.MaxLateralAccel, GT::Gravity, 1e-9);
	GT_CHECK_NEAR(S.GetHullRadiusM(), 0.15, 1e-9);            // the airframe is 0.30 m across
	GT_CHECK_NEAR(S.ContactClearanceM, 0.12, 1e-9);
	GT_CHECK_NEAR(S.CrashMinSpeedMps, 6.0, 1e-9);
	GT_CHECK(S.MinSpeedMps == 0.0 && S.CruiseSpeedMps == 0.0 && S.SlowSpeedMps == 0.0 && S.BoostSpeedMps == 0.0);   // a multirotor has no speed setpoint range and no boost
	GT_CHECK(S.Assist.DefaultMode == EGTAssistMode::Off);     // the player flies its height, like the other aircraft
	// Where it sits among the multirotors: quicker than LANTERN on every stick, never as sharp as MOTH, and the most forgiving of the three in a bump.
	GT_CHECK(S.MaxSpeedMps > Lantern.MaxSpeedMps && S.MaxSpeedMps < Moth.MaxSpeedMps);
	GT_CHECK(S.MaxClimbMps > Lantern.MaxClimbMps && S.MaxClimbMps < Moth.MaxClimbMps);
	GT_CHECK(S.TurnRateDegPerSec > Lantern.TurnRateDegPerSec && S.TurnRateDegPerSec < Moth.TurnRateDegPerSec);
	GT_CHECK(S.Params.VelocityResponse > Lantern.Params.VelocityResponse && S.Params.VelocityResponse < Moth.Params.VelocityResponse);
	GT_CHECK(S.Params.MaxLateralAccel > Lantern.Params.MaxLateralAccel && S.Params.MaxLateralAccel < Moth.Params.MaxLateralAccel);
	GT_CHECK(S.CrashMinSpeedMps > Lantern.CrashMinSpeedMps && S.CrashMinSpeedMps > Moth.CrashMinSpeedMps);
	GT_CHECK(S.GetHullRadiusM() < Lantern.GetHullRadiusM());
	// The attitude loop is close to critically damped (damping / (2 sqrt(stiffness)) about 1): quick, with no wobble.
	GT_CHECK_RANGE(S.Params.AttitudeDamping / (2.0 * std::sqrt(S.Params.AttitudeStiffness)), 0.9, 1.1);
}

GT_TEST(wren_hovers_and_strafes_and_reverses)
{
	// Multirotor privileges: hover with zero input, strafe sideways keeping the nose, fly backwards.
	FFlatGround Ground(0.0);
	FGTFlightRun Run;
	Run.Start(OpenAirMission(EGTAircraftId::Wren, 30.0), &Ground, nullptr);
	FGTPilotInput In;
	for (int K = 0; K < 120 * 10; ++K) { Run.StepTick(In); }
	GT_CHECK((Run.GetPositionM() - FGTVec3(0, 0, 30)).Size() < 0.2);   // hover
	GT_CHECK(Run.GetSpeedMps() < 0.05);
	In.Right = 1.0;
	for (int K = 0; K < 120 * 6; ++K) { Run.StepTick(In); }
	const FGTVec3 V = Run.GetVelocityMps();
	const FGTVec3 Nose = Run.GetModel().Attitude.GetForwardVector();
	GT_INFO("strafe: velocity east %.2f north %.2f m/s, nose north component %.3f", V.X, V.Y, Nose.Y);
	GT_CHECK(V.X > 0.85 * Run.GetSpec().MaxSpeedMps);   // moves sideways at about full speed
	GT_CHECK(std::fabs(V.Y) < 1.0);
	GT_CHECK(Nose.Y > 0.95);                            // while keeping its nose
	In = FGTPilotInput();
	In.Forward = -1.0;
	for (int K = 0; K < 120 * 8; ++K) { Run.StepTick(In); }
	GT_CHECK(Run.GetVelocityMps().Y < -0.7 * Run.GetSpec().MaxSpeedMps);   // reverse flight is allowed for the multirotor
}

GT_TEST(wren_envelope_is_bounded)
{
	FFlatGround Ground(0.0);
	FGTFlightRun Run;
	Run.Start(OpenAirMission(EGTAircraftId::Wren, 60.0), &Ground, nullptr);
	const FGTAircraftSpec& S = Run.GetSpec();
	FGTRandom Random;
	Random.Seed(5);
	FGTPilotInput In;
	double MaxHSpeed = 0.0, MaxUp = 0.0, MaxDown = 0.0, MaxTilt = 0.0;
	for (int K = 0; K < 120 * 60; ++K)
	{
		if (K % 60 == 0) { In.Forward = Random.Uniform() * 2 - 1; In.Right = Random.Uniform() * 2 - 1; In.Yaw = Random.Uniform() * 2 - 1; In.Climb = Random.Uniform() * 2 - 1; }
		Run.StepTick(In);
		const FGTVec3 V = Run.GetVelocityMps();
		MaxHSpeed = std::max(MaxHSpeed, V.Size2D());
		MaxUp = std::max(MaxUp, V.Z);
		MaxDown = std::max(MaxDown, -V.Z);
		MaxTilt = std::max(MaxTilt, BankDegrees(Run.GetModel()));
	}
	GT_INFO("60 s of random stick: horizontal speed peak %.2f m/s (max %.0f), climb %.2f m/s, descent %.2f m/s (limit %.1f), tilt %.0f deg", MaxHSpeed, S.MaxSpeedMps, MaxUp, MaxDown, S.MaxClimbMps, MaxTilt);
	GT_CHECK(MaxHSpeed <= S.MaxSpeedMps * 1.15);
	GT_CHECK(MaxUp <= S.MaxClimbMps * 1.15);
	GT_CHECK(MaxDown <= S.MaxClimbMps * 1.15);
	// It never rolls onto its side, whatever the stick does: the most the thrust is ever asked to lean is full lateral acceleration while it lets itself down.
	GT_CHECK(MaxTilt < GT::RadToDeg(std::atan2(S.Params.MaxLateralAccel, GT::Gravity - S.Params.MaxDescentAccel)) + 5.0 && MaxTilt < 75.0);
	GT_CHECK(Run.IsRunning());
}

GT_TEST(wren_is_fixed_step_deterministic_at_any_frame_rate)
{
	// The same stick schedule (a function of sim time) gives bit-identical state at 30 and 144 fps, with irregular frames and with hitches.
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
		Run.Start(OpenAirMission(EGTAircraftId::Wren, 80.0), &Ground, nullptr);
		while (Run.GetTickIndex() < 120 * 20) { Run.StepTick(S.GetInput(Run)); }
		RefPos = Run.GetPositionM(); RefVel = Run.GetVelocityMps(); RefAtt = Run.GetModel().Attitude;
		GT_INFO("reference after 20 s: position %.6f %.6f %.6f", RefPos.X, RefPos.Y, RefPos.Z);
	}
	for (const auto& C : Cases)
	{
		FGTFlightRun Run;
		FScripted S;
		Run.Start(OpenAirMission(EGTAircraftId::Wren, 80.0), &Ground, nullptr);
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

GT_TEST(wren_handling_is_quicker_than_lantern_and_calmer_than_moth)
{
	const FGTWRHandling Wren = GTWRMeasure(EGTAircraftId::Wren), Lantern = GTWRMeasure(EGTAircraftId::Lantern), Moth = GTWRMeasure(EGTAircraftId::Moth);
	struct { const char* Name; const FGTWRHandling* H; EGTAircraftId Id; } Rows[] = {{"WREN", &Wren, EGTAircraftId::Wren}, {"LANTERN", &Lantern, EGTAircraftId::Lantern}, {"MOTH", &Moth, EGTAircraftId::Moth}};
	for (const auto& R : Rows)
	{
		GT_INFO("%-8s hover drift %.3f m | 0 to 10 m/s in %.2f s, to 90%% of %.0f m/s in %.2f s (tilt %.0f deg, tilt rate %.0f deg/s) | stop from full speed %.2f s / %.1f m, slides back %.2f m/s | yaw lag %.2f s | climb %.1f m/s",
			R.Name, R.H->HoverDriftM, R.H->SecondsTo10, GTGetAircraftSpec(R.Id).MaxSpeedMps, R.H->SecondsTo90, R.H->PeakTiltDeg, R.H->PeakTiltRateDegPerSec, R.H->StopSeconds, R.H->StopDistanceM, R.H->BackslideMps,
			R.H->YawLagSeconds, R.H->ClimbMps);
	}
	GT_CHECK(Wren.HoverDriftM < 0.1);                                               // hands off, it stays where it is
	GT_CHECK(Wren.SecondsTo10 > 0.0 && Wren.SecondsTo10 < Lantern.SecondsTo10);     // off the mark sooner than the 6 kg hexacopter
	GT_CHECK_RANGE(Wren.SecondsTo90, 1.0, 2.5);                                     // but 16 m/s still takes a moment: speed is never instant
	GT_CHECK_RANGE(Wren.StopDistanceM, 5.0, 20.0);                                  // release the stick and it stops within a gate spacing
	GT_CHECK(Wren.StopSeconds > 0.0 && Wren.StopSeconds < 3.0);
	GT_CHECK(Wren.BackslideMps < 0.5 && Wren.BackslideMps < Lantern.BackslideMps);  // and it rocks back less than the hexacopter does when it stops
	GT_CHECK(Wren.YawLagSeconds < 0.6);
	GT_CHECK_RANGE(Wren.ClimbMps, 4.5, 5.75);
	GT_CHECK(Wren.PeakTiltDeg < 55.0);
	// Calmer than MOTH: it leans less and it snaps over more slowly, so the picture does not twitch.
	GT_CHECK(Wren.PeakTiltDeg < Moth.PeakTiltDeg);
	GT_CHECK(Wren.PeakTiltRateDegPerSec < Moth.PeakTiltRateDegPerSec);
}

GT_TEST(wren_neutral_climb_holds_altitude_during_turns)
{
	FFlatGround Ground(0.0);
	FGTFlightRun Run;
	Run.Start(OpenAirMission(EGTAircraftId::Wren, 30.0), &Ground, nullptr);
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
	GT_INFO("WREN 10 s turning at neutral climb: altitude %.2f .. %.2f m (start 30.0 m)", MinAlt, MaxAlt);
	GT_CHECK(MinAlt > 29.0 && MaxAlt < 31.0);
}

// ---------------------------------------------------------------------------------------------------------------------
// Forgiving: a slow bump bounces, a hit at speed is still a crash
// ---------------------------------------------------------------------------------------------------------------------

GT_TEST(wren_bump_under_six_metres_per_second_bounces_and_a_hit_at_speed_crashes)
{
	const FGTWRBump Slow = GTWRFlyIntoBank(EGTAircraftId::Wren, 5.5), Faster = GTWRFlyIntoBank(EGTAircraftId::Wren, 7.0), Flat = GTWRFlyIntoBank(EGTAircraftId::Wren, 16.0);
	const FGTWRBump Hex = GTWRFlyIntoBank(EGTAircraftId::Lantern, 5.5);
	GT_INFO("WREN into a 45 degree bank at %.1f m/s: %s, %d contacts", Slow.SpeedAtBankMps, Slow.bCrashed ? "CRASH" : "bounces and flies on", Slow.Contacts);
	GT_INFO("WREN at %.1f m/s: %s at %.1f m/s; flat out at %.1f m/s: %s at %.1f m/s", Faster.SpeedAtBankMps, Faster.bCrashed ? "CRASH" : "no crash", Faster.CrashSpeedMps, Flat.SpeedAtBankMps,
		Flat.bCrashed ? "CRASH" : "no crash", Flat.CrashSpeedMps);
	GT_INFO("LANTERN into the same bank at %.1f m/s: %s", Hex.SpeedAtBankMps, Hex.bCrashed ? "CRASH" : "no crash");
	GT_CHECK_RANGE(Slow.SpeedAtBankMps, 5.0, 5.9);
	GT_CHECK(!Slow.bCrashed && Slow.bRunning && Slow.Contacts >= 1);                 // under 6 m/s: a bump, the run goes on
	GT_CHECK_RANGE(Faster.SpeedAtBankMps, 6.2, 7.5);
	GT_CHECK(Faster.bCrashed && Faster.CrashSpeedMps >= 6.0);                        // over it: a crash, like every other aircraft
	GT_CHECK(Flat.bCrashed && Flat.CrashSpeedMps > 12.0);
	GT_CHECK_RANGE(Hex.SpeedAtBankMps, 5.0, 5.9);
	GT_CHECK(Hex.bCrashed);                                                          // the same bump ends LANTERN's run (it crashes from 5 m/s): WREN is the forgiving one
}

GT_TEST(wren_held_descent_onto_the_ground_settles_instead_of_crashing)
{
	FFlatGround Ground(0.0);
	FGTMissionSpec M = OpenAirMission(EGTAircraftId::Wren, 6.0, false);
	M.bCrashOnImpact = true;
	FGTFlightRun Run;
	Run.Start(M, &Ground, nullptr);
	FGTPilotInput Down; Down.Climb = -1.0;
	for (int K = 0; K < 120 * 20 && Run.IsRunning(); ++K) { Run.StepTick(Down); }
	double Agl = 99.0;
	Run.GetAglM(Agl);
	GT_INFO("WREN descending onto the ground with crashes on: %s, %d contacts, %.2f m above the ground, speed %.1f m/s", Run.IsRunning() ? "still flying" : "ended", Run.GetContacts(), Agl, Run.GetSpeedMps());
	GT_CHECK(Run.IsRunning() && !Run.GetCrash().bCrashed);
	GT_CHECK(Agl < 0.5 && Agl >= Run.GetSpec().ContactClearanceM - 1e-6);
}

// ---------------------------------------------------------------------------------------------------------------------
// Registries: every aircraft id is complete, and only the multirotors hover
// ---------------------------------------------------------------------------------------------------------------------

GT_TEST(wren_and_every_other_aircraft_id_is_complete_in_the_plain_registries)
{
	const int Count = static_cast<int>(EGTAircraftId::Count);
	GT_CHECK(Count >= 5);    // LANTERN, PETREL, HALCYON, MOTH, WREN. A later aircraft is checked by the same loops: it needs a row in every table this test and the next two read
	std::vector<std::string> Names;
	for (int I = 0; I < Count; ++I)
	{
		const EGTAircraftId Id = static_cast<EGTAircraftId>(I);
		const FGTAircraftSpec& S = GTGetAircraftSpec(Id);
		const std::string Name = GTAircraftName(Id);
		GT_CHECK_MSG(S.Id == Id, "the spec table is not in enum order at %d (%s)", I, S.Name);
		GT_CHECK(!Name.empty() && Name == S.Name && Name.size() <= 8);
		for (const char C : Name) { GT_CHECK_MSG(C >= 'A' && C <= 'Z', "%s: an aircraft name is capital letters only", Name.c_str()); }
		for (const std::string& Other : Names) { GT_CHECK_MSG(Other != Name, "two aircraft are called %s", Name.c_str()); }
		Names.push_back(Name);
		// The name round trip every loader uses (missions.json aircraft_id, gt.Flow.Finished, the track header), in any letter case.
		std::string Lower = Name;
		for (char& C : Lower) { C = static_cast<char>(C - 'A' + 'a'); }
		EGTAircraftId Back = EGTAircraftId::Count;
		GT_CHECK(GTAircraftFromString(Name.c_str(), Back) && Back == Id);
		Back = EGTAircraftId::Count;
		GT_CHECK(GTAircraftFromString(Lower.c_str(), Back) && Back == Id);
		GT_CHECK(std::string(S.ClassText).size() > 3 && std::string(S.Description).size() > 10);
		// Flight numbers a run needs.
		GT_CHECK(S.Params.MassKg > 0.0 && S.MaxSpeedMps > 0.0 && S.MaxClimbMps > 0.0 && S.TurnRateDegPerSec > 0.0 && S.GetHullRadiusM() > 0.0 && S.ContactClearanceM > 0.0 && S.StartAglM > 0.0);
		GT_CHECK(S.IsFixedWing() != GTWRIsMultirotor(Id));
		if (S.IsFixedWing())
		{
			GT_CHECK(S.MinSpeedMps > 0.0 && S.CruiseSpeedMps >= S.MinSpeedMps && S.CruiseSpeedMps <= S.MaxSpeedMps);
			GT_CHECK(S.CrashMinSpeedMps == 0.0);                    // it never hovers: any impact is a crash
		}
		else
		{
			GT_CHECK(S.MinSpeedMps == 0.0 && S.CruiseSpeedMps == 0.0);
			GT_CHECK(S.CrashMinSpeedMps > 0.0 && S.CrashMinSpeedMps < S.MaxSpeedMps);   // a gentle touch settles, a hit at speed crashes
		}
		// The chase camera has a setting of its own, far enough back to see the whole airframe and near enough to see it at all.
		const FGTChaseCameraSettings Cam = GTChaseCameraSettingsFor(Id);
		GT_CHECK(Cam.DistanceM > 1.0 && Cam.HeightM > 0.0 && Cam.LookAheadM > 0.0 && Cam.BaseFovDegrees > 40.0 && Cam.BaseFovDegrees + Cam.SpeedExtraFovDegrees < 120.0);
		GT_CHECK_MSG(Cam.DistanceM > 2.0 * S.GetHullRadiusM() && Cam.MinGroundClearanceM > S.ContactClearanceM, "%s: chase camera %.2f m back, hull %.2f m", Name.c_str(), Cam.DistanceM, S.GetHullRadiusM());
		GT_CHECK(Cam.bTrackHeadingOnly == !S.IsFixedWing());        // a multirotor's camera follows the nose (it strafes and reverses), a wing's follows the flight path
		// The Choose list: an icon and a difficulty for every name; the hover-and-strafe aircraft are the easy ones.
		const GTUI::EAircraftGlyph Glyph = GTUI::AircraftGlyphOf(Name);
		const std::string Difficulty = GTUI::DifficultyOf(Name);
		GT_CHECK((Glyph == GTUI::EAircraftGlyph::Hexacopter || Glyph == GTUI::EAircraftGlyph::Quadcopter) == !S.IsFixedWing());
		GT_CHECK((Difficulty == "EASY") == !S.IsFixedWing());
		GT_CHECK(GTUI::AircraftGlyphOf(Lower) == Glyph && Difficulty == GTUI::DifficultyOf(Lower));
	}
	GT_CHECK(GTUI::AircraftGlyphOf("WREN") == GTUI::EAircraftGlyph::Quadcopter);        // four rotors, its own icon
	GT_CHECK(GTUI::AircraftGlyphOf("LANTERN") == GTUI::EAircraftGlyph::Hexacopter);     // and the older three keep theirs
	GT_CHECK(GTUI::AircraftGlyphOf("PETREL") == GTUI::EAircraftGlyph::FixedWingProp);
	GT_CHECK(GTUI::AircraftGlyphOf("HALCYON") == GTUI::EAircraftGlyph::FixedWingJet);
	GT_CHECK(std::string(GTUI::DifficultyOf("WREN")) == "EASY" && std::string(GTUI::DifficultyOf("PETREL")) == "MEDIUM" && std::string(GTUI::DifficultyOf("HALCYON")) == "HARD");
	EGTAircraftId None = EGTAircraftId::Count;
	GT_CHECK(!GTAircraftFromString("WRENS", None) && !GTAircraftFromString("", None) && !GTAircraftFromString(nullptr, None) && None == EGTAircraftId::Count);
	// The chase camera of the 0.30 m quad sits close (it would be a dot from LANTERN's 4 m) but not inside it.
	GT_CHECK_RANGE(GTChaseCameraSettingsFor(EGTAircraftId::Wren).DistanceM, 1.0, 2.0);
	GT_CHECK(GTChaseCameraSettingsFor(EGTAircraftId::Wren).DistanceM < GTChaseCameraSettingsFor(EGTAircraftId::Lantern).DistanceM);
}

GT_TEST(wren_hovers_hands_off_like_every_multirotor_and_no_fixed_wing_ever_does)
{
	// Which aircraft may hover is a rule of the game (FLIGHT.md): a multirotor may, a fixed wing never does. A new aircraft must not change that for the others.
	for (int I = 0; I < static_cast<int>(EGTAircraftId::Count); ++I)
	{
		const EGTAircraftId Id = static_cast<EGTAircraftId>(I);
		const bool bMayHover = GTWRIsMultirotor(Id);
		FFlatGround Ground(0.0);
		FGTFlightRun Run;
		Run.Start(OpenAirMission(Id, bMayHover ? 30.0 : 2000.0), &Ground, nullptr);
		const FGTAircraftSpec& S = Run.GetSpec();
		const FGTVec3 Start = Run.GetPositionM();
		FGTPilotInput In;                                           // hands off
		double MinSpeed = 1e9;
		for (int K = 0; K < 120 * 10; ++K) { Run.StepTick(In); if (K >= 120 * 3) { MinSpeed = std::min(MinSpeed, Run.GetSpeedMps()); } }
		if (bMayHover)
		{
			GT_INFO("%-8s hands off for 10 s: speed %.3f m/s, %.3f m from where it started", S.Name, Run.GetSpeedMps(), (Run.GetPositionM() - Start).Size());
			GT_CHECK(Run.GetSpeedMps() < 0.05 && (Run.GetPositionM() - Start).Size() < 0.2);
			continue;
		}
		// A wing hands off flies on at its cruise; then the worst a player can do to its speed: the slow trigger held and the nose pulled up, for 20 s.
		const double HandsOff = MinSpeed;
		In.Forward = -1.0;
		In.Climb = 1.0;
		for (int K = 0; K < 120 * 20; ++K) { Run.StepTick(In); MinSpeed = std::min(MinSpeed, Run.GetSpeedMps()); }
		GT_INFO("%-8s hands off: never under %.1f m/s (cruise %.0f); slow trigger and full nose up for 20 s: never under %.1f m/s (stall %.1f, slowest setpoint %.0f)", S.Name, HandsOff, S.CruiseSpeedMps, MinSpeed,
			Run.GetModel().GetStallSpeedMps(), S.MinSpeedMps);
		GT_CHECK(Run.IsRunning());
		GT_CHECK(HandsOff > 0.9 * S.CruiseSpeedMps);
		GT_CHECK(MinSpeed > Run.GetModel().GetStallSpeedMps());     // never below the stall: no hover
		GT_CHECK(MinSpeed > 0.8 * S.MinSpeedMps);
	}
}

GT_TEST(wren_and_every_other_aircraft_has_its_model_and_sound_in_the_shipped_data)
{
	// Content/GroundTruthData/Aircraft/aircraft_visuals.json through the game's own reader: an entry per aircraft id, and WREN's is a believable 0.3 m quad.
	std::string Text, Error;
	GT_CHECK(GTWRReadText("Content/GroundTruthData/Aircraft/aircraft_visuals.json", Text));
	FGTAircraftVisualTable T;
	GT_CHECK_MSG(GTParseAircraftVisuals(Text, T, Error), "%s", Error.c_str());
	// At least one entry per id: an entry ahead of its id (an aircraft that is still being added) is fine, an id without an entry is not (the loop below names it).
	GT_CHECK_MSG(static_cast<int>(T.Aircraft.size()) >= static_cast<int>(EGTAircraftId::Count), "%d visuals entries for %d aircraft ids", static_cast<int>(T.Aircraft.size()), static_cast<int>(EGTAircraftId::Count));
	for (int I = 0; I < static_cast<int>(EGTAircraftId::Count); ++I)
	{
		const char* Name = GTAircraftName(static_cast<EGTAircraftId>(I));
		GT_CHECK_MSG(T.Find(Name) != nullptr, "no visuals entry for %s", Name);
	}
	const FGTAircraftVisualSpec* W = T.Find("WREN");
	GT_CHECK(W != nullptr);
	if (W)
	{
		const std::string Meshes = "/Game/GroundTruth/Aircraft/Meshes/";
		GT_CHECK(W->Body.MeshPath == Meshes + "SM_Wren_Body/StaticMeshes/SM_Wren_Body.SM_Wren_Body");
		GT_CHECK(W->VisualScale == 1.0);                             // true size in a 1:1 world
		GT_CHECK_RANGE(W->DeclaredSpanM, 0.2, 0.5);
		GT_CHECK_RANGE(W->DeclaredLengthM, 0.15, 0.5);
		GT_CHECK_NEAR(W->DeclaredSpanM, 2.0 * GTGetAircraftSpec(EGTAircraftId::Wren).GetHullRadiusM(), 0.02);   // the crash hull is the airframe, no bigger
		GT_CHECK_EQ(W->Rotors.size(), 4);                            // a quadcopter
		GT_CHECK(W->GroundParts.empty() && W->Surfaces.empty());
		if (W->Rotors.size() == 4)
		{
			// Front left, front right, rear left, rear right (X forward, Y right). Each has its own mesh; the two of a diagonal turn the same way and the
			// neighbours turn against them, so the torque cancels; left and right mirror each other.
			const FGTVisualPart& FL = W->Rotors[0]; const FGTVisualPart& FR = W->Rotors[1]; const FGTVisualPart& RL = W->Rotors[2]; const FGTVisualPart& RR = W->Rotors[3];
			GT_CHECK(FL.LocationCm[0] > 0.0 && FR.LocationCm[0] > 0.0 && RL.LocationCm[0] < 0.0 && RR.LocationCm[0] < 0.0);
			GT_CHECK(FL.LocationCm[1] < 0.0 && RL.LocationCm[1] < 0.0 && FR.LocationCm[1] > 0.0 && RR.LocationCm[1] > 0.0);
			GT_CHECK_NEAR(FL.LocationCm[1], -FR.LocationCm[1], 0.01);
			GT_CHECK_NEAR(RL.LocationCm[1], -RR.LocationCm[1], 0.01);
			GT_CHECK_NEAR(FL.LocationCm[2], FR.LocationCm[2], 0.01);
			GT_CHECK(FL.Spin == RR.Spin && FR.Spin == RL.Spin && FL.Spin == -FR.Spin && (FL.Spin == 1 || FL.Spin == -1));
			const char* Suffix[4] = {"FL", "FR", "RL", "RR"};
			for (int R = 0; R < 4; ++R)
			{
				const std::string Mesh = std::string("SM_Wren_Prop_") + Suffix[R];
				GT_CHECK_MSG(W->Rotors[static_cast<size_t>(R)].MeshPath == Meshes + Mesh + "/StaticMeshes/" + Mesh + "." + Mesh, "rotor %d is %s", R, W->Rotors[static_cast<size_t>(R)].MeshPath.c_str());
				// every hub lies inside the airframe's declared size
				GT_CHECK(std::fabs(W->Rotors[static_cast<size_t>(R)].LocationCm[0]) < 50.0 * W->DeclaredLengthM && std::fabs(W->Rotors[static_cast<size_t>(R)].LocationCm[1]) < 50.0 * W->DeclaredSpanM);
			}
		}
		// The display prop speed is not clipped by the per-frame cap at 60 fps (the same rule as the other aircraft, Aircraft/PlainTests).
		GT_CHECK_NEAR(GTPropStepDegrees(W->Spin.MaxRpm, 1.0 / 60.0, W->Spin.Blades, W->Spin.MaxStepFraction), W->Spin.MaxRpm * 6.0 / 60.0, 1e-9);
		GT_CHECK(W->Spin.IdleRpm > 0.0 && W->Spin.IdleRpm < W->Spin.MaxRpm && W->Spin.Blades == 2);
		// Every mesh and texture the entry needs has its source in ArtSource/Aircraft/wren (what Scripts/aircraft_import_wren.py imports).
		for (const char* File : {"SM_Wren_Body.glb", "SM_Wren_Prop_FL.glb", "SM_Wren_Prop_FR.glb", "SM_Wren_Prop_RL.glb", "SM_Wren_Prop_RR.glb", "textures/T_Wren_Body_D.png", "textures/T_Wren_Body_N.png",
			"textures/T_Wren_Body_ORM.png", "textures/T_Wren_Lens_D.png", "textures/T_Wren_Lens_N.png", "textures/T_Wren_Lens_ORM.png"})
		{
			std::vector<uint8_t> Bytes;
			GT_CHECK_MSG(GTWRReadBytes(GTWRRoot() + "/ArtSource/Aircraft/wren/" + File, Bytes) && (Bytes.size() > 1000 || GTWRIsLfsPointer(Bytes)), "missing art source %s", File);
		}
		// The Choose card's portrait beside the other aircraft's: a cut-out, so a PNG with an alpha channel (IHDR colour type 6).
		std::vector<uint8_t> Png;
		GT_CHECK_MSG(GTWRReadBytes(GTWRRoot() + "/Content/GroundTruthData/UI/Aircraft/WREN.png", Png) && (Png.size() > 10000 || GTWRIsLfsPointer(Png)), "no portrait Content/GroundTruthData/UI/Aircraft/WREN.png");
		if (!GTWRIsLfsPointer(Png)) { GT_CHECK(Png.size() > 26 && Png[0] == 0x89 && Png[1] == 'P' && Png[2] == 'N' && Png[3] == 'G' && Png[25] == 6); }
	}
	// Content/GroundTruthData/Audio/audio.json: an engine for every aircraft; WREN's is the small-rotor voice (its own loop when a WAV is dropped in, else the synth).
	std::string Audio;
	GT_CHECK(GTWRReadText("Content/GroundTruthData/Audio/audio.json", Audio));
	FGTJsonValue Doc;
	GT_CHECK_MSG(GTParseJson(Audio, Doc, Error), "%s", Error.c_str());
	const FGTJsonValue* Engines = Doc.Find("engines");
	GT_CHECK(Engines != nullptr && Engines->IsObject());
	if (Engines && Engines->IsObject())
	{
		for (int I = 0; I < static_cast<int>(EGTAircraftId::Count); ++I)
		{
			const char* Name = GTAircraftName(static_cast<EGTAircraftId>(I));
			GT_CHECK_MSG(Engines->Find(Name) != nullptr, "no engine sound for %s in audio.json", Name);
		}
		std::string Synth;
		GT_CHECK(Engines->Find("WREN") && Engines->Find("WREN")->GetString("synth", Synth) && Synth == "SmallRotor");
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// The guest table (Arcade/GTArcadeGuest.h): WREN flies LANTERN's Zion mission
// ---------------------------------------------------------------------------------------------------------------------

GT_TEST(wren_guest_table_names_one_host_mission_and_only_the_guest_changes_aircraft)
{
	GT_CHECK_EQ(GTArcade::kGuestCount, 1);
	GT_CHECK(GTArcade::GuestFlight(0).Aircraft == EGTAircraftId::Wren && std::string(GTArcade::GuestFlight(0).HostMissionId) == "real_lantern_zion");
	GT_CHECK(&GTArcade::GuestFlight(-3) == &GTArcade::GuestFlight(0) && &GTArcade::GuestFlight(99) == &GTArcade::GuestFlight(GTArcade::kGuestCount - 1));   // an index out of range is clamped
	GT_CHECK(std::string(GTArcade::GuestMissionOf(EGTAircraftId::Wren)) == "real_lantern_zion");
	for (EGTAircraftId Id : {EGTAircraftId::Lantern, EGTAircraftId::Petrel, EGTAircraftId::Halcyon, EGTAircraftId::Moth, EGTAircraftId::Count})
	{
		GT_CHECK(std::string(GTArcade::GuestMissionOf(Id)).empty());                 // the others fly their own missions
		GT_CHECK(!GTArcade::IsGuestOf(Id, "real_lantern_zion") && !GTArcade::IsGuestOf(Id, ""));
	}
	GT_CHECK(GTArcade::IsGuestOf(EGTAircraftId::Wren, "real_lantern_zion"));
	GT_CHECK(!GTArcade::IsGuestOf(EGTAircraftId::Wren, "real_lantern_manhattan") && !GTArcade::IsGuestOf(EGTAircraftId::Wren, "") && !GTArcade::IsGuestOf(EGTAircraftId::Wren, "REAL_LANTERN_ZION"));

	// The mission id to load: an explicit id always wins; the aircraft's name alone finds a guest its host mission and leaves everyone else to missions.json.
	GT_CHECK(GTArcade::MissionIdToLoad("WREN", "") == "real_lantern_zion");
	GT_CHECK(GTArcade::MissionIdToLoad("wren", "") == "real_lantern_zion");
	GT_CHECK(GTArcade::MissionIdToLoad("WREN", "real_lantern_manhattan") == "real_lantern_manhattan");
	GT_CHECK(GTArcade::MissionIdToLoad("LANTERN", "").empty() && GTArcade::MissionIdToLoad("PETREL", "").empty() && GTArcade::MissionIdToLoad("HALCYON", "").empty());
	GT_CHECK(GTArcade::MissionIdToLoad("LANTERN", "real_lantern_zion") == "real_lantern_zion");
	GT_CHECK(GTArcade::MissionIdToLoad("", "").empty() && GTArcade::MissionIdToLoad("nobody", "").empty());

	// After the load: the guest takes the flight over on its host mission, with its own spec and without the host's per-mission tuning; nothing else ever changes.
	const FGTAircraftSpec HostTuning = [] { FGTAircraftSpec S = GTGetAircraftSpec(EGTAircraftId::Lantern); S.MaxSpeedMps = 11.0; return S; }();
	{
		EGTAircraftId Aircraft = EGTAircraftId::Lantern;
		FGTAircraftSpec Tuning = HostTuning;
		bool bHasTuning = true;
		GT_CHECK(GTArcade::ApplyGuestAircraft("WREN", "real_lantern_zion", Aircraft, Tuning, bHasTuning));
		GT_CHECK(Aircraft == EGTAircraftId::Wren && !bHasTuning && Tuning.Id == EGTAircraftId::Wren && Tuning.MaxSpeedMps == GTGetAircraftSpec(EGTAircraftId::Wren).MaxSpeedMps);
		GT_CHECK(!GTArcade::ApplyGuestAircraft("WREN", "real_lantern_zion", Aircraft, Tuning, bHasTuning) && Aircraft == EGTAircraftId::Wren);   // already the guest: nothing to do
	}
	struct FCase { const char* Wanted; const char* Mission; EGTAircraftId Loaded; };
	for (const FCase& C : {FCase{"LANTERN", "real_lantern_zion", EGTAircraftId::Lantern}, FCase{"WREN", "real_lantern_manhattan", EGTAircraftId::Lantern}, FCase{"WREN", "vr_petrel_kauai_waimea", EGTAircraftId::Petrel},
		FCase{"PETREL", "real_lantern_zion", EGTAircraftId::Lantern}, FCase{"", "real_lantern_zion", EGTAircraftId::Lantern}, FCase{"nobody", "real_lantern_zion", EGTAircraftId::Lantern}, FCase{"WREN", "", EGTAircraftId::Lantern}})
	{
		EGTAircraftId Aircraft = C.Loaded;
		FGTAircraftSpec Tuning = HostTuning;
		bool bHasTuning = true;
		GT_CHECK_MSG(!GTArcade::ApplyGuestAircraft(C.Wanted, C.Mission, Aircraft, Tuning, bHasTuning), "%s on %s", C.Wanted, C.Mission);
		GT_CHECK(Aircraft == C.Loaded && bHasTuning && Tuning.Id == EGTAircraftId::Lantern && Tuning.MaxSpeedMps == 11.0);
	}
}

GT_TEST(wren_guest_row_shares_its_sites_board_and_globe_marker)
{
	// The Choose list as the arcade builds it: one card per (aircraft, mission), the guest last, on a mission an earlier card already flies.
	const std::vector<FGTWRRow> Cards = {{"real_lantern_manhattan"}, {"real_lantern_zion"}, {"vr_petrel_kauai_waimea"}, {"real_halcyon_lauterbrunnen"}, {"real_lantern_zion"}, {""}};
	// The Wall shows one board per mission: only the guest's card repeats one.
	for (size_t I = 0; I < Cards.size(); ++I) { GT_CHECK_MSG(GTArcade::IsRepeatMission(Cards, I) == (I == 4), "card %d", static_cast<int>(I)); }
	GT_CHECK(!GTArcade::IsRepeatMission(Cards, 99));
	GT_CHECK(!GTArcade::IsRepeatMission(std::vector<FGTWRRow>{{""}, {""}}, 1));   // cards without a mission are never "the same mission"

	// The globe draws one marker per site. Nothing highlighted, or another site highlighted: the first row of the site draws it and the guest's is hidden.
	for (int Cursor : {-1, 0, 2, 3, 5, 99})
	{
		for (int I = 0; I < static_cast<int>(Cards.size()); ++I) { GT_CHECK_MSG(GTArcade::IsShadowedPin(Cards, I, Cursor) == (I == 4), "cursor %d pin %d", Cursor, I); }
	}
	// The host's row highlighted: the same. The guest's row highlighted: its own marker is the one drawn (it carries the highlight) and the host's is hidden.
	for (int I = 0; I < static_cast<int>(Cards.size()); ++I) { GT_CHECK(GTArcade::IsShadowedPin(Cards, I, 1) == (I == 4)); }
	for (int I = 0; I < static_cast<int>(Cards.size()); ++I) { GT_CHECK(GTArcade::IsShadowedPin(Cards, I, 4) == (I == 1)); }
	// Whatever is highlighted, exactly one marker of the shared site is drawn and every other site keeps its own.
	for (int Cursor = -1; Cursor <= static_cast<int>(Cards.size()); ++Cursor)
	{
		int ZionMarkers = 0, OtherHidden = 0;
		for (int I = 0; I < static_cast<int>(Cards.size()); ++I)
		{
			const bool bHidden = GTArcade::IsShadowedPin(Cards, I, Cursor);
			if (Cards[static_cast<size_t>(I)].MissionId == "real_lantern_zion") { ZionMarkers += bHidden ? 0 : 1; }
			else { OtherHidden += bHidden ? 1 : 0; }
		}
		GT_CHECK_MSG(ZionMarkers == 1 && OtherHidden == 0, "cursor %d: %d markers on the shared site, %d other markers hidden", Cursor, ZionMarkers, OtherHidden);
	}
	GT_CHECK(!GTArcade::IsShadowedPin(Cards, -1, 0) && !GTArcade::IsShadowedPin(Cards, 99, 0));
}

GT_TEST(wren_flies_the_real_zion_mission_as_a_guest_and_the_scripted_pilot_completes_it)
{
	std::string Text, Error;
	if (!GTWRReadText("Config/missions.json", Text))
	{
		GT_CHECK_MSG(false, "Config/missions.json is missing");
		return;
	}
	// The table against the real missions.json: each host mission is a built, real mission of ANOTHER aircraft of the same kind, and the guest has none of its own.
	std::vector<FGTMissionListing> Listing;
	GT_CHECK_MSG(GTListGreyboxMissions(Text, Listing, Error), "%s", Error.c_str());
	for (int G = 0; G < GTArcade::kGuestCount; ++G)
	{
		const GTArcade::FGuestFlight& Guest = GTArcade::GuestFlight(G);
		const char* GuestName = GTAircraftName(Guest.Aircraft);
		GT_CHECK_MSG(GTChooseMissionIdForAircraft(Listing, GuestName, true).empty() && GTChooseMissionIdForAircraft(Listing, GuestName, false).empty(),
			"%s has a mission of its own in missions.json now: delete its row in Arcade/GTArcadeGuest.h", GuestName);
		const FGTMissionListing* Host = nullptr;
		for (const FGTMissionListing& L : Listing) { if (L.MissionId == Guest.HostMissionId) { Host = &L; } }
		GT_CHECK_MSG(Host != nullptr, "the host mission %s of %s is not listed in missions.json", Guest.HostMissionId, GuestName);
		if (!Host) { continue; }
		EGTAircraftId HostAircraft = EGTAircraftId::Count;
		GT_CHECK(GTAircraftFromString(Host->AircraftId.c_str(), HostAircraft) && HostAircraft != Guest.Aircraft);
		GT_CHECK(!Host->bSynthetic && Host->Status != "candidate" && Host->bHasOrigin);      // the Choose list offers it and the globe has a place for it
		GT_CHECK(GTGetAircraftSpec(HostAircraft).IsFixedWing() == GTGetAircraftSpec(Guest.Aircraft).IsFixedWing());   // a hoverer's mission for a hoverer
	}

	// Loaded the way the pawn loads it (Greybox/GTGreyboxPawn.cpp LoadMission): by the aircraft's name alone, and with the Choose card's mission id.
	for (const char* AskedMission : {"", "real_lantern_zion"})
	{
		FGTGreyboxMission M;
		const bool bLoaded = GTLoadGreyboxMission(Text, GTWRReader(), "WREN", GTArcade::MissionIdToLoad("WREN", AskedMission), M, Error);
		GT_CHECK_MSG(bLoaded, "%s", Error.c_str());
		if (!bLoaded) { return; }
		GT_CHECK(M.MissionId == "real_lantern_zion" && M.Spec.Aircraft == EGTAircraftId::Lantern);    // the mission as missions.json has it ...
		GT_CHECK(GTArcade::ApplyGuestAircraft("WREN", M.MissionId, M.Spec.Aircraft, M.AircraftTuning, M.bHasAircraftTuning));
		GT_CHECK(M.Spec.Aircraft == EGTAircraftId::Wren && M.GetSpecOverride() == nullptr);          // ... flown by the guest with its own flight model
	}
	// LANTERN asked for by name still gets its own mission, untouched.
	FGTGreyboxMission Host;
	GT_CHECK_MSG(GTLoadGreyboxMission(Text, GTWRReader(), "LANTERN", GTArcade::MissionIdToLoad("LANTERN", ""), Host, Error), "%s", Error.c_str());
	GT_CHECK(Host.MissionId == "real_lantern_zion");
	GT_CHECK(!GTArcade::ApplyGuestAircraft("LANTERN", Host.MissionId, Host.Spec.Aircraft, Host.AircraftTuning, Host.bHasAircraftTuning) && Host.Spec.Aircraft == EGTAircraftId::Lantern);

	FGTGreyboxMission Guest;
	GT_CHECK(GTLoadGreyboxMission(Text, GTWRReader(), "WREN", GTArcade::MissionIdToLoad("WREN", ""), Guest, Error));
	GTArcade::ApplyGuestAircraft("WREN", Guest.MissionId, Guest.Spec.Aircraft, Guest.AircraftTuning, Guest.bHasAircraftTuning);
	// The same route, gates, corridor and radar floor for both: only the aircraft differs.
	GT_CHECK(Guest.Spec.Route.size() == Host.Spec.Route.size() && Guest.Spec.Gates.size() == Host.Spec.Gates.size() && Guest.bHasCorridor == Host.bHasCorridor);
	GT_CHECK(Guest.Spec.ParSeconds == Host.Spec.ParSeconds && Guest.Spec.GoalEastM == Host.Spec.GoalEastM && Guest.Spec.StartAglM == Host.Spec.StartAglM);

	// The scripted route follower, hugging 15 m as Test_RealMissions flies LANTERN here: WREN completes the mission clean, a little sooner than LANTERN (16 against 14 m/s).
	const FGTWRFlown W = GTWRFly(Guest, 15.0), L = GTWRFly(Host, 15.0);
	GT_INFO("WREN    on %s: %s in %.1f s (par %.1f s), top speed %.1f m/s, start %.1f m above ground, gates %d of %d, contacts %d, wall contacts %d, exposed %.2f s", Guest.MissionId.c_str(), GTOutcomeText(W.Outcome),
		W.Seconds, Guest.Spec.ParSeconds, W.TopSpeedMps, W.StartAglM, W.GatesPassed, W.GatesTotal, W.Contacts, W.WallContacts, W.ExposureSeconds);
	GT_INFO("LANTERN on %s: %s in %.1f s (par %.1f s), top speed %.1f m/s, start %.1f m above ground, gates %d of %d, contacts %d, wall contacts %d, exposed %.2f s", Host.MissionId.c_str(), GTOutcomeText(L.Outcome),
		L.Seconds, Host.Spec.ParSeconds, L.TopSpeedMps, L.StartAglM, L.GatesPassed, L.GatesTotal, L.Contacts, L.WallContacts, L.ExposureSeconds);
	GT_CHECK(W.Flown == EGTAircraftId::Wren && L.Flown == EGTAircraftId::Lantern);
	GT_CHECK(W.Outcome == EGTRunOutcome::Complete && W.Contacts == 0 && W.WallContacts == 0);
	GT_CHECK(W.TopSpeedMps <= GTGetAircraftSpec(EGTAircraftId::Wren).MaxSpeedMps * 1.15 && W.TopSpeedMps > GTGetAircraftSpec(EGTAircraftId::Lantern).MaxSpeedMps);
	GT_CHECK(L.Outcome == EGTRunOutcome::Complete);
	// Quicker, not in another league: the two share the mission's board. If this fails after the host mission or its LANTERN tuning changed, retune WREN or give it a board of its own.
	GT_CHECK_MSG(W.Seconds < L.Seconds && W.Seconds > 0.75 * L.Seconds, "WREN %.1f s against LANTERN %.1f s on %s", W.Seconds, L.Seconds, Guest.MissionId.c_str());
}
