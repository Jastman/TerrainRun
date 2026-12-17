// ACQUISITION v1: the target acquisition state machine (Flow/GTAcquisition.h). Plain C++, header-only.
#include <array>
#include <set>
#include <string>

#include "Flow/GTAcquisition.h"
#include "GTTestHarness.h"

namespace
{
	/** Idle -> Armed -> ... -> Entering (the live prompt just started) with a fixed sequence 2,0,3,1 unless a config says otherwise. */
	FGTAcquisition GTAMakeLive(FGTAcqConfig Config = FGTAcqConfig(), uint64_t Seed = 7, EGTAcqDevice Device = EGTAcqDevice::Pad)
	{
		FGTAcquisition A;
		A.Configure(Config);
		A.Arm(Seed, Device);
		A.Tick(Config.EnterSeconds + Config.ShowSeconds + 1.0e-6);
		return A;
	}

	FGTAcqConfig GTAFixed()
	{
		FGTAcqConfig C;
		C.Mode = EGTAcqMode::Fixed;
		C.FixedSequence = {2, 0, 3, 1};
		return C;
	}

	void GTAPress(FGTAcquisition& A, int Abstract) { A.Press(static_cast<EGTAcqInput>(Abstract)); }

	int GTAIndex(const FGTAcqSequence& S)
	{
		int Code = 0;
		for (int I = 0; I < 4; ++I) { Code = Code * 8 + S[static_cast<size_t>(I)]; }
		return Code;
	}
}

GT_TEST(acq_every_draw_is_four_distinct_inputs_and_all_1680_are_reachable)
{
	std::set<int> Seen;
	for (uint64_t Seed = 0; Seed < 60000; ++Seed)
	{
		const FGTAcqSequence S = GTAcqDraw(Seed);
		GT_CHECK(GTAcqIsValidSequence(S, GTAcqButtonPool));
		Seen.insert(GTAIndex(S));
	}
	GT_CHECK_EQ(Seen.size(), 1680); // 8 x 7 x 6 x 5
}

GT_TEST(acq_pool_of_four_gives_the_old_24_and_never_a_shoulder_or_trigger)
{
	std::set<int> Seen;
	for (uint64_t Seed = 0; Seed < 4000; ++Seed)
	{
		const FGTAcqSequence S = GTAcqDraw(Seed, nullptr, 4);
		GT_CHECK(GTAcqIsValidSequence(S, 4));
		Seen.insert(GTAIndex(S));
	}
	GT_CHECK_EQ(Seen.size(), 24);
}

GT_TEST(acq_shoulders_and_triggers_appear_in_random_sequences_and_every_input_is_used)
{
	int Count[GTAcqButtonPool] = {};
	for (uint64_t Seed = 0; Seed < 4000; ++Seed)
	{
		for (const uint8_t V : GTAcqDraw(Seed)) { ++Count[V]; }
	}
	for (int I = 0; I < GTAcqButtonPool; ++I)
	{
		// Each of 8 inputs is in half of the sequences (4 of 8): about 2000 of 4000.
		GT_CHECK_MSG(Count[I] > 1700 && Count[I] < 2300, "input %d used %d times", I, Count[I]);
	}
}

GT_TEST(acq_arcade_draws_distinct_inputs_and_uses_all_four_directions)
{
	int Count[GTAcqMaxPool] = {};
	FGTAcqSequence Previous = {0, 1, 2, 3};
	for (uint64_t Seed = 0; Seed < 4000; ++Seed)
	{
		const FGTAcqSequence S = GTAcqDraw(Seed, &Previous, GTAcqMaxPool);
		GT_CHECK(GTAcqIsValidSequence(S, GTAcqMaxPool) && S != Previous);
		for (const uint8_t V : S) { ++Count[V]; }
		Previous = S;
	}
	for (int I = 0; I < GTAcqMaxPool; ++I)
	{
		GT_CHECK_MSG(Count[I] > 1150 && Count[I] < 1500, "input %d used %d times", I, Count[I]);
	}
}

