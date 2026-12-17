// TERRAIN RUN ARCADE (ARCADE.md features 6 and 11): the result screen. No Recap (no QR, no upload): the Debrief is the last screen and returns to the Wall; a cabinet's initials
// entry on a ranked run; the 90 s walk-away; Fly again after a crash stays; the booth's Debrief -> Recap -> Wall is unchanged when the flag is off; the sound of the way out.
// (Arcade/GTArcadeScores.h, FGTFlowConfig::bSkipRecap and bArcadeInitials in Flow/GTFlowController.h, the cue tracker in Audio/GTAudioLogic.h.)
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

#include "Arcade/GTArcadeFlow.h"
#include "Arcade/GTArcadeInputFold.h"
#include "Arcade/GTArcadeProfile.h"
#include "Arcade/GTArcadeScores.h"
#include "Audio/GTAudioLogic.h"
#include "Flow/GTFlowController.h"
#include "Flow/GTInputLayer.h"
#include "GTTestHarness.h"

namespace
{
	/** The arcade's result rules as the director sets them (bArcade), or the booth's (false). WalkAwaySeconds 0 = no walk-away (the unattended autopilot, the booth's unit tests). */
	FGTFlowController GTARMake(bool bArcade = true, double WalkAwaySeconds = GTArcade::kResultsIdleSeconds)
	{
		FGTFlowController C;
		C.Config.bSkipRecap = bArcade && GTArcade::kSkipRecap;
		C.Config.bArcadeInitials = bArcade && GTArcade::kArcadeInitials;
		C.Config.PostMissionReturnSeconds = WalkAwaySeconds;
		C.Config.bAcquisitionEnabled = false;   // a completed run goes Fly -> Scan -> Debrief (the acquisition has its own tests)
		C.SetFinishedAircraft({EGTAircraftId::Lantern, EGTAircraftId::Petrel, EGTAircraftId::Halcyon});
		C.SetScanStructureCount(4);
		C.SetPickedStructure(3);
		C.Reset();
		return C;
	}

	FGTFlowInput GTARPress() { FGTFlowInput I; I.bConfirm = true; I.bAnyButton = true; return I; }
	FGTFlowInput GTARBack() { FGTFlowInput I; I.bBack = true; I.bAnyButton = true; return I; }
	FGTFlowInput GTARMove(int X, int Y) { FGTFlowInput I; I.MoveX = X; I.MoveY = Y; return I; }
	FGTFlowInput GTARHold(int Y) { FGTFlowInput I; I.InitialsHoldY = Y; return I; }

	FGTFlowEvents GTARTick(FGTFlowController& C, const FGTFlowInput& Input, const FGTFlowHostStatus& Host, double Dt = 1.0 / 60.0)
	{
		return C.Tick(Dt, Input, Host);
	}

	/** Seconds of nothing (or of one input held every frame) in 1/60 steps; returns the events that changed the state. */
	std::vector<FGTFlowEvents> GTARRun(FGTFlowController& C, double Seconds, const FGTFlowHostStatus& Host, const FGTFlowInput& Input = FGTFlowInput())
	{
		std::vector<FGTFlowEvents> Changes;
		const int Steps = static_cast<int>(Seconds * 60.0 + 0.5);
		for (int I = 0; I < Steps; ++I)
		{
			const FGTFlowEvents E = C.Tick(1.0 / 60.0, Input, Host);
			if (E.bStateChanged) { Changes.push_back(E); }
		}
		return Changes;
	}

	/** From the Wall through one flight that ends with Outcome; stops on the Debrief's first frame and returns the host status the Debrief keeps seeing. */
	FGTFlowHostStatus GTARFlyToDebrief(FGTFlowController& C, EGTRunOutcome Outcome)
	{
		FGTFlowHostStatus Host;
		Host.bMissionReady = true;
		GTARTick(C, GTARPress(), Host, 1.0);   // Wall -> Choose
		GTARTick(C, GTARPress(), Host, 0.5);   // Choose -> Brief
		GTARTick(C, GTARPress(), Host, 0.8);   // Brief -> Drop
		GTARRun(C, 8.2, Host);                 // Drop -> Launch
		GTARRun(C, 5.5, Host);                 // Launch -> Fly
		GT_CHECK(C.GetState() == EGTFlowState::Fly);
		Host.bRunFinished = true;
		Host.Outcome = Outcome;
		Host.FlightSeconds = 40.0;
		for (int I = 0; I < 60 * 30 && C.GetState() != EGTFlowState::Debrief; ++I) { GTARTick(C, FGTFlowInput(), Host); }   // the Scan (8 s), or the crash beat (1.8 s)
		GT_CHECK(C.GetState() == EGTFlowState::Debrief);
		return Host;
	}

