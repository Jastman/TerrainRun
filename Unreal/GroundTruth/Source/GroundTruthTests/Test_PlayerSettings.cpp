// Player settings (Flow/GTPlayerSettings.h) and how the input mapper uses them: classic inverted pitch by default, the menu rows, the saved text form.
#include <string>

#include "Flow/GTInputLayer.h"
#include "Flow/GTInputScript.h"
#include "Flow/GTPlayerSettings.h"
#include "GTTestHarness.h"

GT_TEST(settings_default_is_classic_inverted_pitch_and_a_sane_everything_else)
{
	const FGTPlayerSettings D;
	GT_CHECK(D.bInvertPitch);                      // stick up pitches the nose down, pull back climbs
	GT_CHECK(!D.bInvertKeyPitch && !D.bInvertLookY && !D.bStartInCockpit);
	GT_CHECK_NEAR(D.StickDeadZone, 0.12, 1e-9);
	GT_CHECK_NEAR(D.StickResponse, 1.5, 1e-9);
	GT_CHECK_NEAR(D.MasterVolume, 1.0, 1e-9);

	// The live pitch the mapper makes from a full stick: up dives, down climbs (fixed wing only).
	FGTFlightInputMapper M;
	M.bInvertPitch = D.bInvertPitch;
	FGTRawInput Up; Up.LeftY = 1.0f;
	FGTRawInput Down; Down.LeftY = -1.0f;
	GT_CHECK(M.Update(Up, true, 0.016).Climb < -0.99);
	GT_CHECK(M.Update(Down, true, 0.016).Climb > 0.99);
	GT_CHECK(M.Update(Up, false, 0.016).Forward > 0.99);   // a multirotor still goes forward with stick up
}

GT_TEST(settings_keyboard_look_dead_zone_and_response_reach_the_pilot_input)
{
	using C = EGTControl;
	// Keyboard pitch: W climbs until the keyboard row is inverted, then it dives; the gamepad row does not touch it.
	FGTFlightInputMapper K;
	FGTRawInput W; W.Set(C::KeyW, true);
	FGTPilotInput In;
	for (int I = 0; I < 30; ++I) { In = K.Update(W, true, 0.05); }
	GT_CHECK_NEAR(In.Climb, 1.0, 1e-9);
	FGTFlightInputMapper KI;
	KI.bInvertKeyPitch = true;
	for (int I = 0; I < 30; ++I) { In = KI.Update(W, true, 0.05); }
	GT_CHECK_NEAR(In.Climb, -1.0, 1e-9);

	// Look stick Y.
	FGTFlightInputMapper L;
	FGTRawInput Look; Look.RightY = 1.0f;
	GT_CHECK(L.Update(Look, true, 0.016).LookY > 0.99);
	L.bInvertLookY = true;
	GT_CHECK(L.Update(Look, true, 0.016).LookY < -0.99);

	// Dead zone: a stick at 0.2 does nothing with a 0.25 dead zone and does move at 0.05.
	FGTFlightInputMapper Z;
	FGTRawInput Small; Small.LeftX = 0.2f;
	Z.DeadZone = 0.25;
	GT_CHECK_NEAR(Z.Update(Small, true, 0.016).Right, 0.0, 1e-9);
	Z.DeadZone = 0.05;
	GT_CHECK(Z.Update(Small, true, 0.016).Right > 0.05);

	// Response: linear gives more at half stick than the soft curve; full stick is 1 in both.
	FGTFlightInputMapper Lin, Soft;
	Lin.Expo = 1.0; Soft.Expo = 2.0;
	FGTRawInput Half; Half.LeftX = 0.5f;
	GT_CHECK(Lin.Update(Half, true, 0.016).Right > Soft.Update(Half, true, 0.016).Right + 0.1);
	FGTRawInput Full; Full.LeftX = 1.0f;
	GT_CHECK_NEAR(Lin.Update(Full, true, 0.016).Right, 1.0, 1e-9);
	GT_CHECK_NEAR(Soft.Update(Full, true, 0.016).Right, 1.0, 1e-9);
}