GT_TEST(acq_trigger_edge_fires_once_per_pull_with_hysteresis)
{
	FGTAcqTriggerEdge T;
	GT_CHECK(!T.Update(0.0));
	GT_CHECK(!T.Update(0.5));   // below the press threshold
	GT_CHECK(T.Update(0.7));    // the pull
	GT_CHECK(!T.Update(1.0));   // still held
	GT_CHECK(!T.Update(0.45));  // between the thresholds: still down, no re-fire
	GT_CHECK(!T.Update(0.8));   // jitter back up without a release: no re-fire
	GT_CHECK(!T.Update(0.1));   // released
	GT_CHECK(T.Update(0.9));    // a second pull fires again
	// A trigger already held when the prompt arms must be released before it can count.
	FGTAcqTriggerEdge H;
	H.Reset(0.95);
	GT_CHECK(!H.Update(1.0));
	GT_CHECK(!H.Update(0.2));
	GT_CHECK(H.Update(0.8));
}

GT_TEST(acq_a_sequence_with_shoulders_and_triggers_can_be_entered)
{
	FGTAcqConfig C;
	C.Mode = EGTAcqMode::Fixed;
	C.FixedSequence = {6, 4, 0, 7}; // LT LB A RT
	FGTAcquisition A = GTAMakeLive(C);
	A.Tick(0.4);
	A.Press(EGTAcqInput::LT);
	A.Press(EGTAcqInput::LB);
	A.Press(EGTAcqInput::A);
	GT_CHECK(A.GetState() == EGTAcqState::Entering);
	A.Press(EGTAcqInput::RT);
	GT_CHECK(A.GetState() == EGTAcqState::Success);
	GT_CHECK(A.GetResult().bFullSuccess);

	// RB where LT was due marks slot 0 wrong and moves on to slot 1; it does not end the run.
	FGTAcquisition B = GTAMakeLive(C);
	B.Press(EGTAcqInput::RB);
	GT_CHECK(B.GetState() == EGTAcqState::Entering);
	GT_CHECK_EQ(B.GetResult().WrongInput, 5);
	GT_CHECK_EQ(static_cast<int>(B.GetResult().SlotOutcome[0]), -1);
	GT_CHECK_EQ(B.Snapshot().Active, 1);
}

GT_TEST(acq_an_input_outside_the_pool_is_ignored_not_a_mistake)
{
	FGTAcqConfig C;
	C.PoolSize = 4;
	C.Mode = EGTAcqMode::Fixed;
	C.FixedSequence = {2, 0, 3, 1};
	FGTAcquisition A = GTAMakeLive(C);
	A.Press(EGTAcqInput::RT); // a trigger pull when only A B X Y are in play
	GT_CHECK(A.GetState() == EGTAcqState::Entering);
	GT_CHECK_EQ(A.GetResult().Entered, 0);
	// A fixed sequence using an input outside the pool is invalid and falls back to a random draw inside it.
	FGTAcqConfig Bad = C;
	Bad.FixedSequence = {6, 4, 0, 7};
	GT_CHECK(!GTAcqValidate(Bad).empty());
	FGTAcquisition B;
	B.Configure(Bad);
	B.Arm(5, EGTAcqDevice::Pad);
	GT_CHECK(GTAcqIsValidSequence(B.GetSequence(), 4));
	C.PoolSize = 3;
	GT_CHECK(!GTAcqValidate(C).empty());
}

GT_TEST(acq_same_seed_same_sequence_and_no_immediate_repeat)
{
	GT_CHECK(GTAcqDraw(12345) == GTAcqDraw(12345));
	FGTAcqSequence Prev = GTAcqDraw(1);
	for (uint64_t Seed = 2; Seed < 3000; ++Seed)
	{
		const FGTAcqSequence Next = GTAcqDraw(Seed, &Prev);
		GT_CHECK(GTAcqIsValidSequence(Next));
		GT_CHECK_MSG(Next != Prev, "seed %llu repeated the previous sequence", static_cast<unsigned long long>(Seed));
		Prev = Next;
	}
	// A previous that is not a permutation is ignored rather than trusted.
	const FGTAcqSequence Bad = {0, 0, 0, 0};
	GT_CHECK(GTAcqDraw(5, &Bad) == GTAcqDraw(5));
}

GT_TEST(acq_phases_enter_show_then_live_in_real_time)
{
	FGTAcqConfig C = GTAFixed();
	FGTAcquisition A;
	A.Configure(C);
	GT_CHECK(A.GetState() == EGTAcqState::Idle);
	GT_CHECK(A.Arm(1, EGTAcqDevice::Pad));
	GT_CHECK(A.GetState() == EGTAcqState::Armed);
	A.Tick(0.4);
	GT_CHECK(A.GetState() == EGTAcqState::Armed);
	A.Tick(0.2); // 0.6 s: into Showing
	GT_CHECK(A.GetState() == EGTAcqState::Showing);
	GT_CHECK_NEAR(A.Snapshot().ShowFraction, 0.1 / 1.5, 1.0e-9);
	A.Tick(1.3); // 1.9 s: still showing
	GT_CHECK(A.GetState() == EGTAcqState::Showing);
	A.Tick(0.2); // 2.1 s: live
	GT_CHECK(A.GetState() == EGTAcqState::Entering);
	const FGTAcqSnapshot S = A.Snapshot();
	GT_CHECK_EQ(S.Active, 0);
	GT_CHECK_NEAR(S.WindowRemaining, 6.0 - 0.1, 1.0e-9); // the 0.1 s carried over into the live phase
}

