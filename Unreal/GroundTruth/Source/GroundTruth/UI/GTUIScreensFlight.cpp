#include "UI/GTUIScreenKit.h"
#include "Scoring/GTScoring.h"
#include "UI/GTQrCode.h"

// Scenes 05 Fly (05A hidden, 05B seen with the lock banner), 05C Relay scan, 06 Debrief and 06B What you just saw. Layout rules are
// the same as in GTUIScreens.cpp: design pixels on 1920 x 1080, content between y = 54 and y = 940, text 22 px or larger.
// HiddenMarginM is POSITIVE MEANS HIDDEN everywhere on these screens.

namespace
{
	constexpr float GTUIFlightBottom = GTUI::kContentBottom;
	constexpr float GTUIMiniMapW = 460.0f;   // map pass 2026-11-12: 360 square -> 460 x 260, the shape of the route plus its band (FlyFixedPanels in GTUILogic.cpp matches)
	constexpr float GTUIMiniMapH = 260.0f;
	constexpr uint32 GTUICautionHex = 0xFFE15A;   // coverage tier 1: a caution yellow, clearly apart from the danger red of tier 2 and the amber route line
	constexpr uint32 GTUICautionFillHex = 0xC9A62E;   // tier fills: mid-tone yellow and red, so the bright route, arrow and edges stay on top
	constexpr uint32 GTUIDangerFillHex = 0xB3303C;

	/** TARGET ACQUISITION input glyph (Jake, 2026-11-13: Xbox controller icons when a pad is in use). Drawn with painter shapes, one tint, so the ring colours
	 *  (white idle, amber active, green right, red wrong) stay the only colour signal: A B X Y are discs, LB RB bumper pills, LT RT trigger wedges.
	 *  Anything else (the keyboard's letters) is a key cap. Centred on Mid, fits inside about 84 px. */
	void GTUIDrawInputGlyph(FGTUIPainter& P, const std::string& Name, FVector2f Mid, const GTUI::FRgba& Tint)
	{
		using namespace GTUI;
		const FString Text = FString(UTF8_TO_TCHAR(Name.c_str()));
		const FRgba Soft = WithAlpha(Tint, 0.20f);
		if (Name == "A" || Name == "B" || Name == "X" || Name == "Y")
		{
			P.Dot(Mid, 36.0f, Soft);
			P.Circle(Mid, 36.0f, Tint, 4.0f, 40);
			P.Text(Text, EGTUIFont::Display, 46.0f, FVector2f(Mid.X, Mid.Y - 28.0f), Tint, EGTUIAlign::Center);
		}
		else if (Name == "LB" || Name == "RB")
		{
			P.RoundRect(FVector2f(Mid.X - 46.0f, Mid.Y - 34.0f), FVector2f(92.0f, 30.0f), 14.0f, Soft, Tint, 4.0f);
			P.Text(Text, EGTUIFont::Display, 36.0f, FVector2f(Mid.X, Mid.Y - 2.0f), Tint, EGTUIAlign::Center);
		}
		else if (Name == "LT" || Name == "RT")
		{
			const FVector2f TL(Mid.X - 26.0f, Mid.Y - 38.0f), TR(Mid.X + 26.0f, Mid.Y - 38.0f), BR(Mid.X + 38.0f, Mid.Y - 2.0f), BL(Mid.X - 38.0f, Mid.Y - 2.0f);
			P.FillTriangle(TL, TR, BR, Soft);
			P.FillTriangle(TL, BR, BL, Soft);
			TArray<FVector2f> Edge;
			Edge.Add(TL); Edge.Add(TR); Edge.Add(BR); Edge.Add(BL);
			P.Poly(Edge, Tint, 4.0f, true);
			P.Text(Text, EGTUIFont::Display, 36.0f, FVector2f(Mid.X, Mid.Y + 2.0f), Tint, EGTUIAlign::Center);
		}
		else
		{
			P.RoundRect(FVector2f(Mid.X - 34.0f, Mid.Y - 34.0f), FVector2f(68.0f, 68.0f), 10.0f, Soft, Tint, 3.0f);
			P.Text(Text, EGTUIFont::Display, 46.0f, FVector2f(Mid.X, Mid.Y - 28.0f), Tint, EGTUIAlign::Center);
		}
	}

	/** ILLUSTRATIVE radar coverage (Radar/GTCoverageRaster.h). Tier 2 (floor under kSeenAboveNearM above the ground: only a low flight is hidden) is red;
	 *  tier 1 (under 50 m) caution yellow. Each is a light fill with a crisp edge where the tier begins (legibility pass 2026-11-12, second round:
	 *  rose-on-dark read as grey-brown, and overlapping row rectangles stacked alpha into scanlines). Row rectangles now share exact edges. */
	template <typename FAt>
	void GTUIDrawCoverage(FGTUIPainter& P, const FGTCoverageRaster& Cov, FAt At, float Strength)
	{
		using namespace GTUI;
		const FRgba Fill[3] = {WithAlpha(Red, 0.0f), Hex(GTUICautionFillHex, 0.88f * Strength), Hex(GTUIDangerFillHex, 0.88f * Strength)};   // review 3: half-alpha fills over the dark glass read olive and maroon; near-opaque mid tones keep the hue
		const FRgba Edge[3] = {WithAlpha(Red, 0.0f), Hex(GTUICautionHex, 0.85f * Strength), WithAlpha(Red, 0.95f * Strength)};
		auto LevelAt = [&Cov](int Col, int Row) -> int
		{
			if (Col < 0 || Row < 0 || Col >= Cov.Columns || Row >= Cov.Rows) { return 0; }
			return FMath::Min<int>(2, Cov.Level[static_cast<size_t>(Row) * static_cast<size_t>(Cov.Columns) + static_cast<size_t>(Col)]);
		};
		auto Corner = [&](int Col, int Row) { return At(Cov.MinEastM + Col * Cov.CellSizeM, Cov.MinNorthM + Row * Cov.CellSizeM); };   // a cell corner (Row counts north)
		for (int Row = 0; Row < Cov.Rows; ++Row)
		{
			const float Top = Corner(0, Row + 1).Y, Bottom = Corner(0, Row).Y;
			int Col = 0;
			while (Col < Cov.Columns)
			{
				const int Level = LevelAt(Col, Row);
				int End = Col + 1;
				while (End < Cov.Columns && LevelAt(End, Row) == Level) { ++End; }
				if (Level > 0)
				{
					const float Left = Corner(Col, Row).X, Right = Corner(End, Row).X;
					P.Rect(FVector2f(Left, Top), FVector2f(Right - Left, Bottom - Top), Fill[Level]);
				}
				Col = End;
			}
		}
		// Edges: for each tier, a 2 px line along cell sides where "at least this tier" changes, drawn on the inside of the tier.
		const float W = 2.0f;
		for (int Row = 0; Row < Cov.Rows; ++Row)
		{
			for (int Col = 0; Col < Cov.Columns; ++Col)
			{
				const int L = LevelAt(Col, Row);
				if (L == 0) { continue; }
				const FVector2f Nw = Corner(Col, Row + 1), Se = Corner(Col + 1, Row);
				for (int T = 1; T <= L; ++T)
				{
					if (LevelAt(Col, Row + 1) < T) { P.Rect(Nw, FVector2f(Se.X - Nw.X, W), Edge[T]); }                              // north side
					if (LevelAt(Col, Row - 1) < T) { P.Rect(FVector2f(Nw.X, Se.Y - W), FVector2f(Se.X - Nw.X, W), Edge[T]); }        // south side
					if (LevelAt(Col - 1, Row) < T) { P.Rect(Nw, FVector2f(W, Se.Y - Nw.Y), Edge[T]); }                              // west side
					if (LevelAt(Col + 1, Row) < T) { P.Rect(FVector2f(Se.X - W, Nw.Y), FVector2f(W, Se.Y - Nw.Y), Edge[T]); }        // east side
				}
			}
		}
	}

	/** The coverage legend swatch colours: the tier fill made solid enough to read as the same hue as the map's edge lines. */
	inline GTUI::FRgba GTUICoverageSwatch(int Level) { using namespace GTUI; return Level >= 2 ? Hex(GTUIDangerFillHex, 0.88f) : Hex(GTUICautionFillHex, 0.88f); }

	/** The baked Sentinel-2 basemap (2026-11-12) at its ENU rectangle, dimmed by Tint (an sRGB grey) so tiers, route and aircraft stay on top.
	 *  Call inside the map clip, before the coverage. Returns the map (null: no image, the vector-only look stays). */
	template <typename FAt>
	const FGTUIBasemap* GTUIDrawBasemap(FGTUIPainter& P, const FGTUILogos& Logos, const FGTMissionBrief& M, FAt At, uint32 Tint)
	{
		const FGTUIBasemap* Map = Logos.FindBasemap(FString(UTF8_TO_TCHAR(M.MissionId.c_str())));
		if (!Map) { return nullptr; }
		const FVector2f A = At(Map->MinEastM, Map->MaxNorthM);
		const FVector2f B = At(Map->MaxEastM, Map->MinNorthM);
		P.Image(Map->Brush.Get(), A, B - A, GTUI::Hex(Tint, 1.0f));
		return Map;
	}

	/** The imagery credit as one small line inside the map's bottom edge (licence requirement), shadowed, no plate. bFull: the whole ion
	 *  credit (Debrief, wide map); otherwise the short form (minimap). Shrinks to fit, never below 12 px. */
	void GTUIDrawBasemapCredit(FGTUIPainter& P, const FGTUIBasemap* Map, FVector2f Origin, FVector2f Box, bool bFull)
	{
		using namespace GTUI;
		if (!Map) { return; }
		const FString& Text = (bFull && !Map->CreditFull.IsEmpty()) ? Map->CreditFull : Map->Credit;
		if (Text.IsEmpty()) { return; }
		P.SetSmallTextAllowed(true);
		float Px = kFooterPx;
		while (Px > 12.0f && P.MeasureText(Text, EGTUIFont::Sans, Px, 0.0f).X > Box.X - 20.0f) { Px -= 1.0f; }
		P.Text(Text, EGTUIFont::Sans, Px, FVector2f(Origin.X + 10.0f, Origin.Y + Box.Y - Px - 7.0f), WithAlpha(White, 0.82f), EGTUIAlign::Left, 0.0f, true);
		P.SetSmallTextAllowed(false);
	}

	/** Number text of FormatMargin without its unit: "+38 m" gives "+38". */
	FString GTUIMarginNumber(double HiddenMarginM)
	{
		std::string Text = GTUI::FormatMargin(HiddenMarginM);
		if (Text.size() > 2 && Text.compare(Text.size() - 2, 2, " m") == 0) { Text.resize(Text.size() - 2); }
		return FString(UTF8_TO_TCHAR(Text.c_str()));
	}

