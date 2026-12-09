#pragma once

// TERRAIN RUN ARCADE: DIFFICULTY (ARCADE.md feature 7) and the finale scan's cabinet glyphs (feature 5), as pure C++ (no Unreal types), tested in GroundTruthTests/Test_ArcadeDifficulty.cpp.
//
// FIRST VERSION (2026-12-09). Easy / Normal / Hard is chosen on the Brief (the last screen before Launch) with the stick, left and right, no wrap. Normal is today's tuning exactly (scale 1).
// WIRED: the gates' radius (GTApplyGateDifficulty, applied where a mission's gates are loaded) and the finale scan's live window (GTScanWindowSeconds, applied to FGTAcqConfig).
// The board key and the ghost slot key use Word() so Easy, Normal and Hard runs never share a board.
// NOT DONE: "forgiving collision" and "no assist" (both live in the flight code), wider corridors (the radar floor is baked per mission), and per-player difficulty in 2P (the state is per player, the 2P game is not built).

#include <algorithm>
#include <array>
#include <string>
#include <vector>

#include "Flow/GTAcquisition.h"
#include "Scoring/GTGates.h"

namespace GTArcade
{
	enum class EDifficulty : int { Easy = 0, Normal = 1, Hard = 2 };
	inline constexpr int kDifficultyCount = 3;

	inline EDifficulty DifficultyFromIndex(int Index) { return static_cast<EDifficulty>(std::clamp(Index, 0, kDifficultyCount - 1)); }

	/** The word the boards and ghost slots are keyed with. */
	inline const char* Word(EDifficulty D)
	{
		switch (D) { case EDifficulty::Easy: return "easy"; case EDifficulty::Hard: return "hard"; default: return "normal"; }
	}

	/** Easy / Normal / Hard from a board word; anything else (an empty word, an unknown one) is Normal. */
	inline EDifficulty ParseWord(const std::string& W)
	{
		if (W == "easy") { return EDifficulty::Easy; }
		if (W == "hard") { return EDifficulty::Hard; }
		return EDifficulty::Normal;
	}

	/** The symbol of a level: 1, 2 or 3 lit pips out of 3 (drawn as round lamps, no text needed). */
	inline int LitPips(EDifficulty D) { return static_cast<int>(D) + 1; }

	/** The word under the pips, for the one place text is kept for a screen reader of the screenshot (the pips are the real signal). */
	inline const char* Label(EDifficulty D)
	{
		switch (D) { case EDifficulty::Easy: return "EASY"; case EDifficulty::Hard: return "HARD"; default: return "NORMAL"; }
	}

	/** One stick step (-1 left, +1 right); the ends do not wrap, so mashing the stick never flips Hard to Easy. */
	inline EDifficulty Step(EDifficulty D, int Direction)
	{
		return DifficultyFromIndex(static_cast<int>(D) + (Direction > 0 ? 1 : (Direction < 0 ? -1 : 0)));
	}

	/** The scale a level puts on a gate's radius (Normal 1). */
	inline double GateRadiusScale(EDifficulty D)
	{
		switch (D) { case EDifficulty::Easy: return 1.30; case EDifficulty::Hard: return 0.80; default: return 1.0; }
	}

	/** The scale a level puts on the scan's live window (Normal 1). */
	inline double ScanWindowScale(EDifficulty D)
	{
		switch (D) { case EDifficulty::Easy: return 1.5; case EDifficulty::Hard: return 0.65; default: return 1.0; }
	}

	inline double ScanWindowSeconds(double BaseSeconds, EDifficulty D) { return BaseSeconds > 0.0 ? BaseSeconds * ScanWindowScale(D) : 0.0; }

	/** Scales every gate's radius (they are the authored radius at Normal). Returns how many gates were changed. */
	inline size_t ApplyGateDifficulty(std::vector<FGTGate>& Gates, EDifficulty D)
	{
		const double Scale = GateRadiusScale(D);
		if (Scale == 1.0) { return 0; }
		for (FGTGate& G : Gates) { G.RadiusM *= Scale; }
		return Gates.size();
	}

	/** Each side's chosen level for the session (0 = P1, 1 = P2). Game thread only; the Wall resets both to Normal. */
	inline EDifficulty& SessionDifficulty(int Player)
	{
		static EDifficulty Chosen[2] = {EDifficulty::Normal, EDifficulty::Normal};
		return Chosen[Player == 1 ? 1 : 0];
	}
	inline void ResetSessionDifficulty() { SessionDifficulty(0) = EDifficulty::Normal; SessionDifficulty(1) = EDifficulty::Normal; }

	/** The cabinet's 8 caps in scan order, named by their number on the panel (button 1 .. 8). The scan draws each as a round cap, so the number is the glyph. The caps' real colours are unknown
	 *  until the unit is verified (GTArcadeKeyMap.h), so no colour is promised here. */
	inline std::array<std::string, GTAcqMaxPool> CabinetScanLabels() { return {"1", "2", "3", "4", "5", "6", "7", "8"}; }

	/** Puts the cabinet glyphs and the level's window on a scan config (the scan's inputs for the cabinet's side are its 8 buttons, Flow/GTInputLayer.h). */
	inline void ApplyScanConfig(FGTAcqConfig& C, double BaseWindowSeconds, EDifficulty D)
	{
		C.PadLabels = CabinetScanLabels();
		C.WindowSeconds = ScanWindowSeconds(BaseWindowSeconds, D);
	}
}
