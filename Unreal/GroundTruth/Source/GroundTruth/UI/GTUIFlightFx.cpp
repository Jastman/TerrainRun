#include "UI/GTUIScreenKit.h"

// Flight effects (2026-11-10, gt-flight3), kept out of GTUIScreensFlight.cpp so that file stays gt-hud's:
//   speed streaks    cheap screen-space lines that rush outward from the middle of the view, scaled by the speed fraction: nearly off at cruise (about
//                    0.09), full at the boost speed; none while slow. Pure function of the animation clock and the speed, no particles, no texture.
//   proximity warning  a compact text under the clock and a pulsing edge in the screen margins when the line along the velocity vector meets the
//                    terrain or a canyon wall inside the warning time (FGTFlightRun::GetImpactWarning; the wall is the canyon corridor, the ground the raster).
//   crash            CRASHED across the view for the beat before the Debrief.
//   speed readout    one small line under the height panel.
//   boost bar        under the speed readout (2026-11-28): cyan and draining while boosting, red and pulsing RECHARGE while an emptied bar refills (locked),
//                    dim while an unlocked bar tops up; boosting also adds a second, faster ring of streaks.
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
		// 2026-12-01 (Jake): streaks only while boosting, and few at first: the count grows with the speed as the boost builds.
		constexpr int32 Streaks = 34;
		const int32 Shown = L.bBoostActive ? FMath::Clamp(FMath::CeilToInt(Streaks * SpeedFx), 0, Streaks) : 0;
		for (int32 I = 0; I < Shown; ++I)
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
	// ---- boost streaks: a denser, faster, cyan-tinted ring that only runs while boost is applied (its alpha follows the speed, so it ramps in)
	if (L.bClockRunning && !L.bCrashed && L.bBoostActive && SpeedFx > 0.05f)
	{
		constexpr int32 Streaks = 40;
		const int32 Shown = FMath::Clamp(FMath::CeilToInt(Streaks * SpeedFx), 0, Streaks);
		for (int32 I = 0; I < Shown; ++I)
		{
			const float Angle = GTFxHash(I, 10) * 6.2831853f;
			const FVector2f Dir(FMath::Cos(Angle), FMath::Sin(Angle));
			const float ToEdge = FMath::Min(Centre.X / FMath::Max(FMath::Abs(Dir.X), 0.001f), Centre.Y / FMath::Max(FMath::Abs(Dir.Y), 0.001f));
			const float Phase = FMath::Frac(A.TimeSeconds * (2.6f + 1.8f * GTFxHash(I, 11)) + GTFxHash(I, 12));
			const float R0 = ToEdge * (0.30f + 0.68f * Phase * Phase);
			const float Length = ToEdge * (0.16f + 0.14f * Phase);
			const float EdgeFade = Clamp01((1.0f - R0 / ToEdge) * 4.0f);
			const float Alpha = 0.55f * SpeedFx * (0.4f + 0.6f * GTFxHash(I, 13)) * EdgeFade * Clamp01(Phase * 6.0f);
			if (Alpha < 0.01f) { continue; }
			const FRgba Tint = GTFxHash(I, 14) < 0.5f ? Cyan : White;
			P.Line(Centre + Dir * R0, Centre + Dir * FMath::Min(R0 + Length, ToEdge), WithAlpha(Tint, Alpha), 2.0f + 3.0f * SpeedFx);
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
		P.FullBleedGradient(FVector2f(0.0f, 0.0f), FVector2f(kDesignWidth, 120.0f), Strong, Clear, true);
		P.FullBleedGradient(FVector2f(0.0f, kDesignHeight - 120.0f), FVector2f(kDesignWidth, 120.0f), Clear, Strong, true);
		P.FullBleedGradient(FVector2f(0.0f, 0.0f), FVector2f(130.0f, kDesignHeight), Strong, Clear, false);
		P.FullBleedGradient(FVector2f(kDesignWidth - 130.0f, 0.0f), FVector2f(130.0f, kDesignHeight), Clear, Strong, false);
		const FString Word = L.bImpactWall ? FString(TEXT("WALL")) : FString(TEXT("TERRAIN"));
		const FString Advice = L.bImpactWall ? FString(TEXT("TURN")) : FString(TEXT("CLIMB"));
		const FString Line = FString::Printf(TEXT("%s %.1f S  %s"), *Word, L.ImpactSeconds, *Advice);
		const float W = 470.0f;
		const FRgba Edge = Red;
		// [Gemini GEM-UI] Keep Terrain Warning clear of MissionStartBanner (first 1.8 s, Y=250..396) and top-clamped NextGateMarker (Y=226..274).
		const float WarnY = (S.StateSeconds < GTMissionStartBannerSeconds) ? 412.0f : 292.0f;
		P.Glass(FVector2f(0.5f * (kDesignWidth - W), WarnY), FVector2f(W, 62.0f), true, &Edge, 2.0f);
		P.Text(Line, EGTUIFont::Mono, 34.0f, FVector2f(0.5f * kDesignWidth, WarnY + 12.0f), WithAlpha(White, 0.75f + 0.25f * Beat), EGTUIAlign::Center, 0.06f);
	}

	// ---- lightweight Ace Combat HUD layer (fixed-wing only: FPV, subtle artificial horizon, bank ticks, G readout)
	// [Gemini GEM-UI] Crisp low-opacity flight-instrument cues driven by live Pitch/Roll/G/FPM telemetry.
	const EGTAircraftId ActiveAircraft = ResolveAircraft(S);
	const bool bMultirotor = (ActiveAircraft == EGTAircraftId::Lantern || ActiveAircraft == EGTAircraftId::Moth);
	if (L.bClockRunning && !L.bCrashed && !bMultirotor && !L.bFirstPerson)   // first person draws the full HUD below instead
	{
		const FRgba HudCyan = WithAlpha(Cyan, 0.42f);
		const FRgba HudSoft = WithAlpha(Cyan, 0.26f);

		// Artificial horizon bars (open center around aircraft) + subtle +-10 deg pitch bars
		const float RollDeg = static_cast<float>(L.RollDegrees);
		const float RollRad = FMath::DegreesToRadians(-RollDeg);
		const FVector2f HorzRight(FMath::Cos(RollRad), FMath::Sin(RollRad));
		const FVector2f HorzUp(-HorzRight.Y, HorzRight.X);
		const float PitchShiftPx = FMath::Clamp(static_cast<float>(L.PitchDegrees), -30.0f, 30.0f) * 6.0f;
		const FVector2f HorzMid = Centre + HorzUp * PitchShiftPx;
		for (int32 Side = -1; Side <= 1; Side += 2)
		{
			const float Sgn = static_cast<float>(Side);
			const FVector2f Inner = HorzMid + HorzRight * (Sgn * 92.0f);
			const FVector2f Outer = HorzMid + HorzRight * (Sgn * 165.0f);
			P.Line(Inner, Outer, HudCyan, 2.0f);
			P.Line(Inner, Inner + HorzUp * 9.0f, HudCyan, 2.0f);
			for (int32 StepDeg : { -10, 10 })
			{
				const FVector2f StepMid = HorzMid - HorzUp * (static_cast<float>(StepDeg) * 6.0f);
				const FVector2f PIn = StepMid + HorzRight * (Sgn * 56.0f);
				const FVector2f POut = StepMid + HorzRight * (Sgn * 88.0f);
				P.Line(PIn, POut, HudSoft, 1.5f);
			}
		}

		// Subtle upper bank-angle ticks (-45, -30, 0, +30, +45 deg) + live roll caret
		const float BankRadius = 196.0f;
		for (int32 TickDeg : { -45, -30, 0, 30, 45 })
		{
			const float Ang = FMath::DegreesToRadians(-90.0f + static_cast<float>(TickDeg));
			const FVector2f Radial(FMath::Cos(Ang), FMath::Sin(Ang));
			const float TickLen = (TickDeg == 0) ? 12.0f : 8.0f;
			P.Line(Centre + Radial * BankRadius, Centre + Radial * (BankRadius + TickLen), HudSoft, (TickDeg == 0) ? 2.0f : 1.5f);
		}
		{
			const float CaretDeg = FMath::Clamp(-RollDeg, -55.0f, 55.0f);
			const float CaretAng = FMath::DegreesToRadians(-90.0f + CaretDeg);
			const FVector2f Rad(FMath::Cos(CaretAng), FMath::Sin(CaretAng));
			const FVector2f Tan(-Rad.Y, Rad.X);
			const FVector2f Tip = Centre + Rad * (BankRadius - 3.0f);
			const FVector2f Base = Centre + Rad * (BankRadius - 12.0f);
			P.FillTriangle(Tip, Base + Tan * 5.0f, Base - Tan * 5.0f, HudCyan);
		}

		// Flight Path Vector (FPV) circle + wings + tail fin at projected velocity vector
		if (L.bFpmValid)
		{
			const FVector2f Fpv(
				FMath::Clamp(L.FpmNdcX * kDesignWidth, 320.0f, kDesignWidth - 320.0f),
				FMath::Clamp(L.FpmNdcY * kDesignHeight, 230.0f, kDesignHeight - 230.0f));
			P.Circle(Fpv, 11.0f, HudCyan, 2.0f, 24);
			P.Line(Fpv - FVector2f(26.0f, 0.0f), Fpv - FVector2f(11.0f, 0.0f), HudCyan, 2.0f);
			P.Line(Fpv + FVector2f(11.0f, 0.0f), Fpv + FVector2f(26.0f, 0.0f), HudCyan, 2.0f);
			P.Line(Fpv - FVector2f(0.0f, 11.0f), Fpv - FVector2f(0.0f, 21.0f), HudCyan, 2.0f);
		}

		// Subtle G-load readout during high-G maneuvers (> 1.8 G)
		if (L.LoadFactorG > 1.8)
		{
			const FRgba GInk = WithAlpha(L.LoadFactorG >= 5.0 ? Amber : Cyan, 0.68f);
			P.Text(FString::Printf(TEXT("%.1fG"), L.LoadFactorG), EGTUIFont::Mono, kMinTextPx,
				FVector2f(Centre.X - 240.0f, Centre.Y - 150.0f), GInk, EGTUIAlign::Right, 0.04f, true);
		}
	}

	// ---- First-person aircraft HUD (Jake, 2026-11-30): in first person the model is hidden, so the view carries a real head-up display for every
	// aircraft: the true horizon and a pitch ladder (from the camera, L.Horizon*), the flight path marker, a speed box left and a height box right
	// of the centre, a heading tape at the bottom and (fixed wing) the bank scale. All inside x 480..1440, y 230..890, clear of the fixed panels.
	if (L.bClockRunning && !L.bCrashed && L.bFirstPerson)
	{
		const FRgba Hud = WithAlpha(Cyan, 0.86f);
		const FRgba HudDim = WithAlpha(Cyan, 0.55f);
		const FRgba HudShade = WithAlpha(Night, 0.35f);
		auto HudLine = [&](FVector2f From, FVector2f To, const FRgba& Ink, float Width)
		{
			P.Line(From, To, HudShade, Width + 2.0f);   // a soft dark edge so the cyan reads on sky and snow
			P.Line(From, To, Ink, Width);
		};
		auto Inside = [](FVector2f Pt) { return Pt.X > 470.0f && Pt.X < 1450.0f && Pt.Y > 230.0f && Pt.Y < 790.0f; };

		// Horizon and pitch ladder (every 10 deg, -40..+40), open in the middle so the boresight stays clear.
		if (L.bHorizonValid && L.PitchPxPerDeg > 0.5f)
		{
			const FVector2f H(L.HorizonX, L.HorizonY);
			const FVector2f Along(L.HorizonDirX, L.HorizonDirY);
			const FVector2f Sky(Along.Y, -Along.X);
			for (int32 Deg = -40; Deg <= 40; Deg += 10)
			{
				const FVector2f Mid = H + Sky * (static_cast<float>(Deg) * L.PitchPxPerDeg);
				if (!Inside(Mid)) { continue; }
				const float Gap = Deg == 0 ? 120.0f : 70.0f;
				const float Reach = Deg == 0 ? 236.0f : 170.0f;   // the level horizon stops short of the speed and height boxes (inner edges 255 px out)
				for (int32 Side = -1; Side <= 1; Side += 2)
				{
					const float Sgn = static_cast<float>(Side);
					const FVector2f In = Mid + Along * (Sgn * Gap);
					const FVector2f Out = Mid + Along * (Sgn * Reach);
					if (Deg >= 0)
					{
						HudLine(In, Out, Deg == 0 ? Hud : HudDim, Deg == 0 ? 3.0f : 2.0f);
					}
					else
					{
						for (int32 Dash = 0; Dash < 4; ++Dash)   // below the horizon: dashed rungs
						{
							const float T0 = static_cast<float>(Dash) / 4.0f, T1 = T0 + 0.14f;
							HudLine(In + (Out - In) * T0, In + (Out - In) * T1, HudDim, 2.0f);
						}
					}
					if (Deg != 0)
					{
						const FVector2f Tip = Out + Sky * (Deg > 0 ? -12.0f : 12.0f);   // end ticks point toward the horizon
						HudLine(Out, Tip, HudDim, 2.0f);
						const FVector2f LabelAt = Out + Along * (Sgn * 34.0f) - FVector2f(0.0f, 13.0f);
						P.Text(FString::Printf(TEXT("%d"), FMath::Abs(Deg)), EGTUIFont::Mono, kMinTextPx, LabelAt, HudDim, EGTUIAlign::Center, 0.0f, true);
					}
				}
			}
		}

		// Boresight: a wing chevron for the fixed wing, an open cross for the multirotor gimbal.
		if (!bMultirotor)
		{
			HudLine(Centre - FVector2f(40.0f, 0.0f), Centre - FVector2f(14.0f, 0.0f), Hud, 2.5f);
			HudLine(Centre + FVector2f(14.0f, 0.0f), Centre + FVector2f(40.0f, 0.0f), Hud, 2.5f);
			HudLine(Centre - FVector2f(14.0f, 0.0f), Centre + FVector2f(0.0f, 12.0f), Hud, 2.5f);
			HudLine(Centre + FVector2f(14.0f, 0.0f), Centre + FVector2f(0.0f, 12.0f), Hud, 2.5f);
		}
		else
		{
			HudLine(Centre - FVector2f(30.0f, 0.0f), Centre - FVector2f(10.0f, 0.0f), Hud, 2.5f);
			HudLine(Centre + FVector2f(10.0f, 0.0f), Centre + FVector2f(30.0f, 0.0f), Hud, 2.5f);
			HudLine(Centre - FVector2f(0.0f, 30.0f), Centre - FVector2f(0.0f, 10.0f), Hud, 2.5f);
			HudLine(Centre + FVector2f(0.0f, 10.0f), Centre + FVector2f(0.0f, 30.0f), Hud, 2.5f);
			P.Dot(Centre, 3.0f, Hud);
		}

		// Flight path marker: where the aircraft is actually going.
		if (L.bFpmValid)
		{
			const FVector2f Fpm(FMath::Clamp(L.FpmNdcX * kDesignWidth, 500.0f, 1420.0f), FMath::Clamp(L.FpmNdcY * kDesignHeight, 250.0f, 770.0f));
			P.Circle(Fpm, 13.0f, HudShade, 4.0f, 24);
			P.Circle(Fpm, 13.0f, Hud, 2.5f, 24);
			HudLine(Fpm - FVector2f(32.0f, 0.0f), Fpm - FVector2f(13.0f, 0.0f), Hud, 2.5f);
			HudLine(Fpm + FVector2f(13.0f, 0.0f), Fpm + FVector2f(32.0f, 0.0f), Hud, 2.5f);
			HudLine(Fpm - FVector2f(0.0f, 13.0f), Fpm - FVector2f(0.0f, 25.0f), Hud, 2.5f);
		}

		// Bank scale and caret (fixed wing; the multirotor gimbal stays level).
		if (!bMultirotor)
		{
			const float RollDeg = static_cast<float>(L.RollDegrees);
			const float BankRadius = 230.0f;
			for (int32 TickDeg : { -60, -45, -30, -20, -10, 0, 10, 20, 30, 45, 60 })
			{
				const float Ang = FMath::DegreesToRadians(-90.0f + static_cast<float>(TickDeg));
				const FVector2f Radial(FMath::Cos(Ang), FMath::Sin(Ang));
				const bool bMajor = TickDeg == 0 || FMath::Abs(TickDeg) == 30 || FMath::Abs(TickDeg) == 60;
				HudLine(Centre + Radial * BankRadius, Centre + Radial * (BankRadius + (bMajor ? 16.0f : 9.0f)), bMajor ? Hud : HudDim, 2.0f);
			}
			const float CaretAng = FMath::DegreesToRadians(-90.0f + FMath::Clamp(-RollDeg, -62.0f, 62.0f));
			const FVector2f Rad(FMath::Cos(CaretAng), FMath::Sin(CaretAng));
			const FVector2f Tan(-Rad.Y, Rad.X);
			const FVector2f Tip = Centre + Rad * (BankRadius - 3.0f);
			const FVector2f Base = Centre + Rad * (BankRadius - 17.0f);
			P.FillTriangle(Tip, Base + Tan * 8.0f, Base - Tan * 8.0f, Hud);
			if (L.LoadFactorG > 1.3)
			{
				P.Text(FString::Printf(TEXT("%.1fG"), L.LoadFactorG), EGTUIFont::Mono, 26.0f, FVector2f(Centre.X - 330.0f, Centre.Y + 60.0f),
					L.LoadFactorG >= 5.0 ? Amber : Hud, EGTUIAlign::Center, 0.04f, true);
			}
		}

		// Speed box (left) and height box (right), level with the boresight.
		{
			const FVector2f BoxSize(150.0f, 50.0f);
			const FVector2f SpdPos(Centre.X - 330.0f - 0.5f * BoxSize.X, Centre.Y - 0.5f * BoxSize.Y);
			const FVector2f AltPos(Centre.X + 330.0f - 0.5f * BoxSize.X, Centre.Y - 0.5f * BoxSize.Y);
			const int32 SpeedShown = bMultirotor ? FMath::RoundToInt(static_cast<float>(L.SpeedMps)) : FMath::RoundToInt(static_cast<float>(L.SpeedMps * 1.94384449));
			const bool bLow = L.bAglKnown && L.AglM < (bMultirotor ? 7.0 : 18.0);
			for (int32 Box = 0; Box < 2; ++Box)
			{
				const FVector2f Pos = Box == 0 ? SpdPos : AltPos;
				const FRgba Edge = (Box == 1 && bLow) ? Red : Hud;
				P.RoundRect(Pos, BoxSize, 6.0f, WithAlpha(Night, 0.30f), Edge, 2.0f);
				const FString Value = Box == 0 ? FString::Printf(TEXT("%d"), FMath::Max(0, SpeedShown))
					: (L.bAglKnown ? FString::Printf(TEXT("%d"), FMath::Max(0, FMath::RoundToInt(static_cast<float>(L.AglM)))) : FString(TEXT("--")));
				P.Text(Value, EGTUIFont::Mono, 34.0f, FVector2f(Pos.X + BoxSize.X - 14.0f, Pos.Y + 5.0f), Box == 1 && bLow ? Red : Hud, EGTUIAlign::Right, 0.02f, true);
				P.Text(Box == 0 ? (bMultirotor ? TEXT("M/S") : TEXT("KTS")) : TEXT("M AGL"), EGTUIFont::Mono, kMinTextPx,
					FVector2f(Pos.X + 0.5f * BoxSize.X, Pos.Y + BoxSize.Y + 4.0f), HudDim, EGTUIAlign::Center, 0.06f, true);
			}
			// Vertical speed under the height label: an arrow and metres per second.
			const float Vs = static_cast<float>(L.VerticalSpeedMps);
			if (FMath::Abs(Vs) >= 0.5f)
			{
				P.Text(FString::Printf(TEXT("%s%.0f"), Vs > 0.0f ? TEXT("+") : TEXT("-"), FMath::Abs(Vs)), EGTUIFont::Mono, kMinTextPx,
					FVector2f(AltPos.X + 0.5f * BoxSize.X, AltPos.Y + BoxSize.Y + 32.0f), HudDim, EGTUIAlign::Center, 0.04f, true);
			}
		}

		// Heading tape, bottom centre: ticks every 5 deg, numbers every 10 deg (N E S W at the cardinals), the heading in a box.
		{
			const float TapeY = 836.0f;
			const float HalfW = 230.0f;
			const float PxPerDeg = 5.0f;
			const float Heading = static_cast<float>(L.HeadingDegrees);
			const int32 First = FMath::FloorToInt((Heading - HalfW / PxPerDeg) / 5.0f) * 5;
			for (int32 Deg = First; static_cast<float>(Deg) <= Heading + HalfW / PxPerDeg; Deg += 5)
			{
				const float TickX = Centre.X + (static_cast<float>(Deg) - Heading) * PxPerDeg;
				if (FMath::Abs(TickX - Centre.X) > HalfW) { continue; }
				const int32 Wrapped = ((Deg % 360) + 360) % 360;
				const bool bTen = (Wrapped % 10) == 0;
				const float Fade = 1.0f - 0.6f * FMath::Abs(TickX - Centre.X) / HalfW;
				HudLine(FVector2f(TickX, TapeY), FVector2f(TickX, TapeY - (bTen ? 14.0f : 8.0f)), WithAlpha(Cyan, 0.75f * Fade), 2.0f);
				if (bTen && FMath::Abs(TickX - Centre.X) > 44.0f)
				{
					const TCHAR* Cardinal = Wrapped == 0 ? TEXT("N") : Wrapped == 90 ? TEXT("E") : Wrapped == 180 ? TEXT("S") : Wrapped == 270 ? TEXT("W") : nullptr;
					const FString TickLabel = Cardinal ? FString(Cardinal) : FString::Printf(TEXT("%02d"), Wrapped / 10);
					P.Text(TickLabel, EGTUIFont::Mono, kMinTextPx, FVector2f(TickX, TapeY - 44.0f), WithAlpha(Cyan, 0.80f * Fade), EGTUIAlign::Center, 0.0f, true);
				}
			}
			HudLine(FVector2f(Centre.X - HalfW, TapeY), FVector2f(Centre.X + HalfW, TapeY), HudDim, 2.0f);
			const FVector2f HdgBox(76.0f, 36.0f);
			const FVector2f HdgPos(Centre.X - 0.5f * HdgBox.X, TapeY + 8.0f);
			P.RoundRect(HdgPos, HdgBox, 6.0f, WithAlpha(Night, 0.30f), Hud, 2.0f);
			P.Text(FString::Printf(TEXT("%03d"), FMath::RoundToInt(Heading) % 360), EGTUIFont::Mono, 26.0f, FVector2f(Centre.X, HdgPos.Y + 3.0f), Hud, EGTUIAlign::Center, 0.02f, true);
			P.FillTriangle(FVector2f(Centre.X, TapeY + 2.0f), FVector2f(Centre.X - 7.0f, TapeY + 9.0f), FVector2f(Centre.X + 7.0f, TapeY + 9.0f), Hud);
		}
	}


	// ---- crash beat
	if (L.bCrashed)
	{
		P.FullBleedGradient(FVector2f(0.0f, 0.0f), FVector2f(kDesignWidth, 260.0f), WithAlpha(Red, 0.35f), WithAlpha(Red, 0.0f), true);
		P.FullBleedGradient(FVector2f(0.0f, kDesignHeight - 260.0f), FVector2f(kDesignWidth, 260.0f), WithAlpha(Red, 0.0f), WithAlpha(Red, 0.35f), true);
		P.Text(TEXT("CRASHED"), EGTUIFont::Display, 150.0f, FVector2f(0.5f * kDesignWidth, 250.0f), Red, EGTUIAlign::Center, 0.0f, true);
	}

	// ---- speed readout (collision-free left column: X=54..294, Y=398..460)
	// [Gemini GEM-UI] Compact 240x62 speed card showing KTS (+ Mach on HALCYON >= 0.45 M) for fixed-wing, M/S for multirotors.
	if (L.bClockRunning && !L.bCrashed)
	{
		const FVector2f SpdPos(kMargin, 398.0f);
		const FVector2f SpdSize(240.0f, 62.0f);
		P.Glass(SpdPos, SpdSize);
		if (!bMultirotor)
		{
			const int32 Knots = FMath::Max(0, FMath::RoundToInt(static_cast<float>(L.SpeedMps * 1.94384449)));
			P.Text(FString::Printf(TEXT("%d KTS"), Knots), EGTUIFont::Mono, 32.0f, FVector2f(SpdPos.X + 18.0f, SpdPos.Y + 13.0f), White, EGTUIAlign::Left, 0.04f);
			const double Mach = L.SpeedMps / 340.29;
			if (ActiveAircraft == EGTAircraftId::Halcyon && Mach >= 0.45)
			{
				P.Text(FString::Printf(TEXT("M%.2f"), Mach), EGTUIFont::Mono, kMinTextPx, FVector2f(SpdPos.X + SpdSize.X - 14.0f, SpdPos.Y + 19.0f), Amber, EGTUIAlign::Right, 0.02f);
			}
		}
		else
		{
			P.Text(FString::Printf(TEXT("%d M/S"), FMath::Max(0, FMath::RoundToInt(static_cast<float>(L.SpeedMps)))), EGTUIFont::Mono, 36.0f, FVector2f(SpdPos.X + 20.0f, SpdPos.Y + 11.0f), White, EGTUIAlign::Left, 0.06f);
		}
	}

	// ---- boost bar (collision-free left column: X=54..294, Y=470..532 — 118 px above pills, 136 px left of NextGateMarker)
	// [Gemini GEM-UI] Stacked cleanly under Speed in the left column with a 12 px bar.
	if (L.bClockRunning && !L.bCrashed && L.bBoostEnabled)
	{
		const float Energy = Clamp01(static_cast<float>(L.BoostEnergy));
		const float Beat = Pulse(A.TimeSeconds, 0.6f);
		const FVector2f Pos(kMargin, 470.0f);
		const FVector2f Size(240.0f, 62.0f);
		const FRgba EdgeLocked = WithAlpha(Red, 0.5f + 0.5f * Beat);
		P.Glass(Pos, Size, false, L.bBoostLocked ? &EdgeLocked : nullptr, L.bBoostLocked ? 2.0f : 1.0f);
		P.Label(TEXT("Boost"), FVector2f(Pos.X + 18.0f, Pos.Y + 8.0f));
		const TCHAR* BoostTag = L.bBoostLocked ? TEXT("RECHARGE") : (L.bBoostActive ? TEXT("BOOST") : (Energy >= 0.999f ? TEXT("READY") : TEXT("")));
		const FRgba StateColour = L.bBoostLocked ? WithAlpha(Red, 0.6f + 0.4f * Beat) : (L.bBoostActive ? Cyan : Label);
		P.Text(BoostTag, EGTUIFont::Mono, kMinTextPx, FVector2f(Pos.X + Size.X - 18.0f, Pos.Y + 6.0f), StateColour, EGTUIAlign::Right, 0.06f);
		const FVector2f BarPos(Pos.X + 18.0f, Pos.Y + 38.0f);
		const FVector2f BarSize(Size.X - 36.0f, 12.0f);
		P.Rect(BarPos, BarSize, WithAlpha(White, 0.10f));
		const FRgba Fill = L.bBoostLocked ? WithAlpha(Red, 0.55f + 0.35f * Beat) : (L.bBoostActive ? Cyan : WithAlpha(Cyan, Energy >= 0.999f ? 0.85f : 0.5f));
		if (Energy > 0.002f) { P.Rect(BarPos, FVector2f(BarSize.X * Energy, BarSize.Y), Fill); }
		P.RectOutline(BarPos, BarSize, WithAlpha(White, 0.25f), 1.0f);
	}

	// The always-on camera view chip (1ST / 3RD PERSON with a Y or V badge, GEM-35) was removed on 2026-11-30 (Jake): the view change
	// shows for itself, and the camera key is listed on the controls card at the start of each mission (GTUIScreensFlight.cpp Fly()).
}