	int GTARCursor(const FGTFlowController& C)
	{
		FGTFlowSnapshot S;
		C.FillSnapshot(S);
		return S.Debrief.InitialsCursor;
	}

	bool GTARLeftForTheWall(const FGTFlowEvents& E)
	{
		return E.bStateChanged && E.From == EGTFlowState::Debrief && E.To == EGTFlowState::Wall && E.bEndSession;
	}
}

GT_TEST(arcade_result_constants_no_recap_ninety_seconds_and_no_follow_up_feeds)
{
	GT_CHECK(GTArcade::kSkipRecap);
	GT_CHECK(GTArcade::kResultsIdleSeconds == 90.0);                 // ARCADE.md feature 6: results return to attract after 90 s
	GT_CHECK(GTArcade::kResultsIdleSeconds < GTArcade::kIdleReturnSeconds);
	GT_CHECK(!GTArcade::kWriteFollowUpFeeds);                        // nothing is written for an uploader that never runs
	GT_CHECK(GTArcade::kArcadeInitials);
	GT_CHECK(GTArcade::ShowsInitials(true) && !GTArcade::ShowsInitials(false));          // the cabinet: only a completed run signs
	GT_CHECK(GTArcade::ShowsInitials(true, false) && GTArcade::ShowsInitials(false, false));   // the booth: every Debrief does
	// Minimal words, and none of the booth's: no "What you just saw", no QR, no "today".
	GT_CHECK(std::strlen(GTArcade::kResultConfirmLabel) > 0 && std::strlen(GTArcade::kResultConfirmLabel) <= 6);
	GT_CHECK(std::string(GTArcade::kRankLabel) == "Rank");
	GT_CHECK(GTArcade::kInitialsRepeatDelaySeconds > GTArcade::kInitialsRepeatIntervalSeconds && GTArcade::kInitialsRepeatMaxSeconds < GTArcade::kResultsIdleSeconds);
}

GT_TEST(arcade_result_a_completed_run_signs_three_letters_and_returns_to_the_wall_without_a_recap)
{
	FGTFlowController C = GTARMake();
	const FGTFlowHostStatus Host = GTARFlyToDebrief(C, EGTRunOutcome::Complete);
	GT_CHECK(C.DebriefTakesInitials(Host.Outcome));
	GT_CHECK(!GTARTick(C, GTARPress(), Host, 0.5).bStateChanged);    // inside the 1.5 s guard: a press carried over from the flight does nothing
	GT_CHECK_EQ(GTARCursor(C), 0);
	GTARRun(C, 1.2, Host);
	GTARTick(C, GTARMove(0, 1), Host);                               // A -> B
	GT_CHECK(!GTARTick(C, GTARPress(), Host).bStateChanged);         // the button accepts the letter: on to the second
	GT_CHECK_EQ(GTARCursor(C), 1);
	GTARTick(C, GTARMove(0, -1), Host);                              // A -> Z (the list wraps)
	GT_CHECK(!GTARTick(C, GTARPress(), Host).bStateChanged);
	GT_CHECK_EQ(GTARCursor(C), 2);
	GTARTick(C, GTARMove(0, 1), Host);
	GTARTick(C, GTARMove(0, 1), Host);                               // A -> C
	GT_CHECK(C.GetState() == EGTFlowState::Debrief);
	const FGTFlowEvents Done = GTARTick(C, GTARPress(), Host);       // the button on the third letter finishes
	GT_CHECK(GTARLeftForTheWall(Done));
	GT_CHECK(!Done.bSkipBoardRecord && !Done.bFlyAgain);             // the director saves the row on this event ...
	GT_CHECK(C.GetInitials() == "BZC");                              // ... with these letters
	GT_CHECK(C.GetState() == EGTFlowState::Wall);
}

GT_TEST(arcade_result_the_last_press_can_set_a_letter_and_finish_in_one_frame)
{
	// The saved row reads the controller's letters, not the snapshot's (which is a frame old on the frame the Debrief ends).
	FGTFlowController C = GTARMake();
	const FGTFlowHostStatus Host = GTARFlyToDebrief(C, EGTRunOutcome::Complete);
	GTARRun(C, 1.6, Host);
	GTARTick(C, GTARPress(), Host);
	GTARTick(C, GTARPress(), Host);
	FGTFlowInput Both = GTARPress();
	Both.MoveY = 1;
	FGTFlowSnapshot Before;
	C.FillSnapshot(Before);
	GT_CHECK(GTARLeftForTheWall(GTARTick(C, Both, Host)));
	GT_CHECK(std::string(Before.Debrief.Initials, 3) == "AAA" && C.GetInitials() == "AAB");
}