GT_TEST(acq_presses_while_armed_are_ignored_but_a_press_during_the_preview_counts_as_slot_one)
{
	FGTAcquisition A;
	A.Configure(GTAFixed());
	A.Arm(1, EGTAcqDevice::Pad);
	GTAPress(A, 2); // still Armed (the panel is opening): ignored
	GT_CHECK(A.GetState() == EGTAcqState::Armed);
	GT_CHECK_EQ(A.GetResult().Attempted, 0);
	A.Tick(0.6); // Showing
	GT_CHECK(A.GetState() == EGTAcqState::Showing);
	GTAPress(A, 2); // the player already knows the first input: it goes live and is judged as slot 0
	GT_CHECK(A.GetState() == EGTAcqState::Entering);
	GT_CHECK_EQ(A.GetResult().Attempted, 1);
	GT_CHECK_EQ(A.GetResult().Entered, 1);
	GT_CHECK_EQ(static_cast<int>(A.GetResult().SlotOutcome[0]), 1);
	GT_CHECK_EQ(A.Snapshot().Active, 1);
	GT_CHECK(!A.GetResult().bFinished);
}

GT_TEST(acq_each_press_is_judged_against_the_active_slot_only)
{
	// Jake's report: the first press was right, the second was judged against slot 0 again. Each press must move on.
	FGTAcquisition A = GTAMakeLive(GTAFixed()); // 2,0,3,1
	GTAPress(A, 2);
	GT_CHECK_EQ(A.Snapshot().Active, 1);
	GTAPress(A, 0); // slot 1 wants 0: right (slot 0's input would be 2)
	GT_CHECK_EQ(A.GetResult().Entered, 2);
	GT_CHECK_EQ(A.Snapshot().Active, 2);
	GTAPress(A, 2); // slot 2 wants 3: pressing slot 0's input again is wrong for slot 2
	GT_CHECK_EQ(A.GetResult().Entered, 2);
	GT_CHECK_EQ(static_cast<int>(A.GetResult().SlotOutcome[2]), -1);
	GT_CHECK_EQ(A.Snapshot().Active, 3);
	GT_CHECK(A.GetState() == EGTAcqState::Entering);
}

GT_TEST(acq_wrong_then_continue_scores_two_of_four)
{
	FGTAcquisition A = GTAMakeLive(GTAFixed()); // 2,0,3,1
	A.Tick(0.3); GTAPress(A, 2); // right
	A.Tick(0.3); GTAPress(A, 1); // wrong (wants 0)
	GT_CHECK(A.GetState() == EGTAcqState::Entering);
	A.Tick(0.3); GTAPress(A, 3); // right
	GT_CHECK(A.GetState() == EGTAcqState::Entering);
	A.Tick(0.3); GTAPress(A, 0); // wrong (wants 1)
	GT_CHECK(A.GetState() == EGTAcqState::Failed);
	const FGTAcqResult R = A.GetResult();
	GT_CHECK(R.bFinished);
	GT_CHECK(!R.bFullSuccess);
	GT_CHECK(R.Fail == EGTAcqFail::WrongInput);
	GT_CHECK_EQ(R.Attempted, 4);
	GT_CHECK_EQ(R.Entered, 2);
	GT_CHECK_EQ(R.WrongInput, 1); // the first wrong input
	GT_CHECK_EQ(static_cast<int>(R.SlotOutcome[0]), 1);
	GT_CHECK_EQ(static_cast<int>(R.SlotOutcome[1]), -1);
	GT_CHECK_EQ(static_cast<int>(R.SlotOutcome[2]), 1);
	GT_CHECK_EQ(static_cast<int>(R.SlotOutcome[3]), -1);
	GT_CHECK_EQ(R.Points, 2 * 250);
}

