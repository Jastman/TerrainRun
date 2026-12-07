#pragma once

// TERRAIN RUN ARCADE: how the Wall asks for a visitor (ARCADE.md feature 6: attract loop -> PRESS START). Plain C++ and header-only like GTArcadeBrand.h, no Unreal types
// (the painter side is Arcade/GTArcadePressStart.h), tested in GroundTruthTests/Test_ArcadeFlow.cpp.
//
// Jake, 2026-12-07: "the wall should have the traditional Press Start instruction/button, but any button should trigger starting game". The Wall SHOWS "PRESS START"; what starts it is
// any start-eligible button (Flow/GTInputLayer.h GTIsStartButtonDown: every button and key except directions, Esc, Tab and the staff Back button) or a click. The booth (main) keeps its
// own rule, only the confirm button it shows; this file is only compiled into the arcade branch's behaviour through FGTFlowConfig::bWallAnyButtonStarts.

#include <cmath>

namespace GTArcade
{
	inline constexpr const char* kWallPrompt = "PRESS START";
	inline constexpr bool kWallAnyButtonStarts = true;

	/** Jake, 2026-12-07: "if any part of game is left running, it reverts back to the wall after 5 minutes". A visitor who walks away from the mode cards, the mission list or the Brief
	 *  (the screens that wait for a person) is returned to the Wall after this long without any input (FGTFlowConfig::IdleReturnSeconds). A flight in progress ends on its own at the hard cap
	 *  and the Debrief and Recap have their own walk-away timer, so none of them can sit longer than this either. */
	inline constexpr double kIdleReturnSeconds = 300.0;

	/** Jake, 2026-12-07: "the wall shouldn't have music background, or it fades to mute after a few minutes (so it doesn't bother people in the office). Music turns on after hitting start."
	 *  The Wall plays nothing from the first frame (0). A value above 0 would play the menu music for that many seconds after the Wall appears and then fade it to mute (the bed's own
	 *  crossfade); every other screen plays its music as before, so the music starts when the player presses Start. */
	inline constexpr double kWallMusicSeconds = 0.0;

	/** True when the audio must be silent: on the Wall once its music time is up, and for the whole idle attract demo (a flight that plays by itself while nobody is there, so neither its music
	 *  nor its engine may sound in the office). Plain, so the audio subsystem and the tests share it. */
	inline bool ShouldBeSilent(bool bOnWall, bool bAttractDemo, double WallSeconds, double WallMusicSeconds = kWallMusicSeconds)
	{
		if (bAttractDemo) { return true; }
		return bOnWall && WallSeconds >= WallMusicSeconds;
	}

	/** The classic hard blink: the words are lit for the first 62 percent of every second. The button itself stays lit. */
	inline constexpr double kBlinkPeriodSeconds = 1.0;
	inline constexpr double kBlinkOnFraction = 0.62;

	inline bool PressStartTextVisible(double TimeSeconds)
	{
		double Phase = std::fmod(TimeSeconds, kBlinkPeriodSeconds);
		if (Phase < 0.0) { Phase += kBlinkPeriodSeconds; }
		return Phase < kBlinkPeriodSeconds * kBlinkOnFraction;
	}
}