	/** The bounds the minimap shows (map pass 2026-11-12, Jake): the route, start and relay plus the coverage band, never the radar site,
	 *  so the map is zoomed on the action. Falls back to the mission's raster extent when there is no route. */
	bool GTUIMapBounds(const FGTFlowSnapshot& S, double& MinE, double& MaxE, double& MinN, double& MaxN)
	{
		static_assert(GTUI::kMapBandPadM >= GTCoverage::kBandHalfWidthM, "the map margin must show the whole coverage band");
		const FGTMissionBrief& M = S.Mission;
		bool bAny = false;
		auto Add = [&](double E, double N)
		{
			if (!bAny) { MinE = MaxE = E; MinN = MaxN = N; bAny = true; return; }
			MinE = FMath::Min(MinE, E); MaxE = FMath::Max(MaxE, E); MinN = FMath::Min(MinN, N); MaxN = FMath::Max(MaxN, N);
		};
		for (const FGTMapPoint& P : M.Route) { Add(P.EastM, P.NorthM); }
		if (bAny && M.bValid) { Add(M.Relay.EastM, M.Relay.NorthM); }
		if (bAny)
		{
			MinE -= GTUI::kMapBandPadM; MaxE += GTUI::kMapBandPadM; MinN -= GTUI::kMapBandPadM; MaxN += GTUI::kMapBandPadM;
			return true;
		}
		if (M.MapMaxEastM > M.MapMinEastM && M.MapMaxNorthM > M.MapMinNorthM)
		{
			MinE = M.MapMinEastM; MaxE = M.MapMaxEastM; MinN = M.MapMinNorthM; MaxN = M.MapMaxNorthM;
			return true;
		}
		return false;
	}

	/** Grow the bounds to the box aspect (no letterbox) and keep them inside the basemap when it is there. */
	void GTUIFillBox(const FGTUILogos& Logos, const FGTMissionBrief& M, double& MinE, double& MaxE, double& MinN, double& MaxN, FVector2f Box)
	{
		const FGTUIBasemap* Map = Logos.FindBasemap(FString(UTF8_TO_TCHAR(M.MissionId.c_str())));
		const double Outer[4] = { Map ? Map->MinEastM : 0.0, Map ? Map->MaxEastM : 0.0, Map ? Map->MinNorthM : 0.0, Map ? Map->MaxNorthM : 0.0 };
		GTUI::FillMapBox(MinE, MaxE, MinN, MaxN, Box.X, Box.Y, Map ? Outer : nullptr);
	}
}

// ---- pieces shared by the flight screens -----------------------------------------------------------------------------------

void FGTUIScreenKit::DrawRedEdge(float Blend)
{
	using namespace GTUI;
	if (Blend < 0.01f) { return; }
	P.ClearGroup();
	const float Alpha = 0.34f * Blend * (0.75f + 0.25f * Pulse(A.TimeSeconds, 0.9f));
	const FRgba Strong = WithAlpha(Red, Alpha);
	const FRgba Clear = WithAlpha(Red, 0.0f);
	P.Gradient(FVector2f(0.0f, 0.0f), FVector2f(kDesignWidth, 210.0f), Strong, Clear, true);
	P.Gradient(FVector2f(0.0f, kDesignHeight - 210.0f), FVector2f(kDesignWidth, 210.0f), Clear, Strong, true);
	P.Gradient(FVector2f(0.0f, 0.0f), FVector2f(210.0f, kDesignHeight), Strong, Clear, false);
	P.Gradient(FVector2f(kDesignWidth - 210.0f, 0.0f), FVector2f(210.0f, kDesignHeight), Clear, Strong, false);
}

void FGTUIScreenKit::DrawMarginPanel(FVector2f Pos, float Width, EGTAircraftId Aircraft)
{
	// Compact indicator (Jake, Nov 18): label and state word on one line, the real margin number with a slim gauge beside it. Same data and
	// colours as the old large panel (HiddenMarginM is positive when hidden; never smoothed in the number).
	using namespace GTUI;
	const FGTLiveFlight& L = S.Live;
	const EMarginState State = ClassifyMargin(L.bFloorKnown, L.bSeen);
	const FRgba Col = MarginColor(State);
	const double Half = GaugeHalfRangeM(Aircraft);
	const float Height = MarginIndicatorRect().H;

	const FRgba SeenEdge = Red;
	P.Glass(Pos, FVector2f(Width, Height), false, State == EMarginState::Seen ? &SeenEdge : nullptr, State == EMarginState::Seen ? 3.0f : 1.0f);
	P.Text(TEXT("RADAR MARGIN"), EGTUIFont::Mono, kMinTextPx, Pos + FVector2f(18.0f, 8.0f), Label, EGTUIAlign::Left, 0.06f);
	P.Text(U(MarginWord(State)), EGTUIFont::Mono, kMinTextPx, Pos + FVector2f(Width - 18.0f, 8.0f), Col, EGTUIAlign::Right, 0.06f);

	const FString Number = L.bFloorKnown ? GTUIMarginNumber(L.HiddenMarginM) : FString(TEXT("--"));
	constexpr float NumPx = 44.0f;
	const float NumberW = P.MeasureText(Number, EGTUIFont::Display, NumPx).X;
	P.Text(Number, EGTUIFont::Display, NumPx, Pos + FVector2f(18.0f, 30.0f), Col, EGTUIAlign::Left, 0.0f, true);
	P.Text(TEXT("m"), EGTUIFont::Mono, kMinTextPx, Pos + FVector2f(18.0f + NumberW + 6.0f, 50.0f), Label);

	// Slim gauge: red on the seen side (left), cyan on the hidden side (right), a needle that glides. Starts right of the number.
	const float Bx0 = Pos.X + FMath::Max(150.0f, 18.0f + NumberW + 50.0f);
	const float Bx1 = Pos.X + Width - 18.0f;
	const float Bh = 12.0f;
	const float By = Pos.Y + 52.0f;
	const float Cx = 0.5f * (Bx0 + Bx1);
	P.Rect(FVector2f(Bx0, By), FVector2f(Cx - 2.0f - Bx0, Bh), WithAlpha(Red, 0.95f));
	P.Rect(FVector2f(Cx - 2.0f, By), FVector2f(4.0f, Bh), Hex(0x0A0F14));
	P.Rect(FVector2f(Cx + 2.0f, By), FVector2f(Bx1 - Cx - 2.0f, Bh), WithAlpha(Cyan, 0.95f));
	if (L.bFloorKnown)
	{
		const float F = GaugeFraction(A.Margin, Half);
		const float Nx2 = Cx + F * 0.5f * (Bx1 - Bx0);
		P.FillTriangle(FVector2f(Nx2 - 8.0f, By - 14.0f), FVector2f(Nx2 + 8.0f, By - 14.0f), FVector2f(Nx2, By - 2.0f), White);
		P.Rect(FVector2f(Nx2 - 1.5f, By - 2.0f), FVector2f(3.0f, Bh + 4.0f), White);
	}
}

void FGTUIScreenKit::DrawGatesPanel()
{
	using namespace GTUI;
	const FGTLiveFlight& L = S.Live;
	if (!L.bGates || L.GatesTotal <= 0) { return; }
	const FPanelRect Rect = GatesPanelRect();
	const float Rw = Rect.W;
	const float Rh = Rect.H;
	const float Rx = Rect.X;
	const float Ry = Rect.Y;
	const int Tier = GateStreakTier(L);
	const FRgba TierColour = Tier >= 3 ? White : (Tier == 2 ? Hex(0xFFD27A) : Amber);
	const FRgba TierEdge = TierColour;
	const float Beat = 0.75f + 0.25f * Pulse(A.TimeSeconds, Tier >= 3 ? 0.5f : 0.9f);
	P.Glass(FVector2f(Rx, Ry), FVector2f(Rw, Rh), false, Tier >= 1 ? &TierEdge : nullptr, Tier >= 3 ? 4.0f : (Tier >= 1 ? 2.0f : 1.0f));
	P.Label(TEXT("Gates"), FVector2f(Rx + 24.0f, Ry + 16.0f));
	const std::string Streak = GateStreakText(L);
	if (!Streak.empty()) { P.Text(U(Streak), EGTUIFont::Mono, kMinTextPx, FVector2f(Rx + Rw - 24.0f, Ry + 18.0f), WithAlpha(TierColour, Beat), EGTUIAlign::Right, 0.04f); }
	P.Text(U(GateCounterText(L)), EGTUIFont::Display, 64.0f, FVector2f(Rx + 24.0f, Ry + 40.0f), White, EGTUIAlign::Left, 0.0f, true);

	// One line: the flash after a gate (points, or MISSED); otherwise the distance to the next gate.
	const std::string Flash = GateFlashText(L);
	if (!Flash.empty()) { P.Text(U(Flash), EGTUIFont::Mono, kMinTextPx, FVector2f(Rx + 24.0f, Ry + 112.0f), L.LastGateEvent > 0 ? Cyan : Amber, EGTUIAlign::Left, 0.04f); }
	else
	{
		const std::string Next = NextGateText(L);
		if (!Next.empty()) { P.Text(U(Next), EGTUIFont::Mono, kMinTextPx, FVector2f(Rx + 24.0f, Ry + 112.0f), Label, EGTUIAlign::Left, 0.04f); }
	}

	// The count as pips: filled when passed, the next one highlighted, hollow when still to come, a red mark when missed.
	const std::vector<GTCue::EPip> Pips = GatePipStates(L);
	if (!Pips.empty())
	{
		const float Avail = Rw - 48.0f;
		const float Gap = 8.0f;
		const float N = static_cast<float>(Pips.size());
		const float Pw = FMath::Min(30.0f, (Avail - Gap * (N - 1.0f)) / N);
		const float Ph = 26.0f;
		const float Total = Pw * N + Gap * (N - 1.0f);
		float Px = Rx + 24.0f + 0.5f * (Avail - Total);
		const float Py = Ry + 152.0f;
		for (const GTCue::EPip Pip : Pips)
		{
			switch (Pip)
			{
			case GTCue::EPip::Passed:
				P.RoundRect(FVector2f(Px, Py), FVector2f(Pw, Ph), 6.0f, Cyan, WithAlpha(Cyan, 0.0f), 0.0f);
				break;
			case GTCue::EPip::Current:
				P.RoundRect(FVector2f(Px - 3.0f, Py - 4.0f), FVector2f(Pw + 6.0f, Ph + 8.0f), 8.0f, WithAlpha(Amber, Beat), White, 2.0f);
				break;
			case GTCue::EPip::Missed:
				P.RoundRect(FVector2f(Px, Py), FVector2f(Pw, Ph), 6.0f, WithAlpha(Red, 0.22f), WithAlpha(Red, 0.80f), 2.0f);
				break;
			default:
				P.RoundRect(FVector2f(Px, Py), FVector2f(Pw, Ph), 6.0f, WithAlpha(White, 0.05f), WithAlpha(White, 0.45f), 2.0f);
				break;
			}
			Px += Pw + Gap;
		}
	}
}