GT_TEST(acq_all_wrong_scores_zero_and_four_presses_end_it)
{
	FGTAcquisition A = GTAMakeLive(GTAFixed()); // 2,0,3,1
	for (const int In : {0, 2, 1, 3}) { GTAPress(A, In); }
	GT_CHECK(A.GetState() == EGTAcqState::Failed);
	GT_CHECK_EQ(A.GetResult().Attempted, 4);
	GT_CHECK_EQ(A.GetResult().Entered, 0);
	GT_CHECK_EQ(A.GetResult().Points, 0);
}

GT_TEST(acq_correct_sequence_is_full_success_with_timing_bonus)
{
	FGTAcquisition A = GTAMakeLive(GTAFixed());
	const int Seq[4] = {2, 0, 3, 1};
	for (int I = 0; I < 4; ++I)
	{
		A.Tick(0.5);
		GTAPress(A, Seq[I]);
		GT_CHECK_EQ(A.GetResult().Entered, I + 1);
	}
	GT_CHECK(A.GetState() == EGTAcqState::Success);
	const FGTAcqResult& R = A.GetResult();
	GT_CHECK(R.bFullSuccess);
	GT_CHECK(R.Fail == EGTAcqFail::None);
	GT_CHECK_EQ(R.Points, 4000 + 4 * 250);
	for (int I = 0; I < 4; ++I) { GT_CHECK_NEAR(R.ResponseSeconds[static_cast<size_t>(I)], 0.5, 1.0e-4); }
	GT_CHECK_NEAR(R.LiveSeconds, 2.0, 1.0e-4);
}

GT_TEST(acq_slow_presses_get_no_timing_bonus_but_the_full_bonus)
{
	FGTAcquisition A = GTAMakeLive(GTAFixed());
	const int Seq[4] = {2, 0, 3, 1};
	const double Gaps[4] = {1.0, 1.4, 1.1, 1.3}; // two within 1.2 s of their prompt, two not (total 4.8 s, inside the window)
	for (int I = 0; I < 4; ++I) { A.Tick(Gaps[I]); GTAPress(A, Seq[I]); }
	GT_CHECK(A.GetResult().bFullSuccess);
	GT_CHECK_EQ(A.GetResult().Points, 4000 + 2 * 250);
}

GT_TEST(acq_one_wrong_press_does_not_end_it_and_there_is_no_retry_after_four)
{
	FGTAcquisition A = GTAMakeLive(GTAFixed());
	A.Tick(0.3); GTAPress(A, 2);
	A.Tick(0.3); GTAPress(A, 0);
	A.Tick(0.3); GTAPress(A, 1); // slot 2 wants 3: wrong, but slot 3 is still to come
	GT_CHECK(A.GetState() == EGTAcqState::Entering);
	A.Tick(0.3); GTAPress(A, 1); // slot 3 wants 1: right
	GT_CHECK(A.GetState() == EGTAcqState::Failed);
	const FGTAcqResult R = A.GetResult();
	GT_CHECK(!R.bFullSuccess);
	GT_CHECK(R.Fail == EGTAcqFail::WrongInput);
	GT_CHECK_EQ(R.WrongInput, 1);
	GT_CHECK_EQ(R.Entered, 3);
	GT_CHECK_EQ(R.Points, 3 * 250);
	// No retry: presses after the fourth change nothing.
	GTAPress(A, 3);
	GTAPress(A, 1);
	GT_CHECK(A.GetState() == EGTAcqState::Failed);
	GT_CHECK_EQ(A.GetResult().Attempted, 4);
	GT_CHECK_EQ(A.GetResult().Entered, 3);
	GT_CHECK_EQ(A.GetResult().Points, R.Points);
}

GT_TEST(acq_window_is_six_real_seconds_and_a_timeout_scores_progress)
{
	FGTAcquisition A = GTAMakeLive(GTAFixed());
	A.Tick(0.5); GTAPress(A, 2);
	A.Tick(0.5); GTAPress(A, 0);
	A.Tick(0.5); GTAPress(A, 3);
	GT_CHECK(A.GetState() == EGTAcqState::Entering);
	A.Tick(4.4); // 5.9 s live: still open
	GT_CHECK(A.GetState() == EGTAcqState::Entering);
	GT_CHECK_NEAR(A.Snapshot().WindowRemaining, 0.1, 1.0e-4);
	A.Tick(0.2); // 6.1 s: over
	GT_CHECK(A.GetState() == EGTAcqState::Failed);
	GTAPress(A, 1); // the last, correct press arrives too late
	GT_CHECK(A.GetResult().Fail == EGTAcqFail::Timeout);
	GT_CHECK_EQ(A.GetResult().Entered, 3);
	GT_CHECK_EQ(A.GetResult().Points, 3 * 250);
	GT_CHECK_NEAR(A.GetResult().LiveSeconds, 6.0, 1.0e-4);
}

