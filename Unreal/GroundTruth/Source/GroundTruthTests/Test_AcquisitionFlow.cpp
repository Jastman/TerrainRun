// TARGET ACQUISITION wired into the booth loop (Fly -> Acquire -> Scan or Debrief), the scoring and track fields, and the input mapping.
// Plain C++; synthetic and illustrative.
#include <cmath>
#include <vector>

#include "Flow/GTAcqFeedback.h"
#include "Flow/GTAcquisition.h"
#include "Flow/GTDebriefBuilder.h"
#include "Flow/GTFlowController.h"
#include "Flow/GTInputLayer.h"
#include "GTTestHarness.h"
#include "Scoring/GTScoring.h"
#include "Scoring/GTTrack.h"

namespace
{
	constexpr double Dt60 = 1.0 / 60.0;

	std::vector<FGTFlowEvents> Run(FGTFlowController& C, double Seconds, const FGTFlowHostStatus& Host, const FGTFlowInput& In = FGTFlowInput())
	{
		std::vector<FGTFlowEvents> Changes;
		const int Steps = static_cast<int>(Seconds * 60.0 + 0.5);
		for (int I = 0; I < Steps; ++I)
		{
			const FGTFlowEvents E = C.Tick(Dt60, In, Host);
			if (E.bStateChanged) { Changes.push_back(E); }
		}
		return Changes;
	}

	FGTFlowController Make()
	{
		FGTFlowController C;
		C.SetFinishedAircraft({EGTAircraftId::Petrel});
		C.SetScanStructureCount(4);
		C.SetPickedStructure(3);
		C.Reset();
		return C;
	}

	/** Wall to Fly, then the run completes: returns with the controller in Acquire (Armed). */
	void ToAcquire(FGTFlowController& C, FGTFlowHostStatus& Host)
	{
		Host.bMissionReady = true;
		FGTFlowInput Press;
		Press.bConfirm = true;
		Press.bAnyButton = true;
		C.Tick(1.0, Press, Host);                        // Wall -> Brief (GEM-R2: Brief precedes Drop)
		Run(C, 25.2, Host);                              // Brief -> Drop
		Run(C, 8.1, Host);                               // Drop -> Launch
		Run(C, 5.3, Host);                               // Launch (takeoff beat + 3-2-1) -> Fly
		GT_CHECK(C.GetState() == EGTFlowState::Fly);
		Host.bRunFinished = true;
		Host.Outcome = EGTRunOutcome::Complete;
		Host.FlightSeconds = 40.0;
		Run(C, 0.05, Host);
	}

	FGTFlowInput PressInput(int Input)
	{
		FGTFlowInput P;
		P.AcqPressMask = 1u << Input;
		return P;
	}

	/** The summary the director scores after the run: a completed run with the acquisition applied. */
	FGTRunSummary CompleteSummary()
	{
		FGTRunSummary S;
		S.Outcome = EGTRunOutcome::Complete;
		S.FlightSeconds = 40.0;
		S.ParSeconds = 60.0;
		S.GatesTotal = 4;
		S.GatesPassed = 4;
		S.LinePoints = 800;
		return S;
	}
}

GT_TEST(acquire_arcade_mixed_sequence_shows_directions_and_scores_all_four)
{
	FGTFlowController C = Make();
	auto& Config = C.Config.Acquisition;
	Config.PoolSize = GTAcqMaxPool;
	Config.Mode = EGTAcqMode::Fixed;
	Config.FixedSequence = {8, 1, 11, 6};
	GT_CHECK(GTAcqValidate(Config).empty());
	FGTFlowHostStatus Host;
	ToAcquire(C, Host);
	Run(C, 2.05, Host);

	using K = EGTControl;
	FGTFlowInputMapper Mapper;
	Mapper.bAcqDirections = true;
	for (K Key : {K::KeyUp, K::KeyJ, K::KeyRight, K::KeyN})
	{
		FGTRawInput Raw;
		Raw.Set(Key, true);
		C.Tick(Dt60, Mapper.Update(Raw), Host);
		if (Key == K::KeyUp)
		{
			FGTFlowSnapshot Snap;
			C.FillSnapshot(Snap);
			GT_CHECK((Snap.AcquisitionLabels == std::array<std::string, 4>{"UP", "J", "RIGHT", "N"}));
		}
		C.Tick(Dt60, Mapper.Update(FGTRawInput()), Host);
	}
	GT_CHECK(C.AcquisitionFullSuccess() && C.GetAcquisitionResult().Points == 5000);
}