GT_TEST(arcade_result_a_held_stick_keeps_the_letter_turning_after_a_short_delay)
{
	FGTFlowController C = GTARMake();
	const FGTFlowHostStatus Host = GTARFlyToDebrief(C, EGTRunOutcome::Complete);
	GTARRun(C, 1.0, Host);                                           // the stick at rest
	FGTFlowInput Push = GTARMove(0, 1);
	Push.InitialsHoldY = 1;
	GTARTick(C, Push, Host);                                         // the push: one step (the input layer's edge)
	GT_CHECK(C.GetInitials() == "BAA");
	GTARRun(C, 0.35, Host, GTARHold(1));
	GT_CHECK(C.GetInitials() == "BAA");                              // held, but not yet for the delay
	GTARRun(C, 0.65, Host, GTARHold(1));                             // one second held in all
	const char AfterOneSecond = C.GetInitials()[0];
	GT_CHECK_MSG(AfterOneSecond >= 'G' && AfterOneSecond <= 'H', "after a 1 s hold the letter is %c", AfterOneSecond);   // five or six more letters
	GTARRun(C, 0.5, Host);                                           // let go: it stays
	GT_CHECK(C.GetInitials()[0] == AfterOneSecond);
	FGTFlowInput PushDown = GTARMove(0, -1);
	PushDown.InitialsHoldY = -1;
	GTARTick(C, PushDown, Host);
	GTARRun(C, 1.0, Host, GTARHold(-1));                             // and down again by as much
	GT_CHECK_MSG(C.GetInitials()[0] >= 'A' && C.GetInitials()[0] <= 'B', "after holding down for 1 s the letter is %c", C.GetInitials()[0]);
	GT_CHECK(C.GetInitials()[1] == 'A' && C.GetInitials()[2] == 'A' && GTARCursor(C) == 0);   // only the letter under the cursor turns
	GT_CHECK(C.GetState() == EGTFlowState::Debrief);
}

GT_TEST(arcade_result_a_stick_still_held_from_the_flight_turns_no_letter)
{
	FGTFlowController C = GTARMake();
	const FGTFlowHostStatus Host = GTARFlyToDebrief(C, EGTRunOutcome::Complete);
	GTARRun(C, 4.0, Host, GTARHold(1));                              // pulled since before the screen opened (no edge: the input layer saw the push long ago)
	GT_CHECK(C.GetInitials() == "AAA");
	GTARRun(C, 0.1, Host);                                           // let go
	FGTFlowInput Push = GTARMove(0, 1);
	Push.InitialsHoldY = 1;
	GTARTick(C, Push, Host);
	GTARRun(C, 1.0, Host, GTARHold(1));
	GT_CHECK(C.GetInitials()[0] >= 'G');                             // a fresh push repeats as usual
}

GT_TEST(arcade_result_back_and_the_stick_move_between_letters)
{
	FGTFlowController C = GTARMake();
	const FGTFlowHostStatus Host = GTARFlyToDebrief(C, EGTRunOutcome::Complete);
	GTARRun(C, 1.6, Host);
	GT_CHECK_EQ(GTARCursor(C), 0);
	GTARTick(C, GTARPress(), Host);
	GTARTick(C, GTARPress(), Host);
	GT_CHECK_EQ(GTARCursor(C), 2);
	GT_CHECK(!GTARTick(C, GTARBack(), Host).bStateChanged);          // Back: one letter back
	GT_CHECK_EQ(GTARCursor(C), 1);
	GTARTick(C, GTARMove(-1, 0), Host);                              // the stick moves the cursor too, as at the booth
	GT_CHECK_EQ(GTARCursor(C), 0);
	GTARTick(C, GTARMove(1, 0), Host);
	GTARTick(C, GTARMove(1, 0), Host);
	GTARTick(C, GTARMove(1, 0), Host);                               // and stops at the third letter
	GT_CHECK_EQ(GTARCursor(C), 2);
	FGTFlowInput X;
	X.bCycleLens = true;
	X.bAnyButton = true;
	GT_CHECK(!GTARTick(C, X, Host).bStateChanged);                   // X is nothing here
	GT_CHECK(GTARLeftForTheWall(GTARTick(C, GTARPress(), Host)));    // the cursor is on the third letter: the button finishes
}

