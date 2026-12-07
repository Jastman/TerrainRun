#pragma once

// TERRAIN RUN ARCADE: the painter side of the PRESS START button (Arcade/GTArcadeFlow.h has the plain, tested wording and blink). Header-only and templated on the painter, like
// GTArcadeTitle.h, so the same call compiles against FGTUIPainter and the UI preview tool's stand-in.

#include "Arcade/GTArcadeFlow.h"
#include "UI/GTUITokens.h"

namespace GTArcade
{
	/** Draws the PRESS START button: a solid amber pill with a softly pulsing white edge and the words in the mono face, blinking. Pos is the top left of the pill, or the top centre when
	 *  bCenterX. Returns the pill size. Text is the string to show (the caller makes it from kWallPrompt: FString in the game, std::string in the preview tool). */
	template <class TPainter, class TFont, class TString>
	FVector2f DrawPressStart(TPainter& P, const TString& Text, TFont Font, double TimeSeconds, FVector2f Pos, bool bCenterX, float Px = 46.0f)
	{
		using namespace GTUI;
		const float TextW = P.MeasureText(Text, Font, Px, 0.08f).X;
		const FVector2f Size(TextW + 150.0f, Px * 2.05f);
		const FVector2f Origin(bCenterX ? Pos.X - 0.5f * Size.X : Pos.X, Pos.Y);
		const float Pulse = 0.80f + 0.20f * static_cast<float>(std::sin(TimeSeconds * 3.2));
		P.RoundRect(Origin, Size, 18.0f, WithAlpha(Amber, 0.97f), WithAlpha(White, Pulse), 3.0f);
		if (PressStartTextVisible(TimeSeconds))
		{
			P.Text(Text, Font, Px, FVector2f(Origin.X + 0.5f * Size.X, Origin.Y + 0.5f * Size.Y - 0.52f * Px), Night, EGTUIAlign::Center, 0.08f);
		}
		return Size;
	}
}
