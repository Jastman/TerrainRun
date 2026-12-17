// TERRAIN RUN ARCADE: the players' route to Settings (Jake, 2026-12-15): START+COIN together (Arcade/GTArcadeSettings.h FStartCoinCombo), the fold that keeps that pair from
// starting the Wall, and the player access level (no INSTALL, no QUIT) against the hidden staff combo.
#include "Arcade/GTArcadeInputFold.h"
#include "Arcade/GTArcadeSettings.h"
#include "GTTestHarness.h"

GT_TEST(start_coin_pair_fires_once_when_both_go_down_within_the_window)
{
	GTArcade::FStartCoinCombo C;
	GT_CHECK(!C.Update(0.016, true, false));
	GT_CHECK(!C.Update(0.10, true, false));
	GT_CHECK(C.Update(0.10, true, true));        // coin 0.2 s after start: inside 0.3 s
	GT_CHECK(!C.Update(0.016, true, true));      // held: no second fire
	GT_CHECK(!C.Update(2.0, true, true));
	GT_CHECK(!C.Update(0.016, false, false));    // both released
	GT_CHECK(!C.Update(0.016, false, true));
	GT_CHECK(C.Update(0.05, true, true));        // coin first, start 0.05 s later: fires again
}

GT_TEST(start_coin_pair_ignores_a_slow_or_one_sided_press)
{
	GTArcade::FStartCoinCombo C;
	GT_CHECK(!C.Update(0.016, true, false));
	GT_CHECK(!C.Update(0.5, true, false));       // start held half a second
	GT_CHECK(!C.Update(0.016, true, true));      // then coin: too slow, not a combo
	GT_CHECK(!C.Update(0.5, true, true));        // and it stays not a combo while both stay down
	GT_CHECK(!C.Update(0.016, false, false));
	GT_CHECK(!C.Update(1.0, false, true));       // a coin alone never does anything
	C.Reset();
	GT_CHECK(C.Update(0.0, true, true));         // pressed in the same frame
}

GT_TEST(start_coin_pair_is_per_side_and_never_confirms)
{
	using namespace GTArcade;
	FGTRawInput Raw;
	Raw.bArcadeProfile = true;
	Raw.Set(SideControl(0, SideStart), true);
	Raw.Set(SideControl(1, SideCoin), true);     // P1 start with P2 coin: not a pair
	GT_CHECK(!StartCoinDown(Raw, 0) && !StartCoinDown(Raw, 1));
	FGTRawInput Scratch;
	const FGTRawInput& Folded = FoldForFlow(Raw, -1, false, Scratch);
	GT_CHECK(!Folded.bAnyStartKeyDown && !Folded.IsDown(EGTControl::KeyEnter) && !Folded.IsDown(EGTControl::PadA));
	FGTRawInput Pair;
	Pair.bArcadeProfile = true;
	Pair.Set(SideControl(0, SideStart), true);
	Pair.Set(SideControl(0, SideCoin), true);
	GT_CHECK(StartCoinDown(Pair, 0) && !StartCoinDown(Pair, 1));
	FGTRawInput Scratch2;
	const FGTRawInput& F2 = FoldForFlow(Pair, -1, false, Scratch2);
	GT_CHECK(!F2.bAnyStartKeyDown && !F2.IsDown(EGTControl::KeyEnter));      // the pair is the shortcut only: it does not also start or confirm
}

GT_TEST(player_settings_cannot_install_but_staff_settings_can)
{
	using namespace GTArcade;
	FSettingsController S;
	FUpdateState U;
	U.bValid = true; U.bUpdateAvailable = true;
	S.SetState(U);
	S.Open(true);
	GT_CHECK(S.InstallEnabled() && S.MakeView().bStaff && S.MakeView().bOpenAny);
	S.Close();
	S.Open(false);                                // a player: START+COIN or the SETTINGS item
	GT_CHECK(!S.InstallEnabled() && !S.MakeView().bStaff && S.MakeView().bActive);
	S.Cursor = FSettingsController::RowInstall;
	GT_CHECK(S.Input(0, 0, true, false) == FSettingsController::EResult::None);   // A on INSTALL does nothing for a player
	S.Cursor = FSettingsController::RowCheck;
	GT_CHECK(S.Input(0, 0, true, false) == FSettingsController::EResult::SendCheck);   // checking is harmless
	GT_CHECK(S.Input(0, 0, false, true) == FSettingsController::EResult::Close);       // B closes
	S.Open();
	GT_CHECK(S.bStaff);                           // the default (the hidden combo) is staff
}
