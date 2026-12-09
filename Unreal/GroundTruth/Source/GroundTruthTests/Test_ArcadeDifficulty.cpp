// TERRAIN RUN ARCADE difficulty (ARCADE.md feature 7) and the finale scan's cabinet glyphs (feature 5): Arcade/GTArcadeDifficulty.h and its seams in the flow controller.
#include <string>
#include <vector>

#include "Arcade/GTArcadeDifficulty.h"
#include "Flow/GTFlowController.h"
#include "GTTestHarness.h"

namespace
{
	FGTFlowEvents GTADTick(FGTFlowController& C, const FGTFlowInput& In = FGTFlowInput(), double Dt = 1.0 / 60.0)
	{
		const FGTFlowHostStatus Host;
		return C.Tick(Dt, In, Host);
	}

	/** Wall -> mode cards -> Single Player -> the list -> the Brief, with the arcade flow on. */
	FGTFlowController GTADToBrief(bool bArcade)
	{
		FGTFlowController C;
		C.Config.bWallAnyButtonStarts = true;
		C.Config.bModeSelect = bArcade;
		C.SetFinishedAircraft({EGTAircraftId::Petrel, EGTAircraftId::Halcyon});
		C.Reset();
		FGTFlowInput Go; Go.bConfirm = true;
		GTADTick(C, FGTFlowInput(), 1.0);
		GTADTick(C, Go);
		GTADTick(C, FGTFlowInput(), 0.5);
		if (bArcade) { GTADTick(C, Go); }
		GTADTick(C, FGTFlowInput(), 0.5);
		GTADTick(C, Go);
		return C;
	}

	FGTFlowInput GTADStick(int X) { FGTFlowInput I; I.MoveX = X; return I; }
}

GT_TEST(arcade_difficulty_levels_normal_is_today_and_easy_is_kinder_than_hard)
{
	using namespace GTArcade;
	GT_CHECK_NEAR(GateRadiusScale(EDifficulty::Normal), 1.0, 1e-12);
	GT_CHECK_NEAR(ScanWindowScale(EDifficulty::Normal), 1.0, 1e-12);
	GT_CHECK(GateRadiusScale(EDifficulty::Easy) > 1.0 && GateRadiusScale(EDifficulty::Hard) < 1.0);
	GT_CHECK(ScanWindowScale(EDifficulty::Easy) > 1.0 && ScanWindowScale(EDifficulty::Hard) < 1.0);
	GT_CHECK_NEAR(ScanWindowSeconds(6.0, EDifficulty::Normal), 6.0, 1e-12);
	GT_CHECK_NEAR(ScanWindowSeconds(6.0, EDifficulty::Easy), 9.0, 1e-9);
	GT_CHECK_NEAR(ScanWindowSeconds(6.0, EDifficulty::Hard), 3.9, 1e-9);
	GT_CHECK_NEAR(ScanWindowSeconds(0.0, EDifficulty::Hard), 0.0, 1e-12);   // no window stays no window
	GT_CHECK(LitPips(EDifficulty::Easy) == 1 && LitPips(EDifficulty::Normal) == 2 && LitPips(EDifficulty::Hard) == 3);
}

GT_TEST(arcade_difficulty_stick_steps_do_not_wrap_and_words_round_trip)
{
	using namespace GTArcade;
	GT_CHECK(Step(EDifficulty::Normal, 1) == EDifficulty::Hard && Step(EDifficulty::Normal, -1) == EDifficulty::Easy);
	GT_CHECK(Step(EDifficulty::Hard, 1) == EDifficulty::Hard);
	GT_CHECK(Step(EDifficulty::Easy, -1) == EDifficulty::Easy);
	GT_CHECK(Step(EDifficulty::Easy, 0) == EDifficulty::Easy);
	for (int I = 0; I < kDifficultyCount; ++I)
	{
		const EDifficulty D = DifficultyFromIndex(I);
		GT_CHECK(ParseWord(Word(D)) == D);
		GT_CHECK(std::string(Label(D)).size() >= 4);
	}
	GT_CHECK(ParseWord("") == EDifficulty::Normal && ParseWord("nightmare") == EDifficulty::Normal);
	GT_CHECK(DifficultyFromIndex(-4) == EDifficulty::Easy && DifficultyFromIndex(9) == EDifficulty::Hard);
	GT_CHECK(std::string(Word(EDifficulty::Normal)) == std::string(kDefaultDifficulty));   // the board key the booth and every older score file use
}