void FGTUIScreenKit::DrawRadarWarning()
{
	using namespace GTUI;
	const FRadarWarningView V = BuildRadarWarningView(S);
	if (!V.bShow) { return; }
	const FGTLiveFlight& L = S.Live;
	// Right edge, under the gates panel: never over the middle of the picture where the aircraft is. The gates panel is 200 tall at the top.
	const FPanelRect Rect = RadarWarningRect(L.bGates && L.GatesTotal > 0);
	const float Rw = Rect.W;
	const float Rh = Rect.H;
	const float Rx = Rect.X;
	const float Ry = Rect.Y;
	const FRgba Accent = V.bFading ? Amber : Red;
	P.Glass(FVector2f(Rx, Ry), FVector2f(Rw, Rh), true, &Accent, 3.0f);

	// Heading and the way to the radar, on one line.
	P.Label(U(V.Title), FVector2f(Rx + 24.0f, Ry + 16.0f), Accent);
	if (V.bHasRadar)
	{
		const FString RadarText = U(V.RadarText);
		const float TextW = P.MeasureText(RadarText, EGTUIFont::Mono, kMinTextPx, 0.04f).X;
		P.Text(RadarText, EGTUIFont::Mono, kMinTextPx, FVector2f(Rx + Rw - 24.0f, Ry + 16.0f), Label, EGTUIAlign::Right, 0.04f);
		const FVector2f Q(Rx + Rw - 24.0f - TextW - 22.0f, Ry + 28.0f);
		const float Rad = FMath::DegreesToRadians(static_cast<float>(V.RadarBearingDegrees));
		const FVector2f Fwd(FMath::Sin(Rad), -FMath::Cos(Rad));      // up the screen is the direction of travel
		const FVector2f Side(-Fwd.Y, Fwd.X);
		P.FillTriangle(Q + Fwd * 15.0f, Q - Fwd * 9.0f + Side * 11.0f, Q - Fwd * 9.0f - Side * 11.0f, Red);
	}

	// The lock ring: fills toward the limit; the number is the seconds left until the lock completes (or the timer fading away).
	const FVector2f Centre(Rx + 24.0f + 58.0f, Ry + 116.0f);
	const float Radius = 52.0f;
	P.Circle(Centre, Radius, WithAlpha(White, 0.16f), 11.0f, 64);
	if (V.LockFraction > 0.003f)
	{
		const int32 Steps = FMath::Max(2, FMath::CeilToInt(64.0f * V.LockFraction));
		TArray<FVector2f> Arc;
		Arc.Reserve(Steps + 1);
		for (int32 I = 0; I <= Steps; ++I)
		{
			const float A0 = -0.5f * UE_PI + 2.0f * UE_PI * V.LockFraction * static_cast<float>(I) / static_cast<float>(Steps);
			Arc.Add(Centre + FVector2f(FMath::Cos(A0), FMath::Sin(A0)) * Radius);
		}
		P.Poly(Arc, Accent, 11.0f, false);
	}
	P.Text(V.bFading ? TEXT("FADE") : TEXT("LOCK"), EGTUIFont::Mono, kMinTextPx, Centre + FVector2f(0.0f, -38.0f), Label, EGTUIAlign::Center, 0.06f);
	P.Text(U(V.LockText), EGTUIFont::Display, 44.0f, Centre + FVector2f(0.0f, -13.0f), White, EGTUIAlign::Center, 0.0f, true);

	// How to get out.
	if (!V.Action.empty())
	{
		const float Ax = Rx + 176.0f;
		const float Avail = Rw - 176.0f - 24.0f;
		const FString Action = U(V.Action);
		float Px = 40.0f;
		const float Measured = P.MeasureText(Action, EGTUIFont::Display, Px).X;
		if (Measured > Avail) { Px = FMath::Max(kMinTextPx, Px * Avail / Measured); }
		P.Text(Action, EGTUIFont::Display, Px, FVector2f(Ax, Ry + 76.0f), White, EGTUIAlign::Left, 0.0f, true);
		if (!V.Sub.empty()) { P.Text(U(V.Sub), EGTUIFont::Mono, kMinTextPx, FVector2f(Ax, Ry + 128.0f), Text, EGTUIAlign::Left, 0.04f); }
	}
}

void FGTUIScreenKit::DrawMiniMap(FVector2f Pos, FVector2f Size, bool bSeen)
{
	using namespace GTUI;
	// Map pass 2026-11-12 (Jake): the imagery fills the panel edge to edge, zoomed on the route and its coverage band (no radar site or
	// range ring), with a minimal tier key overlaid in the top-left corner and the imagery credit as one line inside the bottom edge.
	const FRgba Edge = bSeen ? Red : GlassEdge;
	P.Glass(Pos, Size, false, &Edge, bSeen ? 3.0f : 1.0f);
	double MinE = 0.0, MaxE = 0.0, MinN = 0.0, MaxN = 0.0;
	if (!GTUIMapBounds(S, MinE, MaxE, MinN, MaxN)) { return; }
	const FGTMissionBrief& M = S.Mission;
	const float Inset = 1.0f;   // inside the glass edge line
	const FVector2f Origin = Pos + FVector2f(Inset, Inset);
	const FVector2f Box = Size - FVector2f(2.0f * Inset, 2.0f * Inset);
	GTUIFillBox(C.Logos, M, MinE, MaxE, MinN, MaxN, Box);
	const FMapFit Fit = FitMap(MinE, MaxE, MinN, MaxN, Box.X, Box.Y);
	auto At = [&](double E, double N) { return Origin + FVector2f(MapX(Fit, E, MinE), MapY(Fit, N, MaxN)); };

	P.ClipBegin(Origin, Box);
	const FGTUIBasemap* Basemap = GTUIDrawBasemap(P, C.Logos, M, At, 0xA0A0A0);   // real imagery, dimmed (vector-only without it)
	// Coverage over the imagery, under everything else (the ILLUSTRATIVE radar floor; raster built once in BuildBrief).
	if (M.Coverage.IsValid() && GTRadarRules()) { GTUIDrawCoverage(P, M.Coverage, At, 1.0f); }
	if (M.Route.size() >= 2)
	{
		TArray<FVector2f> Pts;
		for (const FGTMapPoint& Pt : M.Route) { Pts.Add(At(Pt.EastM, Pt.NorthM)); }
		P.Poly(Pts, WithAlpha(Night, 0.75f), 7.0f);   // a dark under-stroke so the amber route stays apart from the yellow and red coverage
		P.Poly(Pts, WithAlpha(Amber, 0.85f), 4.0f);
	}
	for (const FGTStructureInfo& I : M.Structures) { P.Dot(At(I.EastM, I.NorthM), 5.0f, StructureColor(I)); }
	{
		const FVector2f G = At(M.Relay.EastM, M.Relay.NorthM);
		P.RectOutline(G - FVector2f(10.0f, 10.0f), FVector2f(20.0f, 20.0f), TileBlue, 3.0f);
	}
	// The aircraft: an arrowhead pointing along its heading (clockwise from north), cyan while hidden, red with a white edge and a ring while seen.
	// Off the zoomed map it is held on the edge, so it is never lost.
	{
		const float Keep = 24.0f;
		FVector2f Q = At(S.Live.Position.EastM, S.Live.Position.NorthM);
		Q.X = FMath::Clamp(Q.X, Origin.X + Keep, Origin.X + Box.X - Keep);
		Q.Y = FMath::Clamp(Q.Y, Origin.Y + Keep, Origin.Y + Box.Y - Keep);
		const float H = FMath::DegreesToRadians(static_cast<float>(S.Live.HeadingDegrees));
		const FVector2f Fwd(FMath::Sin(H), -FMath::Cos(H));
		const FVector2f Side(-Fwd.Y, Fwd.X);
		const float Nose = 24.0f, Tail = 14.0f, Half = 16.0f, Rim = 2.5f;
		if (bSeen)
		{
			P.Dot(Q, 34.0f, WithAlpha(Red, 0.30f));                  // a red halo, so the seen state reads as red at a glance
			P.Circle(Q, 39.0f, WithAlpha(White, 0.95f), 3.0f, 44);    // a white outer edge, so the ring does not melt into the red tier
			P.Circle(Q, 34.0f, WithAlpha(Red, 0.95f), 5.0f, 40);
		}
		P.FillTriangle(Q + Fwd * (Nose + Rim * 1.6f), Q - Fwd * (Tail + Rim) + Side * (Half + Rim * 1.4f), Q - Fwd * (Tail + Rim) - Side * (Half + Rim * 1.4f),
			bSeen ? White : WithAlpha(Hex(0x081018), 0.9f));
		P.FillTriangle(Q + Fwd * Nose, Q - Fwd * Tail + Side * Half, Q - Fwd * Tail - Side * Half, bSeen ? Red : Cyan);
	}
	// The tier key, minimal: [red] 30 [yellow] 60 M on a small dark chip in the top-left corner (no sentence; the margin panel carries the meaning).
	if (M.Coverage.IsValid() && GTRadarRules())
	{
		const float Px = kMinTextPx, Gap = 7.0f, Sw = 0.8f * kMinTextPx;
		const FString TNear = FString::Printf(TEXT("%.0f"), GTCoverage::kSeenAboveNearM);
		const FString TFar = FString::Printf(TEXT("%.0f M"), GTCoverage::kSeenAboveFarM);
		const float WNear = P.MeasureText(TNear, EGTUIFont::Mono, Px, 0.04f).X, WFar = P.MeasureText(TFar, EGTUIFont::Mono, Px, 0.04f).X;
		const float ChipW = 2.0f * Sw + WNear + WFar + 5.0f * Gap + 4.0f;
		const FVector2f K0 = Origin + FVector2f(8.0f, 8.0f);
		P.RoundRect(K0, FVector2f(ChipW, Px + 12.0f), 6.0f, WithAlpha(Night, 0.62f), WithAlpha(Night, 0.0f), 0.0f);
		float Kx = K0.X + Gap;
		const float Ky = K0.Y + 6.0f;
		P.Rect(FVector2f(Kx, Ky + 0.12f * Px), FVector2f(Sw, Sw), GTUICoverageSwatch(2));
		Kx += Sw + Gap;
		P.Text(TNear, EGTUIFont::Mono, Px, FVector2f(Kx, Ky), White, EGTUIAlign::Left, 0.04f);
		Kx += WNear + Gap + 2.0f;
		P.Rect(FVector2f(Kx, Ky + 0.12f * Px), FVector2f(Sw, Sw), GTUICoverageSwatch(1));
		Kx += Sw + Gap;
		P.Text(TFar, EGTUIFont::Mono, Px, FVector2f(Kx, Ky), White, EGTUIAlign::Left, 0.04f);
	}
	GTUIDrawBasemapCredit(P, Basemap, Origin, Box, false);
	P.ClipEnd();
	P.RoundRect(Pos, Size, kPanelRadius, WithAlpha(Night, 0.0f), Edge, bSeen ? 3.0f : 1.5f);   // the panel edge again, over the imagery
}

// ---- 05 Fly ----------------------------------------------------------------------------------------------------------------