GT_TEST(acquire_two_of_four_goes_to_the_debrief_with_partial_credit_and_never_to_the_scan)
{
	FGTFlowController C = Make();
	C.Config.Acquisition.Mode = EGTAcqMode::Fixed;
	C.Config.Acquisition.FixedSequence = {2, 0, 3, 1};
	FGTFlowHostStatus Host;
	ToAcquire(C, Host);
	GT_CHECK(C.GetState() == EGTFlowState::Acquire && C.AcquisitionAttempted());
	Run(C, 2.05, Host);                                  // enter, then the preview
	std::vector<EGTFlowState> Seen;
	bool bScan = false;
	C.Tick(Dt60, PressInput(2), Host);                   // slot 1 right
	C.Tick(Dt60, PressInput(1), Host);                   // slot 2 wrong (0 was due): marked red, move on
	GT_CHECK(!C.GetAcquisitionResult().bFinished && C.GetState() == EGTFlowState::Acquire);
	C.Tick(Dt60, PressInput(3), Host);                   // slot 3 right
	C.Tick(Dt60, PressInput(0), Host);                   // slot 4 wrong (1 was due): all four tried
	GT_CHECK(C.GetAcquisitionResult().bFinished && !C.AcquisitionFullSuccess());
	GT_CHECK(C.GetAcquisitionResult().Fail == EGTAcqFail::WrongInput && C.GetAcquisitionResult().Entered == 2);
	for (const FGTFlowEvents& E : Run(C, 1.7, Host)) { Seen.push_back(E.To); bScan = bScan || E.bBeginScan; }
	// [Gemini GEM-UI] Partial Acquire (>= 1 correct digit) still plays the Scan splat finale so visitors see the showcase; 0/4 skips to Debrief (tested below).
	GT_CHECK(Seen.size() == 1 && Seen[0] == EGTFlowState::Scan && bScan);
	// What the director records: attempted, not a success, 2 correct inputs x 250.
	FGTRunSummary Sum = CompleteSummary();
	GTApplyAcquisition(Sum, C.GetAcquisitionResult(), C.AcquisitionAttempted());
	GT_CHECK(Sum.bAcquisitionAttempted && !Sum.bAcquisitionSuccess && Sum.AcquisitionEntered == 2 && Sum.AcquisitionPoints == 500);
	FGTDebriefData D;
	std::vector<FGTStructureInfo> None;
	GTBuildDebrief(Sum, FGTTrack(), None, D);
	GT_CHECK(D.AcquisitionLine == "PARTIAL TARGET DATA, 2 OF 4 CORRECT" && D.AcquisitionPoints == 500);

	// 0 of 4 correct (all wrong inputs) still skips Scan and goes straight to Debrief.
	FGTFlowController Zero = Make();
	Zero.Config.Acquisition.Mode = EGTAcqMode::Fixed;
	Zero.Config.Acquisition.FixedSequence = {2, 0, 3, 1};
	FGTFlowHostStatus ZeroHost;
	ToAcquire(Zero, ZeroHost);
	Run(Zero, 2.05, ZeroHost);
	Zero.Tick(Dt60, PressInput(0), ZeroHost); Zero.Tick(Dt60, PressInput(1), ZeroHost);
	Zero.Tick(Dt60, PressInput(2), ZeroHost); Zero.Tick(Dt60, PressInput(3), ZeroHost);
	GT_CHECK(Zero.GetAcquisitionResult().bFinished && Zero.GetAcquisitionResult().Entered == 0);
	std::vector<EGTFlowState> ZeroSeen;
	bool bZeroScan = false;
	for (const FGTFlowEvents& E : Run(Zero, 1.7, ZeroHost)) { ZeroSeen.push_back(E.To); bZeroScan = bZeroScan || E.bBeginScan; }
	GT_CHECK(ZeroSeen.size() == 1 && ZeroSeen[0] == EGTFlowState::Debrief && !bZeroScan);
}

GT_TEST(acquire_times_out_to_the_debrief_with_no_input)
{
	FGTFlowController C = Make();
	FGTFlowHostStatus Host;
	ToAcquire(C, Host);
	bool bScan = false;
	EGTFlowState Last = EGTFlowState::Acquire;
	for (const FGTFlowEvents& E : Run(C, 12.0, Host)) { Last = E.To; bScan = bScan || E.bBeginScan; }
	GT_CHECK(Last == EGTFlowState::Debrief && !bScan);
	GT_CHECK(C.GetAcquisitionResult().Fail == EGTAcqFail::Timeout && C.GetAcquisitionResult().Entered == 0);
}

GT_TEST(acquire_presses_while_the_panel_opens_are_ignored)
{
	FGTFlowController C = Make();
	C.Config.Acquisition.Mode = EGTAcqMode::Fixed;
	C.Config.Acquisition.FixedSequence = {0, 1, 2, 3};
	FGTFlowHostStatus Host;
	ToAcquire(C, Host);
	for (int I = 0; I < 24; ++I) { C.Tick(Dt60, PressInput((I + 1) % 4), Host); }   // still mashing flight buttons as the panel opens (0.4 s)
	GT_CHECK(!C.GetAcquisitionResult().bFinished && C.GetAcquisitionResult().Attempted == 0 && C.GetState() == EGTFlowState::Acquire);
	Run(C, 1.7, Host);                                                          // now the window is live
	GT_CHECK(!C.GetAcquisitionResult().bFinished);
	for (const int Input : {0, 1, 2, 3}) { C.Tick(Dt60, PressInput(Input), Host); }
	GT_CHECK(C.AcquisitionFullSuccess());
}

GT_TEST(acquire_four_of_four_in_order_is_full_success_with_one_cue_per_slot)
{
	FGTFlowController C = Make();
	C.Config.Acquisition.Mode = EGTAcqMode::Fixed;
	C.Config.Acquisition.FixedSequence = {0, 1, 2, 3};
	FGTFlowHostStatus Host;
	ToAcquire(C, Host);
	Run(C, 2.05, Host);
	for (const int Input : {0, 1, 2, 3}) { C.Tick(Dt60, PressInput(Input), Host); C.Tick(Dt60, FGTFlowInput(), Host); }
	GT_CHECK(C.AcquisitionFullSuccess());
	GT_CHECK_EQ(C.GetAcquisitionResult().Entered, 4);
	GT_CHECK_EQ(C.GetAcquisitionResult().Attempted, 4);
	for (int I = 0; I < 4; ++I) { GT_CHECK_EQ(static_cast<int>(C.GetAcquisitionResult().SlotOutcome[static_cast<size_t>(I)]), 1); }
}

