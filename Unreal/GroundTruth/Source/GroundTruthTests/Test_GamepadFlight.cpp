// gt-input (2026-11-10): Jake's Xbox-pad playtest of the Waimea PETREL mission. Every test here INJECTS raw device values (FGTRawInput: stick
// axes, triggers, buttons and keys) and sends them through the same path the game uses: FGTFlowInputMapper into the booth loop
// (FGTFlowController), and FGTFlightInputMapper into the held input source, the wall assist and the flight core, as AGTGreyboxPawn does. The
// scripted gamepad pilot (Flow/GTInputScript.h) is tested here too. Mechanics only: whether it feels right is Jake's call at the pad.
#include <cmath>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "Cameras/GTChaseCamera.h"
#include "Flight/GTFlightRun.h"
#include "Flight/GTRoutePilot.h"
#include "Flight/GTWallAssist.h"
#include "Flow/GTFlowController.h"
#include "Flow/GTInputLayer.h"
#include "Flow/GTInputScript.h"
#include "GTTestHarness.h"
#include "Greybox/GTGreyboxMission.h"

namespace
{
	using C = EGTControl;

	std::string GTGPRoot()
	{
		std::string Here = __FILE__;
		const size_t Slash = Here.find_last_of('/');
		return (Slash == std::string::npos ? std::string(".") : Here.substr(0, Slash)) + "/../..";
	}
	bool GTGPRead(const std::string& Path, std::vector<uint8_t>& Out)
	{
		std::ifstream In(Path, std::ios::binary);
		if (!In) { return false; }
		Out.assign(std::istreambuf_iterator<char>(In), std::istreambuf_iterator<char>());
		return true;
	}
	bool GTGPLoadWaimea(FGTGreyboxMission& M)
	{
		std::vector<uint8_t> Bytes;
		if (!GTGPRead(GTGPRoot() + "/Config/missions.json", Bytes)) { return false; }
		const std::string Text(Bytes.begin(), Bytes.end());
		const std::string Root = GTGPRoot();
		const FGTReadProjectFile Reader = [Root](const std::string& Rel, std::vector<uint8_t>& Out) { return GTGPRead(Root + "/" + Rel, Out); };
		std::string Error;
		const bool bOk = GTLoadGreyboxMission(Text, Reader, "PETREL", "vr_petrel_kauai_waimea", M, Error);
		if (!bOk) { GT_INFO("Waimea did not load: %s", Error.c_str()); }
		return bOk;
	}

	/**
	 * The pawn's player path on the real Waimea mission, PETREL, ground guard (the playtest default): a raw device state each frame goes through
	 * FGTFlightInputMapper, the held source and the wall assist into the run. The route follower supplies only the STEERING (so the aircraft stays
	 * in the canyon); climb and speed come from the raw input under test. RawAt(t) returns the device state at time t.
	 */
	struct FGTGPFlight
	{
		FGTGreyboxMission M;
		FGTGridGroundQuery* Ground = nullptr;
		FGTGridFloorQuery* Floor = nullptr;
		FGTFlightRun Run;
		FGTWallAssist WallAssist;
		FGTHeldInputSource Held;
		FGTFlightInputMapper Mapper;
		std::unique_ptr<FGTRoutePilot> Steer;
		bool bOk = false;

		FGTGPFlight()
		{
			bOk = GTGPLoadWaimea(M);
			if (!bOk) { return; }
			Ground = new FGTGridGroundQuery(&M.Ground);
			Floor = new FGTGridFloorQuery(&M.Floor);
			FGTMissionSpec Spec = M.Spec;
			Spec.AssistMode = EGTAssistMode::Guard;
			Spec.Lock.LockSeconds = 1.0e9;   // these tests are about the controls: the radar must not end a run that holds a stick for a while
			Spec.BoostSecondsOverride = 1.0e9;   // nor the boost meter (2026-11-28) cut a held trigger: the meter has its own tests in Test_Boost.cpp
			Run.SetCorridor(M.bHasCorridor ? &M.Corridor : nullptr);
			Run.Start(Spec, Ground, Floor, 1, false);
			FGTRoutePilotConfig PC;
			Steer = std::make_unique<FGTRoutePilot>(Spec.Route, PC);
		}
		~FGTGPFlight() { delete Ground; delete Floor; }