GT_TEST(acq_the_window_is_real_time_whatever_the_tick_rate)
{
	// Slow motion is the caller's business: it feeds REAL dt. 360 steps of 1/60 and 36 steps of 1/6 both time out at 6.0 s of real time.
	for (const int Steps : {360, 36})
	{
		FGTAcquisition A = GTAMakeLive(GTAFixed());
		const double Dt = 6.0 / Steps;
		int Ticks = 0;
		while (A.GetState() == EGTAcqState::Entering && Ticks < 1000) { A.Tick(Dt * 1.0000001); ++Ticks; }
		GT_CHECK(A.GetResult().Fail == EGTAcqFail::Timeout);
		GT_CHECK_NEAR(A.GetResult().LiveSeconds, 6.0, 1.0e-4);
	}
}

GT_TEST(acq_per_input_timeout_runs_from_each_prompt)
{
	FGTAcqConfig C = GTAFixed();
	C.PerInputTimeoutSeconds = 1.5;
	FGTAcquisition A = GTAMakeLive(C);
	A.Tick(1.0); GTAPress(A, 2);
	GT_CHECK_NEAR(A.Snapshot().PerInputRemaining, 1.5, 1.0e-6);
	A.Tick(1.4);
	GT_CHECK(A.GetState() == EGTAcqState::Entering);
	A.Tick(0.2); // 1.6 s after the second prompt
	GT_CHECK(A.GetState() == EGTAcqState::Failed);
	GT_CHECK(A.GetResult().Fail == EGTAcqFail::Timeout);
	GT_CHECK_EQ(A.GetResult().Entered, 1);
	// 0 means none: the default config has no per-input limit.
	FGTAcquisition B = GTAMakeLive(GTAFixed());
	B.Tick(5.0);
	GT_CHECK(B.GetState() == EGTAcqState::Entering);
	GT_CHECK_NEAR(B.Snapshot().PerInputRemaining, -1.0, 1.0e-9);
}

GT_TEST(acq_one_huge_tick_runs_through_every_phase_to_done)
{
	FGTAcquisition A;
	A.Configure(GTAFixed());
	A.Arm(3, EGTAcqDevice::Keyboard);
	A.Tick(100.0);
	GT_CHECK(A.IsDone());
	GT_CHECK(A.GetResult().Fail == EGTAcqFail::Timeout);
	GT_CHECK_EQ(A.GetResult().Entered, 0);
	GT_CHECK_EQ(A.GetResult().Points, 0);
	// Done is terminal until Reset.
	GT_CHECK(!A.Arm(4, EGTAcqDevice::Pad));
	A.Reset();
	GT_CHECK(A.GetState() == EGTAcqState::Idle);
	GT_CHECK(A.Arm(4, EGTAcqDevice::Pad));
}

GT_TEST(acq_success_and_failure_hold_then_finish)
{
	FGTAcquisition A = GTAMakeLive(GTAFixed());
	for (const int In : {0, 2, 1, 3}) { GTAPress(A, In); } // four wrong presses
	GT_CHECK(A.GetState() == EGTAcqState::Failed);
	GT_CHECK(A.IsFinished());
	GT_CHECK(!A.IsDone());
	A.Tick(1.5); // the result holds 1.6 s so the last slot's colour is readable
	GT_CHECK(A.GetState() == EGTAcqState::Failed);
	A.Tick(0.2);
	GT_CHECK(A.IsDone());
	GT_CHECK(A.GetResult().Fail == EGTAcqFail::WrongInput); // the result survives Done
}

GT_TEST(acq_random_run_records_seed_device_and_sequence_so_it_reproduces)
{
	FGTAcquisition A;
	A.Arm(99, EGTAcqDevice::Keyboard); // default config is Random
	GT_CHECK(A.GetResult().Mode == EGTAcqMode::Random);
	GT_CHECK_EQ(A.GetResult().Seed, 99);
	GT_CHECK(A.GetResult().Device == EGTAcqDevice::Keyboard);
	GT_CHECK(A.GetResult().Sequence == A.GetSequence());
	GT_CHECK(A.GetSequence() == GTAcqDraw(99));
	FGTAcquisition B;
	B.Arm(99, EGTAcqDevice::Pad);
	GT_CHECK(B.GetSequence() == A.GetSequence()); // the abstract sequence does not depend on the device

	// With a previous sequence the draw skips it, and the machine records the one it used.
	const FGTAcqSequence Prev = A.GetSequence();
	FGTAcquisition C;
	C.Arm(99, EGTAcqDevice::Pad, &Prev);
	GT_CHECK(C.GetSequence() != Prev);
}