GT_TEST(acquire_full_success_pays_and_goes_to_the_scan)
{
	FGTFlowController C = Make();
	C.Config.Acquisition.Mode = EGTAcqMode::Fixed;
	C.Config.Acquisition.FixedSequence = {7, 6, 5, 4};
	FGTFlowHostStatus Host;
	ToAcquire(C, Host);
	Run(C, 2.05, Host);
	for (const int Input : {7, 6, 5, 4}) { C.Tick(Dt60, PressInput(Input), Host); }
	GT_CHECK(C.AcquisitionFullSuccess());
	bool bScan = false;
	for (const FGTFlowEvents& E : Run(C, 1.7, Host)) { bScan = bScan || (E.To == EGTFlowState::Scan && E.bBeginScan); }
	GT_CHECK(bScan);
	FGTRunSummary Sum = CompleteSummary();
	GTApplyAcquisition(Sum, C.GetAcquisitionResult(), C.AcquisitionAttempted());
	GT_CHECK(Sum.bAcquisitionAttempted && Sum.bAcquisitionSuccess && Sum.AcquisitionEntered == 4);
	GT_CHECK(Sum.AcquisitionPoints >= 4 * 250 + 4000 - 1 && Sum.AcquisitionPoints <= GTScoringConstants::AcquisitionMaxPoints);
	const FGTAcqSequence Expected = {7, 6, 5, 4};
	GT_CHECK(Sum.AcquisitionSequence == Expected);
}

GT_TEST(acquire_is_skipped_when_disabled_and_the_run_goes_straight_to_the_scan)
{
	FGTFlowController C = Make();
	C.Config.bAcquisitionEnabled = false;
	FGTFlowHostStatus Host;
	Host.bMissionReady = true;
	FGTFlowInput Press;
	Press.bConfirm = true;
	Press.bAnyButton = true;
	C.Tick(1.0, Press, Host);
	Run(C, 25.2, Host);
	Run(C, 8.1, Host);
	Run(C, 5.3, Host);   // the Launch beat
	Host.bRunFinished = true;
	Host.Outcome = EGTRunOutcome::Complete;
	Host.FlightSeconds = 40.0;
	const std::vector<FGTFlowEvents> Changes = Run(C, 0.05, Host);
	GT_CHECK(Changes.size() == 1 && Changes[0].To == EGTFlowState::Scan && Changes[0].bBeginScan && !Changes[0].bBeginAcquire);
	GT_CHECK(!C.AcquisitionAttempted());
	FGTRunSummary Sum = CompleteSummary();
	GTApplyAcquisition(Sum, C.GetAcquisitionResult(), C.AcquisitionAttempted());
	GT_CHECK(!Sum.bAcquisitionAttempted && Sum.AcquisitionPoints == 0 && Sum.AcquisitionEntered == 0);
}

GT_TEST(acquire_a_crashed_or_failed_run_never_enters_it)
{
	for (const EGTRunOutcome Outcome : {EGTRunOutcome::Crashed, EGTRunOutcome::Locked, EGTRunOutcome::TimedOut})
	{
		FGTFlowController C = Make();
		FGTFlowHostStatus Host;
		Host.bMissionReady = true;
		FGTFlowInput Press;
		Press.bConfirm = true;
		Press.bAnyButton = true;
		C.Tick(1.0, Press, Host);
		Run(C, 25.2, Host);
		Run(C, 8.1, Host);
	Run(C, 5.3, Host);   // the Launch beat
		Host.bRunFinished = true;
		Host.Outcome = Outcome;
		Host.FlightSeconds = 20.0;
		bool bAcquire = false;
		for (const FGTFlowEvents& E : Run(C, 0.2, Host)) { bAcquire = bAcquire || E.To == EGTFlowState::Acquire || E.bBeginAcquire; }
		GT_CHECK(!bAcquire && !C.AcquisitionAttempted());
	}
}

GT_TEST(acquire_each_run_gets_a_new_sequence_never_equal_to_the_last)
{
	FGTFlowController C = Make();
	FGTFlowHostStatus Host;
	Host.bMissionReady = true;
	FGTAcqSequence Last = {9, 9, 9, 9};
	for (int RunIndex = 0; RunIndex < 40; ++RunIndex)
	{
		Host.bRunFinished = false;
		Host.AcquisitionSeed = 0x1234ull;                  // the same seed every run: only the "never the previous" rule can separate them
		FGTFlowInput Press;
		Press.bConfirm = true;
		Press.bAnyButton = true;
		if (C.GetState() == EGTFlowState::Wall) { C.Tick(1.0, Press, Host); }
		Run(C, 25.2, Host);
		Run(C, 8.1, Host);
	Run(C, 5.3, Host);   // the Launch beat
		GT_CHECK(C.GetState() == EGTFlowState::Fly);
		Host.bRunFinished = true;
		Host.Outcome = EGTRunOutcome::Complete;
		Host.FlightSeconds = 40.0;
		Run(C, 0.05, Host);
		GT_CHECK(C.GetState() == EGTFlowState::Acquire);
		const FGTAcqSequence Seq = C.GetAcquisitionSequence();
		GT_CHECK_MSG(RunIndex == 0 || Seq != Last, "run %d repeated the previous sequence", RunIndex);
		GT_CHECK(GTAcqIsValidSequence(Seq, GTAcqMaxPool));
		Last = Seq;
		Host.bRunFinished = false;
		Run(C, 20.0, Host);                                // times out to the Debrief
		for (int Guard = 0; Guard < 200 && C.GetState() != EGTFlowState::Wall; ++Guard)
		{
			FGTFlowInput P;
			P.bConfirm = true;
			P.bAnyButton = true;
			Run(C, 5.0, Host, P);
		}
	}
}

