#pragma once

// TERRAIN RUN ARCADE: the three play modes of the mode screen that follows the Wall (Jake, 2026-12-07: "choose mode ... 3 clear modes to choose from with big
// buttons: Single Player / Versus Battle / Free Fly"). Plain C++ and header-only (no Unreal types), so the flow controller, the UI and the tests share one table.
//
// The mode screen is a STAGE of the Choose state (Flow/GTFlowController.h, FGTFlowConfig::bModeSelect), not a new state: Wall -> Choose (mode cards) -> Choose
// (mission list) -> Brief. Back steps one stage at a time. Only the arcade branch turns it on; the booth loop is untouched.
//
// A mode whose bAvailable is false is drawn dimmed with COMING SOON and a press on it only shakes the card. Versus Battle waits for the 2P split screen (ARCADE.md
// Task 6): flip its flag in this table when it lands, nothing else needs to change. Until then FGTFlowConfig::bVersusPreview (-GTArcadeVersusPreview) opens its path for a
// preview: cards -> mission list -> Brief -> flight, with two players in the snapshot's session, both on the mission's aircraft.
// Free Fly is built (Arcade/GTArcadeFreeFly.h): the globe with the preset places, the aircraft select, then a flight at the chosen place. It is one pilot for now.

#include <cstdint>

enum class EGTPlayMode : uint8_t
{
	SinglePlayer = 0,
	VersusBattle = 1,
	FreeFly = 2
};

namespace GTArcade
{
	/** The arcade build shows the mode screen. (The director copies this into FGTFlowConfig::bModeSelect; the booth never does.) */
	inline constexpr bool kModeSelect = true;
	inline constexpr int kModeCount = 3;

	struct FModeInfo
	{
		EGTPlayMode Mode;
		const char* Name;          // the big coloured name on the card
		const char* Description;   // two or three short sentences
		const char* Pilots;        // "1 PILOT", "2 PILOTS", "1 OR 2 PILOTS"
		bool bAvailable;           // false: COMING SOON, the card only shakes
	};

	inline const FModeInfo& ModeInfo(int Index)
	{
		static const FModeInfo Table[kModeCount] = {
			{EGTPlayMode::SinglePlayer, "SINGLE PLAYER", 				"Fly a real-world canyon run on your own. Thread the gates, beat the clock and post your initials.", "1 PILOT", true},
			{EGTPlayMode::VersusBattle, "VERSUS BATTLE", 				"Two pilots, one split screen. Same course, same clock. The higher score takes the round.", "2 PILOTS", false},
			{EGTPlayMode::FreeFly, "FREE FLY", 				"Pick an aircraft and roam the planet at your own pace. Nothing to score, nowhere to be.", "1 PILOT", true},
		};
		return Table[Index < 0 ? 0 : (Index >= kModeCount ? kModeCount - 1 : Index)];
	}

	inline bool ModeAvailable(int Index) { return Index >= 0 && Index < kModeCount && ModeInfo(Index).bAvailable; }

	/** One card left (Delta -1) or right (+1); wraps at both ends, so the stick never dead-ends on a card. */
	inline int StepMode(int Current, int Delta)
	{
		const int N = kModeCount;
		const int Base = (Current < 0 || Current >= N) ? 0 : Current;
		const int Step = Delta > 0 ? 1 : (Delta < 0 ? N - 1 : 0);
		return (Base + Step) % N;
	}

	/** The cards' layout in design pixels. Fixed: every card has the same size and the text in it never changes size or position, whichever card is highlighted (Jake, 2026-12-07:
	 *  text that moves or resizes with the highlight is cheap). The highlight is an amber border, glow and corner brackets, and the others dim. */
	inline constexpr float kCardWidth = 520.0f, kCardHeight = 640.0f, kCardGap = 40.0f;
	/** The picture at the top of each card (inset 14 px on every side): its height; the width is kCardWidth - 28. The art files are made to this shape (about 1.54 : 1). */
	inline constexpr float kArtHeight = 320.0f;
}