		/** One 60 Hz frame with this device state. bSteer false: the steering comes from the raw input too. */
		void Frame(const FGTRawInput& Raw, bool bSteer = true)
		{
			const double Dt = 1.0 / 60.0;
			FGTPilotInput In = Mapper.Update(Raw, true, Dt);
			if (bSteer) { const FGTPilotInput Auto = Steer->GetInput(Run); In.Right = Auto.Right; In.Yaw = 0.0; }
			Held.Input = In;
			FGTWallAssistSource Assisted(Held, WallAssist);
			Run.Advance(Dt, Assisted);
		}
		void Hold(const FGTRawInput& Raw, double Seconds, bool bSteer = true) { for (int I = 0; I < static_cast<int>(Seconds * 60.0 + 0.5); ++I) { Frame(Raw, bSteer); } }
	};

	FGTRawInput GTGPKeys(std::initializer_list<EGTControl> Controls)
	{
		FGTRawInput R;
		for (EGTControl K : Controls) { R.Set(K, true); }
		return R;
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// A. Only the shown button advances a screen
// ---------------------------------------------------------------------------------------------------------------------

GT_TEST(input_sticks_and_triggers_never_confirm_skip_or_wake_any_screen)
{
	// Two booth loops in lockstep: one gets full stick and trigger sweeps on every frame (both sticks, both triggers, fast and slow, through the
	// threshold again and again), the other gets nothing. Both get the same A presses at the same moments (to walk Wall -> Choose -> Drop and then
	// let every later screen run on its timer). Every frame both must be in the same state at the same time: no stick or trigger ever confirmed,
	// skipped, launched, woke or continued anything. Sticks may move the Choose highlight and the initials (where the prompts show the stick).
	FGTFlowController A, B;
	for (FGTFlowController* F : {&A, &B})
	{
		F->SetFinishedAircraft({EGTAircraftId::Lantern, EGTAircraftId::Petrel, EGTAircraftId::Halcyon});
		F->SetScanStructureCount(4);
		F->Reset();
	}
	FGTFlowInputMapper MA, MB;
	FGTFlowHostStatus Host;
	Host.bMissionReady = true;
	const double Dt = 1.0 / 60.0;
	double T = 0.0;
	int StickFrames = 0, StickConfirms = 0, StickAny = 0, Transitions = 0;
	std::vector<EGTFlowState> Seen;
	int Session = 0;
	for (int Frame = 0; Frame < 60 * 140; ++Frame, T += Dt)
	{
		FGTRawInput Sticks;
		Sticks.LeftX = static_cast<float>(std::sin(T * 7.1));
		Sticks.LeftY = static_cast<float>(std::cos(T * 5.3));
		Sticks.RightX = static_cast<float>(std::sin(T * 3.7 + 1.0));
		Sticks.RightY = static_cast<float>(std::cos(T * 9.2));
		Sticks.LeftTrigger = static_cast<float>(0.5 + 0.5 * std::sin(T * 4.4));
		Sticks.RightTrigger = static_cast<float>(0.5 + 0.5 * std::cos(T * 6.1));
		// In TARGET ACQUISITION the triggers ARE inputs (LT and RT are two of the eight), so they rest there; the sticks keep sweeping and must still do nothing.
		if (A.GetState() == EGTFlowState::Acquire) { Sticks.LeftTrigger = 0.0f; Sticks.RightTrigger = 0.0f; }
		FGTRawInput Empty;
		// The A presses: on the Wall at 2 s (first session only) and on Choose at 1 s; one frame down.
		const bool bPress = (A.GetState() == EGTFlowState::Wall && Session == 0 && A.GetStateSeconds() >= 2.0 && A.GetStateSeconds() < 2.0 + Dt)
			|| (A.GetState() == EGTFlowState::Choose && A.GetStateSeconds() >= 1.0 && A.GetStateSeconds() < 1.0 + Dt);
		if (bPress) { Sticks.Set(C::PadA, true); Empty.Set(C::PadA, true); }
		const FGTFlowInput InA = MA.Update(Sticks);
		const FGTFlowInput InB = MB.Update(Empty);
		if (!bPress)
		{
			++StickFrames;
			if (InA.bConfirm || InA.bBack || InA.bToggleFloor || InA.bCycleLens) { ++StickConfirms; }
			if (InA.bAnyButton) { ++StickAny; }
		}
		Host.bRunFinished = A.GetState() == EGTFlowState::Fly && A.GetStateSeconds() > 5.0;
		Host.Outcome = EGTRunOutcome::Complete;
		Host.FlightSeconds = 5.0;
		const FGTFlowEvents EA = A.Tick(Dt, InA, Host);
		const FGTFlowEvents EB = B.Tick(Dt, InB, Host);
		GT_CHECK_MSG(A.GetState() == B.GetState() && std::fabs(A.GetStateSeconds() - B.GetStateSeconds()) < 1e-9,
			"at %.2f s the stick loop is in %s (%.2f s), the idle loop in %s (%.2f s)", T, GTFlowStateName(A.GetState()), A.GetStateSeconds(), GTFlowStateName(B.GetState()), B.GetStateSeconds());
		if (EA.bStateChanged) { ++Transitions; Seen.push_back(EA.To); if (EA.To == EGTFlowState::Wall) { ++Session; } }
		GT_CHECK(EA.bStateChanged == EB.bStateChanged);
		if (A.GetState() != B.GetState()) { break; }
	}
	GT_CHECK_EQ(StickConfirms, 0);
	GT_CHECK_EQ(StickAny, 0);
	GT_CHECK_MSG(Seen.size() >= 7 && Seen[0] == EGTFlowState::Choose && Seen.back() == EGTFlowState::Wall, "the loop walked %zu states", Seen.size());
	GT_CHECK(A.GetState() == EGTFlowState::Wall);       // and the second Wall stays put for the rest of the sweep (about a minute of sticks)
	GT_INFO("%d frames of full stick and trigger sweeps: 0 confirms, 0 wakes; %d state changes, identical to the idle loop", StickFrames, Transitions);
}

GT_TEST(input_only_the_shown_button_advances_a_screen)
{
	// The Wall shows "Press A to fly" and the Recap "Next flight" with A: only A, Enter or Space (or a click, tested with the pointer adapter)
	// moves them on. Every other button and key, the D-pad, the stick and the triggers leave them where they are.
	for (EGTFlowState Where : {EGTFlowState::Wall, EGTFlowState::Recap})
	{
		for (size_t I = 0; I < static_cast<size_t>(C::Count); ++I)
		{
			const C Control = static_cast<C>(I);
			const bool bShown = Control == C::PadA || Control == C::KeyEnter || Control == C::KeySpace;
			FGTFlowController F;
			F.SetFinishedAircraft({EGTAircraftId::Petrel});
			F.Reset();
			FGTFlowHostStatus Host;
			Host.bMissionReady = true;
			FGTFlowInputMapper M;
			auto Press = [&](C K) { M.Update(FGTRawInput()); FGTRawInput R; R.Set(K, true); return M.Update(R); };
			if (Where == EGTFlowState::Recap)
			{
				F.Tick(1.0, Press(C::PadA), Host);   // Wall -> Drop
				for (int S = 0; S < 60 * 60 && F.GetState() != EGTFlowState::Recap; ++S)
				{
					Host.bRunFinished = F.GetState() == EGTFlowState::Fly;
					Host.Outcome = EGTRunOutcome::Locked;
					F.Tick(1.0 / 60.0, FGTFlowInput(), Host);
				}
				GT_CHECK(F.GetState() == EGTFlowState::Recap);
				F.Tick(2.0, FGTFlowInput(), Host);   // past the Recap guard
			}
			else
			{
				F.Tick(1.0, FGTFlowInput(), Host);   // past the Wall guard
			}
			F.Tick(1.0 / 60.0, Press(Control), Host);
			const bool bMoved = F.GetState() != Where;
			GT_CHECK_MSG(bMoved == bShown, "%s: control %d %s", GTFlowStateName(Where), static_cast<int>(I), bShown ? "did not move it on" : "moved it on");
		}
	}
	// The stick on the Choose screen moves the highlight one card per push (threshold 0.6, re-armed under 0.35, so a stick resting near the
	// threshold does not chatter); in the Debrief it steps the initials. Neither confirms.
	FGTFlowInputMapper M;
	FGTRawInput R;
	int Steps = 0;
	for (int I = 0; I < 600; ++I)
	{
		R.LeftX = static_cast<float>(0.62 + 0.05 * std::sin(I * 0.9));   // hovering at 0.57 .. 0.67 around the threshold
		const FGTFlowInput In = M.Update(R);
		Steps += In.MoveX;
		GT_CHECK(!In.bConfirm);
	}
	GT_CHECK_EQ(Steps, 1);
	R.LeftX = 0.2f; M.Update(R);
	R.LeftX = 0.9f; GT_CHECK_EQ(M.Update(R).MoveX, 1);                     // a real second push
	R = FGTRawInput(); R.LeftY = 0.95f; GT_CHECK_EQ(M.Update(R).MoveY, 1);
	R.LeftY = -0.95f; GT_CHECK_EQ(M.Update(R).MoveY, -1);
}

// ---------------------------------------------------------------------------------------------------------------------
// B. Climb and descend from the stick and the keys
// ---------------------------------------------------------------------------------------------------------------------

GT_TEST(gamepad_right_stick_y_climbs_and_descends_on_the_waimea_mission)
{
	// [Gemini GEM-FLIGHT] Gold-standard Xbox / Ace Combat 7 layout: LEFT stick flies (X banks, Y climbs/dives); RIGHT stick looks around.
	// From 5 s into the run (clear of the start, the guard idle), 3 s of left stick up, centred, or down. The dive case climbs for 3 s first so it has height under it.
	double Change[3] = {0, 0, 0};
	const float Ys[3] = {1.0f, 0.0f, -1.0f};
	double PeakVertical = 0.0;
	for (int K = 0; K < 3; ++K)
	{
		FGTGPFlight F;
		GT_CHECK(F.bOk);
		if (!F.bOk) { return; }
		F.Hold(FGTRawInput(), 5.0);
		if (K == 2) { FGTRawInput Up; Up.LeftY = 1.0f; F.Hold(Up, 3.0); F.Hold(FGTRawInput(), 1.0); }
		const double Alt0 = F.Run.GetAltitudeM();
		FGTRawInput Raw;
		Raw.LeftY = Ys[K];
		for (int I = 0; I < 180; ++I) { F.Frame(Raw); PeakVertical = std::max(PeakVertical, std::fabs(F.Run.GetModel().VelocityMps.Z)); }
		Change[K] = F.Run.GetAltitudeM() - Alt0;
		GT_CHECK(F.Run.IsRunning());
	}
	GT_INFO("3 s of left stick: up %+.1f m, centred %+.1f m, down %+.1f m (peak vertical %.1f m/s, PETREL limit %.0f m/s)", Change[0], Change[1], Change[2], PeakVertical,
		GTGetAircraftSpec(EGTAircraftId::Petrel).MaxClimbMps);
	GT_CHECK(Change[0] > 10.0);
	GT_CHECK(Change[2] < -10.0);
	GT_CHECK(std::fabs(Change[1]) < 2.0);
	GT_CHECK(PeakVertical <= GTGetAircraftSpec(EGTAircraftId::Petrel).MaxClimbMps * 1.3);   // never an unlimited climb or dive

	// A partial stick climbs less than a full one, and a stick inside the 2D radial dead zone (0.12) does nothing at all.
	FGTGPFlight Half, Rest, Idle;
	GT_CHECK(Half.bOk && Rest.bOk && Idle.bOk);
	if (!Half.bOk) { return; }
	for (FGTGPFlight* F : {&Half, &Rest, &Idle}) { F->Hold(FGTRawInput(), 5.0); }
	FGTRawInput H; H.LeftY = 0.5f;
	FGTRawInput Noise;
	const double A0 = Half.Run.GetAltitudeM();
	Half.Hold(H, 3.0);
	for (int I = 0; I < 180; ++I)
	{
		Noise.LeftX = static_cast<float>(0.07 * std::sin(I * 0.7)); Noise.LeftY = static_cast<float>(0.07 * std::cos(I * 1.3));
		Noise.RightX = static_cast<float>(0.07 * std::sin(I * 2.1)); Noise.RightY = -0.07f; Noise.LeftTrigger = 0.05f; Noise.RightTrigger = 0.05f;
		Rest.Frame(Noise, false);
		Idle.Frame(FGTRawInput(), false);
	}
	const double HalfChange = Half.Run.GetAltitudeM() - A0;
	GT_CHECK(HalfChange > 2.0 && HalfChange < Change[0]);
	GT_CHECK_NEAR(Rest.Run.GetAltitudeM(), Idle.Run.GetAltitudeM(), 1e-9);
	GT_CHECK_NEAR(Rest.Run.GetSpeedMps(), Idle.Run.GetSpeedMps(), 1e-9);
	GT_CHECK_NEAR(Rest.Run.GetTrackRadians(), Idle.Run.GetTrackRadians(), 1e-9);
	GT_INFO("half stick %+.1f m in 3 s; radial stick noise <= 0.10 and triggers at 0.05 change nothing (dead zones %.2f and %.2f)", HalfChange,
		FGTFlightInputMapper::StickDeadZone, FGTFlightInputMapper::TriggerDeadZone);
}

GT_TEST(keyboard_w_s_and_up_down_climb_and_descend_the_wing_and_the_stick_x_steers)
{
	struct FCase { C Key; double Sign; };
	for (const FCase& K : {FCase{C::KeyW, 1.0}, FCase{C::KeyUp, 1.0}, FCase{C::KeyS, -1.0}, FCase{C::KeyDown, -1.0}})
	{
		FGTGPFlight F;
		GT_CHECK(F.bOk);
		if (!F.bOk) { return; }
		F.Hold(FGTRawInput(), 5.0);
		if (K.Sign < 0.0) { F.Hold(GTGPKeys({C::KeyW}), 2.5); F.Hold(FGTRawInput(), 1.0); }  // gain altitude before full dive so ground contact does not reset the speed setpoint
		const double Alt0 = F.Run.GetAltitudeM();
		F.Hold(GTGPKeys({K.Key}), 3.0);
		const double D = F.Run.GetAltitudeM() - Alt0;
		GT_CHECK_MSG(D * K.Sign > 9.0, "key %d moved the height by %+.1f m", static_cast<int>(K.Key), D);
		// W and S are not speed any more: the speed SETPOINT stays at cruise. (The speed itself follows physics now that a full stick climbs or dives steeply: a dive gains some, a climb
		// loses some, so it is bounded to the aircraft's own range instead of to cruise +- 2 m/s.)
		GT_CHECK_NEAR(F.Run.GetPilot().SpeedSetpointMps, GTGetAircraftSpec(EGTAircraftId::Petrel).CruiseSpeedMps, 1e-6);
		GT_CHECK(F.Run.GetSpeedMps() > GTGetAircraftSpec(EGTAircraftId::Petrel).MinSpeedMps && F.Run.GetSpeedMps() < GTGetAircraftSpec(EGTAircraftId::Petrel).MaxSpeedMps * 1.25);
	}
	// [Gemini GEM-FLIGHT] LEFT stick X turns the wing (bank to turn); RIGHT stick only looks around (the camera), never banks or pitches the wing.
	auto TurnAfter = [](const FGTRawInput& Raw)
	{
		FGTGPFlight F;
		F.Hold(FGTRawInput(), 2.0, false);
		const double H0 = F.Run.GetTrackRadians();
		F.Hold(Raw, 1.5, false);
		return GT::UnwindRadians(F.Run.GetTrackRadians() - H0);
	};
	FGTRawInput Right; Right.LeftX = 1.0f;
	FGTRawInput Left; Left.LeftX = -1.0f;
	FGTRawInput RightStick; RightStick.RightX = 1.0f; RightStick.RightY = 1.0f;
	const double TR = TurnAfter(Right), TL = TurnAfter(Left), TN = TurnAfter(FGTRawInput()), TRS = TurnAfter(RightStick);
	GT_INFO("1.5 s of stick: left stick right %+.1f deg, left %+.1f deg, centred %+.1f deg, right stick (look) %+.1f deg", GT::RadToDeg(TR), GT::RadToDeg(TL), GT::RadToDeg(TN), GT::RadToDeg(TRS));
	GT_CHECK(GT::RadToDeg(TR) > 10.0 && GT::RadToDeg(TL) < -10.0);
	GT_CHECK_NEAR(TRS, TN, 1e-9);
}

// ---------------------------------------------------------------------------------------------------------------------
// C. Triggers: faster and slower, inside the envelope
// ---------------------------------------------------------------------------------------------------------------------

GT_TEST(triggers_boost_and_slow_the_wing_inside_its_envelope_and_release_returns_to_cruise)
{
	const FGTAircraftSpec& S = GTGetAircraftSpec(EGTAircraftId::Petrel);
	GT_CHECK(S.SlowSpeedMps > S.MinSpeedMps + 2.0 && S.BoostSpeedMps < S.MaxSpeedMps);
	GT_CHECK_NEAR(S.SlowSpeedMps / S.CruiseSpeedMps, 0.75, 1e-9);
	GT_CHECK_NEAR(S.BoostSpeedMps / S.CruiseSpeedMps, 1.25, 1e-9);
	GT_CHECK_NEAR(S.ThrottleTargetSpeedMps(0.0), S.CruiseSpeedMps, 1e-9);
	GT_CHECK_NEAR(S.SpeedFraction(S.CruiseSpeedMps), 0.5, 1e-9);
	const FGTAircraftSpec& H = GTGetAircraftSpec(EGTAircraftId::Halcyon);
	GT_CHECK(H.SlowSpeedMps > H.MinSpeedMps && H.BoostSpeedMps < H.MaxSpeedMps);

	FGTGPFlight F;
	GT_CHECK(F.bOk);
	if (!F.bOk) { return; }
	F.Hold(FGTRawInput(), 3.0);
	const double Cruise = F.Run.GetSpeedMps();
	const double FracCruise = F.Run.GetSpeedFraction();
	FGTRawInput RT; RT.RightTrigger = 1.0f;
	double MinSpeed = 1e9, MaxSpeed = 0.0;
	auto Track = [&](const FGTRawInput& Raw, double Seconds) { for (int I = 0; I < static_cast<int>(Seconds * 60); ++I) { F.Frame(Raw); MinSpeed = std::min(MinSpeed, F.Run.GetSpeedMps()); MaxSpeed = std::max(MaxSpeed, F.Run.GetSpeedMps()); } };
	Track(RT, 1.0);
	const double After1sBoost = F.Run.GetSpeedMps();
	Track(RT, 5.0);
	const double Boost = F.Run.GetSpeedMps();
	const double FracBoost = F.Run.GetSpeedFraction();
	const double Thrust = F.Run.GetThrustFraction();
	Track(FGTRawInput(), 6.0);
	const double Back = F.Run.GetSpeedMps();
	FGTRawInput LT; LT.LeftTrigger = 1.0f;
	Track(LT, 1.0);
	const double After1sSlow = F.Run.GetSpeedMps();
	Track(LT, 7.0);
	const double Slow = F.Run.GetSpeedMps();
	const double FracSlow = F.Run.GetSpeedFraction();
	GT_INFO("speed: cruise %.1f m/s (fraction %.2f); RT 1 s %.1f, 6 s %.1f (fraction %.2f, thrust %.2f); released 6 s %.1f; LT 1 s %.1f, 8 s %.1f (fraction %.2f); range seen %.1f .. %.1f",
		Cruise, FracCruise, After1sBoost, Boost, FracBoost, Thrust, Back, After1sSlow, Slow, FracSlow, MinSpeed, MaxSpeed);
	GT_CHECK(After1sBoost > Cruise + 1.0);                    // a felt response within a second
	GT_CHECK(Boost > S.BoostSpeedMps - 2.0 && MaxSpeed <= S.MaxSpeedMps + 0.5);
	GT_CHECK(std::fabs(Back - S.CruiseSpeedMps) < 2.5);       // released: back to cruise
	GT_CHECK(After1sSlow < Back - 1.0);
	GT_CHECK(Slow < S.SlowSpeedMps + 2.5 && MinSpeed > S.MinSpeedMps);   // slower, never below the minimum, never a hover
	GT_CHECK(FracBoost > 0.85 && FracSlow < 0.2 && FracCruise > 0.35 && FracCruise < 0.65);
	GT_CHECK(F.Run.IsRunning());

	// Keyboard: Shift (or E) is faster and Ctrl (or Q) slower, the same as the triggers.
	FGTGPFlight K;
	K.Hold(FGTRawInput(), 3.0);
	K.Hold(GTGPKeys({C::KeyShift}), 4.0);
	const double KeyBoost = K.Run.GetSpeedMps();
	K.Hold(GTGPKeys({C::KeyQ}), 8.0);
	GT_CHECK(KeyBoost > S.CruiseSpeedMps + 4.0 && K.Run.GetSpeedMps() < S.CruiseSpeedMps - 3.0);
}

// ---------------------------------------------------------------------------------------------------------------------
// F. Camera: closer, climbs read, speed reads
// ---------------------------------------------------------------------------------------------------------------------

GT_TEST(chase_camera_is_closer_tilts_with_climbs_and_responds_to_speed)
{
	const FGTChaseCameraSettings S = GTChaseCameraSettingsFor(EGTAircraftId::Petrel);
	GT_CHECK(S.DistanceM <= 8.0 && S.HeightM <= 2.5);       // was 12 m behind and 3.2 m above
	const FGTVec3 East(1.0, 0.0, 0.0);
	FGTChaseCamera Cam;
	FGTVec3 P(0.0, 0.0, 100.0);
	Cam.Reset(S, P, East);
	FGTChaseCameraPose Pose;
	for (int I = 0; I < 120; ++I) { P.X += 28.0 / 60.0; Pose = Cam.Update(1.0 / 60.0, P, East * 28.0, East, FGTVec3::Up(), false, 0.0); }
	const double LevelPitch = std::asin(Pose.ForwardDir.Z);
	const double CruiseFov = Pose.FovDegrees, CruiseDistance = Cam.GetLastDistanceM();
	// Climbing at 6 m/s: the view tilts up (the camera's height lags), the aircraft stays at the centre of the view.
	for (int I = 0; I < 60; ++I) { P.X += 28.0 / 60.0; P.Z += 6.0 / 60.0; Pose = Cam.Update(1.0 / 60.0, P, FGTVec3(28.0, 0.0, 6.0), East, FGTVec3::Up(), false, 0.0); }
	const double ClimbPitch = std::asin(Pose.ForwardDir.Z);
	const FGTVec3 ToAircraft = (P - Pose.PositionM).GetSafeNormal();
	GT_CHECK(GT::RadToDeg(ClimbPitch - LevelPitch) > 5.0);
	// [Gemini GEM-FLIGHT] PETREL frames aircraft AircraftBelowCentreDegrees (4.5 deg) below centre of view.
	const double OffAxisDeg = GT::RadToDeg(std::acos(GT::Clamp(ToAircraft.Dot(Pose.ForwardDir), -1.0, 1.0)));
	GT_CHECK_NEAR(OffAxisDeg, S.AircraftBelowCentreDegrees, 1.0);
	GT_CHECK(P.Z - (Pose.PositionM.Z - S.HeightM) <= S.MaxVerticalLagM + 1e-6);
	// Boost speed: wider and a little further back; slow: narrower and closer.
	for (int I = 0; I < 180; ++I) { P.X += 35.0 / 60.0; Pose = Cam.Update(1.0 / 60.0, P, East * 35.0, East, FGTVec3::Up(), false, 0.0); }
	const double BoostFov = Pose.FovDegrees, BoostDistance = Cam.GetLastDistanceM();
	for (int I = 0; I < 180; ++I) { P.X += 21.0 / 60.0; Pose = Cam.Update(1.0 / 60.0, P, East * 21.0, East, FGTVec3::Up(), false, 0.0); }
	const double SlowFov = Pose.FovDegrees, SlowDistance = Cam.GetLastDistanceM();
	GT_INFO("PETREL camera: %.1f m behind at cruise (%.1f at boost, %.1f slow); FOV %.1f cruise, %.1f boost, %.1f slow; a 6 m/s climb tilts the view %.1f deg",
		CruiseDistance, BoostDistance, SlowDistance, CruiseFov, BoostFov, SlowFov, GT::RadToDeg(ClimbPitch - LevelPitch));
	GT_CHECK(BoostFov > CruiseFov + 5.0 && SlowFov < CruiseFov - 5.0);
	GT_CHECK(BoostDistance > CruiseDistance + 0.5 && SlowDistance < CruiseDistance - 0.5);
	GT_CHECK(BoostFov <= S.BaseFovDegrees + S.SpeedExtraFovDegrees + 1e-9);
	for (EGTAircraftId Id : {EGTAircraftId::Lantern, EGTAircraftId::Halcyon, EGTAircraftId::Moth})
	{
		const FGTChaseCameraSettings O = GTChaseCameraSettingsFor(Id);
		GT_CHECK(O.DistanceM > 0.0 && O.DistanceM - O.DistanceSpeedExtraM > 0.0);
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// The scripted gamepad pilot
// ---------------------------------------------------------------------------------------------------------------------

GT_TEST(input_script_parses_and_drives_the_same_mapper_as_a_pad)
{
	const std::string Text =
		"# a short gamepad flight\n"
		"Wall 1.0 PadA\n"
		"Brief 1.0 KeyEnter 1 0.2\n"
		"Fly 2.0 shot level\n"
		"Fly 3.0 LeftY 1.0 3.0   # climb (Xbox / Ace Combat 7: left stick flies)\n"
		"Fly 3.5 RT 1 2\n"
		"Fly 6.5 shot climb\n"
		"Any 300 quit\n";
	FGTInputScript S;
	std::string Error;
	GT_CHECK_MSG(S.Parse(Text, Error), "%s", Error.c_str());
	GT_CHECK_EQ(S.GetEvents().size(), 7);
	// Errors name the line; a script must quit.
	FGTInputScript Bad;
	GT_CHECK(!Bad.Parse("Fly 1 LeftY 2\nAny 9 quit\n", Error) && Error.find("line 1") != std::string::npos);
	GT_CHECK(!Bad.Parse("Fly 1 Thumb 1\nAny 9 quit\n", Error));
	GT_CHECK(!Bad.Parse("Nowhere 1 PadA\nAny 9 quit\n", Error));
	GT_CHECK(!Bad.Parse("Fly 1 shot ../x\nAny 9 quit\n", Error));
	GT_CHECK(!Bad.Parse("Fly 1 PadA\n", Error) && Error.find("quit") != std::string::npos);
	EGTControl Ctl;
	GT_CHECK(FGTInputScript::ControlFromName("KeyCtrl", Ctl) && Ctl == C::KeyCtrl && !FGTInputScript::ControlFromName("KeyCmd", Ctl));

	// Overlay: on the Wall at 1.0 s A is down for 0.15 s; in Fly from 3 s the left stick is up for 3 s, then released.
	FGTRawInput Raw;
	S.Advance(EGTFlowState::Wall, 1, 0.5, 0.5); Raw = FGTRawInput(); S.Overlay(Raw); GT_CHECK(!Raw.IsDown(C::PadA));
	S.Advance(EGTFlowState::Wall, 1, 1.05, 1.05); Raw = FGTRawInput(); S.Overlay(Raw); GT_CHECK(Raw.IsDown(C::PadA));
	S.Advance(EGTFlowState::Wall, 1, 1.2, 1.2); Raw = FGTRawInput(); S.Overlay(Raw); GT_CHECK(!Raw.IsDown(C::PadA));
	FGTInputScript::FActions Act = S.Advance(EGTFlowState::Fly, 4, 2.1, 30.0);
	GT_CHECK(Act.Shots.size() == 1 && Act.Shots[0] == "level" && !Act.bQuit);
	GT_CHECK(S.Advance(EGTFlowState::Fly, 4, 2.2, 30.1).Shots.empty());   // once
	S.Advance(EGTFlowState::Fly, 4, 4.0, 32.0);
	Raw = FGTRawInput(); Raw.LeftY = -0.3f; S.Overlay(Raw);
	GT_CHECK_NEAR(Raw.LeftY, 1.0, 1e-6); GT_CHECK_NEAR(Raw.RightTrigger, 1.0, 1e-6);   // a scripted axis replaces the device's
	FGTFlightInputMapper Mapper;
	const FGTPilotInput In = Mapper.Update(Raw, true, 1.0 / 60.0);
	GT_CHECK_NEAR(In.Climb, 1.0, 1e-9); GT_CHECK(In.Forward > 0.99 && In.bAbsoluteThrottle);
	S.Advance(EGTFlowState::Fly, 4, 6.6, 34.6);
	Raw = FGTRawInput(); S.Overlay(Raw); GT_CHECK_NEAR(Raw.LeftY, 0.0, 1e-9);
	// A second visit to a state (a new serial) does not replay its events.
	S.Advance(EGTFlowState::Wall, 9, 1.05, 200.0); Raw = FGTRawInput(); S.Overlay(Raw); GT_CHECK(!Raw.IsDown(C::PadA));
	GT_CHECK(S.Advance(EGTFlowState::Wall, 9, 2.0, 300.0).bQuit);

	// The project's own check script parses.
	std::vector<uint8_t> Bytes;
	if (GTGPRead(GTGPRoot() + "/Scripts/input_gamepad_check.txt", Bytes))
	{
		FGTInputScript P;
		GT_CHECK_MSG(P.Parse(std::string(Bytes.begin(), Bytes.end()), Error), "%s", Error.c_str());
	}
}
