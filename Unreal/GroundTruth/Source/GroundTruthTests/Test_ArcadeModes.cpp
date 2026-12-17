// TERRAIN RUN ARCADE mode screen: after the Wall, three cards (Single Player / Versus Battle / Free Fly) as the first stage of Choose
// (Arcade/GTArcadeModes.h, Flow/GTFlowController.h FGTFlowConfig::bModeSelect). The booth loop (the flag off) is unchanged.
#include <string>

#include "Arcade/GTArcadeModes.h"
#include "Flow/GTFlowController.h"
#include "Flow/GTUIInputAdapter.h"
#include "GTTestHarness.h"

namespace
{
	FGTFlowController GTAMMake(bool bModeSelect, size_t FinishedCount = 2)
	{
		FGTFlowController C;
		C.Config.bWallAnyButtonStarts = true;
		C.Config.bModeSelect = bModeSelect;
		std::vector<EGTAircraftId> Finished = {EGTAircraftId::Petrel, EGTAircraftId::Halcyon, EGTAircraftId::Lantern};
		Finished.resize(FinishedCount);
		C.SetFinishedAircraft(Finished);
		C.Reset();
		return C;
	}

	FGTFlowEvents GTAMTick(FGTFlowController& C, const FGTFlowInput& In = FGTFlowInput(), double Dt = 1.0 / 60.0)
	{
		const FGTFlowHostStatus Host;
		return C.Tick(Dt, In, Host);
	}

	FGTFlowInput GTAMConfirm() { FGTFlowInput I; I.bConfirm = true; return I; }
	FGTFlowInput GTAMBack() { FGTFlowInput I; I.bBack = true; return I; }
	FGTFlowInput GTAMRight() { FGTFlowInput I; I.MoveX = 1; return I; }
	FGTFlowInput GTAMLeft() { FGTFlowInput I; I.MoveX = -1; return I; }

	/** Wall -> the mode cards (past the Wall guard and the cards' own 0.3 s guard). */
	void GTAMToCards(FGTFlowController& C)
	{
		GTAMTick(C, FGTFlowInput(), 1.0);
		GTAMTick(C, GTAMConfirm());                              // the Wall starts
		GTAMTick(C, FGTFlowInput(), 0.5);                        // the cards' guard
	}

	FGTFlowSnapshot GTAMSnap(const FGTFlowController& C)
	{
		FGTFlowSnapshot S;
		C.FillSnapshot(S);
		return S;
	}
}

GT_TEST(arcade_modes_table_has_three_modes_and_all_are_built)
{
	GT_CHECK(GTArcade::kModeCount == 3);
	GT_CHECK(std::string(GTArcade::ModeInfo(0).Name) == "SINGLE PLAYER");
	GT_CHECK(std::string(GTArcade::ModeInfo(1).Name) == "VERSUS BATTLE");
	GT_CHECK(std::string(GTArcade::ModeInfo(2).Name) == "FREE FLY");
	GT_CHECK(GTArcade::ModeInfo(0).Mode == EGTPlayMode::SinglePlayer);
	GT_CHECK(GTArcade::ModeInfo(1).Mode == EGTPlayMode::VersusBattle);
	GT_CHECK(GTArcade::ModeInfo(2).Mode == EGTPlayMode::FreeFly);
	GT_CHECK(GTArcade::ModeAvailable(0));
	GT_CHECK(GTArcade::ModeAvailable(1));     // Versus Battle: one screen, two pilots (Docs/GroundTruth/ARCADE_VERSUS.md)
	GT_CHECK(GTArcade::ModeAvailable(2));     // Free Fly: the globe, the aircraft select and a flight at the chosen place (Arcade/GTArcadeFreeFly.h)
	GT_CHECK(!GTArcade::ModeAvailable(-1) && !GTArcade::ModeAvailable(3));
	for (int I = 0; I < GTArcade::kModeCount; ++I)
	{
		GT_CHECK(std::string(GTArcade::ModeInfo(I).Description).size() > 20);
		GT_CHECK(std::string(GTArcade::ModeInfo(I).Pilots).size() > 3);
	}
	// No conference reference on any card (Jake, 2026-12-07: nothing I/ITSEC in the arcade build).
	for (int I = 0; I < GTArcade::kModeCount; ++I)
	{
		std::string All = std::string(GTArcade::ModeInfo(I).Name) + GTArcade::ModeInfo(I).Description;
		for (char& Ch : All) { Ch = static_cast<char>(std::tolower(static_cast<unsigned char>(Ch))); }
		GT_CHECK(All.find("itsec") == std::string::npos);
	}
}