GT_TEST(acq_fixed_mode_uses_the_sequence_and_an_invalid_one_falls_back_to_random)
{
	FGTAcquisition A;
	A.Configure(GTAFixed());
	A.Arm(5, EGTAcqDevice::Pad);
	GT_CHECK((A.GetSequence() == FGTAcqSequence{2, 0, 3, 1}));
	GT_CHECK(A.GetResult().Mode == EGTAcqMode::Fixed);

	FGTAcqConfig Bad = GTAFixed();
	Bad.FixedSequence = {1, 1, 2, 3};
	GT_CHECK(!GTAcqValidate(Bad).empty());
	FGTAcquisition B;
	B.Configure(Bad);
	B.Arm(5, EGTAcqDevice::Pad);
	GT_CHECK(B.GetSequence() == GTAcqDraw(5));
	GT_CHECK(B.GetResult().Mode == EGTAcqMode::Random);
}

GT_TEST(acq_labels_follow_the_device_and_keep_the_order)
{
	const FGTAcqConfig C;
	GT_CHECK(GTAcqValidate(C).empty());
	const FGTAcqSequence S = {2, 0, 3, 1};
	const std::array<std::string, 4> Pad = GTAcqSequenceLabels(C, EGTAcqDevice::Pad, S);
	const std::array<std::string, 4> Key = GTAcqSequenceLabels(C, EGTAcqDevice::Keyboard, S);
	GT_CHECK((Pad == std::array<std::string, 4>{"X", "A", "Y", "B"}));
	GT_CHECK((Key == std::array<std::string, 4>{"K", "I", "L", "J"}));
	const std::array<std::string, 4> Pad2 = GTAcqSequenceLabels(C, EGTAcqDevice::Pad, FGTAcqSequence{6, 4, 0, 7});
	const std::array<std::string, 4> Key2 = GTAcqSequenceLabels(C, EGTAcqDevice::Keyboard, FGTAcqSequence{6, 4, 0, 7});
	GT_CHECK((Pad2 == std::array<std::string, 4>{"LT", "LB", "A", "RT"}));
	GT_CHECK((Key2 == std::array<std::string, 4>{"N", "U", "I", "M"}));
	// Out-of-range abstract inputs clamp rather than read out of bounds.
	GT_CHECK(GTAcqInputLabel(C, EGTAcqDevice::Pad, 99) == "RIGHT");
	GT_CHECK(GTAcqInputLabel(C, EGTAcqDevice::Pad, -1) == "A");
}

GT_TEST(acq_keyboard_keys_must_not_be_flight_or_menu_keys_or_duplicate)
{
	for (const char* Key : {"W", "a", "S", "d", "Q", "e", "Up", "DOWN", "Left", "right", "Space", "Shift", "Ctrl", "Esc", "Enter"})
	{
		FGTAcqConfig C;
		C.KeyLabels[0] = Key;
		GT_CHECK_MSG(!GTAcqValidate(C).empty(), "%s should be refused", Key);
	}
	FGTAcqConfig Dup;
	Dup.KeyLabels[1] = Dup.KeyLabels[0];
	GT_CHECK(!GTAcqValidate(Dup).empty());
	FGTAcqConfig Empty;
	Empty.PadLabels[2] = "";
	GT_CHECK(!GTAcqValidate(Empty).empty());
	FGTAcqConfig Neg;
	Neg.WindowSeconds = -1.0;
	GT_CHECK(!GTAcqValidate(Neg).empty());
	// The defaults I J K L are fine.
	GT_CHECK(GTAcqValidate(FGTAcqConfig()).empty());
}

GT_TEST(acq_a_perfect_run_is_comparable_with_the_old_relay_award)
{
	// ACQUISITION.md: relay 6,000 (partial) + acquisition 4,000 + up to 4 x 250 timing = 11,000, the old 10,000 + 1,000.
	const FGTAcqConfig C;
	GT_CHECK_EQ(6000 + C.AcquisitionBonus + 4 * C.TimingBonusPerInput, 11000);
}