void FGTUIScreenKit::Fly()
{
	using namespace GTUI;
	const FGTLiveFlight& L = S.Live;
	const EGTAircraftId Aircraft = ResolveAircraft(S);
	const bool bSeen = L.bFloorKnown && L.bSeen;

	DrawRedEdge(A.SeenBlend);
	DrawFlightFx();   // speed streaks, terrain-proximity warning, crash beat, speed readout (UI/GTUIFlightFx.cpp, gt-flight3 2026-11-10)
	MissionStartBanner();   // the first GTMissionStartBannerSeconds of the flight (UI/GTUIScreensLoading.cpp)

	// Objective, top left.
	Enter(0);
	P.Glass(FVector2f(kMargin, kMargin), FVector2f(310.0f, 164.0f));
	P.Label(TEXT("Objective"), FVector2f(kMargin + 24.0f, kMargin + 16.0f));
	P.Text(TEXT("RELAY SITE"), EGTUIFont::Mono, 30.0f, FVector2f(kMargin + 24.0f, kMargin + 46.0f), White, EGTUIAlign::Left, 0.04f);
	const FVector2f DistSize = P.Text(U(FormatDistance(L.DistanceToGoalM)).ToUpper(), EGTUIFont::Display, 64.0f, FVector2f(kMargin + 24.0f, kMargin + 84.0f), Amber);
	P.FillTriangle(FVector2f(kMargin + 24.0f + DistSize.X + 14.0f, kMargin + 100.0f), FVector2f(kMargin + 24.0f + DistSize.X + 14.0f, kMargin + 132.0f),
		FVector2f(kMargin + 24.0f + DistSize.X + 38.0f, kMargin + 116.0f), Amber);

	// Clock, top centre.
	Enter(1);
	const float Tw = 430.0f;
	const float Tx = 0.5f * (kDesignWidth - Tw);
	P.Glass(FVector2f(Tx, kMargin), FVector2f(Tw, 168.0f));
	P.Text(U(FormatClockTenths(L.ClockSeconds)), EGTUIFont::Display, 104.0f, FVector2f(Tx + 0.5f * Tw, kMargin + 6.0f), White, EGTUIAlign::Center, 0.0f, true);
	P.Label(U(GTAircraftName(Aircraft)) + TEXT(" ") + U(kMiddleDot) + TEXT(" par ") + U(FormatPar(L.ParSeconds > 0.0 ? L.ParSeconds : S.Mission.ParSeconds)), FVector2f(Tx + 0.5f * Tw, kMargin + 122.0f), Label, EGTUIAlign::Center);

	DrawRadarWarning();

	// Height above ground, left, a little above the middle.
	Enter(2);
	{
		const float Aw = 240.0f;
		const float Ay = 372.0f;
		P.Glass(FVector2f(kMargin, Ay), FVector2f(Aw, 170.0f));
		P.Label(TEXT("Alt AGL"), FVector2f(kMargin + 24.0f, Ay + 16.0f));
		P.Label(TEXT("m"), FVector2f(kMargin + Aw - 24.0f, Ay + 16.0f), Label, EGTUIAlign::Right);
		const FString Agl = L.bAglKnown ? FString::Printf(TEXT("%03d"), FMath::Max(0, FMath::RoundToInt(static_cast<float>(L.AglM)))) : FString(TEXT("--"));
		P.Text(Agl, EGTUIFont::Display, 96.0f, FVector2f(kMargin + 24.0f, Ay + 42.0f), White, EGTUIAlign::Left, 0.0f, true);
	}

	// The radar margin: the one number that matters.
	Enter(3);
	if (GTRadarRules())
	{
		const FPanelRect MR = MarginIndicatorRect();
		DrawMarginPanel(FVector2f(MR.X, MR.Y), MR.W, Aircraft);
	}

	// Gates (optional, valley run): the counter, the pips (7 small marks), the streak and a short flash after each gate. Nothing without gates.
	Enter(1);
	DrawGatesPanel();

	// The next gate's edge marker (2026-11-19): the ring is often above or beside the frame (the chase camera looks down), so an amber arrow points to it.
	if (L.bGates && L.NextGateIndex >= 0 && L.bNextGateMarker)
	{
		const float Cx = 0.5f * kDesignWidth;
		const float Cy = 0.5f * kDesignHeight;
		FVector2f Dir(static_cast<float>(L.NextGateNdcX) * Cx, static_cast<float>(-L.NextGateNdcY) * Cy);
		const float Len = FMath::Max(1.0f, Dir.Size());
		Dir /= Len;
		const FVector2f Pos(FMath::Clamp(Cx + static_cast<float>(L.NextGateNdcX) * Cx, 430.0f, kDesignWidth - 430.0f),
			FMath::Clamp(Cy - static_cast<float>(L.NextGateNdcY) * Cy, 250.0f, 780.0f));
		const FVector2f Perp(-Dir.Y, Dir.X);
		const FRgba MarkColour = WithAlpha(Amber, 0.95f);
		P.FillTriangle(Pos + Dir * 30.0f, Pos - Dir * 16.0f + Perp * 24.0f, Pos - Dir * 16.0f - Perp * 24.0f, MarkColour);
		const std::string NextText = NextGateText(L);
		if (!NextText.empty())
		{
			// Beside the arrow, on a dark plate (below it the MISSION START banner covered the text).
			const bool bRight = Pos.X < 1300.0f;
			const float PlateW = 210.0f;
			const float PlateX = bRight ? Pos.X + 44.0f : Pos.X - 44.0f - PlateW;
			P.Glass(FVector2f(PlateX, Pos.Y - 24.0f), FVector2f(PlateW, 48.0f));
			P.Text(U(NextText), EGTUIFont::Mono, 28.0f, FVector2f(PlateX + 14.0f, Pos.Y - 15.0f), Amber, EGTUIAlign::Left, 0.04f);
		}
	}

	// Mini-map, bottom right.
	Enter(4);
	DrawMiniMap(FVector2f(kDesignWidth - kMargin - GTUIMiniMapW, GTUIFlightBottom - GTUIMiniMapH), FVector2f(GTUIMiniMapW, GTUIMiniMapH), bSeen);   // P2 declutter 250 px; legibility pass 2026-11-12: 330

	// Three prompts, always visible, bottom left. They follow the aircraft and the input device in use, with short labels; the other
	// device's equivalent is the small second line. Not clickable (the cursor is hidden while flying).
	// P2 declutter (2026-11-13): the three prompts show for the first 14 s of the flight, then leave the picture clear.
	const bool bShowPrompts = !L.bClockRunning || L.ClockSeconds < 14.0;
	Enter(5);
	std::vector<FPrompt> Prompts = FlyPrompts(Aircraft, L.Prompts);
	if (!bShowPrompts) { Prompts.clear(); }
	// (2026-11-10, gt-input: the labels come from FlyPrompts only; one pill per control, no stick shown twice, the same in every assist mode.)
	float Yp = GTUIFlightBottom - 3.0f * 80.0f - 2.0f * 10.0f;
	for (const FPrompt& Pr : Prompts)
	{
		PromptPill(Pr, U(Pr.Label), FVector2f(kMargin, Yp), FGTUITarget());
		Yp += 80.0f + 10.0f;
	}
	EndEnter();
}

// ---- 05C Relay scan --------------------------------------------------------------------------------------------------------

void FGTUIScreenKit::Scan()
{
	using namespace GTUI;
	const FGTScanState& Sc = S.Scan;
	P.Gradient(FVector2f(0.0f, 0.0f), FVector2f(700.0f, 1080.0f), WithAlpha(Night, 0.45f), WithAlpha(Night, 0.0f), false);

	Enter(0);
	P.Glass(FVector2f(kMargin, kMargin), FVector2f(670.0f, 200.0f));
	P.Label(TEXT("Objective complete ") + U(kMiddleDot) + TEXT(" ") + U(FormatClockTenths(Sc.ObjectiveClockSeconds > 0.0 ? Sc.ObjectiveClockSeconds : S.Live.ClockSeconds)), FVector2f(kMargin + 28.0f, kMargin + 20.0f), Cyan);
	P.Text(TEXT("RELAY REACHED"), EGTUIFont::Display, 88.0f, FVector2f(kMargin + 28.0f, kMargin + 50.0f), White, EGTUIAlign::Left, 0.0f, true);
	P.Label(TEXT("Flight clock stopped"), FVector2f(kMargin + 28.0f, kMargin + 150.0f), Mute, EGTUIAlign::Left, kMinTextPx);

	// (2026-11-12: the "Camera pass" stage list was removed; the camera still moves through approach/arc/close, it just isn't labelled.)

	// The picked structure: its card, with the pale blue edge that marks data read from the world.
	if (Sc.bPicked && Sc.PickedIndex >= 0 && Sc.PickedIndex < static_cast<int32>(S.Mission.Structures.size()))
	{
		Enter(2);
		const FGTStructureInfo& I = S.Mission.Structures[static_cast<size_t>(Sc.PickedIndex)];
		const float Cw = 590.0f;
		const float Cx = RightX(Cw);
		const bool bNote = !I.Note.empty();
		const int32 RowCount = 2 + (bNote ? 1 : 0) + (I.bFloorKnown && GTRadarRules() ? 1 : 0);
		const float Ch = 140.0f + 44.0f * static_cast<float>(RowCount) + 30.0f;
		const FRgba Edge = TileBlue;
		P.Glass(FVector2f(Cx, kMargin), FVector2f(Cw, Ch), false, &Edge, 2.0f);
		P.Label(X.bMetadataFromTiles ? TEXT("Picked ") + U(kMiddleDot) + TEXT(" from tile metadata") : TEXT("Picked ") + U(kMiddleDot) + TEXT(" structure data"), FVector2f(Cx + 28.0f, kMargin + 20.0f), TileBlue);
		P.Text(U(I.Name).ToUpper(), EGTUIFont::Display, 68.0f, FVector2f(Cx + 28.0f, kMargin + 50.0f), White);
		float Yr = kMargin + 140.0f;
		auto Row = [&](const TCHAR* Name, const FString& Value, const FRgba& Color)
		{
			P.Label(FString(Name), FVector2f(Cx + 28.0f, Yr + 6.0f));
			P.Text(Value, EGTUIFont::Sans, 28.0f, FVector2f(Cx + Cw - 28.0f, Yr), Color, EGTUIAlign::Right);
			Yr += 44.0f;
		};
		Row(TEXT("Category"), U(GTStructureCategoryName(I.Category)), White);
		Row(TEXT("Height"), FString::Printf(TEXT("%d m"), FMath::RoundToInt(static_cast<float>(I.HeightM))), White);
		if (bNote) { Row(TEXT("Note"), U(I.Note), White); }
		if (I.bFloorKnown && GTRadarRules())
		{
			Row(TEXT("Radar"), (I.bSeen ? TEXT("Seen by radar ") : TEXT("Hidden by terrain ")) + U(kMiddleDot) + TEXT(" ") + U(FormatMargin(I.HiddenMarginM)), I.bSeen ? Red : Cyan);
		}

		// The structure's components, read one at a time: the card follows the part lit amber on the 3D model (2026-11-12: replaces the scan
		// sweep bar; the data is placeholder, shaped like per-feature tile metadata).
		const int32 Count = static_cast<int32>(Sc.Components.size());
		if (Sc.ComponentIndex >= 0 && Sc.ComponentIndex < Count)
		{
			Enter(3);
			const FGTComponentInfo& K = Sc.Components[static_cast<size_t>(Sc.ComponentIndex)];
			const float Y1 = kMargin + Ch + 16.0f;
			const float H1 = 130.0f + 44.0f * 3.0f + 20.0f;
			const FRgba AmberEdge = Amber;
			P.Glass(FVector2f(Cx, Y1), FVector2f(Cw, H1), false, &AmberEdge, 2.0f);
			P.Label(FString::Printf(TEXT("Component %d of %d"), Sc.ComponentIndex + 1, Count), FVector2f(Cx + 28.0f, Y1 + 20.0f), Amber);
			P.Text(U(K.Name).ToUpper(), EGTUIFont::Display, 56.0f, FVector2f(Cx + 28.0f, Y1 + 50.0f), White);
			float Y2 = Y1 + 130.0f;
			auto KRow = [&](const TCHAR* Name, const FString& Value)
			{
				P.Label(FString(Name), FVector2f(Cx + 28.0f, Y2 + 6.0f));
				P.Text(Value, EGTUIFont::Sans, 28.0f, FVector2f(Cx + Cw - 28.0f, Y2), White, EGTUIAlign::Right);
				Y2 += 44.0f;
			};
			KRow(TEXT("Role"), U(K.Role));
			KRow(TEXT("Rating"), U(K.Spec));
			KRow(TEXT("Mounted at"), FString::Printf(TEXT("%d m"), FMath::RoundToInt(static_cast<float>(K.HeightM))));
		}
	}

	EndEnter();
}