GT_TEST(arcade_modes_step_wraps_both_ways_and_survives_bad_input)
{
	GT_CHECK(GTArcade::StepMode(0, 1) == 1);
	GT_CHECK(GTArcade::StepMode(1, 1) == 2);
	GT_CHECK(GTArcade::StepMode(2, 1) == 0);
	GT_CHECK(GTArcade::StepMode(0, -1) == 2);
	GT_CHECK(GTArcade::StepMode(2, -1) == 1);
	GT_CHECK(GTArcade::StepMode(1, 0) == 1);
	GT_CHECK(GTArcade::StepMode(-5, 1) == 1);     // out of range counts from the first card
	GT_CHECK(GTArcade::StepMode(9, -1) == 2);
}

GT_TEST(arcade_modes_cards_have_one_fixed_size_so_nothing_moves_with_the_highlight)
{
	// Jake, 2026-12-07: text that changes size or jumps lines when the highlight moves is cheap. The layout is constants only: there is no size that depends on the highlight.
	const float Row = static_cast<float>(GTArcade::kModeCount) * GTArcade::kCardWidth + static_cast<float>(GTArcade::kModeCount - 1) * GTArcade::kCardGap;
	GT_CHECK(Row < 1920.0f - 2.0f * 54.0f);                                // inside the design margins
	GT_CHECK(GTArcade::kCardHeight < 700.0f);                              // clear of the title above and the prompts below
	GT_CHECK(GTArcade::kArtHeight < 0.6f * GTArcade::kCardHeight);         // room under the picture for the name, the description and COMING SOON
	GT_CHECK(GTArcade::kCardWidth - 28.0f > GTArcade::kArtHeight * 1.4f);  // the art is landscape (its files are made 1.54 : 1)
}

GT_TEST(arcade_modes_wall_opens_the_cards_then_the_mission_list_then_the_brief)
{
	FGTFlowController C = GTAMMake(true);
	GTAMToCards(C);
	GT_CHECK(C.GetState() == EGTFlowState::Choose);
	GT_CHECK(C.IsModeStage());
	GT_CHECK(GTAMSnap(C).Mode.bActive);
	GT_CHECK(GTAMSnap(C).Mode.Index == 0);
	GTAMTick(C, GTAMConfirm());                                            // Single Player
	GT_CHECK(C.GetState() == EGTFlowState::Choose);
	GT_CHECK(!C.IsModeStage());                                            // now the mission list (the booth's Choose screen)
	GT_CHECK(!GTAMSnap(C).Mode.bActive);
	GT_CHECK(C.GetPlayMode() == EGTPlayMode::SinglePlayer);
	GTAMTick(C, FGTFlowInput(), 0.5);
	GTAMTick(C, GTAMConfirm());
	GT_CHECK(C.GetState() == EGTFlowState::Brief);
}

GT_TEST(arcade_modes_the_stages_are_one_visit_to_choose_and_the_list_has_its_own_guard)
{
	FGTFlowController C = GTAMMake(true);
	GTAMToCards(C);
	const uint32_t Serial = C.GetSerial();
	const double Clock = C.GetStateSeconds();
	GTAMTick(C, GTAMConfirm());                                            // cards -> list
	GT_CHECK(!C.IsModeStage());
	GT_CHECK(C.GetSerial() == Serial);                                     // the same visit: input scripts and the autopilot key on it
	GT_CHECK(C.GetStateSeconds() > Clock);                                 // and the state clock runs on
	GTAMTick(C, GTAMConfirm(), 0.1);                                       // a second press right behind the first must not fly the mission
	GT_CHECK(C.GetState() == EGTFlowState::Choose);
	GTAMTick(C, FGTFlowInput(), 0.3);
	GTAMTick(C, GTAMConfirm());
	GT_CHECK(C.GetState() == EGTFlowState::Brief);
	GTAMTick(C, GTAMBack());                                               // Brief -> list
	GT_CHECK(!C.IsModeStage());
	GTAMTick(C, GTAMConfirm(), 0.1);                                       // the same guard on the way back
	GT_CHECK(C.GetState() == EGTFlowState::Choose);
}