GT_TEST(arcade_result_the_cabinet_stick_and_buttons_sign_a_run_through_the_input_layer)
{
	// The whole path a player's hands take: the cabinet's own controls (the profile on) -> the flow's input mapper -> the controller. A digital stick and buttons, no mouse.
	const FGTArcadeProfile& P = GTArcade::Profile();
	const int ConfirmButton = GTArcade::ButtonForPad(P, EGTArcadePad::A), BackButton = GTArcade::ButtonForPad(P, EGTArcadePad::B);
	GT_CHECK(ConfirmButton >= 0 && BackButton >= 0);
	const EGTControl Confirm = GTArcade::ButtonControl(0, ConfirmButton), Back = GTArcade::ButtonControl(0, BackButton);
	FGTFlowController C = GTARMake();
	const FGTFlowHostStatus Host = GTARFlyToDebrief(C, EGTRunOutcome::Complete);
	FGTFlowInputMapper Mapper;
	FGTFlowEvents Last;
	auto Hold = [&](double Seconds, std::initializer_list<EGTControl> Down)
	{
		const int Frames = static_cast<int>(Seconds * 60.0 + 0.5);
		for (int I = 0; I < Frames && C.GetState() == EGTFlowState::Debrief; ++I)
		{
			FGTRawInput Raw;
			Raw.bArcadeProfile = true;
			for (EGTControl K : Down) { Raw.Set(K, true); }
			Last = GTARTick(C, Mapper.Update(Raw), Host);
		}
	};
	auto Tap = [&](EGTControl K) { Hold(0.1, {K}); Hold(0.15, {}); };
	Hold(1.6, {});                                                   // the guard
	Hold(1.0, {EGTControl::ArcP1Up});                                // the stick held up for a second: one step at once, then the repeat
	Hold(0.15, {});
	const char First = C.GetInitials()[0];
	GT_CHECK_MSG(First >= 'G' && First <= 'H', "a 1 s hold of the cabinet stick gave %c", First);
	Tap(EGTControl::ArcP1Down);                                      // a tap: one letter back
	GT_CHECK(C.GetInitials()[0] == First - 1);
	Tap(Confirm);                                                    // the confirm button: on to the second letter
	GT_CHECK_EQ(GTARCursor(C), 1);
	Tap(EGTControl::ArcP1Down);                                      // A -> Z
	Tap(EGTControl::ArcP1Start);
	GT_CHECK_EQ(GTARCursor(C), 1);                                   // Start is not confirm
	Tap(Confirm);
	GT_CHECK_EQ(GTARCursor(C), 2);
	Tap(Back);
	GT_CHECK_EQ(GTARCursor(C), 1);
	Tap(EGTControl::ArcP1Right);                                     // the stick moves between the letters as well
	GT_CHECK_EQ(GTARCursor(C), 2);
	Tap(EGTControl::ArcP1Up);
	Tap(EGTControl::ArcP1Up);                                        // A -> C
	GT_CHECK(C.GetState() == EGTFlowState::Debrief);
	Hold(0.1, {Confirm});                                            // the confirm button on the third letter: done
	GT_CHECK(GTARLeftForTheWall(Last));
	const std::string Signed = C.GetInitials();
	GT_CHECK_MSG(Signed[0] == First - 1 && Signed[1] == 'Z' && Signed[2] == 'C', "signed %s", Signed.c_str());
}

GT_TEST(arcade_result_back_from_first_initial_exits)
{
	FGTFlowController C = GTARMake();
	const FGTFlowHostStatus Host = GTARFlyToDebrief(C, EGTRunOutcome::Complete);
	GTARTick(C, {}, Host, C.Config.DebriefGuardSeconds + 0.1);
	GT_CHECK_EQ(GTARCursor(C), 0);
	GT_CHECK(GTARLeftForTheWall(GTARTick(C, GTARBack(), Host)));
}