// ---- 05B Target acquisition (ACQUISITION.md v1: the sequence is shown, then entered; the rail camera, rings and time dilation are v2) --------

void FGTUIScreenKit::Acquire()
{
	using namespace GTUI;
	const FGTAcqSnapshot& Q = S.Acquisition;
	const FGTAcqResult& R = S.AcquisitionResult;
	P.Gradient(FVector2f(0.0f, 0.0f), FVector2f(kDesignWidth, 420.0f), WithAlpha(Night, 0.55f), WithAlpha(Night, 0.0f), false);

	Enter(0);
	P.Glass(FVector2f(kMargin, kMargin), FVector2f(760.0f, 200.0f));
	P.Label(TEXT("Objective complete ") + U(kMiddleDot) + TEXT(" ") + U(FormatClockTenths(S.Scan.ObjectiveClockSeconds > 0.0 ? S.Scan.ObjectiveClockSeconds : S.Live.ClockSeconds)), FVector2f(kMargin + 28.0f, kMargin + 20.0f), Cyan);
	P.Text(TEXT("TARGET ACQUISITION"), EGTUIFont::Display, 80.0f, FVector2f(kMargin + 28.0f, kMargin + 50.0f), White, EGTUIAlign::Left, 0.0f, true);
	const TCHAR* Hint = Q.State == EGTAcqState::Showing ? TEXT("Memorise the sequence") : (Q.State == EGTAcqState::Entering ? TEXT("Press each input in order") : TEXT("Flight clock stopped"));
	P.Label(FString(Hint), FVector2f(kMargin + 28.0f, kMargin + 150.0f), Mute, EGTUIAlign::Left, kMinTextPx);

	// The ring (Jake, 2026-11-13): four icons around the locked target at screen centre, in clockwise sequence order from the top. While Showing
	// they are previewed one by one clockwise; while Entering the active one pulses amber, a correct press goes green, a wrong one red.
	const bool bShown = Q.State != EGTAcqState::Idle && Q.State != EGTAcqState::Armed;
	const FVector2f Ctr(kDesignWidth * 0.5f, kDesignHeight * 0.5f);
	const float RingR = 230.0f;
	const float Slot = 124.0f;
	const int32 Revealed = GTAcqRevealedCount(Q);

	// Cue-driven feedback (GTAcqFeedback.h): the same events that play the sound and the rumble. Age is in real seconds since the latest cue.
	// Success is a green bloom, a wrong input a red flash and a shaken tile, a timeout a slow amber dim: three outcomes you can tell apart at a glance.
	const EGTAcqCue LastCue = S.AcqLastCue;
	const int32 CueIdx = S.AcqLastCueIndex;
	const float Age = static_cast<float>(FMath::Min(S.AcqCueAge, 100.0));
	auto Fade = [Age](float Dur) { return FMath::Clamp(1.0f - Age / Dur, 0.0f, 1.0f); };
	const bool bFailedWrong = Q.bFinished && !R.bFullSuccess && R.Fail == EGTAcqFail::WrongInput;
	const bool bFailedTime = Q.bFinished && !R.bFullSuccess && R.Fail != EGTAcqFail::WrongInput;

	if (LastCue == EGTAcqCue::InputWrong) { P.FullBleed(WithAlpha(Red, 0.38f * Fade(0.45f))); }
	if (LastCue == EGTAcqCue::Success)
	{
		P.FullBleed(WithAlpha(Green, 0.30f * Fade(0.70f)));
		P.Gradient(FVector2f(0.0f, kDesignHeight * 0.5f), FVector2f(kDesignWidth, kDesignHeight * 0.5f), WithAlpha(Green, 0.0f), WithAlpha(Green, 0.35f * Fade(1.4f)), true);
	}
	if (LastCue == EGTAcqCue::Timeout) { P.FullBleed(WithAlpha(Night, 0.45f * Fade(0.9f))); }
	if (bFailedWrong) { P.RectOutline(FVector2f(6.0f, 6.0f), FVector2f(kDesignWidth - 12.0f, kDesignHeight - 12.0f), WithAlpha(Red, 0.75f), 12.0f); }
	else if (bFailedTime) { P.RectOutline(FVector2f(6.0f, 6.0f), FVector2f(kDesignWidth - 12.0f, kDesignHeight - 12.0f), WithAlpha(Amber, 0.45f), 8.0f); }
	else if (R.bFinished && R.bFullSuccess) { P.RectOutline(FVector2f(6.0f, 6.0f), FVector2f(kDesignWidth - 12.0f, kDesignHeight - 12.0f), WithAlpha(Green, 0.65f), 8.0f); }
	else if (Q.State == EGTAcqState::Entering && Q.WindowRemaining > 0.0 && Q.WindowRemaining <= GTAcqWarnSeconds)
	{
		// The last two seconds: a red edge that breathes.
		const float Pulse = 0.5f + 0.5f * FMath::Sin(static_cast<float>(Q.WindowRemaining) * 12.0f);
		P.RectOutline(FVector2f(6.0f, 6.0f), FVector2f(kDesignWidth - 12.0f, kDesignHeight - 12.0f), WithAlpha(Red, 0.20f + 0.35f * Pulse), 8.0f);
	}

	for (int32 I = 0; I < 4; ++I)
	{
		const float Th = (-90.0f + 90.0f * static_cast<float>(I)) * (PI / 180.0f);   // slot 1 at the top, then clockwise: right, bottom, left
		FVector2f Pos(Ctr.X + RingR * FMath::Cos(Th) - Slot * 0.5f, Ctr.Y + RingR * FMath::Sin(Th) - Slot * 0.5f);
		const bool bDone = I < Q.Entered || (Q.bFinished && R.bFullSuccess);
		const bool bActive = Q.State == EGTAcqState::Entering && I == Q.Active;
		const bool bWrong = Q.State == EGTAcqState::Failed && I == Q.Entered;
		const bool bCueSlot = I == CueIdx;
		const bool bShownGlyph = I < Revealed;
		if (bWrong && LastCue == EGTAcqCue::InputWrong) { Pos.X += FMath::Sin(Age * 70.0f) * 14.0f * Fade(0.40f); }   // the wrong icon shakes
		const FVector2f Mid = Pos + FVector2f(Slot * 0.5f, Slot * 0.5f);
		const float Breath = 0.5f + 0.5f * FMath::Sin(S.Live.ClockSeconds * 7.0f);
		const FRgba Edge = bDone ? Green : (bWrong ? Red : (bActive ? Amber : (bShownGlyph ? White : Mute)));
		if (!bShownGlyph)
		{
			// Not yet previewed: an empty slot holds its place on the ring.
			P.RectOutline(Pos, FVector2f(Slot, Slot), WithAlpha(Mute, 0.40f), 2.0f);
			P.Label(FString::Printf(TEXT("%d"), I + 1), Mid - FVector2f(0.0f, 12.0f), Mute, EGTUIAlign::Center, kMinTextPx);
			continue;
		}
		P.Glass(Pos, FVector2f(Slot, Slot), bWrong, &Edge, bActive ? 4.0f + 2.0f * Breath : 3.0f);
		P.Circle(Mid, Slot * 0.5f - 10.0f, WithAlpha(Edge, bDone || bWrong || bActive ? 0.85f : 0.40f), 2.0f, 40);

		if (LastCue == EGTAcqCue::Reveal && bCueSlot)
		{
			const float F = Fade(0.30f);   // a ring that grows off the icon that was just previewed
			const float Grow = (1.0f - F) * 26.0f;
			P.RectOutline(Pos - FVector2f(Grow, Grow), FVector2f(Slot + 2.0f * Grow, Slot + 2.0f * Grow), WithAlpha(White, 0.75f * F), 4.0f);
		}
		if (LastCue == EGTAcqCue::Go) { P.RectOutline(Pos, FVector2f(Slot, Slot), WithAlpha(Amber, 0.9f * Fade(0.40f)), 8.0f); }   // your turn: every icon flares amber once
		if (LastCue == EGTAcqCue::InputOk && bCueSlot)
		{
			P.Rect(Pos, FVector2f(Slot, Slot), WithAlpha(Green, 0.55f * Fade(0.30f)));   // the icon you just pressed flashes green
			const float Grow = (1.0f - Fade(0.30f)) * 22.0f;
			P.RectOutline(Pos - FVector2f(Grow, Grow), FVector2f(Slot + 2.0f * Grow, Slot + 2.0f * Grow), WithAlpha(Green, 0.85f * Fade(0.30f)), 4.0f);
		}
		if (LastCue == EGTAcqCue::InputWrong && bWrong) { P.Rect(Pos, FVector2f(Slot, Slot), WithAlpha(Red, 0.50f * Fade(0.45f))); }
		if (LastCue == EGTAcqCue::Success)
		{
			const float Stagger = static_cast<float>(I) * 0.08f;   // the four icons light in order, clockwise
			P.Rect(Pos, FVector2f(Slot, Slot), WithAlpha(Green, 0.50f * FMath::Clamp(1.0f - (Age - Stagger) / 0.5f, 0.0f, 1.0f) * (Age >= Stagger ? 1.0f : 0.0f)));
		}
		if (bFailedTime && !bDone) { P.Rect(Pos, FVector2f(Slot, Slot), WithAlpha(Night, 0.35f)); }   // a timeout leaves the remaining icons dimmed

		GTUIDrawInputGlyph(P, S.AcquisitionLabels[static_cast<size_t>(I)], Mid, bDone ? Green : (bWrong ? Red : (bActive ? Amber : White)));
		P.Label(FString::Printf(TEXT("%d"), I + 1), FVector2f(Pos.X + 10.0f, Pos.Y + 6.0f), Mute, EGTUIAlign::Left, kMinTextPx);
	}

	// Clockwise chevrons on the ring between the icons, each appearing with the icon it points to, green once that step is entered.
	for (int32 I = 0; I < 3; ++I)
	{
		if (Revealed <= I + 1) { continue; }
		const float Th = (-45.0f + 90.0f * static_cast<float>(I)) * (PI / 180.0f);
		const FVector2f Tip(Ctr.X + RingR * FMath::Cos(Th), Ctr.Y + RingR * FMath::Sin(Th));
		const FVector2f Tan(-FMath::Sin(Th), FMath::Cos(Th));
		const FVector2f Nrm(FMath::Cos(Th), FMath::Sin(Th));
		const FRgba Tint = I + 1 <= Q.Entered ? Green : White;
		P.FillTriangle(Tip + Tan * 14.0f, Tip - Tan * 10.0f + Nrm * 12.0f, Tip - Tan * 10.0f - Nrm * 12.0f, WithAlpha(Tint, I + 1 <= Q.Entered ? 0.9f : 0.55f));
	}

	// Lock-on brackets at the corners of the ring, snapping in from wide when the first icon is previewed.
	if (bShown)
	{
		const float Snap = 1.0f + ((LastCue == EGTAcqCue::Reveal && CueIdx == 0) ? 0.35f * Fade(0.50f) : 0.0f);
		const float Half = 300.0f * Snap;
		const float Arm = 46.0f;
		const FRgba Lock = bFailedWrong ? Red : (bFailedTime ? Amber : (R.bFullSuccess && Q.bFinished ? Green : White));
		const FRgba Brk = WithAlpha(Lock, 0.75f);
		for (int32 Sx = -1; Sx <= 1; Sx += 2)
		{
			for (int32 Sy = -1; Sy <= 1; Sy += 2)
			{
				const FVector2f Corner(Ctr.X + static_cast<float>(Sx) * Half, Ctr.Y + static_cast<float>(Sy) * Half);
				P.Line(Corner, Corner - FVector2f(static_cast<float>(Sx) * Arm, 0.0f), Brk, 4.0f);
				P.Line(Corner, Corner - FVector2f(0.0f, static_cast<float>(Sy) * Arm), Brk, 4.0f);
			}
		}
		P.Circle(Ctr, RingR, WithAlpha(White, 0.38f), 3.0f, 96);
	}

	// The window countdown (real seconds), pulsing red in the last two, and the result line.
	if (Q.State == EGTAcqState::Entering)
	{
		const bool bLow = Q.WindowRemaining < GTAcqWarnSeconds;
		const float Beat = (LastCue == EGTAcqCue::Warning) ? 1.0f + 0.25f * Fade(0.35f) : 1.0f;
		P.Text(FString::Printf(TEXT("%.1f s"), Q.WindowRemaining), EGTUIFont::Display, 40.0f * Beat, FVector2f(kDesignWidth * 0.5f, 858.0f), bLow ? Red : White, EGTUIAlign::Center);
	}
	if (Q.bFinished)
	{
		Enter(1);
		const bool bOk = R.bFullSuccess;
		P.Text(bOk ? TEXT("TARGET DATA ACQUIRED") : TEXT("RELAY REACHED, DATA NOT ACQUIRED"), EGTUIFont::Display, 64.0f, FVector2f(kDesignWidth * 0.5f, 842.0f), bOk ? Green : Amber, EGTUIAlign::Center);
		P.Label(FString::Printf(TEXT("%d of 4 entered "), R.Entered) + U(kMiddleDot) + FString::Printf(TEXT(" +%d acquisition points"), R.Points), FVector2f(kDesignWidth * 0.5f, 916.0f), White, EGTUIAlign::Center, kMinTextPx);
	}
	EndEnter();
}

