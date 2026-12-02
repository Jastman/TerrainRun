#include "UI/GTUIScreenKit.h"

// The live score on the Fly HUD (2026-12-02, Jake: "for all missions we don't show any indication anywhere of your current points score, how you're getting
// points (+xxxx when you go through a gate), and the combo bonus is nearly hidden in the upper right. Make it clearer and more celebratory when you get
// points or combos, and note when you lose points or streaks for things like missing a gate").
//
//   score panel   top left, between the objective and the clock, on every mission: the BANKED score in big digits that count up (and down) as it changes, the
//                 combo as a filled chip ("COMBO X2.5", tier coloured, beating), the streak in the header, and one line for what is paying or costing right now
//                 ("CLOSE +150/S" in cyan while close-and-hidden pays, "SEEN -1,000/S" in red while the radar sees the aircraft).
//   score pops    the middle of the view, above the aircraft: a gate pass springs up "+1,125" with a ring burst (and sparks on a bullseye or a long combo) and the
//                 combo line under it; a missed gate or a lost combo shakes in red ("GATE MISSED / COMBO X2.5 LOST", "COMBO LOST / SEEN BY RADAR").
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
	const float Left = R.X + 24.0f;

	// How fresh the last gate and the last loss are (the pops come newest first): they drive the flash, the number's bump and the header delta.
	float PassFlash = 0.0f;
	float LossFlash = 0.0f;
	float DeltaAge = 99.0f;
	int DeltaPoints = 0;
	for (const FGTScorePop& Pop : L.ScorePops)
	{
		const float Age = static_cast<float>(Pop.AgeSeconds);
		if (Pop.Kind == EGTScorePopKind::GatePass)
		{
			PassFlash = FMath::Max(PassFlash, Clamp01(1.0f - Age / 0.7f));
			if (Age < DeltaAge) { DeltaAge = Age; DeltaPoints = Pop.Points; }
		}
		else { LossFlash = FMath::Max(LossFlash, Clamp01(1.0f - Age / 0.9f)); }
	}

	const FRgba Tier = GTScoreTierColour(L.GateStreak);
	const bool bCombo = L.bGates && L.GateStreak >= 1;
	const float Beat = 0.75f + 0.25f * Pulse(A.TimeSeconds, 0.9f);
	const std::string SeenText = SeenPenaltyText(L);
	const std::string CloseText = CloseHiddenText(L);

	// The panel: its edge lights up in the combo colour, flashes on every gate and goes red on a loss.
	FRgba EdgeColour = Tier;
	float EdgeWidth = 1.0f;
	bool bEdge = false;
	if (LossFlash > 0.05f) { EdgeColour = Red; EdgeWidth = 2.0f + 3.0f * LossFlash; bEdge = true; }
	else if (PassFlash > 0.02f) { EdgeWidth = 2.0f + 4.0f * PassFlash; bEdge = true; }
	else if (bCombo) { EdgeWidth = 2.0f; bEdge = true; }
	P.Glass(FVector2f(R.X, R.Y), FVector2f(R.W, R.H), LossFlash > 0.3f, bEdge ? &EdgeColour : nullptr, EdgeWidth);

	// Header: SCORE on the left; on the right the points a gate just paid (rising and fading), else the streak.
	P.Label(TEXT("Score"), FVector2f(Left, R.Y + 16.0f));
	if (DeltaPoints > 0 && DeltaAge < 1.3f)
	{
		const float T = Clamp01(DeltaAge / 1.3f);
		P.Text(U("+" + FormatCount(DeltaPoints)), EGTUIFont::Mono, 28.0f, FVector2f(R.X + R.W - 24.0f, R.Y + 12.0f - 10.0f * EaseOutCubic(T)),
			WithAlpha(Tier, 1.0f - T * T), EGTUIAlign::Right, 0.04f);
	}
	else if (bCombo)
	{
		P.Text(U(ComboStreakText(L)), EGTUIFont::Mono, kMinTextPx, FVector2f(R.X + R.W - 24.0f, R.Y + 18.0f), WithAlpha(Tier, Beat), EGTUIAlign::Right, 0.04f);
	}

	// The banked score, big. It counts toward the real figure, bumps on a gate (and takes the combo colour), and turns red on a loss or while seen.
	const int Shown = FMath::Max(0, FMath::RoundToInt(A.ScoreShown));
	const FString Number = U(LiveScoreText(Shown));
	float NumPx = 76.0f;
	const float MaxW = R.W - 48.0f;
	const float NumW = P.MeasureText(Number, EGTUIFont::Display, NumPx).X;
	if (NumW > MaxW) { NumPx *= MaxW / NumW; }
	const float Bump = 1.0f + 0.14f * PassFlash;
	FRgba NumColour = GTScoreMix(White, Tier, PassFlash);
	if (!SeenText.empty()) { NumColour = GTScoreMix(NumColour, Red, 0.35f + 0.25f * Pulse(A.TimeSeconds, 0.5f)); }
	NumColour = GTScoreMix(NumColour, Red, LossFlash);
	P.Text(Number, EGTUIFont::Display, NumPx * Bump, FVector2f(Left, R.Y + 36.0f - 0.5f * NumPx * (Bump - 1.0f)), NumColour, EGTUIAlign::Left, 0.0f, true);

	// The combo: a filled chip in the combo colour that beats while it runs; a dim outline when there is none (so the player knows it exists).
	float RowY = R.Y + 126.0f;
	if (L.bGates)
	{
		constexpr float CapPx = 28.0f;
		constexpr float ChipH = 34.0f;
		const FString Combo = bCombo ? U(ComboText(L)) : FString(TEXT("NO COMBO"));
		const FVector2f ComboSize = P.MeasureText(Combo, EGTUIFont::Mono, CapPx, 0.04f);
		const float ChipW = ComboSize.X + 28.0f;
		if (bCombo)
		{
			P.RoundRect(FVector2f(Left, RowY), FVector2f(ChipW, ChipH), 8.0f, WithAlpha(Tier, Clamp01(0.78f * Beat + 0.35f * PassFlash)), WithAlpha(White, 0.55f), 1.5f);
			P.Text(Combo, EGTUIFont::Mono, CapPx, FVector2f(Left + 0.5f * ChipW, RowY + 0.5f * (ChipH - ComboSize.Y)), Hex(0x10161C), EGTUIAlign::Center, 0.04f);
		}
		else
		{
			const FRgba Dim = GTScoreMix(WithAlpha(White, 0.40f), Red, LossFlash);
			P.RoundRect(FVector2f(Left, RowY), FVector2f(ChipW, ChipH), 8.0f, WithAlpha(White, 0.04f), WithAlpha(Dim, 0.60f), 1.5f);
			P.Text(Combo, EGTUIFont::Mono, CapPx, FVector2f(Left + 0.5f * ChipW, RowY + 0.5f * (ChipH - ComboSize.Y)), Dim, EGTUIAlign::Center, 0.04f);
		}
		RowY += ChipH + 6.0f;
	}

	// What is paying or costing right now: the radar penalty (red) outranks close-and-hidden (cyan).
	const bool bSeenNow = !SeenText.empty();
	if (bSeenNow || !CloseText.empty())
	{
		const FRgba Ink = bSeenNow ? Red : Cyan;
		const float Alpha = bSeenNow ? 0.72f + 0.28f * Pulse(A.TimeSeconds, 0.5f) : 0.90f;
		P.Dot(FVector2f(Left + 6.0f, RowY + 14.0f), 6.0f, WithAlpha(Ink, Alpha));
		P.Text(U(bSeenNow ? SeenText : CloseText), EGTUIFont::Mono, 24.0f, FVector2f(Left + 20.0f, RowY + 1.0f), WithAlpha(Ink, Alpha), EGTUIAlign::Left, 0.04f);
	}
}