GT_TEST(arcade_modes_back_steps_one_stage_at_a_time)
{
	FGTFlowController C = GTAMMake(true);
	GTAMToCards(C);
	GTAMTick(C, GTAMConfirm());                                            // list
	GT_CHECK(!C.IsModeStage());
	GTAMTick(C, GTAMBack());                                               // list -> cards, not the Wall
	GT_CHECK(C.GetState() == EGTFlowState::Choose);
	GT_CHECK(C.IsModeStage());
	const FGTFlowEvents Left = GTAMTick(C, GTAMBack());                    // cards -> Wall
	GT_CHECK(C.GetState() == EGTFlowState::Wall);
	GT_CHECK(Left.bEndSession);
	GT_CHECK(!C.IsModeStage());
	// From the Brief, Back returns to the mission list (the mode is already chosen), then to the cards.
	GTAMToCards(C);
	GTAMTick(C, GTAMConfirm());
	GTAMTick(C, FGTFlowInput(), 0.5);
	GTAMTick(C, GTAMConfirm());
	GT_CHECK(C.GetState() == EGTFlowState::Brief);
	GTAMTick(C, GTAMBack());
	GT_CHECK(C.GetState() == EGTFlowState::Choose);
	GT_CHECK(!C.IsModeStage());
	GTAMTick(C, GTAMBack());
	GT_CHECK(C.IsModeStage());
}

GT_TEST(arcade_modes_left_and_right_move_and_wrap)
{
	FGTFlowController C = GTAMMake(true);
	GTAMToCards(C);
	GTAMTick(C, GTAMRight());
	GT_CHECK(C.GetModeIndex() == 1);
	GTAMTick(C, GTAMRight());
	GT_CHECK(C.GetModeIndex() == 2);
	GTAMTick(C, GTAMRight());
	GT_CHECK(C.GetModeIndex() == 0);                                       // wraps
	GTAMTick(C, GTAMLeft());
	GT_CHECK(C.GetModeIndex() == 2);
	GT_CHECK(C.IsModeStage());                                             // moving never leaves the cards
	GT_CHECK(GTAMSnap(C).Mode.Index == 2);
}

GT_TEST(arcade_modes_versus_battle_opens_its_path_with_two_players)
{
	FGTFlowController C = GTAMMake(true);
	GTAMToCards(C);
	GTAMTick(C, GTAMRight());                                              // Versus Battle
	GTAMTick(C, GTAMConfirm());
	GT_CHECK(!C.IsModeStage());                                            // no longer a locked card: it opens the mission list
	GT_CHECK(C.GetPlayMode() == EGTPlayMode::VersusBattle && C.GetNumPlayers() == 2);
	GT_CHECK(GTAMSnap(C).Mode.bAvailable[0] && GTAMSnap(C).Mode.bAvailable[1] && GTAMSnap(C).Mode.bAvailable[2]);
}