GT_TEST(arcade_result_after_a_crash_confirm_flies_again_x_does_nothing_and_back_returns_to_the_wall)
{
	FGTFlowController C = GTARMake();
	const FGTFlowHostStatus Host = GTARFlyToDebrief(C, EGTRunOutcome::Crashed);
	GT_CHECK(!C.DebriefTakesInitials(Host.Outcome));                 // a crash is not ranked: nothing to sign
	GT_CHECK(!GTARTick(C, GTARBack(), Host, 0.5).bStateChanged);     // inside the guard
	GTARRun(C, 1.2, Host);
	FGTFlowInput X;
	X.bCycleLens = true;
	X.bAnyButton = true;
	GT_CHECK(!GTARTick(C, X, Host).bStateChanged);                   // the booth's "Flight video & QR": there is no Recap to go to
	GT_CHECK(C.GetState() == EGTFlowState::Debrief);
	GTARTick(C, GTARMove(1, 1), Host);                               // the stick: no hidden letters change
	FGTFlowInput Push = GTARMove(0, 1);
	Push.InitialsHoldY = 1;
	GTARTick(C, Push, Host);
	GTARRun(C, 2.0, Host, GTARHold(1));
	GT_CHECK(C.GetInitials() == "AAA" && GTARCursor(C) == 0);
	const FGTFlowEvents Again = GTARTick(C, GTARPress(), Host);      // Fly again stays
	GT_CHECK(Again.bFlyAgain && Again.To == EGTFlowState::Brief && !Again.bEndSession);
	// The other way out: Back ends the session and returns to the Wall.
	FGTFlowController D = GTARMake();
	const FGTFlowHostStatus HostD = GTARFlyToDebrief(D, EGTRunOutcome::Crashed);
	GTARRun(D, 1.6, HostD);
	const FGTFlowEvents Left = GTARTick(D, GTARBack(), HostD);
	GT_CHECK(GTARLeftForTheWall(Left) && !Left.bFlyAgain);
}

GT_TEST(arcade_result_a_lock_or_a_time_out_has_nothing_to_sign_and_one_press_returns_to_the_wall)
{
	const EGTRunOutcome Outcomes[2] = {EGTRunOutcome::Locked, EGTRunOutcome::TimedOut};
	for (EGTRunOutcome Outcome : Outcomes)
	{
		FGTFlowController C = GTARMake();
		const FGTFlowHostStatus Host = GTARFlyToDebrief(C, Outcome);
		GT_CHECK(!C.DebriefTakesInitials(Host.Outcome));
		GTARRun(C, 1.6, Host);
		GTARTick(C, GTARMove(0, 1), Host);
		GT_CHECK(C.GetInitials() == "AAA");
		const FGTFlowEvents Done = GTARTick(C, GTARPress(), Host);   // no Fly again here (the booth offers it only after a crash): the press ends the session
		GT_CHECK(GTARLeftForTheWall(Done) && !Done.bFlyAgain);
	}
}

GT_TEST(arcade_result_left_alone_for_ninety_seconds_it_returns_to_the_wall_with_a_countdown_in_the_last_thirty)
{
	FGTFlowController C = GTARMake();
	const FGTFlowHostStatus Host = GTARFlyToDebrief(C, EGTRunOutcome::Complete);
	FGTFlowSnapshot S;
	C.FillSnapshot(S);
	GT_CHECK(S.PostMissionReturnSecondsRemaining < 0.0);             // 90 s left: nothing on the screen yet
	GT_CHECK(S.Debrief.RemainingSeconds == 0.0);                     // and no "Continuing in" count: nothing follows the Debrief
	GT_CHECK_NEAR(S.StateLimitSeconds, GTArcade::kResultsIdleSeconds, 1.0e-9);
	GT_CHECK(GTARRun(C, 25.0, Host).empty());                        // past the booth's 20 s Debrief timeout: still the player's screen
	GTARRun(C, 40.0, Host);                                          // 65 s untouched
	C.FillSnapshot(S);
	GT_CHECK(S.PostMissionReturnSecondsRemaining > 20.0 && S.PostMissionReturnSecondsRemaining < 30.0);   // inside the last 30 s: the countdown shows
	GT_CHECK(S.Debrief.RemainingSeconds == 0.0);
	GTARTick(C, GTARMove(1, 0), Host);                               // a touch starts the count again and hides the countdown
	C.FillSnapshot(S);
	GT_CHECK(S.PostMissionReturnSecondsRemaining < 0.0);
	GT_CHECK(GTARRun(C, 89.0, Host).empty());
	const std::vector<FGTFlowEvents> Gone = GTARRun(C, 2.0, Host);
	GT_CHECK(Gone.size() == 1 && GTARLeftForTheWall(Gone[0]));       // the session ends on the Debrief itself; there is no Recap
	GT_CHECK(Gone.size() == 1 && !Gone[0].bSkipBoardRecord);         // a ranked run is still saved, with the letters as they stand
	GT_CHECK(C.GetInitials() == "AAA" && C.GetState() == EGTFlowState::Wall);
	// A crash left alone goes the same way (nobody pressed Fly again).
	FGTFlowController D = GTARMake();
	const FGTFlowHostStatus HostD = GTARFlyToDebrief(D, EGTRunOutcome::Crashed);
	GT_CHECK(GTARRun(D, 89.0, HostD).empty());
	const std::vector<FGTFlowEvents> GoneD = GTARRun(D, 2.0, HostD);
	GT_CHECK(GoneD.size() == 1 && GTARLeftForTheWall(GoneD[0]));
}