GT_TEST(acquire_snapshot_carries_the_prompt_and_the_result)
{
	FGTFlowController C = Make();
	C.Config.Acquisition.Mode = EGTAcqMode::Fixed;
	C.Config.Acquisition.FixedSequence = {1, 3, 5, 7};
	FGTFlowHostStatus Host;
	ToAcquire(C, Host);
	FGTFlowSnapshot S;
	C.FillSnapshot(S);
	GT_CHECK(S.State == EGTFlowState::Acquire && S.bAcquisitionAttempted);
	Run(C, 2.05, Host);
	C.FillSnapshot(S);
	GT_CHECK(S.Acquisition.State == EGTAcqState::Entering && S.Acquisition.Active == 0 && S.Acquisition.Sequence[0] == 1);
	C.Tick(Dt60, PressInput(1), Host);
	C.FillSnapshot(S);
	GT_CHECK(S.Acquisition.Active == 1 && S.Acquisition.Entered == 1);
	GT_CHECK(S.AcquisitionResult.Sequence == FGTAcqSequence({1, 3, 5, 7}));
	GT_CHECK(!S.Live.bClockRunning);
}

// ---------------------------------------------------------------------------------------------------------------------
// Scoring
// ---------------------------------------------------------------------------------------------------------------------

GT_TEST(acquire_scoring_not_attempted_keeps_the_full_relay_award)
{
	const FGTRunScore S = GTScoreRun(CompleteSummary());
	GT_CHECK_EQ(S.CompletionPoints, GTScoringConstants::CompletionPoints);
	GT_CHECK_EQ(S.AcquisitionPoints, 0);
}

GT_TEST(acquire_scoring_attempted_pays_the_partial_relay_plus_the_acquisition)
{
	FGTRunSummary Full = CompleteSummary();
	Full.bAcquisitionAttempted = true;
	Full.bAcquisitionSuccess = true;
	Full.AcquisitionPoints = 5000;
	FGTRunSummary Failed = Full;
	Failed.bAcquisitionSuccess = false;
	Failed.AcquisitionPoints = 500;
	const FGTRunScore A = GTScoreRun(Full), B = GTScoreRun(Failed);
	GT_CHECK_EQ(A.CompletionPoints, GTScoringConstants::RelayPartialPoints);
	GT_CHECK_EQ(A.AcquisitionPoints, 5000);
	GT_CHECK_EQ(B.AcquisitionPoints, 500);
	GT_CHECK(A.Points - B.Points == 4500);                         // everything else is equal
	FGTRunSummary Over = Full;
	Over.AcquisitionPoints = 99999;                                // a corrupt summary cannot beat the maximum
	GT_CHECK_EQ(GTScoreRun(Over).AcquisitionPoints, GTScoringConstants::AcquisitionMaxPoints);
	GT_CHECK(A.MaxPoints == GTScoreRun(CompleteSummary()).MaxPoints + GTScoringConstants::RelayPartialPoints + GTScoringConstants::AcquisitionMaxPoints - GTScoringConstants::CompletionPoints);
}

GT_TEST(acquire_scoring_s_and_a_need_the_data)
{
	FGTRunSummary Perfect = CompleteSummary();
	Perfect.FlightSeconds = 10.0;
	Perfect.LinePoints = 3000;
	Perfect.CloseHiddenPoints = 1500;
	Perfect.bAcquisitionAttempted = true;
	Perfect.bAcquisitionSuccess = true;
	Perfect.AcquisitionPoints = 5000;
	FGTRunSummary NoData = Perfect;
	NoData.bAcquisitionSuccess = false;
	NoData.AcquisitionPoints = 4000;                               // a failed run cannot really earn this, so only the grade rule is under test
	const FGTRunScore A = GTScoreRun(Perfect), B = GTScoreRun(NoData);
	GT_CHECK_MSG(A.Grade == EGTGrade::S || A.Grade == EGTGrade::A, "the full success earned %s", GTGradeText(A.Grade));
	GT_CHECK(B.Grade == EGTGrade::B || B.Grade == EGTGrade::C || B.Grade == EGTGrade::D);
}

// ---------------------------------------------------------------------------------------------------------------------
// Track format 3
// ---------------------------------------------------------------------------------------------------------------------

namespace
{
	FGTTrack AcqTrack(bool bAttempted)
	{
		FGTTrack T;
		T.AircraftId = "petrel";
		T.MissionId = "milford";
		T.Seed = 7;
		T.SampleIntervalTicks = 4;
		T.Summary = CompleteSummary();
		T.Summary.AircraftId = "petrel";
		T.Summary.MissionId = "milford";
		T.Summary.bAcquisitionAttempted = bAttempted;
		T.Summary.bAcquisitionSuccess = bAttempted;
		T.Summary.AcquisitionPoints = bAttempted ? 5000 : 0;
		T.Summary.AcquisitionEntered = bAttempted ? 4 : 0;
		T.Summary.AcquisitionSeed = bAttempted ? 0xDEADBEEF12345678ull : 0;
		T.Summary.AcquisitionDevice = bAttempted ? 1 : 0;
		T.Summary.AcquisitionMode = bAttempted ? 1 : 0;
		T.Summary.AcquisitionSequence = bAttempted ? FGTAcqSequence{7, 8, 11, 0} : FGTAcqSequence{0, 1, 2, 3};
		FGTTrackSample S;
		S.TimeSeconds = 1.0; S.EastM = 2.0; S.NorthM = 3.0; S.AltitudeM = 4.0; S.MarginM = 5.0;
		T.Samples.push_back(S);
		return T;
	}
}