GT_TEST(arcade_globe_dive_skips_in_all_modes_only_after_a_full_view_and_streaming)
{
	for (int Mode = 0; Mode < GTArcade::kModeCount; ++Mode)
	{
		FGTFlowController C = GTAMMake(true);
		auto EnterDrop = [&](int Index)
		{
			GTAMToCards(C);
			FGTFlowInput Pick;
			Pick.ModeSelect = Index;
			GTAMTick(C, Pick);
			GTAMTick(C, GTAMConfirm());
			GT_CHECK(C.GetPlayMode() == GTArcade::ModeInfo(Index).Mode);
			GTAMTick(C, FGTFlowInput(), 1.0);
			GTAMTick(C, GTAMConfirm());  // mission -> Brief, or place -> aircraft select
			GTAMTick(C, FGTFlowInput(), 1.0);
			GT_CHECK(GTAMTick(C, GTAMConfirm()).bLoadMission && C.GetState() == EGTFlowState::Drop);
		};

		FGTFlowHostStatus Host;
		Host.bMissionReady = true;
		Host.bDropStreamingComplete = true;
		EnterDrop(2);  // watch Free Fly's dive, then return to the Wall without resetting the running game
		GT_CHECK(!C.CanSkipDrop(Host) && !C.Tick(0.1, GTAMConfirm(), Host).bStateChanged);
		const FGTFlowEvents First = C.Tick(C.Config.DropSeconds, FGTFlowInput(), Host);
		GT_CHECK(First.To == EGTFlowState::Launch && !First.bSkippedDrop);
		GT_CHECK(C.Tick(C.Config.LaunchPreflightSeconds + C.Config.LaunchCountSeconds + 0.1, FGTFlowInput(), Host).bStartRun);
		GT_CHECK(GTAMTick(C, GTAMBack()).bEndFreeFlight);
		for (int Step = 0; Step < 3; ++Step)
		{
			GTAMTick(C, FGTFlowInput(), 0.5);
			GTAMTick(C, GTAMBack());
		}
		GT_CHECK(C.GetState() == EGTFlowState::Wall);

		EnterDrop(Mode);
		Host.bDropStreamingComplete = false;
		Host.bWorldReady = false;
		GT_CHECK(!C.CanSkipDrop(Host) && !C.Tick(0.1, GTAMConfirm(), Host).bStateChanged && C.GetStateSeconds() == 0.0);
		Host.bWorldReady = true;
		GT_CHECK(!C.CanSkipDrop(Host) && !C.Tick(0.1, GTAMConfirm(), Host).bStateChanged);  // fallback release is not confirmed readiness
		Host.bDropStreamingComplete = true;
		FGTFlowInput Other;
		Other.bAnyButton = true;
		Other.bStartPress = true;
		GT_CHECK(C.CanSkipDrop(Host) && !C.Tick(0.1, Other, Host).bStateChanged);
		const FGTFlowEvents Skip = C.Tick(0.1, GTAMConfirm(), Host);
		GT_CHECK(Skip.To == EGTFlowState::Launch && Skip.bSkippedDrop && !Skip.bStartRun);
		GT_CHECK(!C.Tick(0.1, GTAMConfirm(), Host).bStateChanged);  // launch countdown is still required
	}
}

GT_TEST(arcade_modes_confirm_needs_the_guard_so_the_wall_press_cannot_skip_the_cards)
{
	FGTFlowController C = GTAMMake(true);
	GTAMTick(C, FGTFlowInput(), 1.0);
	GTAMTick(C, GTAMConfirm());                                            // the Wall starts
	GT_CHECK(C.IsModeStage());
	GTAMTick(C, GTAMConfirm(), 0.1);                                       // a held button, 0.1 s later: ignored
	GT_CHECK(C.IsModeStage());
}

GT_TEST(arcade_modes_pointer_highlights_on_hover_and_confirms_on_click)
{
	FGTFlowController C = GTAMMake(true);
	GTAMToCards(C);
	const FGTUIActionResult Hover = GTUITargetToAction(GTUIMakeTarget(EGTUITargetKind::ChooseMode, 1), false);
	GT_CHECK(Hover.Input.ModeSelect == 1 && !Hover.Input.bConfirm);
	GTAMTick(C, Hover.Input);
	GT_CHECK(C.GetModeIndex() == 1 && C.IsModeStage());
	const FGTUIActionResult ClickVersus = GTUITargetToAction(GTUIMakeTarget(EGTUITargetKind::ChooseMode, 1), true);   // Versus Battle: built
	GT_CHECK(ClickVersus.Input.ModeSelect == 1 && ClickVersus.Input.bConfirm);
	FGTFlowController C2 = GTAMMake(true);
	GTAMToCards(C2);
	GTAMTick(C2, ClickVersus.Input);
	GT_CHECK(!C2.IsModeStage() && C2.GetPlayMode() == EGTPlayMode::VersusBattle);
	const FGTUIActionResult ClickSingle = GTUITargetToAction(GTUIMakeTarget(EGTUITargetKind::ChooseMode, 0), true);
	GTAMTick(C, ClickSingle.Input);
	GT_CHECK(!C.IsModeStage() && C.GetState() == EGTFlowState::Choose);    // Single Player in one click
	FGTFlowInput A, B;
	B.ModeSelect = 1;
	GTMergeFlowInput(A, B);
	GT_CHECK(A.ModeSelect == 1);                                           // the merge keeps it
}

