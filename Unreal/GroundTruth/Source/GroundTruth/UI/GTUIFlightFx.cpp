#include "UI/GTUIScreenKit.h"

// Flight effects (2026-11-10, gt-flight3), kept out of GTUIScreensFlight.cpp so that file stays gt-hud's:
//   speed streaks    cheap screen-space lines that rush outward from the middle of the view, scaled by the speed fraction: nearly off at cruise (about
//                    0.09), full at the boost speed; none while slow. Pure function of the animation clock and the speed, no particles, no texture.
//   proximity warning  a compact text under the clock and a pulsing edge in the screen margins when the line along the velocity vector meets the
//                    terrain or a canyon wall inside the warning time (FGTFlightRun::GetImpactWarning; the wall is the canyon corridor, the ground the raster).
//   crash            CRASHED across the view for the beat before the Debrief.
//   speed readout    one small line under the height panel.
// The middle of the view (the aircraft) and the bottom panels stay clear: streaks start 40 percent of the way out and fade toward the edge.

namespace
{
	float GTFxHash(int32 Index, int32 Channel)
	{
		uint32 X = static_cast<uint32>(Index) * 747796405u + static_cast<uint32>(Channel) * 2891336453u + 12345u;
		X = ((X >> ((X >> 28u) + 4u)) ^ X) * 277803737u;
		X = (X >> 22u) ^ X;
		return static_cast<float>(X & 0xFFFFFFu) / 16777215.0f;
	}
}

void FGTUIScreenKit::DrawFlightFx()
{
	using namespace GTUI;
	const FGTLiveFlight& L = S.Live;
	P.ClearGroup();
	const FVector2f Centre(0.5f * kDesignWidth, 0.5f * kDesignHeight);

	// ---- speed streaks
	const float SpeedFx = Clamp01((static_cast<float>(L.SpeedFraction) - 0.45f) / 0.55f);
	if (L.bClockRunning && !L.bCrashed && SpeedFx > 0.02f)
	{
		constexpr int32 Streaks = 34;
		for (int32 I = 0; I < Streaks; ++I)
		{
			const float Angle = GTFxHash(I, 0) * 6.2831853f;
			const FVector2f Dir(FMath::Cos(Angle), FMath::Sin(Angle));
			// distance from the centre to the screen edge along this ray
			const float ToEdge = FMath::Min(Centre.X / FMath::Max(FMath::Abs(Dir.X), 0.001f), Centre.Y / FMath::Max(FMath::Abs(Dir.Y), 0.001f));
			const float Rate = 0.9f + 1.1f * GTFxHash(I, 1) + 1.2f * SpeedFx;
			const float Phase = FMath::Frac(A.TimeSeconds * Rate + GTFxHash(I, 2));
			const float R0 = ToEdge * (0.40f + 0.58f * Phase * Phase);
			const float Length = ToEdge * (0.05f + 0.13f * SpeedFx) * (0.5f + Phase);
			const float EdgeFade = Clamp01((1.0f - R0 / ToEdge) * 4.0f);
			const float Alpha = (0.15f + 0.45f * SpeedFx) * (0.35f + 0.65f * GTFxHash(I, 3)) * EdgeFade * Clamp01(Phase * 6.0f);
			if (Alpha < 0.01f) { continue; }
			P.Line(Centre + Dir * R0, Centre + Dir * FMath::Min(R0 + Length, ToEdge), WithAlpha(White, Alpha), 3.0f + 3.0f * SpeedFx);
		}
	}

	// ---- terrain-proximity warning: the pulse in the margins and the compact text under the clock
	if (L.bClockRunning && !L.bCrashed && L.bImpactWarning)
	{
		const float Strength = Clamp01(static_cast<float>(L.ImpactIntensity));
		const float Beat = Pulse(A.TimeSeconds, 0.5f);
		const float Alpha = (0.20f + 0.34f * Strength) * (0.40f + 0.60f * Beat);
		const FRgba Strong = WithAlpha(Red, Alpha);
		const FRgba Clear = WithAlpha(Red, 0.0f);
		P.Gradient(FVector2f(0.0f, 0.0f), FVector2f(kDesignWidth, 120.0f), Strong, Clear, true);
		P.Gradient(FVector2f(0.0f, kDesignHeight - 120.0f), FVector2f(kDesignWidth, 120.0f), Clear, Strong, true);
		P.Gradient(FVector2f(0.0f, 0.0f), FVector2f(130.0f, kDesignHeight), Strong, Clear, false);
		P.Gradient(FVector2f(kDesignWidth - 130.0f, 0.0f), FVector2f(130.0f, kDesignHeight), Clear, Strong, false);
		const FString Word = L.bImpactWall ? FString(TEXT("WALL")) : FString(TEXT("TERRAIN"));
		const FString Advice = L.bImpactWall ? FString(TEXT("TURN")) : FString(TEXT("CLIMB"));
		const FString Line = FString::Printf(TEXT("%s %.1f S  %s"), *Word, L.ImpactSeconds, *Advice);
		const float W = 470.0f;
		const FRgba Edge = Red;
		P.Glass(FVector2f(0.5f * (kDesignWidth - W), kMargin + 178.0f), FVector2f(W, 62.0f), true, &Edge, 2.0f);
		P.Text(Line, EGTUIFont::Mono, 34.0f, FVector2f(0.5f * kDesignWidth, kMargin + 190.0f), WithAlpha(White, 0.75f + 0.25f * Beat), EGTUIAlign::Center, 0.06f);
	}

	// ---- crash beat
	if (L.bCrashed)
	{
		P.Gradient(FVector2f(0.0f, 0.0f), FVector2f(kDesignWidth, 260.0f), WithAlpha(Red, 0.35f), WithAlpha(Red, 0.0f), true);
		P.Gradient(FVector2f(0.0f, kDesignHeight - 260.0f), FVector2f(kDesignWidth, 260.0f), WithAlpha(Red, 0.0f), WithAlpha(Red, 0.35f), true);
		P.Text(TEXT("CRASHED"), EGTUIFont::Display, 150.0f, FVector2f(0.5f * kDesignWidth, 250.0f), Red, EGTUIAlign::Center, 0.0f, true);
	}

	// ---- speed readout (small, under the height panel)
	if (L.bClockRunning && !L.bCrashed)
	{
		P.Glass(FVector2f(kMargin, 552.0f), FVector2f(330.0f, 80.0f));
		P.Text(FString::Printf(TEXT("%d M/S"), FMath::RoundToInt(static_cast<float>(L.SpeedMps))), EGTUIFont::Mono, 44.0f, FVector2f(kMargin + 24.0f, 566.0f), White, EGTUIAlign::Left, 0.06f);
	}
}