GT_TEST(arcade_result_a_stuck_stick_cannot_hold_the_result_screen)
{
	FGTFlowController C = GTARMake();
	const FGTFlowHostStatus Host = GTARFlyToDebrief(C, EGTRunOutcome::Complete);
	GTARRun(C, 1.0, Host);
	FGTFlowInput Push = GTARMove(0, 1);
	Push.InitialsHoldY = 1;
	GTARTick(C, Push, Host);
	GTARRun(C, 5.0, Host, GTARHold(1));                              // and the stick never comes back
	GT_CHECK(C.GetInitials() != "BAA");                              // the letter turns while a person could be holding it
	GTARRun(C, 8.0, Host, GTARHold(1));                              // 13 s: past kInitialsRepeatMaxSeconds
	const std::string Stopped = C.GetInitials();
	GTARRun(C, 5.0, Host, GTARHold(1));
	GT_CHECK(C.GetInitials() == Stopped);                            // it has stopped turning
	// The walk-away counts from the last step (at about 12 s): still here at 100 s, back on the Wall by 104 s.
	GTARRun(C, 82.0, Host, GTARHold(1));
	GT_CHECK(C.GetState() == EGTFlowState::Debrief);
	const std::vector<FGTFlowEvents> Gone = GTARRun(C, 4.0, Host, GTARHold(1));
	GT_CHECK(Gone.size() == 1 && GTARLeftForTheWall(Gone[0]));
	GT_CHECK(GTARRun(C, 30.0, Host, GTARHold(1)).empty());           // and the held stick does not start a game from the Wall
}

GT_TEST(arcade_result_the_unattended_autopilot_finishes_with_its_one_press_or_by_the_debrief_timeout)
{
	// The director leaves bArcadeInitials off and the walk-away at 0 for the autopilot: its single confirm must end the Debrief, and a run nobody presses must not sit there.
	FGTFlowController C = GTARMake(true, 0.0);
	C.Config.bArcadeInitials = false;
	C.Config.bFlyAgainOnCrash = false;
	FGTFlowHostStatus Host = GTARFlyToDebrief(C, EGTRunOutcome::Complete);
	GTARRun(C, 2.0, Host);
	GTARTick(C, GTARMove(0, 1), Host);                               // the autopilot's letter
	GT_CHECK(GTARLeftForTheWall(GTARTick(C, GTARPress(), Host)));    // one press: the Wall, never the Recap
	GT_CHECK(C.GetInitials() == "BAA");
	FGTFlowController D = GTARMake(true, 0.0);
	D.Config.bArcadeInitials = false;
	D.Config.bFlyAgainOnCrash = false;
	Host = GTARFlyToDebrief(D, EGTRunOutcome::Crashed);
	GTARRun(D, 2.0, Host);
	GT_CHECK(GTARLeftForTheWall(GTARTick(D, GTARPress(), Host)));    // a crash with Fly again off (a soak must not loop): also the Wall
	FGTFlowController E = GTARMake(true, 0.0);
	E.Config.bArcadeInitials = false;
	Host = GTARFlyToDebrief(E, EGTRunOutcome::Complete);
	GTARRun(E, 10.0, Host);
	GTARTick(E, GTARMove(0, 1), Host);                               // input pushes the timeout back, as at the booth
	GT_CHECK(GTARRun(E, 19.0, Host).empty());
	const std::vector<FGTFlowEvents> Gone = GTARRun(E, 2.0, Host);
	GT_CHECK(Gone.size() == 1 && GTARLeftForTheWall(Gone[0]));       // DebriefSeconds (20 s) without input: the Wall
}