GT_TEST(arcade_difficulty_scales_gate_radius_and_leaves_normal_untouched)
{
	using namespace GTArcade;
	std::vector<FGTGate> Gates(3);
	Gates[0].RadiusM = 20.0; Gates[1].RadiusM = 10.0; Gates[2].RadiusM = 18.0;
	GT_CHECK(ApplyGateDifficulty(Gates, EDifficulty::Normal) == 0 && Gates[0].RadiusM == 20.0 && Gates[1].RadiusM == 10.0);
	GT_CHECK(ApplyGateDifficulty(Gates, EDifficulty::Hard) == 3);
	GT_CHECK_NEAR(Gates[0].RadiusM, 16.0, 1e-9);
	GT_CHECK_NEAR(Gates[1].RadiusM, 8.0, 1e-9);
	std::vector<FGTGate> Easy(1);
	Easy[0].RadiusM = 20.0;
	ApplyGateDifficulty(Easy, EDifficulty::Easy);
	GT_CHECK_NEAR(Easy[0].RadiusM, 26.0, 1e-9);
	std::vector<FGTGate> None;
	GT_CHECK(ApplyGateDifficulty(None, EDifficulty::Hard) == 0);
}

GT_TEST(arcade_session_difficulty_is_per_player_and_resets_to_normal)
{
	using namespace GTArcade;
	ResetSessionDifficulty();
	SessionDifficulty(0) = EDifficulty::Hard;
	GT_CHECK(SessionDifficulty(1) == EDifficulty::Normal);   // per player: P2 keeps their own
	SessionDifficulty(1) = EDifficulty::Easy;
	GT_CHECK(SessionDifficulty(0) == EDifficulty::Hard && SessionDifficulty(1) == EDifficulty::Easy);
	ResetSessionDifficulty();
	GT_CHECK(SessionDifficulty(0) == EDifficulty::Normal && SessionDifficulty(1) == EDifficulty::Normal);
}

GT_TEST(arcade_scan_config_uses_cabinet_cap_numbers_and_the_levels_window)
{
	using namespace GTArcade;
	FGTAcqConfig C;
	ApplyScanConfig(C, 6.0, EDifficulty::Hard);
	GT_CHECK(GTAcqValidate(C).empty());                                  // eight distinct, non-empty labels
	GT_CHECK_NEAR(C.WindowSeconds, 3.9, 1e-9);
	for (int I = 0; I < GTAcqMaxPool; ++I) { GT_CHECK(GTAcqInputLabel(C, EGTAcqDevice::Pad, I) == std::to_string(I + 1)); }
	const FGTAcqSequence Seq = {2, 0, 5, 7};
	const std::array<std::string, 4> Labels = GTAcqSequenceLabels(C, EGTAcqDevice::Pad, Seq);
	GT_CHECK(Labels[0] == "3" && Labels[1] == "1" && Labels[2] == "6" && Labels[3] == "8");
	// The window really is the level's: nothing pressed, the scan times out at 3.9 s of live time on Hard, not 6.
	FGTAcquisition A;
	A.Configure(C);
	A.Arm(1234, EGTAcqDevice::Pad);
	double T = 0.0;
	while (T < C.EnterSeconds + C.ShowSeconds + 3.8) { A.Tick(0.05); T += 0.05; }
	GT_CHECK(A.GetState() == EGTAcqState::Entering);
	while (T < C.EnterSeconds + C.ShowSeconds + 4.1) { A.Tick(0.05); T += 0.05; }
	GT_CHECK(A.GetState() == EGTAcqState::Failed || A.GetState() == EGTAcqState::Done);
}

GT_TEST(arcade_brief_stick_picks_the_level_and_the_booth_brief_ignores_it)
{
	GTArcade::ResetSessionDifficulty();
	FGTFlowController C = GTADToBrief(true);
	GT_CHECK(C.GetState() == EGTFlowState::Brief);
	FGTFlowSnapshot S;
	C.FillSnapshot(S);
	GT_CHECK(S.Mission.bShowDifficulty && S.Mission.DifficultyLevel == 1);   // Normal until the stick moves
	GTADTick(C, GTADStick(1));
	C.FillSnapshot(S);
	GT_CHECK(S.Mission.DifficultyLevel == 2 && GTArcade::SessionDifficulty(0) == GTArcade::EDifficulty::Hard);
	GTADTick(C, GTADStick(1));
	C.FillSnapshot(S);
	GT_CHECK(S.Mission.DifficultyLevel == 2);                                // the end: no wrap
	GTADTick(C, GTADStick(-1)); GTADTick(C, GTADStick(-1)); GTADTick(C, GTADStick(-1));
	C.FillSnapshot(S);
	GT_CHECK(S.Mission.DifficultyLevel == 0);
	GTArcade::ResetSessionDifficulty();
	FGTFlowController Booth = GTADToBrief(false);
	GT_CHECK(Booth.GetState() == EGTFlowState::Brief);
	GTADTick(Booth, GTADStick(1));
	Booth.FillSnapshot(S);
	GT_CHECK(!S.Mission.bShowDifficulty && GTArcade::SessionDifficulty(0) == GTArcade::EDifficulty::Normal);
	GTArcade::ResetSessionDifficulty();
}