GT_TEST(settings_menu_rows_adjust_clamp_and_reset)
{
	FGTPlayerSettings S;
	GT_CHECK(GTSettingsAdjust(S, static_cast<int>(EGTSettingRow::PitchStick), 0) && !S.bInvertPitch);   // confirm flips a switch
	GT_CHECK(GTSettingsAdjust(S, static_cast<int>(EGTSettingRow::PitchStick), 1) && S.bInvertPitch);    // so does left or right
	GT_CHECK(GTSettingsRowValue(S, static_cast<int>(EGTSettingRow::PitchStick)).find("INVERTED") == 0);

	const int Master = static_cast<int>(EGTSettingRow::Master);
	GT_CHECK(!GTSettingsAdjust(S, Master, 0));                      // confirm on a slider changes nothing
	GT_CHECK(!GTSettingsAdjust(S, Master, 1) && S.MasterVolume == 1.0);   // already at the top
	for (int I = 0; I < 30; ++I) { GTSettingsAdjust(S, Master, -1); }
	GT_CHECK_NEAR(S.MasterVolume, 0.0, 1e-9);                       // clamps at zero, never negative
	GT_CHECK(GTSettingsRowValue(S, Master) == "0%");

	const int Dead = static_cast<int>(EGTSettingRow::DeadZone);
	for (int I = 0; I < 40; ++I) { GTSettingsAdjust(S, Dead, 1); }
	GT_CHECK_NEAR(S.StickDeadZone, FGTPlayerSettings::kMaxDeadZone, 1e-9);
	for (int I = 0; I < 40; ++I) { GTSettingsAdjust(S, Dead, -1); }
	GT_CHECK_NEAR(S.StickDeadZone, FGTPlayerSettings::kMinDeadZone, 1e-9);

	GT_CHECK(GTSettingsRowIsAction(static_cast<int>(EGTSettingRow::Reset)));
	GT_CHECK(!GTSettingsAdjust(S, static_cast<int>(EGTSettingRow::Reset), 1));   // a side arrow never resets
	GT_CHECK(GTSettingsAdjust(S, static_cast<int>(EGTSettingRow::Reset), 0));
	GT_CHECK(S == FGTPlayerSettings());
	GT_CHECK(GTSettingsRowCount == 11);   // Quit is a button at the top of the menu ("QUIT [ESC]"), not a row
	for (int Row = 0; Row < GTSettingsRowCount; ++Row) { GT_CHECK(std::string(GTSettingsRowLabel(Row)).size() > 0 && GTSettingsRowValue(S, Row).size() > 0); }
}

GT_TEST(settings_text_form_round_trips_and_survives_damage)
{
	FGTPlayerSettings S;
	S.bInvertPitch = false; S.bInvertKeyPitch = true; S.bInvertLookY = true; S.bStartInCockpit = true;
	S.StickDeadZone = 0.2; S.StickResponse = 1.2; S.MasterVolume = 0.5; S.MusicVolume = 0.25; S.SfxVolume = 0.75;
	GT_CHECK(GTPlayerSettingsParse(GTPlayerSettingsSerialize(S)) == S);

	GT_CHECK(GTPlayerSettingsParse("") == FGTPlayerSettings());                           // no file: the defaults (inverted pitch)
	const FGTPlayerSettings Damaged = GTPlayerSettingsParse("garbage\ninvert_pitch=0\r\nstick_dead_zone=9\nmaster_volume=nan\nunknown_key=1\nsfx_volume=-3\n");
	GT_CHECK(!Damaged.bInvertPitch);
	GT_CHECK_NEAR(Damaged.StickDeadZone, FGTPlayerSettings::kMaxDeadZone, 1e-9);          // out of range: clamped
	GT_CHECK_NEAR(Damaged.SfxVolume, 0.0, 1e-9);
	GT_CHECK_NEAR(Damaged.MasterVolume, 1.0, 1e-9);                                       // not a number: ignored, default kept
}

GT_TEST(settings_tab_and_start_alone_raise_the_open_request_through_the_script_overlay)
{
	using C = EGTControl;
	FGTFlowInputMapper M;
	FGTRawInput Tab; Tab.Set(C::KeyTab, true);
	M.Update(FGTRawInput());
	GT_CHECK(M.Update(Tab).bOpenSettings);
	GT_CHECK(!M.Update(Tab).bOpenSettings);                 // held: an edge, once
	FGTRawInput Start; Start.Set(C::PadStart, true);
	M.Update(FGTRawInput());
	GT_CHECK(M.Update(Start).bOpenSettings);
	FGTRawInput Chord = Start; Chord.Set(C::PadBack, true);
	FGTFlowInputMapper M2;
	M2.Update(FGTRawInput());
	GT_CHECK(!M2.Update(Chord).bOpenSettings);              // the staff chord never opens it

	// The same through the scripted pilot: Tab 0.5 s into the Wall.
	FGTInputScript Script;
	std::string Error;
	GT_CHECK(Script.Parse("Wall 0.5 KeyTab\nWall 3 quit\n", Error));
	FGTFlowInputMapper M3;
	bool bOpened = false;
	for (double T = 0.0; T < 1.2; T += 0.016)
	{
		Script.Advance(EGTFlowState::Wall, 1, T, T);
		FGTRawInput Raw;
		Script.Overlay(Raw);
		if (M3.Update(Raw).bOpenSettings) { bOpened = true; }
	}
	GT_CHECK(bOpened);
}
