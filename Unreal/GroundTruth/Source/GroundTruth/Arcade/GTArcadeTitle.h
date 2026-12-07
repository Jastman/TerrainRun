#pragma once

// TERRAIN RUN ARCADE: the painter side of the title lockup (Arcade/GTArcadeBrand.h has the plain, tested layout). Header-only and templated on the
// painter so it only needs Rect() and MeasureText(): the same call compiles against FGTUIPainter and the UI preview tool's stand-in.

#include "Arcade/GTArcadeBrand.h"
#include "UI/GTUITokens.h"

namespace GTArcade
{
	/** Draws the pixel-italic ARCADE wordmark with its top left at Pos. One filled rectangle per run of cells, a hard drop shadow first (down and right,
	 *  half a cell: the arcade-sign look). Returns the size drawn, shadow excluded. CellPx is the side of one pixel cell in design pixels. */
	template <class TPainter>
	FVector2f DrawWordmark(TPainter& P, FVector2f Pos, float CellPx, const GTUI::FRgba& Fill, const GTUI::FRgba& Shadow)
	{
		const FLayout L = LayoutWord(kWordmark, true);
		const float Pad = 0.6f;   // each run is a hair taller than a cell so rows never show a hairline between them at fractional scales
		const float Drop = 0.5f * CellPx;
		for (int Layer = 0; Layer < 2; ++Layer)
		{
			const GTUI::FRgba& Color = (Layer == 0) ? Shadow : Fill;
			const FVector2f Off = (Layer == 0) ? FVector2f(Drop, Drop) : FVector2f(0.0f, 0.0f);
			for (const FRun& R : L.Runs)
			{
				P.Rect(FVector2f(Pos.X + Off.X + R.X * CellPx, Pos.Y + Off.Y + R.Y * CellPx), FVector2f(R.Len * CellPx, CellPx + Pad), Color);
			}
		}
		return FVector2f(L.WidthCells * CellPx, L.HeightCells * CellPx);
	}

	/** The title lockup on the Wall and the loading screen: the big display word (already drawn by the caller at TextPos) and the ARCADE wordmark to its
	 *  right on the same line, bottom edges level. Text is the word the caller drew ("RUN"), Font and Px the slot and size it used. Returns the right edge. */
	template <class TPainter, class TFont, class TString>
	float DrawWordmarkBesideText(TPainter& P, const TString& Text, TFont Font, float Px, FVector2f TextPos)
	{
		const FVector2f Measured = P.MeasureText(Text, Font, Px, 0.0f);
		const float CellPx = Px * 0.085f;                          // 190 px display type gives a 16 px cell: the wordmark is about 0.8 of the cap height
		const float Gap = Px * 0.20f;
		const float BaselineY = TextPos.Y + Measured.Y * 0.80f;   // where the capitals of the display face end inside its line box (tuned on a render)
		const FVector2f Origin(TextPos.X + Measured.X + Gap, BaselineY - kGlyphH * CellPx);
		// A dark shadow, not a light one: a pale shadow showed through the letters' counters as a second ghost image (first render, 2026-12-07).
		const FVector2f Size = DrawWordmark(P, Origin, CellPx, GTUI::Cyan, GTUI::WithAlpha(GTUI::Night, 0.92f));
		return Origin.X + Size.X;
	}
}