GT_TEST(arcade_modes_one_finished_aircraft_has_no_list_so_the_cards_lead_to_the_brief)
{
	FGTFlowController C = GTAMMake(true, 1);
	GTAMToCards(C);
	GT_CHECK(C.IsModeStage());                                             // still asked which mode
	GTAMTick(C, GTAMConfirm());
	GT_CHECK(C.GetState() == EGTFlowState::Brief);
	GTAMTick(C, GTAMBack());                                               // back goes to the cards (there is no list)
	GT_CHECK(C.GetState() == EGTFlowState::Choose);
	GT_CHECK(C.IsModeStage());
	GTAMTick(C, FGTFlowInput(), 0.5);
	GTAMTick(C, GTAMBack());
	GT_CHECK(C.GetState() == EGTFlowState::Wall);
}

GT_TEST(booth_loop_is_unchanged_when_the_mode_screen_is_off)
{
	FGTFlowController C = GTAMMake(false);
	GTAMToCards(C);
	GT_CHECK(C.GetState() == EGTFlowState::Choose);
	GT_CHECK(!C.IsModeStage());
	GT_CHECK(!GTAMSnap(C).Mode.bActive);
	GTAMTick(C, GTAMBack());                                               // Back is straight to the Wall, as before
	GT_CHECK(C.GetState() == EGTFlowState::Wall);
	FGTFlowController One = GTAMMake(false, 1);
	GTAMTick(One, FGTFlowInput(), 1.0);
	GTAMTick(One, GTAMConfirm());
	GT_CHECK(One.GetState() == EGTFlowState::Brief);                       // one aircraft: no Choose at all
}

GT_TEST(arcade_modes_unattended_runs_pass_the_cards_as_single_player)
{
	FGTFlowController C = GTAMMake(true);
	C.Config.bModeAutoPass = true;
	GTAMTick(C, FGTFlowInput(), 1.0);
	GTAMTick(C, GTAMConfirm());
	GT_CHECK(C.IsModeStage());
	GTAMTick(C, FGTFlowInput(), 0.3);
	GT_CHECK(C.IsModeStage());
	GTAMTick(C, FGTFlowInput(), 0.3);                                      // past ModeAutoPassSeconds (0.5 s)
	GT_CHECK(!C.IsModeStage());
	GT_CHECK(C.GetPlayMode() == EGTPlayMode::SinglePlayer);
}

GT_TEST(arcade_modes_no_countdown_shows_on_the_cards_and_a_new_session_starts_on_single_player)
{
	FGTFlowController C = GTAMMake(true);
	C.Config.bChooseAutoAdvance = true;
	GTAMToCards(C);
	GT_CHECK(GTAMSnap(C).AutoPickSecondsRemaining < 0.0);
	GT_CHECK(GTAMSnap(C).ChooseStartSecondsRemaining < 0.0);
	FGTFlowController D = GTAMMake(true);
	GTAMToCards(D);
	GTAMTick(D, GTAMRight());
	GTAMTick(D, GTAMBack());                                               // Wall
	GTAMToCards(D);
	GT_CHECK(D.GetModeIndex() == 0);                                       // the next visitor starts on Single Player
}

GT_TEST(arcade_modes_selected_card_grows_and_the_others_shrink)
{
	FGTFlowController C = GTAMMake(true);
	GTAMToCards(C);
	FGTFlowSnapshot S = GTAMSnap(C);
	GT_CHECK(S.Mode.Focus[0] > 0.99f && S.Mode.Focus[1] < 0.01f && S.Mode.Focus[2] < 0.01f);
	GTAMTick(C, GTAMRight());
	for (int I = 0; I < 3; ++I) { GTAMTick(C); }
	S = GTAMSnap(C);
	GT_CHECK(S.Mode.Focus[1] > 0.0f && S.Mode.Focus[1] < 1.0f);           // eased, not snapped
	GT_CHECK(S.Mode.Focus[0] < 1.0f && S.Mode.Focus[0] > 0.0f);
	for (int I = 0; I < 120; ++I) { GTAMTick(C); }
	S = GTAMSnap(C);
	GT_CHECK(S.Mode.Focus[1] > 0.99f && S.Mode.Focus[0] < 0.01f);
}