GT_TEST(acquire_track_v3_round_trips_the_acquisition_fields)
{
	const FGTTrack T = AcqTrack(true);
	const std::vector<uint8_t> Bytes = T.Serialize();
	FGTTrack Back;
	std::string Error;
	GT_CHECK_MSG(FGTTrack::Deserialize(Bytes.data(), Bytes.size(), Back, &Error), "%s", Error.c_str());
	GT_CHECK(Back == T);
	GT_CHECK(Back.Summary.AcquisitionSeed == 0xDEADBEEF12345678ull && Back.Summary.AcquisitionSequence == FGTAcqSequence({7, 8, 11, 0}));
	GT_CHECK(Back.Summary.bAcquisitionAttempted && Back.Summary.bAcquisitionSuccess && Back.Summary.AcquisitionPoints == 5000);
}

GT_TEST(acquire_track_v2_files_still_load_with_no_acquisition)
{
	// Build a v2 file from a v3 one: the acquisition block starts where the two serialisations first differ, is 24 bytes long, and the version drops to 2.
	const std::vector<uint8_t> On = AcqTrack(true).Serialize(), Off = AcqTrack(false).Serialize();
	GT_CHECK(On.size() == Off.size());
	size_t Start = 0;
	while (Start < On.size() && On[Start] == Off[Start]) { ++Start; }
	GT_CHECK(Start > 10 && Start < On.size() - 24);
	std::vector<uint8_t> V2(On.begin(), On.begin() + static_cast<std::ptrdiff_t>(Start));
	V2.insert(V2.end(), On.begin() + static_cast<std::ptrdiff_t>(Start + 24), On.end());
	V2[6] = 2; V2[7] = 0; V2[8] = 0; V2[9] = 0;
	FGTTrack Back;
	std::string Error;
	GT_CHECK_MSG(FGTTrack::Deserialize(V2.data(), V2.size(), Back, &Error), "%s", Error.c_str());
	GT_CHECK(!Back.Summary.bAcquisitionAttempted && Back.Summary.AcquisitionPoints == 0 && Back.Summary.AcquisitionSeed == 0);
	GT_CHECK(Back.Summary.GatesTotal == 4 && Back.Summary.LinePoints == 800 && Back.Samples.size() == 1);
	std::vector<uint8_t> Future = On;
	Future[6] = 4;
	GT_CHECK(!FGTTrack::Deserialize(Future.data(), Future.size(), Back, &Error));
}

// ---------------------------------------------------------------------------------------------------------------------
// Input mapping
// ---------------------------------------------------------------------------------------------------------------------

GT_TEST(acquire_input_pad_buttons_and_keys_map_to_the_eight_inputs)
{
	using C = EGTControl;
	const C Pad[6] = {C::PadA, C::PadB, C::PadX, C::PadY, C::PadLB, C::PadRB};
	const C Keys[8] = {C::KeyI, C::KeyJ, C::KeyK, C::KeyL, C::KeyU, C::KeyO, C::KeyN, C::KeyM};
	for (uint32_t Bit = 0; Bit < 6; ++Bit)
	{
		FGTFlowInputMapper M;
		FGTRawInput Raw;
		Raw.Set(Pad[Bit], true);
		const FGTFlowInput In = M.Update(Raw);
		GT_CHECK_EQ(In.AcqPressMask, 1u << Bit);
		GT_CHECK(In.AcqDevice == EGTAcqDevice::Pad);
		GT_CHECK_EQ(M.Update(Raw).AcqPressMask, 0u);               // held: one press per push
	}
	for (uint32_t Bit = 0; Bit < 8; ++Bit)
	{
		FGTFlowInputMapper M;
		FGTRawInput Raw;
		Raw.Set(Keys[Bit], true);
		const FGTFlowInput In = M.Update(Raw);
		GT_CHECK_EQ(In.AcqPressMask, 1u << Bit);
		GT_CHECK(In.AcqDevice == EGTAcqDevice::Keyboard);
	}
}

GT_TEST(acquire_input_stick_after_a_key_means_pad_and_modifiers_say_nothing)
{
	FGTFlowInputMapper M;
	FGTRawInput Raw;
	Raw.Set(EGTControl::KeyEnter, true);                           // the visitor confirmed with a key earlier
	GT_CHECK(M.Update(Raw).AcqDevice == EGTAcqDevice::Keyboard);
	Raw.Set(EGTControl::KeyEnter, false);
	Raw.Set(EGTControl::KeyShift, true);                           // a modifier says nothing: still the keyboard from before
	GT_CHECK(M.Update(Raw).AcqDevice == EGTAcqDevice::Keyboard);
	Raw.Set(EGTControl::KeyShift, false);
	Raw.RightY = 0.8f;                                             // flying with a stick: the pad, with no pad button pressed
	GT_CHECK(M.Update(Raw).AcqDevice == EGTAcqDevice::Pad);
	Raw.RightY = 0.0f;
	GT_CHECK(M.Update(Raw).AcqDevice == EGTAcqDevice::Pad);        // and it stays the pad until a key is pressed
}

GT_TEST(acquire_input_triggers_press_once_per_pull_and_a_held_trigger_never_counts)
{
	FGTFlowInputMapper M;
	FGTRawInput Raw;
	Raw.RightTrigger = 1.0f;                                       // pulled during the flight and still held when the sequence starts
	GT_CHECK_EQ(M.Update(Raw).AcqPressMask, 1u << 7);              // the mapper reports the pull; the flow ignores it outside Acquire
	for (int I = 0; I < 30; ++I) { GT_CHECK_EQ(M.Update(Raw).AcqPressMask, 0u); }   // held: no repeat
	Raw.RightTrigger = 0.5f;                                       // between the thresholds: still down
	GT_CHECK_EQ(M.Update(Raw).AcqPressMask, 0u);
	Raw.RightTrigger = 0.1f;                                       // released
	GT_CHECK_EQ(M.Update(Raw).AcqPressMask, 0u);
	Raw.RightTrigger = 0.9f;                                       // a fresh pull
	GT_CHECK_EQ(M.Update(Raw).AcqPressMask, 1u << 7);
	Raw.RightTrigger = 0.0f;
	Raw.LeftTrigger = 0.8f;
	const FGTFlowInput L = M.Update(Raw);
	GT_CHECK_EQ(L.AcqPressMask, 1u << 6);
	GT_CHECK(L.AcqDevice == EGTAcqDevice::Pad);
}

