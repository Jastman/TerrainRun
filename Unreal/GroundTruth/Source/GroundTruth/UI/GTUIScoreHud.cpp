#include "UI/GTUIScreenKit.h"

// The live score on the Fly HUD (2026-12-02, Jake: "for all missions we don't show any indication anywhere of your current points score, how you're getting
// points (+xxxx when you go through a gate), and the combo bonus is nearly hidden in the upper right. Make it clearer and more celebratory when you get
// points or combos, and note when you lose points or streaks for things like missing a gate").
//
//   score panel   the middle of the top strip (UI/GTUILogic.cpp ScorePanelRect, between the clock and the gate count), on every mission: the BANKED score in the
//                 biggest numerals on screen, counting up (and down) as it changes, the streak in the header, and the combo as a filled chip ("COMBO X2.5", tier
//                 coloured, beating) under the number.
//   point deltas  (2026-12-02 round 2, Jake: "show points being added/removed as you gain/lose them, fades after 1 second") a gate pass floats "+1,125" under the
//                 score panel, a missed gate or a lost combo floats "GATE MISSED" / "COMBO LOST" in red; each is gone one second after it began (kScoreDeltaSeconds).
//                 They replace the big springy pops over the middle of the view, so the aircraft's surroundings stay clear.
// The radar lines ("CLOSE +150/S", "SEEN -1,000/S") are no longer drawn: the radar is not part of the game (the logic functions stay, gated by GTRadarRules()).
// Everything is a function of the snapshot's Live fields (ScorePoints, ScorePops, GateStreak, GateMultiplier ...) and the animation clock, nothing is stored here.
// ScorePoints is what the run has banked so far; the relay, time and hidden bonuses are added at the finish (Scoring/GTScoring.cpp).

namespace
{
	GTUI::FRgba GTScoreMix(const GTUI::FRgba& A, const GTUI::FRgba& B, float T)
	{
		return GTUI::FRgba{ A.R + (B.R - A.R) * T, A.G + (B.G - A.G) * T, A.B + (B.B - A.B) * T, A.A + (B.A - A.A) * T };
	}

	/** Combo colour by streak: amber, gold from three in a row, white-hot from five (the same steps as the gate rings, GTCue::StreakTier). */
	GTUI::FRgba GTScoreTierColour(int Streak)
	{
		const int Tier = GTCue::StreakTier(Streak);
		return Tier >= 3 ? GTUI::White : (Tier == 2 ? GTUI::Hex(0xFFD27A) : GTUI::Amber);
	}
}