GT_TEST(arcade_result_the_attract_demo_debrief_still_returns_by_itself_and_saves_nothing)
{
	FGTFlowController C = GTARMake();
	C.Config.IdleAttractSeconds = 5.0;
	FGTFlowHostStatus Host;
	Host.bMissionReady = true;
	GTARRun(C, 6.0, Host);
	GT_CHECK(C.GetState() == EGTFlowState::Drop && C.IsAttractDemo());
	GTARRun(C, 8.2, Host);
	GTARRun(C, 5.5, Host);
	GT_CHECK(C.GetState() == EGTFlowState::Fly);
	Host.bRunFinished = true;
	Host.Outcome = EGTRunOutcome::Complete;
	Host.FlightSeconds = 40.0;
	for (int I = 0; I < 60 * 30 && C.GetState() != EGTFlowState::Debrief; ++I) { GTARTick(C, FGTFlowInput(), Host); }
	GT_CHECK(C.GetState() == EGTFlowState::Debrief && C.IsAttractDemo());
	GT_CHECK(C.GetPostMissionRemainingSeconds() < 0.0);              // no walk-away countdown over a demo
	GT_CHECK(GTARRun(C, 4.5, Host).empty());
	Host.bWorldReady = false;                                        // as in the game: the Wall's own world loads again after a demo (and the Wall's idle clock starts again with it)
	const std::vector<FGTFlowEvents> Gone = GTARRun(C, 1.0, Host);
	GT_CHECK(Gone.size() == 1 && GTARLeftForTheWall(Gone[0]) && Gone[0].bSkipBoardRecord);   // back to the Wall after 5 s, and the director records no row
	GT_CHECK(C.GetState() == EGTFlowState::Wall && !C.IsAttractDemo());
}

GT_TEST(booth_result_flow_is_unchanged_when_the_recap_is_not_skipped)
{
	FGTFlowController C = GTARMake(false, 0.0);
	GT_CHECK(!C.Config.bSkipRecap && !C.Config.bArcadeInitials);
	GT_CHECK(!FGTFlowConfig().bSkipRecap && !FGTFlowConfig().bArcadeInitials);   // the defaults are the booth's
	FGTFlowHostStatus Host = GTARFlyToDebrief(C, EGTRunOutcome::Complete);
	FGTFlowSnapshot S;
	C.FillSnapshot(S);
	GT_CHECK(S.Debrief.RemainingSeconds > 19.0);                     // the booth's "Continuing in" count
	GT_CHECK_NEAR(S.StateLimitSeconds, 20.0, 1.0e-9);
	GTARRun(C, 1.6, Host);
	FGTFlowInput Push = GTARMove(0, 1);
	Push.InitialsHoldY = 1;
	GTARTick(C, Push, Host);
	GTARRun(C, 2.0, Host, GTARHold(1));
	GT_CHECK(C.GetInitials() == "BAA");                              // one step per push: no repeat at the booth
	GT_CHECK(!GTARTick(C, GTARBack(), Host).bStateChanged);          // Back does nothing on the booth's Debrief
	const FGTFlowEvents Next = GTARTick(C, GTARPress(), Host);
	GT_CHECK(Next.bStateChanged && Next.To == EGTFlowState::Recap && !Next.bEndSession);   // one press: on to "What you just saw"
	// The booth's crashed Debrief takes initials (they go on its flight page) and X goes to the Recap.
	FGTFlowController D = GTARMake(false, 0.0);
	Host = GTARFlyToDebrief(D, EGTRunOutcome::Crashed);
	GT_CHECK(D.DebriefTakesInitials(Host.Outcome));
	GTARRun(D, 1.6, Host);
	GTARTick(D, GTARMove(0, 1), Host);
	GT_CHECK(D.GetInitials() == "BAA");
	GT_CHECK(!GTARTick(D, GTARBack(), Host).bStateChanged);
	FGTFlowInput X;
	X.bCycleLens = true;
	GT_CHECK(GTARTick(D, X, Host).To == EGTFlowState::Recap);
	// The booth's walk-away still ends on the Recap, never on the Debrief.
	FGTFlowController W = GTARMake(false, 120.0);
	Host = GTARFlyToDebrief(W, EGTRunOutcome::Complete);
	const std::vector<FGTFlowEvents> ToRecap = GTARRun(W, 25.0, Host);
	GT_CHECK(ToRecap.size() == 1 && ToRecap[0].To == EGTFlowState::Recap);
	GT_CHECK(GTARRun(W, 90.0, Host).empty());
	const std::vector<FGTFlowEvents> ToWall = GTARRun(W, 10.0, Host);
	GT_CHECK(ToWall.size() == 1 && ToWall[0].From == EGTFlowState::Recap && ToWall[0].To == EGTFlowState::Wall && ToWall[0].bEndSession);
}