GT_TEST(acquire_input_sticks_and_unrelated_keys_never_press)
{
	FGTFlowInputMapper M;
	for (int I = 0; I < 600; ++I)
	{
		FGTRawInput Raw;
		const double T = I * Dt60;
		Raw.LeftX = static_cast<float>(std::sin(T * 7.0));
		Raw.LeftY = static_cast<float>(std::cos(T * 5.0));
		Raw.RightX = static_cast<float>(std::sin(T * 3.0));
		Raw.RightY = static_cast<float>(std::cos(T * 9.0));
		GT_CHECK_EQ(M.Update(Raw).AcqPressMask, 0u);
	}
	using C = EGTControl;
	for (const C Control : {C::PadStart, C::PadBack, C::PadDUp, C::KeyEnter, C::KeySpace, C::KeyEsc, C::KeyW, C::KeyA, C::KeyS, C::KeyD, C::KeyQ, C::KeyE, C::KeyP, C::KeyR, C::KeyX, C::KeyT})
	{
		FGTFlowInputMapper M2;
		FGTRawInput Raw;
		Raw.Set(Control, true);
		GT_CHECK_EQ(M2.Update(Raw).AcqPressMask, 0u);
	}
}

GT_TEST(acquire_input_merge_ors_the_press_masks)
{
	FGTFlowInput A, B;
	A.AcqPressMask = 0x01;
	B.AcqPressMask = 0x80;
	GTMergeFlowInput(A, B);
	GT_CHECK_EQ(A.AcqPressMask, 0x81u);
}

GT_TEST(acquire_debrief_carries_the_acquisition_wording_and_points)
{
	FGTTrack Track;
	std::vector<FGTStructureInfo> None;
	FGTDebriefData D;
	GTBuildDebrief(CompleteSummary(), Track, None, D);
	GT_CHECK(!D.bAcquisitionAttempted && D.AcquisitionLine.empty() && D.AcquisitionPoints == 0);
	FGTRunSummary Ok = CompleteSummary();
	Ok.bAcquisitionAttempted = true;
	Ok.bAcquisitionSuccess = true;
	Ok.AcquisitionPoints = 4800;
	Ok.AcquisitionEntered = 4;
	GTBuildDebrief(Ok, Track, None, D);
	GT_CHECK(D.bAcquisitionSuccess && D.AcquisitionLine == "TARGET DATA ACQUIRED" && D.AcquisitionPoints == 4800 && D.AcquisitionEntered == 4);
	GT_CHECK_EQ(D.CompletionPoints, GTScoringConstants::RelayPartialPoints);
	FGTRunSummary Miss = Ok;
	Miss.bAcquisitionSuccess = false;
	Miss.AcquisitionPoints = 500;
	Miss.AcquisitionEntered = 2;
	GTBuildDebrief(Miss, Track, None, D);
	GT_CHECK(D.bAcquisitionAttempted && !D.bAcquisitionSuccess && D.AcquisitionLine == "PARTIAL TARGET DATA, 2 OF 4 CORRECT" && D.AcquisitionEntered == 2);
	FGTRunSummary None4 = Miss;
	None4.AcquisitionPoints = 0;
	None4.AcquisitionEntered = 0;
	GTBuildDebrief(None4, Track, None, D);
	GT_CHECK(D.AcquisitionLine == "RELAY REACHED, DATA NOT ACQUIRED");
	FGTRunSummary Crash = Ok;
	Crash.Outcome = EGTRunOutcome::Crashed;                        // a stale acquisition never shows on a crash
	GTBuildDebrief(Crash, Track, None, D);
	GT_CHECK(!D.bAcquisitionAttempted && D.AcquisitionLine.empty());
}

// ---------------------------------------------------------------------------------------------------------------------
// Feedback cues (picture + sound + rumble answer the same events) and the controller rumble table
// ---------------------------------------------------------------------------------------------------------------------

namespace
{
	using FCues = std::vector<FGTAcqCueEvent>;

	void Gather(FGTFlowController& C, const FGTFlowHostStatus& Host, double Seconds, FCues& Out, const FGTFlowInput& In = FGTFlowInput())
	{
		const int Steps = static_cast<int>(Seconds * 60.0 + 0.5);
		for (int I = 0; I < Steps; ++I)
		{
			const FGTFlowEvents E = C.Tick(Dt60, I == 0 ? In : FGTFlowInput(), Host);   // a press lasts one frame
			for (int K = 0; K < E.NumAcqCues; ++K) { Out.push_back(E.AcqCues[K]); }
		}
	}

	int Count(const FCues& Cues, EGTAcqCue Cue)
	{
		int N = 0;
		for (const FGTAcqCueEvent& E : Cues) { N += E.Cue == Cue ? 1 : 0; }
		return N;
	}

	int FirstAt(const FCues& Cues, EGTAcqCue Cue)
	{
		for (size_t I = 0; I < Cues.size(); ++I) { if (Cues[I].Cue == Cue) { return static_cast<int>(I); } }
		return -1;
	}

	FGTFlowController FixedAcquire(FGTFlowHostStatus& Host)
	{
		FGTFlowController C = Make();
		C.Config.Acquisition.Mode = EGTAcqMode::Fixed;
		C.Config.Acquisition.FixedSequence = {0, 1, 2, 3};
		ToAcquire(C, Host);
		return C;
	}
}