void FGTUIScreenKit::DrawScorePops()
{
	using namespace GTUI;
	const FGTLiveFlight& L = S.Live;
	if (!L.bClockRunning || L.bCrashed || L.ScorePops.empty()) { return; }
	P.ClearGroup();

	constexpr float TopY = 372.0f;      // the newest pop's title (the middle of the view, aircraft at 540, stays clear below it)
	constexpr float RiseStep = 66.0f;   // each older pop sits this far higher, smaller and dimmer
	const float Cx = 0.5f * kDesignWidth;

	int32 Slot = 0;
	for (const FGTScorePop& Pop : L.ScorePops)   // newest first
	{
		if (Slot >= 3) { break; }
		const float Age = static_cast<float>(Pop.AgeSeconds);
		const float Alpha = ScorePopAlpha(Pop);
		if (Alpha < 0.01f) { ++Slot; continue; }
		const bool bPass = Pop.Kind == EGTScorePopKind::GatePass;
		const bool bNewest = Slot == 0;
		const FRgba Main = bPass ? GTScoreTierColour(Pop.Streak) : Red;
		const FScorePopText PopWords = ScorePopText(Pop);

		if (bNewest)
		{
			const float Scale = ScorePopScale(Pop.AgeSeconds);
			const float TitlePx = (bPass ? 92.0f : 74.0f) * Scale;
			const float TitleY = TopY;
			// A loss shakes for a moment.
			const float Shake = !bPass && Age < 0.45f ? FMath::Sin(Age * 70.0f) * 14.0f * (1.0f - Age / 0.45f) : 0.0f;
			const FVector2f Centre(Cx + Shake, TitleY);

			// A soft band behind the text, in the pop's colour (wider and brighter for a long combo).
			const int32 StreakTier = bPass ? GTCue::StreakTier(Pop.Streak) : 0;
			const float BandW = 760.0f + 120.0f * static_cast<float>(StreakTier);
			const float BandA = (bPass ? 0.16f + 0.05f * static_cast<float>(StreakTier) : 0.22f) * Alpha;
			const float BandY = TitleY - 14.0f;
			const float BandH = 168.0f;
			P.Gradient(FVector2f(Cx - 0.5f * BandW, BandY), FVector2f(0.5f * BandW, BandH), WithAlpha(Main, 0.0f), WithAlpha(Main, BandA), false);
			P.Gradient(FVector2f(Cx, BandY), FVector2f(0.5f * BandW, BandH), WithAlpha(Main, BandA), WithAlpha(Main, 0.0f), false);

			if (bPass)
			{
				// Ring burst from the text, and sparks on a bullseye or from three in a row.
				const FVector2f Origin(Cx, TitleY + 56.0f);
				if (Age < 0.55f)
				{
					const float T = Age / 0.55f;
					P.Circle(Origin, 70.0f + 430.0f * EaseOutCubic(T), WithAlpha(Main, 0.85f * (1.0f - T)), 6.0f - 4.0f * T, 64);
				}
				if (Pop.bBullseye && Age > 0.08f && Age < 0.63f)
				{
					const float T = (Age - 0.08f) / 0.55f;
					P.Circle(Origin, 40.0f + 340.0f * EaseOutCubic(T), WithAlpha(White, 0.9f * (1.0f - T)), 5.0f - 3.0f * T, 64);
				}
				if ((Pop.bBullseye || StreakTier >= 2) && Age < 0.7f)
				{
					const float T = Age / 0.7f;
					const float Ease = EaseOutCubic(T);
					for (int32 I = 0; I < 14; ++I)
					{
						const float Angle = 6.2831853f * (static_cast<float>(I) / 14.0f) + 0.21f;
						const FVector2f Dir(FMath::Cos(Angle), FMath::Sin(Angle));
						const float R0 = 110.0f + 330.0f * Ease;
						P.Line(Origin + Dir * R0, Origin + Dir * (R0 + 46.0f * (1.0f - T)), WithAlpha(I % 2 == 0 ? White : Main, 0.9f * (1.0f - T)), 4.0f);
					}
				}
			}
			else if (Age < 0.35f)
			{
				// A short red flash at the top and bottom edges.
				const float T = 1.0f - Age / 0.35f;
				P.FullBleedGradient(FVector2f(0.0f, 0.0f), FVector2f(kDesignWidth, 110.0f), WithAlpha(Red, 0.30f * T), WithAlpha(Red, 0.0f), true);
				P.FullBleedGradient(FVector2f(0.0f, kDesignHeight - 110.0f), FVector2f(kDesignWidth, 110.0f), WithAlpha(Red, 0.0f), WithAlpha(Red, 0.30f * T), true);
			}

			// The text: a dark shadow for legibility on any terrain, then the colour.
			const FString Title = U(PopWords.Title);
			P.Text(Title, EGTUIFont::Display, TitlePx, Centre + FVector2f(0.0f, 5.0f), WithAlpha(Hex(0x070B10), 0.60f * Alpha), EGTUIAlign::Center, 0.0f, true);
			P.Text(Title, EGTUIFont::Display, TitlePx, Centre, WithAlpha(bPass && Pop.bBullseye ? White : Main, Alpha), EGTUIAlign::Center, 0.0f, true);
			const FString Sub = U(PopWords.Sub);
			const float SubY = TitleY + 92.0f;
			const FVector2f SubSize = P.MeasureText(Sub, EGTUIFont::Mono, 30.0f, 0.06f);
			P.Glass(FVector2f(Cx + Shake - 0.5f * SubSize.X - 22.0f, SubY - 8.0f), FVector2f(SubSize.X + 44.0f, SubSize.Y + 16.0f), !bPass, nullptr, 1.0f);
			P.Text(Sub, EGTUIFont::Mono, 30.0f, FVector2f(Cx + Shake, SubY), WithAlpha(bPass ? Cyan : White, Alpha), EGTUIAlign::Center, 0.06f);
		}
		else
		{
			// Older pops: just the title, smaller and dimmer, rising out of the way.
			const float Y = TopY - RiseStep * static_cast<float>(Slot);
			P.Text(U(PopWords.Title), EGTUIFont::Display, 50.0f, FVector2f(Cx, Y), WithAlpha(Main, 0.65f * Alpha), EGTUIAlign::Center, 0.0f, true);
		}
		++Slot;
	}
}
