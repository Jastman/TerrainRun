// TERRAIN RUN ARCADE (Jake, 2026-12-07): a screen left alone for 5 minutes returns to the Wall, and the Wall is silent (music turns on when the player presses Start).
#include "Arcade/GTArcadeFlow.h"
#include "Audio/GTAudioLogic.h"
#include "Flow/GTFlowController.h"
#include "GTTestHarness.h"

namespace
{
	FGTFlowController GTAIMake(double IdleReturnSeconds, bool bModeSelect = true)
	{
		FGTFlowController C;
		C.Config.bWallAnyButtonStarts = true;
		C.Config.bModeSelect = bModeSelect;
		C.Config.IdleReturnSeconds = IdleReturnSeconds;
		C.SetFinishedAircraft({EGTAircraftId::Petrel, EGTAircraftId::Halcyon});
		C.Reset();
		return C;
	}

	FGTFlowEvents GTAITick(FGTFlowController& C, double Dt, const FGTFlowInput& In = FGTFlowInput())
	{
		const FGTFlowHostStatus Host;
		return C.Tick(Dt, In, Host);
	}

	void GTAIStart(FGTFlowController& C)
	{
		GTAITick(C, 1.0);
		FGTFlowInput Start;
		Start.bStartPress = true;
		GTAITick(C, 1.0 / 60.0, Start);
	}

	/** Ticks Seconds of nothing in one-second steps; returns the events of the last tick that changed anything. */
	FGTFlowEvents GTAIIdle(FGTFlowController& C, double Seconds)
	{
		FGTFlowEvents Last;
		for (double T = 0.0; T < Seconds; T += 1.0)
		{
			const FGTFlowEvents E = GTAITick(C, 1.0);
			if (E.bStateChanged || E.bEndSession) { Last = E; }
		}
		return Last;
	}
}

GT_TEST(arcade_idle_constants_are_five_minutes_and_a_silent_wall)
{
	GT_CHECK(GTArcade::kIdleReturnSeconds == 300.0);
	GT_CHECK(GTArcade::kWallMusicSeconds == 0.0);
}

GT_TEST(arcade_idle_the_mode_cards_return_to_the_wall_after_five_minutes_of_nothing)
{
	FGTFlowController C = GTAIMake(GTArcade::kIdleReturnSeconds);
	GTAIStart(C);
	GT_CHECK(C.IsModeStage());
	GTAIIdle(C, 290.0);
	GT_CHECK(C.GetState() == EGTFlowState::Choose);                 // not yet
	const FGTFlowEvents E = GTAIIdle(C, 20.0);
	GT_CHECK(C.GetState() == EGTFlowState::Wall);
	GT_CHECK(E.bEndSession);                                        // the session ends like any walk-away
	GT_CHECK(!C.IsModeStage());
}

GT_TEST(arcade_idle_the_mission_list_returns_too_and_any_input_starts_the_count_again)
{
	FGTFlowController C = GTAIMake(GTArcade::kIdleReturnSeconds);
	GTAIStart(C);
	GTAITick(C, 0.5);
	FGTFlowInput Go;
	Go.bConfirm = true;
	GTAITick(C, 1.0 / 60.0, Go);                                    // Single Player -> the list
	GT_CHECK(C.GetState() == EGTFlowState::Choose && !C.IsModeStage());
	GTAIIdle(C, 250.0);
	FGTFlowInput Browse;
	Browse.bBrowse = true;                                          // the director sets this when the list cursor moves
	GTAITick(C, 1.0 / 60.0, Browse);
	GTAIIdle(C, 250.0);                                             // 250 + 250 s in all, but the count restarted
	GT_CHECK(C.GetState() == EGTFlowState::Choose);
	GTAIIdle(C, 60.0);
	GT_CHECK(C.GetState() == EGTFlowState::Wall);
}

GT_TEST(arcade_idle_a_held_selection_index_is_not_activity_on_the_list)
{
	// The director sets SelectIndex to the highlighted row's aircraft on every frame of the mission list; that must not keep the screen alive.
	FGTFlowController C = GTAIMake(GTArcade::kIdleReturnSeconds);
	GTAIStart(C);
	GTAITick(C, 0.5);
	FGTFlowInput Go;
	Go.bConfirm = true;
	GTAITick(C, 1.0 / 60.0, Go);
	FGTFlowInput Held;
	Held.SelectIndex = 0;
	for (int I = 0; I < 310; ++I) { GTAITick(C, 1.0, Held); }
	GT_CHECK(C.GetState() == EGTFlowState::Wall);
}

GT_TEST(arcade_idle_pointer_hover_on_a_mode_card_counts_as_activity)
{
	FGTFlowController C = GTAIMake(GTArcade::kIdleReturnSeconds);
	GTAIStart(C);
	GTAIIdle(C, 290.0);
	FGTFlowInput Hover;
	Hover.ModeSelect = 1;
	GTAITick(C, 1.0 / 60.0, Hover);
	GTAIIdle(C, 290.0);
	GT_CHECK(C.GetState() == EGTFlowState::Choose);
}

GT_TEST(booth_screens_never_time_out_on_their_own_when_the_idle_return_is_off)
{
	FGTFlowController C = GTAIMake(0.0, false);                     // the booth: no idle return, no mode cards
	GTAIStart(C);
	GT_CHECK(C.GetState() == EGTFlowState::Choose);
	GTAIIdle(C, 3000.0);
	GT_CHECK(C.GetState() == EGTFlowState::Choose);                 // it waits for the visitor, as before
}

GT_TEST(arcade_silence_the_wall_and_the_attract_demo_play_nothing_but_the_menus_play_music)
{
	const double Limit = GTArcade::kWallMusicSeconds;
	GT_CHECK(GTArcade::ShouldBeSilent(true, false, 0.0, Limit));    // the Wall: silent from the first frame
	GT_CHECK(GTArcade::ShouldBeSilent(true, false, 500.0, Limit));
	GT_CHECK(!GTArcade::ShouldBeSilent(false, false, 0.0, Limit));  // Choose, Brief, Fly ...: music as before (it starts when the player presses Start)
	GT_CHECK(!GTArcade::ShouldBeSilent(false, false, 999.0, Limit));
	GT_CHECK(GTArcade::ShouldBeSilent(false, true, 3.0, Limit));    // the idle attract flight: silent too, music and engine
	GT_CHECK(GTArcade::ShouldBeSilent(true, true, 3.0, Limit));
	// A Wall that plays the menu music for 3 minutes and then fades it to mute (the alternative Jake offered): audible, then silent.
	GT_CHECK(!GTArcade::ShouldBeSilent(true, false, 10.0, 180.0));
	GT_CHECK(!GTArcade::ShouldBeSilent(true, false, 179.9, 180.0));
	GT_CHECK(GTArcade::ShouldBeSilent(true, false, 180.0, 180.0));
	// And the bed the booth plays on the Wall is unchanged for the booth.
	GT_CHECK(GTAudio::BedFor(EGTFlowState::Wall) == GTAudio::EBed::Calm);
	GT_CHECK(GTAudio::BedFor(EGTFlowState::Choose) == GTAudio::EBed::Calm);
}