// ---- 06 Debrief ------------------------------------------------------------------------------------------------------------

void FGTUIScreenKit::Debrief()
{
	using namespace GTUI;
	const FGTDebriefData& D = S.Debrief;
	P.FullBleed(WithAlpha(Night, C.bGalleryBackdrop ? 0.86f : 0.92f));

	Enter(0);
	const EGTAircraftId Aircraft = ResolveAircraft(S);
	P.Label(TEXT("After-action review ") + U(kMiddleDot) + TEXT(" ") + U(GTAircraftName(Aircraft)) + TEXT(" ") + U(kMiddleDot) + TEXT(" your track"), FVector2f(kMargin, kMargin), Amber);

	// The map of the run, fitted to the track, the route, the relay and the coverage band (map pass 2026-11-12: no radar site), filled edge to
	// edge with the imagery. The track is cyan where you were hidden and red where you were seen.
	const float Mx = kMargin;
	const float My = 100.0f;
	const float Mw = 1200.0f;
	const float Mh = 690.0f;
	P.Glass(FVector2f(Mx, My), FVector2f(Mw, Mh));
	double MinE = 0.0, MaxE = 0.0, MinN = 0.0, MaxN = 0.0;
	bool bRadarInside = false;
	if (DebriefMapBounds(S, MinE, MaxE, MinN, MaxN, bRadarInside))
	{
		const float Pad = 1.0f;   // inside the glass edge line
		const FVector2f Origin(Mx + Pad, My + Pad);
		const FVector2f Box(Mw - 2.0f * Pad, Mh - 2.0f * Pad);
		GTUIFillBox(C.Logos, S.Mission, MinE, MaxE, MinN, MaxN, Box);
		const FMapFit Fit = FitMap(MinE, MaxE, MinN, MaxN, Box.X, Box.Y);
		auto At = [&](double E, double N) { return Origin + FVector2f(MapX(Fit, E, MinE), MapY(Fit, N, MaxN)); };
		P.ClipBegin(Origin, Box);
		const FGTUIBasemap* Basemap = GTUIDrawBasemap(P, C.Logos, S.Mission, At, 0xA8A8A8);   // real imagery, dimmed (vector-only without it)
		for (int32 I = 1; I < 8; ++I)
		{
			const float Gx = Origin.X + Fit.OffsetX + Fit.Width * static_cast<float>(I) / 8.0f;
			P.Line(FVector2f(Gx, Origin.Y + Fit.OffsetY), FVector2f(Gx, Origin.Y + Fit.OffsetY + Fit.Height), WithAlpha(White, 0.05f), 1.0f);
		}
		for (int32 I = 1; I < 5; ++I)
		{
			const float Gy = Origin.Y + Fit.OffsetY + Fit.Height * static_cast<float>(I) / 5.0f;
			P.Line(FVector2f(Origin.X + Fit.OffsetX, Gy), FVector2f(Origin.X + Fit.OffsetX + Fit.Width, Gy), WithAlpha(White, 0.05f), 1.0f);
		}
		const FGTMissionBrief& M = S.Mission;
		if (M.Coverage.IsValid() && GTRadarRules()) { GTUIDrawCoverage(P, M.Coverage, At, 0.65f); }   // the ILLUSTRATIVE coverage band, softer than in flight, under the track
		if (M.Route.size() >= 2)
		{
			TArray<FVector2f> Pts;
			for (const FGTMapPoint& Pt : M.Route) { Pts.Add(At(Pt.EastM, Pt.NorthM)); }
			P.Poly(Pts, WithAlpha(Amber, 0.35f), 3.0f);
		}
		for (const FGTStructureInfo& I : M.Structures) { P.Dot(At(I.EastM, I.NorthM), 6.0f, StructureColor(I)); }
		const std::vector<FGTTrackPoint>& T = D.Track;
		size_t Start = 0;
		while (Start + 1 < T.size())
		{
			size_t End = Start + 1;
			while (End + 1 < T.size() && T[End].bSeen == T[Start + 1].bSeen) { ++End; }
			TArray<FVector2f> Seg;
			for (size_t K = Start; K <= End; ++K) { Seg.Add(At(T[K].EastM, T[K].NorthM)); }
			P.Poly(Seg, T[Start + 1].bSeen ? Red : Cyan, 7.0f);
			Start = End;
		}
		if (!T.empty())
		{
			P.Circle(At(T.front().EastM, T.front().NorthM), 12.0f, White, 3.0f, 24);
		}
		if (D.bCrashed)
		{
			// The point of impact: a cross, with the word beside it (2026-11-10).
			const FVector2f Hit = At(D.CrashEastM, D.CrashNorthM);
			P.CrossMark(Hit, 15.0f, Red, 5.0f);
			P.Circle(Hit, 24.0f, WithAlpha(Red, 0.8f), 3.0f, 24);
			P.Text(D.bCrashWall ? TEXT("IMPACT (WALL)") : TEXT("IMPACT"), EGTUIFont::Mono, kMinTextPx, Hit + FVector2f(0.0f, -62.0f), Red, EGTUIAlign::Center, 0.08f, true);
		}
		if (D.Outcome == EGTRunOutcome::Complete)
		{
			const FVector2f G = At(M.Relay.EastM, M.Relay.NorthM);
			P.RectOutline(G - FVector2f(11.0f, 11.0f), FVector2f(22.0f, 22.0f), TileBlue, 3.0f);
			P.Text(TEXT("RELAY REACHED"), EGTUIFont::Mono, kMinTextPx, G + FVector2f(-22.0f, -44.0f), TileBlue, EGTUIAlign::Right, 0.08f);
		}
		int32 Notes = 0;
		for (const FGTSeenSegment& Seg : D.SeenSegments)
		{
			if (Notes >= 3 || T.empty()) { break; }
			const double Mid = 0.5 * (Seg.StartSeconds + Seg.EndSeconds);
			size_t Best = 0;
			for (size_t K = 0; K < T.size(); ++K) { if (FMath::Abs(T[K].TimeSeconds - Mid) < FMath::Abs(T[Best].TimeSeconds - Mid)) { Best = K; } }
			const FVector2f Q = At(T[Best].EastM, T[Best].NorthM);
			P.FillTriangle(Q + FVector2f(-11.0f, -50.0f), Q + FVector2f(11.0f, -50.0f), Q + FVector2f(0.0f, -30.0f), Red);
			P.Text(U(FormatSeconds1(Seg.EndSeconds - Seg.StartSeconds)).ToUpper() + TEXT(" SEEN"), EGTUIFont::Mono, kMinTextPx, Q + FVector2f(0.0f, -82.0f), White, EGTUIAlign::Center, 0.06f, true);   // white: red text vanished on the red tier
			++Notes;
		}
		if (!T.empty() && D.FlightSeconds > 0.0)
		{
			size_t Best = 0;
			for (size_t K = 0; K < T.size(); ++K) { if (FMath::Abs(T[K].TimeSeconds - D.ReplayTimeSeconds) < FMath::Abs(T[Best].TimeSeconds - D.ReplayTimeSeconds)) { Best = K; } }
			const FVector2f Q = At(T[Best].EastM, T[Best].NorthM);
			P.Dot(Q, 9.0f, Amber);
			P.Circle(Q, 17.0f, WithAlpha(Amber, 0.8f), 3.0f, 24);
		}
		GTUIDrawBasemapCredit(P, Basemap, Origin, Box, true);
		P.ClipEnd();
		P.RoundRect(FVector2f(Mx, My), FVector2f(Mw, Mh), kPanelRadius, WithAlpha(Night, 0.0f), GlassEdge, 1.5f);   // the panel edge over the imagery
	}

	// The scrubber under the map, and the replay controls (play or pause, 1x 2x 4x): all clickable.
	Enter(1);
	{
		const float Sx0 = Mx;
		const float Sx1 = Mx + Mw;
		const float Sy = My + Mh + 38.0f;
		const FGTUITarget Scrub = GTUIMakeTarget(EGTUITargetKind::ReplayScrub);
		const bool bScrubHover = P.IsHovered(Scrub);
		P.Rect(FVector2f(Sx0, Sy), FVector2f(Sx1 - Sx0, bScrubHover ? 12.0f : 8.0f), WithAlpha(Cyan, 0.7f));
		P.RegisterTarget(Scrub, FVector2f(Sx0, Sy - 16.0f), FVector2f(Sx1 - Sx0, 44.0f));
		if (D.FlightSeconds > 0.0)
		{
			for (const FGTSeenSegment& Seg : D.SeenSegments)
			{
				const float A0 = Sx0 + (Sx1 - Sx0) * Clamp01(static_cast<float>(Seg.StartSeconds / D.FlightSeconds));
				const float A1 = Sx0 + (Sx1 - Sx0) * Clamp01(static_cast<float>(Seg.EndSeconds / D.FlightSeconds));
				P.Rect(FVector2f(A0, Sy), FVector2f(FMath::Max(4.0f, A1 - A0), bScrubHover ? 12.0f : 8.0f), Red);
			}
			const float Hx = Sx0 + (Sx1 - Sx0) * Clamp01(static_cast<float>(D.ReplayTimeSeconds / D.FlightSeconds));
			P.Rect(FVector2f(Hx - 3.0f, Sy - 12.0f), FVector2f(6.0f, 32.0f), Amber);
		}
		P.Text(TEXT("0:00"), EGTUIFont::Mono, kMinTextPx, FVector2f(Sx0, Sy + 22.0f), Label);
		P.Text(U(FormatClock(D.FlightSeconds)), EGTUIFont::Mono, kMinTextPx, FVector2f(Sx1, Sy + 22.0f), Label, EGTUIAlign::Right);
		const float Rx = Sx0 + 0.5f * (Sx1 - Sx0) - 150.0f;
		const FGTUITarget PlayPause = GTUIMakeTarget(EGTUITargetKind::ReplayPlayPause);
		const bool bPlayHover = P.IsHovered(PlayPause);
		if (bPlayHover) { P.RoundRect(FVector2f(Rx - 12.0f, Sy + 14.0f), FVector2f(166.0f, 44.0f), 8.0f, WithAlpha(Amber, 0.12f), WithAlpha(Amber, 0.8f), 2.0f); }
		if (D.bReplayPlaying) { P.FillTriangle(FVector2f(Rx, Sy + 24.0f), FVector2f(Rx, Sy + 48.0f), FVector2f(Rx + 20.0f, Sy + 36.0f), Amber); }
		else { P.Rect(FVector2f(Rx, Sy + 24.0f), FVector2f(7.0f, 24.0f), Amber); P.Rect(FVector2f(Rx + 13.0f, Sy + 24.0f), FVector2f(7.0f, 24.0f), Amber); }
		P.Label(TEXT("Replay"), FVector2f(Rx + 34.0f, Sy + 22.0f), White);
		P.RegisterTarget(PlayPause, FVector2f(Rx - 12.0f, Sy + 14.0f), FVector2f(166.0f, 44.0f));
		const int32 Rates[3] = { 1, 2, 4 };
		for (int32 I = 0; I < 3; ++I)
		{
			const FGTUITarget RateTarget = GTUIMakeTarget(EGTUITargetKind::ReplayRate, Rates[I]);
			const FVector2f RatePos(Rx + 150.0f + 62.0f * static_cast<float>(I), Sy + 22.0f);
			const bool bHover = P.IsHovered(RateTarget);
			if (bHover) { P.RoundRect(RatePos + FVector2f(-8.0f, -6.0f), FVector2f(58.0f, 40.0f), 8.0f, WithAlpha(Amber, 0.12f), WithAlpha(Amber, 0.8f), 2.0f); }
			P.Text(FString::Printf(TEXT("%dX"), Rates[I]), EGTUIFont::Mono, kMinTextPx, RatePos, D.ReplayRate == Rates[I] || bHover ? Amber : Mute, EGTUIAlign::Left, 0.04f);
			P.RegisterTarget(RateTarget, RatePos + FVector2f(-8.0f, -6.0f), FVector2f(58.0f, 40.0f));
		}
	}

	// The right column: what happened, the numbers, the initials.
	Enter(2);
	const float Rx0 = Mx + Mw + 46.0f;
	const float Rw = kDesignWidth - kMargin - Rx0;
	const FRgba HeadColor = D.Outcome == EGTRunOutcome::Complete ? Cyan : ((D.Outcome == EGTRunOutcome::Locked || D.Outcome == EGTRunOutcome::Crashed) ? Red : Amber);
	P.Text(U(OutcomeHeadline(D.Outcome)), EGTUIFont::Display, 80.0f, FVector2f(Rx0, 96.0f), HeadColor, EGTUIAlign::Left, 0.0f, true);
	float Yl = 186.0f;
	for (const FString& Line : P.Wrap(U(OutcomeLine(D.Outcome)), EGTUIFont::Sans, 26.0f, Rw))
	{
		P.Text(Line, EGTUIFont::Sans, 26.0f, FVector2f(Rx0, Yl), Text);
		Yl += 34.0f;
	}
	if (!D.AcquisitionLine.empty())
	{
		P.Text(U(D.AcquisitionLine), EGTUIFont::Sans, 26.0f, FVector2f(Rx0, Yl), D.bAcquisitionSuccess ? Cyan : Amber);   // layout unverified: runs under the outcome line, above the stats at Gy
	}

	Enter(3);
	const float Gy = 290.0f;
	const float ColW = 0.5f * Rw;
	// With the valley-run score lines (D.bScore) the two stat rows are a little smaller, so the score cells fit above the initials.
	const std::vector<FScoreCell> Cells = DebriefScoreCells(D);
	const bool bScoreLines = !Cells.empty();
	const float StatPx = bScoreLines ? 56.0f : 72.0f;
	const float Row2 = bScoreLines ? 100.0f : 125.0f;
	DrawStatBlock(FVector2f(Rx0, Gy), TEXT("Flight time"), U(FormatClock(D.FlightSeconds)), White, StatPx);
	if (GTRadarRules()) DrawStatBlock(FVector2f(Rx0 + ColW, Gy), TEXT("Seen"), U(FormatSeconds1(D.ExposureSeconds)), D.ExposureSeconds > 0.05 ? Red : Cyan, StatPx);
	if (D.bHasClosestCall)
	{
		DrawStatBlock(FVector2f(Rx0, Gy + Row2), TEXT("Closest call"), U(FormatMargin(D.ClosestCallM)), D.ClosestCallM >= 0.0 ? Cyan : Red, StatPx);
	}
	if (D.bRankKnown && D.Rank > 0)
	{
		DrawStatBlock(FVector2f(Rx0 + ColW, Gy + Row2), TEXT("Rank today"), FString::Printf(TEXT("#%d"), D.Rank), Amber, StatPx);
	}
	else if (bScoreLines)
	{
		DrawStatBlock(FVector2f(Rx0 + ColW, Gy + Row2), TEXT("Score"), U(DebriefScoreTotal(D)), Amber, StatPx);
	}
	else if (D.ParSeconds > 0.0)
	{
		DrawStatBlock(FVector2f(Rx0 + ColW, Gy + Row2), TEXT("Par time"), U(FormatPar(D.ParSeconds)), White, StatPx);
	}
	if (bScoreLines)
	{
		// The score lines, two to a row: relay, gates (only with gates), close and hidden, time, seen. Points right-aligned in each half.
		const float Sy = Gy + 2.0f * Row2;
		P.Label(D.ParSeconds > 0.0 ? TEXT("How the score adds up ") + U(kMiddleDot) + TEXT(" par ") + U(FormatPar(D.ParSeconds)) : FString(TEXT("How the score adds up")), FVector2f(Rx0, Sy));
		for (size_t I = 0; I < Cells.size(); ++I)
		{
			const float Cx = Rx0 + (I % 2 == 0 ? 0.0f : ColW + 10.0f);
			const float Cy = Sy + 30.0f + 28.0f * static_cast<float>(I / 2);
			const float Cw = ColW - 10.0f;
			P.Text(U(Cells[I].Text), EGTUIFont::Mono, kMinTextPx, FVector2f(Cx, Cy), Text, EGTUIAlign::Left, 0.02f);
			P.Text(U(Cells[I].Points), EGTUIFont::Mono, kMinTextPx, FVector2f(Cx + Cw, Cy), Cells[I].bPenalty ? Red : Cyan, EGTUIAlign::Right, 0.02f);
		}
		if (GTRadarRules() && D.FacilitiesHidden + D.FacilitiesSeen > 0)
		{
			const float Fy = Sy + 30.0f + 28.0f * static_cast<float>((Cells.size() + 1) / 2) + 4.0f;
			P.Text(FString::Printf(TEXT("FACILITIES %d HIDDEN "), D.FacilitiesHidden) + U(kMiddleDot) + FString::Printf(TEXT(" %d SEEN"), D.FacilitiesSeen),
				EGTUIFont::Mono, kMinTextPx, FVector2f(Rx0, Fy), Mute, EGTUIAlign::Left, 0.02f);
		}
	}
	else if (GTRadarRules() && D.FacilitiesHidden + D.FacilitiesSeen > 0)
	{
		const float Fy = Gy + 258.0f;
		P.Label(TEXT("Facilities at the relay site"), FVector2f(Rx0, Fy));
		P.Text(FString::Printf(TEXT("%d HIDDEN"), D.FacilitiesHidden), EGTUIFont::Mono, 28.0f, FVector2f(Rx0, Fy + 30.0f), Cyan, EGTUIAlign::Left, 0.04f);
		P.Text(FString::Printf(TEXT("%d SEEN"), D.FacilitiesSeen), EGTUIFont::Mono, 28.0f, FVector2f(Rx0 + 210.0f, Fy + 30.0f), Red, EGTUIAlign::Left, 0.04f);
	}

	// Initials: stick up and down sets the letter, left and right move. With the mouse: the small arrows above and below each letter.
	Enter(4);
	{
		const float Iy = 640.0f;
		P.Label(TEXT("Initials"), FVector2f(Rx0, Iy));
		const float BoxY = Iy + 30.0f;
		for (int32 I = 0; I < 3; ++I)
		{
			const float Bx = Rx0 + 78.0f * static_cast<float>(I);
			const bool bCursor = I == D.InitialsCursor;
			P.RoundRect(FVector2f(Bx, BoxY), FVector2f(66.0f, 150.0f), 6.0f, WithAlpha(White, 0.05f), bCursor ? Amber : WithAlpha(White, 0.25f), bCursor ? 3.0f : 1.5f);
			P.RegisterTarget(GTUIMakeTarget(EGTUITargetKind::InitialLetter, I, 0), FVector2f(Bx, BoxY), FVector2f(66.0f, 150.0f));
			const char Letter[2] = { D.Initials[I] ? D.Initials[I] : '-', 0 };
			P.Text(U(Letter), EGTUIFont::Display, 72.0f, FVector2f(Bx + 33.0f, BoxY + 38.0f), White, EGTUIAlign::Center);
			for (int32 Dir = 1; Dir >= -1; Dir -= 2)
			{
				const FGTUITarget Arrow = GTUIMakeTarget(EGTUITargetKind::InitialLetter, I, Dir);
				const bool bHover = P.IsHovered(Arrow);
				const float Ay = Dir > 0 ? BoxY + 6.0f : BoxY + 150.0f - 34.0f;
				P.RegisterTarget(Arrow, FVector2f(Bx, Ay - 2.0f), FVector2f(66.0f, 32.0f));
				const FRgba ArrowColor = bHover ? Amber : WithAlpha(White, 0.55f);
				if (Dir > 0) { P.FillTriangle(FVector2f(Bx + 33.0f, Ay), FVector2f(Bx + 21.0f, Ay + 18.0f), FVector2f(Bx + 45.0f, Ay + 18.0f), ArrowColor); }
				else { P.FillTriangle(FVector2f(Bx + 21.0f, Ay + 8.0f), FVector2f(Bx + 45.0f, Ay + 8.0f), FVector2f(Bx + 33.0f, Ay + 26.0f), ArrowColor); }
			}
		}
		P.Text(TEXT("ARROWS OR CLICK"), EGTUIFont::Mono, kMinTextPx, FVector2f(Rx0 + 250.0f, BoxY + 60.0f), Mute, EGTUIAlign::Left, 0.06f);
	}

	Enter(6);
	{
		FPrompt Next = ActionPrompt("confirm");
		PromptPill(Next, D.bCrashed ? TEXT("Fly again") : TEXT("What you just saw"), FVector2f(Rx0, GTUIFlightBottom - 80.0f), GTUIMakeTarget(EGTUITargetKind::PromptA), false, true);
	}
	EndEnter();
}