void FGTUIScreenKit::DrawScorePanel()
{
	using namespace GTUI;
	const FGTLiveFlight& L = S.Live;
	const FPanelRect R = ScorePanelRect();
	const float Left = R.X + 16.0f;
	const float Mid = R.X + 0.5f * R.W;

	// How fresh the last gate and the last loss are (the pops come newest first): they drive the flash and the number's bump.
	float PassFlash = 0.0f;
	float LossFlash = 0.0f;
	for (const FGTScorePop& Pop : L.ScorePops)
	{
		const float Age = static_cast<float>(Pop.AgeSeconds);
		if (Pop.Kind == EGTScorePopKind::GatePass) { PassFlash = FMath::Max(PassFlash, Clamp01(1.0f - Age / 0.7f)); }
		else { LossFlash = FMath::Max(LossFlash, Clamp01(1.0f - Age / 0.9f)); }
	}

	const FRgba Tier = GTScoreTierColour(L.GateStreak);
	const bool bCombo = L.bGates && L.GateStreak >= 1;
	const float Beat = 0.75f + 0.25f * Pulse(A.TimeSeconds, 0.9f);
	const bool bSeenNow = !SeenPenaltyText(L).empty();   // radar rules only: the number turns red while the penalty runs

	// The panel: its edge lights up in the combo colour, flashes on every gate and goes red on a loss.
	FRgba EdgeColour = Tier;
	float EdgeWidth = 1.0f;
	bool bEdge = false;
	if (LossFlash > 0.05f) { EdgeColour = Red; EdgeWidth = 2.0f + 3.0f * LossFlash; bEdge = true; }
	else if (PassFlash > 0.02f) { EdgeWidth = 2.0f + 4.0f * PassFlash; bEdge = true; }
	else if (bCombo) { EdgeWidth = 2.0f; bEdge = true; }
	P.Glass(FVector2f(R.X, R.Y), FVector2f(R.W, R.H), LossFlash > 0.3f, bEdge ? &EdgeColour : nullptr, EdgeWidth);

	// Header: SCORE on the left, the streak on the right.
	P.Label(TEXT("Score"), FVector2f(Left, R.Y + 12.0f));
	if (bCombo)
	{
		P.Text(U(ComboStreakText(L)), EGTUIFont::Mono, kMinTextPx, FVector2f(R.X + R.W - 16.0f, R.Y + 14.0f), WithAlpha(Tier, Beat), EGTUIAlign::Right, 0.04f);
	}

	// The banked score, the biggest numerals on screen. It counts toward the real figure, bumps on a gate (and takes the combo colour), and turns red on a loss.
	const int Shown = FMath::Max(0, FMath::RoundToInt(A.ScoreShown));
	const FString Number = U(LiveScoreText(Shown));
	float NumPx = 96.0f;
	const float MaxW = R.W - 32.0f;
	const float NumW = P.MeasureText(Number, EGTUIFont::Display, NumPx).X;
	if (NumW > MaxW) { NumPx *= MaxW / NumW; }
	const float Bump = 1.0f + 0.14f * PassFlash;
	FRgba NumColour = GTScoreMix(White, Tier, PassFlash);
	if (bSeenNow) { NumColour = GTScoreMix(NumColour, Red, 0.35f + 0.25f * Pulse(A.TimeSeconds, 0.5f)); }
	NumColour = GTScoreMix(NumColour, Red, LossFlash);
	P.Text(Number, EGTUIFont::Display, NumPx * Bump, FVector2f(Mid, R.Y + 28.0f - 0.5f * NumPx * (Bump - 1.0f)), NumColour, EGTUIAlign::Center, 0.0f, true);

	// The combo: a filled chip in the combo colour that beats while it runs, centred under the number; a dim outline when there is none (so the player knows it exists).
	if (L.bGates)
	{
		constexpr float CapPx = 26.0f;
		constexpr float ChipH = 34.0f;
		const float RowY = R.Y + 138.0f;
		const FString Combo = bCombo ? U(ComboText(L)) : FString(TEXT("NO COMBO"));
		const FVector2f ComboSize = P.MeasureText(Combo, EGTUIFont::Mono, CapPx, 0.04f);
		const float ChipW = ComboSize.X + 28.0f;
		const float ChipX = Mid - 0.5f * ChipW;
		if (bCombo)
		{
			P.RoundRect(FVector2f(ChipX, RowY), FVector2f(ChipW, ChipH), 8.0f, WithAlpha(Tier, Clamp01(0.78f * Beat + 0.35f * PassFlash)), WithAlpha(White, 0.55f), 1.5f);
			P.Text(Combo, EGTUIFont::Mono, CapPx, FVector2f(Mid, RowY + 0.5f * (ChipH - ComboSize.Y)), Hex(0x10161C), EGTUIAlign::Center, 0.04f);
		}
		else
		{
			const FRgba Dim = GTScoreMix(WithAlpha(White, 0.40f), Red, LossFlash);
			P.RoundRect(FVector2f(ChipX, RowY), FVector2f(ChipW, ChipH), 8.0f, WithAlpha(White, 0.04f), WithAlpha(Dim, 0.60f), 1.5f);
			P.Text(Combo, EGTUIFont::Mono, CapPx, FVector2f(Mid, RowY + 0.5f * (ChipH - ComboSize.Y)), Dim, EGTUIAlign::Center, 0.04f);
		}
	}
}

void FGTUIScreenKit::DrawScorePops()
{
	using namespace GTUI;
	const FGTLiveFlight& L = S.Live;
	if (!L.bClockRunning || L.bCrashed || L.ScorePops.empty()) { return; }
	P.ClearGroup();

	// Under the score panel, centred on it (the finale stand-by plate that used to sit here was removed 2026-12-02).
	const FPanelRect Score = ScorePanelRect();
	const float TopY = Score.Y + Score.H + 8.0f;
	const float Cx = Score.X + 0.5f * Score.W;
	constexpr float SlotStep = 58.0f;

	int32 Slot = 0;
	for (const FGTScorePop& Pop : L.ScorePops)   // newest first
	{
		if (Slot >= 2) { break; }
		const float Alpha = ScoreDeltaAlpha(Pop.AgeSeconds);
		if (Alpha < 0.01f) { continue; }   // gone after kScoreDeltaSeconds
		const bool bLoss = ScoreDeltaIsLoss(Pop);
		const FString Words = U(ScorePopText(Pop).Title);   // "+1,125", "GATE MISSED", "COMBO LOST"
		const FRgba Ink = bLoss ? Red : Cyan;
		const float Y = TopY + SlotStep * static_cast<float>(Slot) + ScoreDeltaDrift(Pop.AgeSeconds);
		const FRgba Shadow = WithAlpha(Hex(0x070B10), 0.60f * Alpha);
		if (bLoss)
		{
			P.Text(Words, EGTUIFont::Mono, 30.0f, FVector2f(Cx, Y + 8.0f + 3.0f), Shadow, EGTUIAlign::Center, 0.08f, true);
			P.Text(Words, EGTUIFont::Mono, 30.0f, FVector2f(Cx, Y + 8.0f), WithAlpha(Ink, Alpha), EGTUIAlign::Center, 0.08f, true);
		}
		else
		{
			P.Text(Words, EGTUIFont::Display, 56.0f, FVector2f(Cx, Y + 4.0f), Shadow, EGTUIAlign::Center, 0.0f, true);
			P.Text(Words, EGTUIFont::Display, 56.0f, FVector2f(Cx, Y), WithAlpha(Ink, Alpha), EGTUIAlign::Center, 0.0f, true);
		}
		++Slot;
	}
}