GT_TEST(arcade_result_audio_the_outro_bed_eases_out_into_the_silent_wall)
{
	// What the audio subsystem plays in each state: nothing where the arcade is silent, otherwise the state's bed.
	auto Bed = [](EGTFlowState State, bool bAttractDemo)
	{
		return GTArcade::ShouldBeSilent(State == EGTFlowState::Wall, bAttractDemo, 0.0) ? GTAudio::EBed::None : GTAudio::BedFor(State);
	};
	GT_CHECK(Bed(EGTFlowState::Debrief, false) == GTAudio::EBed::Outro);   // the results music plays through the initials
	GT_CHECK(Bed(EGTFlowState::Wall, false) == GTAudio::EBed::None);       // the Wall straight after it: silent from its first frame
	GT_CHECK(Bed(EGTFlowState::Brief, false) == GTAudio::EBed::Calm);      // Fly again: back to the menu bed
	GT_CHECK(Bed(EGTFlowState::Debrief, true) == GTAudio::EBed::None);     // the attract demo's Debrief makes no sound at all
	// The outro is not cut off: its level eases out with the beds' crossfade (the subsystem's tau is a third of its 2.5 s), about 5 percent left after that time.
	const float Tau = 2.5f / 3.f;
	float Level = GTAudio::Smooth(1.f, 0.f, 1.f / 60.f, Tau);
	GT_CHECK(Level > 0.97f && Level < 1.f);
	bool bFalling = true;
	for (int I = 1; I < 150; ++I)
	{
		const float Next = GTAudio::Smooth(Level, 0.f, 1.f / 60.f, Tau);
		bFalling = bFalling && Next < Level;
		Level = Next;
	}
	GT_CHECK(bFalling && Level < 0.06f);
}

GT_TEST(arcade_result_audio_the_press_that_ends_the_debrief_clicks_and_the_unattended_returns_are_silent)
{
	GTAudio::FCueInput In;
	In.Dt = 1.f / 60.f;
	// The last snapshot on the Debrief (attract demo or not, the walk-away countdown as it stood), then the first snapshot of the next state.
	auto Leave = [&In](bool bAttractDemo, double WalkAwayLeft, EGTFlowState To)
	{
		GTAudio::FCueTracker T;
		FGTFlowSnapshot S;
		S.State = EGTFlowState::Scan;
		T.Update(S, In);                                             // baseline
		S.State = EGTFlowState::Debrief;
		S.bAttractDemo = bAttractDemo;
		S.PostMissionReturnSecondsRemaining = WalkAwayLeft;
		T.Update(S, In);
		T.Update(S, In);
		S.State = To;
		S.bAttractDemo = false;
		S.PostMissionReturnSecondsRemaining = -1.0;
		return (T.Update(S, In) & GTAudio::CueUiConfirm) != 0u;
	};
	GT_CHECK(Leave(false, -1.0, EGTFlowState::Wall));                // the initials confirmed: the same click the booth's Debrief -> Recap press makes
	GT_CHECK(Leave(false, 12.0, EGTFlowState::Wall));                // pressed while the countdown shows
	GT_CHECK(!Leave(false, 0.01, EGTFlowState::Wall));               // the walk-away ran out: nobody is there, the Wall stays silent
	GT_CHECK(!Leave(true, -1.0, EGTFlowState::Wall));                // the attract demo's Debrief: silent
	GT_CHECK(Leave(false, -1.0, EGTFlowState::Brief));               // Fly again
	GT_CHECK(Leave(false, -1.0, EGTFlowState::Recap));               // the booth: unchanged
	// The same, driven by the real controller: the walk-away's own last snapshot is what keeps the return silent, and a press clicks.
	for (int Case = 0; Case < 2; ++Case)
	{
		FGTFlowController C = GTARMake();
		const FGTFlowHostStatus Host = GTARFlyToDebrief(C, EGTRunOutcome::Complete);
		GTAudio::FCueTracker T;
		FGTFlowSnapshot S;
		C.FillSnapshot(S);
		T.Update(S, In);
		bool bClicked = false;
		const int Frames = Case == 0 ? 60 * 95 : 60 * 3;
		for (int I = 0; I < Frames && C.GetState() == EGTFlowState::Debrief; ++I)
		{
			const bool bPress = Case == 1 && I >= 100 && I % 10 == 0;   // Case 1: the button, three times, after the guard
			GTARTick(C, bPress ? GTARPress() : FGTFlowInput(), Host);
			C.FillSnapshot(S);
			const uint32_t Cues = T.Update(S, In);
			if (S.State == EGTFlowState::Wall) { bClicked = (Cues & GTAudio::CueUiConfirm) != 0u; }
		}
		GT_CHECK(C.GetState() == EGTFlowState::Wall);
		GT_CHECK_MSG(bClicked == (Case == 1), "case %d: click %d", Case, bClicked ? 1 : 0);
	}
}