// ---- 06B What you just saw -------------------------------------------------------------------------------------------------

void FGTUIScreenKit::Recap()
{
	using namespace GTUI;
	const FGTDebriefData& D = S.Debrief;
	P.FullBleed(WithAlpha(Night, C.bGalleryBackdrop ? 0.84f : 0.90f));
	const EGTAircraftId Aircraft = ResolveAircraft(S);
	// The next visitor steps up: a click anywhere goes back to the Wall (the flow's guard time still applies).
	P.RegisterTarget(GTUIMakeTarget(EGTUITargetKind::RecapContinue), FVector2f(0.0f, 0.0f), FVector2f(kDesignWidth, kDesignHeight));

	// The header line: this flight, from the real result. A rank only when the leaderboard knows it.
	Enter(0);
	{
		FString Line = TEXT("Terrain Run ") + U(kMiddleDot) + TEXT(" your flight ") + U(kMiddleDot) + TEXT(" ") + U(GTAircraftName(Aircraft));
		if (D.bValid)
		{
			Line += TEXT(" ") + U(kMiddleDot) + TEXT(" ") + U(FormatClock(D.FlightSeconds));
			if (GTRadarRules()) { Line += TEXT(" ") + U(kMiddleDot) + TEXT(" ") + U(FormatSeconds1(D.ExposureSeconds)) + TEXT(" seen"); }
			if (D.bRankKnown && D.Rank > 0) { Line += FString::Printf(TEXT(" %s rank #%d today"), *U(kMiddleDot), D.Rank); }
		}
		P.Label(Line, FVector2f(kMargin + 4.0f, kMargin), Amber);
	}
	Enter(1);
	P.Text(TEXT("WHAT YOU JUST SAW"), EGTUIFont::Display, 112.0f, FVector2f(kMargin, 88.0f), White, EGTUIAlign::Left, 0.0f, true);
	P.Text(TEXT("All of it was streamed live. Here is what Cesium was doing, in the order you met it."), EGTUIFont::Sans, 30.0f, FVector2f(kMargin + 4.0f, 226.0f), Text);

	// The cards: only what ran in this flight, renumbered with no gaps; the grid reflows when one is missing.
	const std::vector<FCapabilityCard> Cards = BuildCapabilityCards(S.Capabilities);
	const float Cx = kMargin;
	const float Cw = 1180.0f;
	const float Top = 300.0f;
	const FRows Rows = StackRows(static_cast<int32>(Cards.size()), GTUIFlightBottom - Top, 176.0f, 14.0f);
	for (size_t I = 0; I < Cards.size(); ++I)
	{
		Enter(2 + static_cast<int32>(I));
		const FCapabilityCard& K = Cards[I];
		const float Cy = Top + static_cast<float>(I) * (Rows.RowHeight + Rows.Gap);
		P.Glass(FVector2f(Cx, Cy), FVector2f(Cw, Rows.RowHeight));
		P.Text(U(K.Number), EGTUIFont::Display, 64.0f, FVector2f(Cx + 24.0f, Cy + 12.0f), Amber);
		float Yn = Cy + 12.0f;
		for (const FString& Line : P.Wrap(U(K.Name).ToUpper(), EGTUIFont::Display, 40.0f, 330.0f))
		{
			P.Text(Line, EGTUIFont::Display, 40.0f, FVector2f(Cx + 118.0f, Yn), White);
			Yn += 44.0f;
		}
		if (!K.SeenText.empty())
		{
			P.Text(U(K.SeenText).ToUpper(), EGTUIFont::Mono, kMinTextPx, FVector2f(Cx + 118.0f, Cy + Rows.RowHeight - 38.0f), Label, EGTUIAlign::Left, 0.04f);
		}
		float Ys = Cy + 14.0f;
		for (const FString& Line : P.Wrap(U(K.Sentence), EGTUIFont::Sans, 26.0f, Cw - 500.0f))
		{
			P.Text(Line, EGTUIFont::Sans, 26.0f, FVector2f(Cx + 470.0f, Ys), Text);
			Ys += 33.0f;
		}
		float Xd = Cx + 470.0f;
		const float Yd = Cy + Rows.RowHeight - 38.0f;
		if (!K.Detail.empty())
		{
			Xd += P.Text(U(K.Detail).ToUpper(), EGTUIFont::Mono, kMinTextPx, FVector2f(Xd, Yd), TileBlue, EGTUIAlign::Left, 0.04f).X + 18.0f;
		}
		if (K.bTechnologyPreview)
		{
			const FString Tag = U(kTechnologyPreview).ToUpper();
			const float Tw = P.MeasureText(Tag, EGTUIFont::Mono, kMinTextPx, 0.06f).X + 26.0f;
			P.RoundRect(FVector2f(Xd, Yd - 4.0f), FVector2f(Tw, 34.0f), 17.0f, FRgba{ 0.0f, 0.0f, 0.0f, 0.0f }, Amber, 2.0f);
			P.Text(Tag, EGTUIFont::Mono, kMinTextPx, FVector2f(Xd + 13.0f, Yd), Amber, EGTUIAlign::Left, 0.06f);
		}
	}

	// Take it with you: the flight code as text, and the same code as a QR link.
	Enter(2);
	const float Rx0 = Cx + Cw + 46.0f;
	const float Rw = kDesignWidth - kMargin - Rx0;
	P.Label(TEXT("Take it with you"), FVector2f(Rx0, kMargin), Amber);
	P.Text(TEXT("YOUR FLIGHT,"), EGTUIFont::Display, 80.0f, FVector2f(Rx0, 90.0f), White, EGTUIAlign::Left, 0.0f, true);
	P.Text(TEXT("AND THE"), EGTUIFont::Display, 80.0f, FVector2f(Rx0, 90.0f + 72.0f), White, EGTUIAlign::Left, 0.0f, true);
	P.Text(TEXT("DETAILS"), EGTUIFont::Display, 80.0f, FVector2f(Rx0, 90.0f + 144.0f), Amber, EGTUIAlign::Left, 0.0f, true);
	float Yc = 346.0f;
	for (const FString& Line : P.Wrap(TEXT("A card appears only for what ran in your flight. The numbers come from your session log."), EGTUIFont::Sans, 26.0f, Rw))
	{
		P.Text(Line, EGTUIFont::Sans, 26.0f, FVector2f(Rx0, Yc), Text);
		Yc += 34.0f;
	}
	Enter(3);
	if (!S.ShortCode.empty())
	{
		// The panel grew from 170 to 226 high (top 548 -> 492, bottom stays 718, clear of the Next flight pill at 740) to hold the QR
		// tile on its right: the follow-up link as a QR code, dark modules on a white tile with a 4-module quiet zone, whole pixels per module.
		const float By = 492.0f;
		const float PanelH = 226.0f;
		const FGTQrCode Qr = GTQrEncode(GTFollowUpUrl(S.ShortCode));
		const int QrTotal = Qr.Size + 8;
		const int QrPx = Qr.IsValid() ? std::max(3, 170 / QrTotal) : 0;
		const float QrSide = static_cast<float>(QrTotal * QrPx);
		const float QrRight = Rx0 + Rw - 24.0f;
		const float QrLeft = QrRight - QrSide;
		const float QrTop = By + 14.0f;
		P.Glass(FVector2f(Rx0, By), FVector2f(Rw, PanelH));
		P.Brackets(FVector2f(Rx0 + 12.0f, By + 12.0f), FVector2f(Rw - 24.0f, PanelH - 24.0f), WithAlpha(Amber, 0.9f), 28.0f, 2.0f);
		P.Label(TEXT("Your flight code"), FVector2f(Rx0 + 30.0f, By + 34.0f));
		const FString CodeText = U(S.ShortCode).ToUpper();
		const float CodeAvail = Qr.IsValid() ? (QrLeft - 24.0f) - (Rx0 + 30.0f) : Rw - 60.0f;
		const float CodeWide = P.MeasureText(CodeText, EGTUIFont::Mono, 68.0f, 0.1f).X;
		const float CodePx = CodeWide > CodeAvail ? 68.0f * CodeAvail / CodeWide : 68.0f;
		P.Text(CodeText, EGTUIFont::Mono, CodePx, FVector2f(Rx0 + 30.0f, By + 72.0f), White, EGTUIAlign::Left, 0.1f);
		if (Qr.IsValid())
		{
			P.RoundRect(FVector2f(QrLeft, QrTop), FVector2f(QrSide, QrSide), 10.0f, White, FRgba{ 0.0f, 0.0f, 0.0f, 0.0f }, 1.0f);
			for (int Row = 0; Row < Qr.Size; ++Row)
			{
				int Col = 0;
				while (Col < Qr.Size)
				{
					if (!Qr.Dark(Col, Row)) { ++Col; continue; }
					int Run = 1;
					while (Col + Run < Qr.Size && Qr.Dark(Col + Run, Row)) { ++Run; }
					P.Rect(FVector2f(QrLeft + static_cast<float>((Col + 4) * QrPx), QrTop + static_cast<float>((Row + 4) * QrPx)),
						FVector2f(static_cast<float>(Run * QrPx), static_cast<float>(QrPx)), Night);
					Col += Run;
				}
			}
			P.Text(TEXT("Scan to get your flight"), EGTUIFont::Sans, kMinTextPx, FVector2f(QrRight, QrTop + QrSide + 6.0f), Label, EGTUIAlign::Right);
		}
	}

	Enter(3);
	{
		FPrompt Done = ActionPrompt("confirm");
		PromptPill(Done, TEXT("Next flight"), FVector2f(Rx0, 740.0f), GTUIMakeTarget(EGTUITargetKind::PromptA));
	}

	// The two logos, unmodified and reversed on dark, bottom right and clear of the credits strip.
	Enter(4);
	DrawLogoPair(FVector2f(kDesignWidth - kMargin, GTUIFlightBottom - 67.0f), 67.0f, 54.0f, EGTUIAlign::Right);
	EndEnter();
}