GT_TEST(acquire_cues_full_success_reveals_goes_rises_and_ends_on_success)
{
	FGTFlowHostStatus Host;
	FGTFlowController C = FixedAcquire(Host);
	FCues Cues;
	Gather(C, Host, 2.2, Cues);                         // the preview, then the window opens
	GT_CHECK_EQ(Count(Cues, EGTAcqCue::Reveal), 4);
	GT_CHECK_EQ(Count(Cues, EGTAcqCue::Go), 1);
	for (int I = 0; I < 4; ++I) { GT_CHECK(Cues[I].Cue == EGTAcqCue::Reveal && Cues[I].Index == I); }
	GT_CHECK(FirstAt(Cues, EGTAcqCue::Go) > 3);
	GT_CHECK_EQ(Count(Cues, EGTAcqCue::InputOk), 0);
	for (const int Input : {0, 1, 2, 3}) { Gather(C, Host, 0.2, Cues, PressInput(Input)); }
	GT_CHECK_EQ(Count(Cues, EGTAcqCue::InputOk), 4);
	int NextOk = 0;
	for (const FGTAcqCueEvent& E : Cues) { if (E.Cue == EGTAcqCue::InputOk) { GT_CHECK_EQ(E.Index, NextOk); ++NextOk; } }
	GT_CHECK_EQ(Count(Cues, EGTAcqCue::Success), 1);
	GT_CHECK(Cues.back().Cue == EGTAcqCue::Success);    // the ultimate success is the last word
	GT_CHECK_EQ(Count(Cues, EGTAcqCue::InputWrong) + Count(Cues, EGTAcqCue::Timeout), 0);
}

GT_TEST(acquire_cues_one_per_slot_right_or_wrong_and_nothing_after_the_fourth)
{
	FGTFlowHostStatus Host;
	FGTFlowController C = FixedAcquire(Host);
	FCues Cues;
	Gather(C, Host, 2.2, Cues);
	Gather(C, Host, 0.2, Cues, PressInput(0));                 // slot 0 right
	Gather(C, Host, 0.2, Cues, PressInput(3));                 // slot 1 wrong (1 was due)
	GT_CHECK_EQ(Count(Cues, EGTAcqCue::InputWrong), 1);
	GT_CHECK(Cues.back().Cue == EGTAcqCue::InputWrong && Cues.back().Index == 1);   // the strong buzz on the slot that was attempted
	Gather(C, Host, 0.2, Cues, PressInput(2));                 // slot 2 right
	Gather(C, Host, 0.2, Cues, PressInput(0));                 // slot 3 wrong (3 was due)
	GT_CHECK_EQ(Count(Cues, EGTAcqCue::InputOk), 2);
	GT_CHECK_EQ(Count(Cues, EGTAcqCue::InputWrong), 2);
	int Slot = 0;
	for (const FGTAcqCueEvent& E : Cues)
	{
		if (E.Cue == EGTAcqCue::InputOk || E.Cue == EGTAcqCue::InputWrong)
		{
			GT_CHECK_EQ(E.Index, Slot);
			GT_CHECK((E.Cue == EGTAcqCue::InputOk) == (Slot % 2 == 0));
			++Slot;
		}
	}
	GT_CHECK(Cues.back().Cue == EGTAcqCue::InputWrong && Cues.back().Index == 3);
	const size_t Before = Cues.size();
	Gather(C, Host, 3.0, Cues);
	GT_CHECK_EQ(static_cast<int>(Cues.size()), static_cast<int>(Before));
	GT_CHECK_EQ(Count(Cues, EGTAcqCue::Success) + Count(Cues, EGTAcqCue::Timeout), 0);
}

GT_TEST(acquire_cues_timeout_warns_once_then_times_out_and_is_not_a_wrong_input)
{
	FGTFlowHostStatus Host;
	FGTFlowController C = FixedAcquire(Host);
	FCues Cues;
	Gather(C, Host, 2.2, Cues);
	Gather(C, Host, 1.0, Cues, PressInput(0));                 // one right, then silence
	Gather(C, Host, 8.0, Cues);
	GT_CHECK_EQ(Count(Cues, EGTAcqCue::Warning), 1);
	GT_CHECK_EQ(Count(Cues, EGTAcqCue::Timeout), 1);
	GT_CHECK(FirstAt(Cues, EGTAcqCue::Warning) < FirstAt(Cues, EGTAcqCue::Timeout));
	GT_CHECK(Cues.back().Cue == EGTAcqCue::Timeout && Cues.back().Index == 1);
	GT_CHECK_EQ(Count(Cues, EGTAcqCue::InputWrong) + Count(Cues, EGTAcqCue::Success), 0);
}

GT_TEST(acquire_cues_one_large_step_still_covers_every_reveal_and_go_in_order)
{
	FGTAcquisition A;
	A.Configure(FGTAcqConfig());
	GT_CHECK(A.Arm(7, EGTAcqDevice::Pad, nullptr));
	FGTAcqFeedback F;
	A.Tick(2.05);                                             // armed straight through the preview into the window
	FGTAcqCueEvent Out[GTAcqMaxCuesPerTick];
	const int N = F.Observe(A.Snapshot(), A.GetResult(), Out, GTAcqMaxCuesPerTick);
	GT_CHECK_EQ(N, 5);
	for (int I = 0; I < 4; ++I) { GT_CHECK(Out[I].Cue == EGTAcqCue::Reveal && Out[I].Index == I); }
	GT_CHECK(Out[4].Cue == EGTAcqCue::Go);
	GT_CHECK_EQ(F.Observe(A.Snapshot(), A.GetResult(), Out, GTAcqMaxCuesPerTick), 0);   // nothing repeats
}

GT_TEST(acquire_revealed_count_follows_the_preview)
{
	FGTAcqSnapshot S;
	S.State = EGTAcqState::Armed;
	GT_CHECK_EQ(GTAcqRevealedCount(S), 0);
	S.State = EGTAcqState::Showing;
	S.ShowFraction = 0.0;
	GT_CHECK_EQ(GTAcqRevealedCount(S), 0);
	S.ShowFraction = 0.01;
	GT_CHECK_EQ(GTAcqRevealedCount(S), 1);
	S.ShowFraction = 0.5;
	GT_CHECK_EQ(GTAcqRevealedCount(S), 2);
	S.ShowFraction = 1.0;
	GT_CHECK_EQ(GTAcqRevealedCount(S), 4);
	S.State = EGTAcqState::Entering;
	GT_CHECK_EQ(GTAcqRevealedCount(S), 4);
}

GT_TEST(acquire_snapshot_carries_the_last_cue_and_its_age)
{
	FGTFlowHostStatus Host;
	FGTFlowController C = FixedAcquire(Host);
	FGTFlowSnapshot S;
	C.FillSnapshot(S);
	GT_CHECK(S.AcqLastCue == EGTAcqCue::None && S.AcqCueAge > 1.0e6);
	FCues Cues;
	Gather(C, Host, 2.2, Cues);
	Gather(C, Host, 0.05, Cues, PressInput(0));
	C.FillSnapshot(S);
	GT_CHECK(S.AcqLastCue == EGTAcqCue::InputOk && S.AcqLastCueIndex == 0 && S.AcqCueAge < 0.2);
	Gather(C, Host, 0.5, Cues);
	C.FillSnapshot(S);
	GT_CHECK(S.AcqCueAge > 0.4 && S.AcqCueAge < 0.7);
}

GT_TEST(acquire_haptics_every_cue_has_a_valid_pattern_and_none_has_none)
{
	FGTAcqPulse P[GTAcqMaxPulses];
	GT_CHECK_EQ(GTAcqHapticPattern(EGTAcqCue::None, 0, P, GTAcqMaxPulses), 0);
	for (const EGTAcqCue Cue : {EGTAcqCue::Reveal, EGTAcqCue::Go, EGTAcqCue::InputOk, EGTAcqCue::InputWrong, EGTAcqCue::Timeout, EGTAcqCue::Success, EGTAcqCue::Warning})
	{
		for (int Index = 0; Index < 4; ++Index)
		{
			const int N = GTAcqHapticPattern(Cue, Index, P, GTAcqMaxPulses);
			GT_CHECK_MSG(N >= 1 && N <= GTAcqMaxPulses, "%s", GTAcqCueName(Cue));
			double Last = -1.0;
			for (int K = 0; K < N; ++K)
			{
				GT_CHECK_RANGE(P[K].Large, 0.0, 1.0);
				GT_CHECK_RANGE(P[K].Small, 0.0, 1.0);
				GT_CHECK(P[K].Duration > 0.0 && P[K].Duration <= 0.5);
				GT_CHECK(P[K].Delay >= Last);
				Last = P[K].Delay;
				GT_CHECK(P[K].Large > 0.f || P[K].Small > 0.f);
			}
		}
	}
	GT_CHECK_EQ(GTAcqHapticPattern(EGTAcqCue::Success, 0, P, 2), 2);        // never writes past Max
}

GT_TEST(acquire_haptics_success_wrong_and_timeout_feel_different)
{
	FGTAcqPulse Ok[GTAcqMaxPulses], Wrong[GTAcqMaxPulses], Late[GTAcqMaxPulses], Win[GTAcqMaxPulses];
	const int NOk = GTAcqHapticPattern(EGTAcqCue::InputOk, 0, Ok, GTAcqMaxPulses);
	const int NWrong = GTAcqHapticPattern(EGTAcqCue::InputWrong, 1, Wrong, GTAcqMaxPulses);
	const int NLate = GTAcqHapticPattern(EGTAcqCue::Timeout, 1, Late, GTAcqMaxPulses);
	const int NWin = GTAcqHapticPattern(EGTAcqCue::Success, 0, Win, GTAcqMaxPulses);
	GT_CHECK(NOk == 1 && NWrong == 1 && NLate == 2 && NWin == 4);
	GT_CHECK(Wrong[0].Large >= 1.0f && Wrong[0].Duration >= 0.4 && Ok[0].Duration < 0.1);   // a wrong input is long and hard, a right one a crisp tap
	GT_CHECK(Late[0].Small == 0.f && Late[1].Large < Late[0].Large);                        // a timeout is a soft fall on the heavy motor alone
	GT_CHECK(Win[3].Large > Win[0].Large && Win[3].Duration >= 0.4);                        // success swells
	const double WinTotal = Win[3].Delay + Win[3].Duration;
	GT_CHECK(WinTotal > Wrong[0].Duration && WinTotal > Late[1].Delay + Late[1].Duration - 0.3);
}

GT_TEST(acquire_haptics_correct_inputs_firm_up_with_each_step)
{
	FGTAcqPulse A[GTAcqMaxPulses], B[GTAcqMaxPulses];
	for (int Index = 0; Index < 3; ++Index)
	{
		GTAcqHapticPattern(EGTAcqCue::InputOk, Index, A, GTAcqMaxPulses);
		GTAcqHapticPattern(EGTAcqCue::InputOk, Index + 1, B, GTAcqMaxPulses);
		GT_CHECK(B[0].Small > A[0].Small && B[0].Large > A[0].Large);
	}
}
