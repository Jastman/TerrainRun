#include "UI/GTUIScreenKit.h"
#include "Arcade/GTArcadeCeiling.h"
#include "Arcade/GTArcadeMach.h"
#include "Arcade/GTArcadeScores.h"
#include "Arcade/GTArcadeVersus.h"
#include "Arcade/GTArcadeUnlocks.h"
#include "Scoring/GTScoring.h"
#include "UI/GTQrCode.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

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

	/** TARGET ACQUISITION input glyph (Jake, 2026-11-13 / GEM-R2: real Xbox Series button icons when a pad is in use, vector fallback for keyboard or missing files).
	 *  Tinted by the slot colour (white idle, yellow active, green right, red wrong). Centred on Mid, fits inside about 84 px. */
	void GTUIDrawInputGlyph(FGTUIPainter& P, const FGTUILogos& Logos, const std::string& Name, FVector2f Mid, const GTUI::FRgba& Tint)
	{
		using namespace GTUI;
		FVector2f Direction(0.0f, 0.0f);
		if (Name == "UP") { Direction.Y = -1.0f; }
		else if (Name == "DOWN") { Direction.Y = 1.0f; }
		else if (Name == "LEFT") { Direction.X = -1.0f; }
		else if (Name == "RIGHT") { Direction.X = 1.0f; }
		if (Direction.X != 0.0f || Direction.Y != 0.0f)
		{
			const FVector2f Side(-Direction.Y, Direction.X);
			const FVector2f Tip = Mid + Direction * 21.0f;
			const FVector2f Shoulder = Tip - Direction * 16.0f;
			P.RoundRect(Mid - FVector2f(34.0f, 34.0f), FVector2f(68.0f, 68.0f), 10.0f, WithAlpha(Tint, 0.20f), Tint, 3.0f);
			P.Line(Mid - Direction * 20.0f, Tip, Tint, 5.0f);
			P.Line(Shoulder + Side * 16.0f, Tip, Tint, 5.0f);
			P.Line(Shoulder - Side * 16.0f, Tip, Tint, 5.0f);
			return;
		}
		// ARCADE: on the cabinet every pad glyph is the round cap that carries it (GTUI::CabinetFace, the same letters as the prompt pills), drawn like A B X Y, never the Xbox art.
		const bool bCabinet = GTUI::CabinetPrompts();
		const std::string Face = bCabinet ? GTUI::CabinetFace(Name) : Name;
		const bool bCabinetCap = bCabinet && Face.size() == 1 && Face[0] >= 'A' && Face[0] <= 'H';
		const FString GlyphText = FString(UTF8_TO_TCHAR(Face.c_str()));
		// [Gemini GEM-R2] Render real Xbox Series button PNG (A/B/X/Y/LB/RB/LT/RT) when loaded; keyboard keys (I/J/K/L/U/O/N/M) fall through to key cap.
		if (const FGTUILogo* XboxIcon = bCabinetCap ? nullptr : Logos.FindXboxIcon(GlyphText.ToUpper()))
		{
			P.ImageFitRect(XboxIcon->Brush.Get(), XboxIcon->Aspect, Mid - FVector2f(42.0f, 42.0f), FVector2f(84.0f, 84.0f), Tint);
			return;
		}
		const FRgba Soft = WithAlpha(Tint, 0.20f);
		if (bCabinetCap || Name == "A" || Name == "B" || Name == "X" || Name == "Y")
		{
			P.Dot(Mid, 36.0f, Soft);
			P.Circle(Mid, 36.0f, Tint, 4.0f, 40);
			P.Text(GlyphText, EGTUIFont::Display, 46.0f, FVector2f(Mid.X, Mid.Y - 28.0f), Tint, EGTUIAlign::Center);
		}
		else if (Name == "LB" || Name == "RB")
		{
			P.RoundRect(FVector2f(Mid.X - 46.0f, Mid.Y - 34.0f), FVector2f(92.0f, 30.0f), 14.0f, Soft, Tint, 4.0f);
			P.Text(GlyphText, EGTUIFont::Display, 36.0f, FVector2f(Mid.X, Mid.Y - 2.0f), Tint, EGTUIAlign::Center);
		}
		else if (Name == "LT" || Name == "RT")
		{
			const FVector2f TL(Mid.X - 26.0f, Mid.Y - 38.0f), TR(Mid.X + 26.0f, Mid.Y - 38.0f), BR(Mid.X + 38.0f, Mid.Y - 2.0f), BL(Mid.X - 38.0f, Mid.Y - 2.0f);
			P.FillTriangle(TL, TR, BR, Soft);
			P.FillTriangle(TL, BR, BL, Soft);
			TArray<FVector2f> Edge;
			Edge.Add(TL); Edge.Add(TR); Edge.Add(BR); Edge.Add(BL);
			P.Poly(Edge, Tint, 4.0f, true);
			P.Text(GlyphText, EGTUIFont::Display, 36.0f, FVector2f(Mid.X, Mid.Y + 2.0f), Tint, EGTUIAlign::Center);
		}
		else
		{
			P.RoundRect(FVector2f(Mid.X - 34.0f, Mid.Y - 34.0f), FVector2f(68.0f, 68.0f), 10.0f, Soft, Tint, 3.0f);
			P.Text(GlyphText, EGTUIFont::Display, 46.0f, FVector2f(Mid.X, Mid.Y - 28.0f), Tint, EGTUIAlign::Center);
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
		const FString& CreditText = (bFull && !Map->CreditFull.IsEmpty()) ? Map->CreditFull : Map->Credit;
		if (CreditText.IsEmpty()) { return; }
		P.SetSmallTextAllowed(true);
		float Px = kFooterPx;
		while (Px > 12.0f && P.MeasureText(CreditText, EGTUIFont::Sans, Px, 0.0f).X > Box.X - 20.0f) { Px -= 1.0f; }
		P.Text(CreditText, EGTUIFont::Sans, Px, FVector2f(Origin.X + 10.0f, Origin.Y + Box.Y - Px - 7.0f), WithAlpha(White, 0.82f), EGTUIAlign::Left, 0.0f, true);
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

	/** The bounds of the CIRCULAR minimap (2026-12-02): a square centred on the route and relay whose inscribed circle holds all of them with the band padding to spare
	 *  (a circle loses the corners of the old rectangle, so the rectangle's own bounds would push the route off the edge). Falls back to the mission raster. */
	bool GTUICircleMapBounds(const FGTFlowSnapshot& S, double& MinE, double& MaxE, double& MinN, double& MaxN)
	{
		double BoxMinE = 0.0, BoxMaxE = 0.0, BoxMinN = 0.0, BoxMaxN = 0.0;
		if (!GTUIMapBounds(S, BoxMinE, BoxMaxE, BoxMinN, BoxMaxN)) { return false; }
		const FGTMissionBrief& M = S.Mission;
		const double CentreE = 0.5 * (BoxMinE + BoxMaxE), CentreN = 0.5 * (BoxMinN + BoxMaxN);
		double Radius = 0.5 * std::hypot(BoxMaxE - BoxMinE, BoxMaxN - BoxMinN);   // no route: the whole raster
		if (!M.Route.empty())
		{
			double Far = 0.0;
			for (const FGTMapPoint& Pt : M.Route) { Far = FMath::Max(Far, std::hypot(Pt.EastM - CentreE, Pt.NorthM - CentreN)); }
			if (M.bValid) { Far = FMath::Max(Far, std::hypot(M.Relay.EastM - CentreE, M.Relay.NorthM - CentreN)); }
			Radius = Far + GTUI::kMapBandPadM;
		}
		MinE = CentreE - Radius; MaxE = CentreE + Radius; MinN = CentreN - Radius; MaxN = CentreN + Radius;
		return Radius > 1.0;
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
	// Compact indicator (Jake, Nov 18; narrowed 2026-12-02 to the width of the circular minimap it sits above): the real margin number, one short state word and a slim
	// gauge under them. Same data and colours as before (HiddenMarginM is positive when hidden; never smoothed in the number). Radar rules only: the radar is off in the
	// shipped config, so this panel normally never draws.
	using namespace GTUI;
	const FGTLiveFlight& L = S.Live;
	const EMarginState State = ClassifyMargin(L.bFloorKnown, L.bSeen);
	const FRgba Col = MarginColor(State);
	const double Half = GaugeHalfRangeM(Aircraft);
	const float Height = MarginIndicatorRect().H;

	const FRgba SeenEdge = Red;
	P.Glass(Pos, FVector2f(Width, Height), false, State == EMarginState::Seen ? &SeenEdge : nullptr, State == EMarginState::Seen ? 3.0f : 1.0f);
	const FString Number = L.bFloorKnown ? GTUIMarginNumber(L.HiddenMarginM) : FString(TEXT("--"));
	constexpr float NumPx = 44.0f;
	const float NumberW = P.MeasureText(Number, EGTUIFont::Display, NumPx).X;
	P.Text(Number, EGTUIFont::Display, NumPx, Pos + FVector2f(16.0f, 8.0f), Col, EGTUIAlign::Left, 0.0f, true);
	P.Text(TEXT("m"), EGTUIFont::Mono, kMinTextPx, Pos + FVector2f(16.0f + NumberW + 6.0f, 28.0f), Label);
	const FString Word = State == EMarginState::Hidden ? FString(TEXT("HIDDEN")) : (State == EMarginState::Seen ? FString(TEXT("SEEN")) : FString(TEXT("NO FLOOR")));
	P.Text(Word, EGTUIFont::Mono, kMinTextPx, Pos + FVector2f(Width - 16.0f, 20.0f), Col, EGTUIAlign::Right, 0.06f);

	// Slim gauge across the full width: red on the seen side (left), cyan on the hidden side (right), a needle that glides.
	const float Bx0 = Pos.X + 16.0f;
	const float Bx1 = Pos.X + Width - 16.0f;
	const float Bh = 12.0f;
	const float By = Pos.Y + Height - 24.0f;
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

void FGTUIScreenKit::DrawClockPanel()
{
	// The strip's left wing (2026-12-02): the clock in big numerals and the par time under it. The aircraft's name is no longer written here (the aircraft is on screen).
	using namespace GTUI;
	const FGTLiveFlight& L = S.Live;
	const FPanelRect R = ClockPanelRect();
	P.Glass(FVector2f(R.X, R.Y), FVector2f(R.W, R.H));
	if (L.bHasClock)
	{
		// A mission with a countdown (ARCADE long missions): the time LEFT, big; amber under 30 s, red under 10 s and blinking; the checkpoints as pips under it, with "+NN S" when one
		// has just added time. Fixed layout: the pips and the flash sit where the par line sits on a booth mission.
		const double Left = L.ClockRemainingSeconds;
		const bool bRed = Left < 10.0 && L.bClockRunning;
		const bool bAmber = !bRed && Left < 30.0 && L.bClockRunning;
		const bool bBlinkOff = bRed && FMath::Fmod(static_cast<float>(A.TimeSeconds), 0.5f) >= 0.3f;
		const FRgba Ink = bRed ? Red : (bAmber ? Amber : White);
		P.Label(TEXT("Time left"), FVector2f(R.X + 16.0f, R.Y + 12.0f), bRed ? Red : (bAmber ? Amber : Label));
		P.Text(U(FormatClockTenths(Left)), EGTUIFont::Display, 68.0f, FVector2f(R.X + 16.0f, R.Y + 30.0f), bBlinkOff ? WithAlpha(Ink, 0.25f) : Ink, EGTUIAlign::Left, 0.0f, true);
		const float PipW = 26.0f, PipH = 20.0f, PipGap = 8.0f;
		float PipX = R.X + 16.0f;
		const float PipY = R.Y + 122.0f;
		for (int32 I = 0; I < L.CheckpointsTotal; ++I)
		{
			if (I < L.CheckpointsPassed) { P.RoundRect(FVector2f(PipX, PipY), FVector2f(PipW, PipH), 5.0f, Cyan, WithAlpha(Cyan, 0.0f), 0.0f); }
			else { P.RoundRect(FVector2f(PipX, PipY), FVector2f(PipW, PipH), 5.0f, WithAlpha(White, 0.05f), WithAlpha(White, 0.55f), 2.0f); }
			PipX += PipW + PipGap;
		}
		if (L.CheckpointsTotal > 0 && L.LastCheckpointAgeSeconds >= 0.0 && L.LastCheckpointAgeSeconds < 3.0 && L.LastCheckpointBonusSeconds > 0.0)
		{
			const float Fade = 1.0f - SmoothStep(Clamp01(static_cast<float>((L.LastCheckpointAgeSeconds - 2.0) / 1.0)));
			P.Text(FString::Printf(TEXT("+%d S"), FMath::RoundToInt(static_cast<float>(L.LastCheckpointBonusSeconds))), EGTUIFont::Display, 46.0f, FVector2f(R.X + R.W - 16.0f, R.Y + 98.0f), WithAlpha(Cyan, Fade), EGTUIAlign::Right, 0.0f, true);
		}
		return;
	}
	P.Label(TEXT("Time"), FVector2f(R.X + 16.0f, R.Y + 12.0f));
	P.Text(U(FormatClockTenths(L.ClockSeconds)), EGTUIFont::Display, 68.0f, FVector2f(R.X + 16.0f, R.Y + 30.0f), White, EGTUIAlign::Left, 0.0f, true);
	const double Par = L.ParSeconds > 0.0 ? L.ParSeconds : S.Mission.ParSeconds;
	if (Par > 0.0) { P.Label(TEXT("Par ") + U(FormatPar(Par)), FVector2f(R.X + 16.0f, R.Y + 118.0f), Label); }
}

void FGTUIScreenKit::DrawGatesPanel()
{
	// The strip's right wing (2026-12-02): the count in big numerals and the gate pips. The distance to the next gate moved to the gate marker (DrawNextGateMarker).
	using namespace GTUI;
	const FGTLiveFlight& L = S.Live;
	if (!L.bGates || L.GatesTotal <= 0) { return; }
	const FPanelRect Rect = GatesPanelRect();
	const float Rw = Rect.W;
	const float Rx = Rect.X;
	const float Ry = Rect.Y;
	const int Tier = GateStreakTier(L);
	const FRgba TierColour = Tier >= 3 ? White : (Tier == 2 ? Hex(0xFFD27A) : Amber);
	const FRgba TierEdge = TierColour;
	const float Beat = 0.75f + 0.25f * Pulse(A.TimeSeconds, Tier >= 3 ? 0.5f : 0.9f);
	P.Glass(FVector2f(Rx, Ry), FVector2f(Rw, Rect.H), false, Tier >= 1 ? &TierEdge : nullptr, Tier >= 3 ? 4.0f : (Tier >= 1 ? 2.0f : 1.0f));
	P.Label(TEXT("Gates"), FVector2f(Rx + 16.0f, Ry + 12.0f));
	// The combo and the points of each gate live in the score panel and the point deltas (UI/GTUIScoreHud.cpp); the panel's edge still takes the combo colour.
	P.Text(U(GateCounterText(L)), EGTUIFont::Display, 68.0f, FVector2f(Rx + 16.0f, Ry + 30.0f), White, EGTUIAlign::Left, 0.0f, true);

	// The count as pips: filled when passed, the next one highlighted, hollow when still to come, a red mark when missed.
	const std::vector<GTCue::EPip> Pips = GatePipStates(L);
	if (!Pips.empty())
	{
		const float Avail = Rw - 32.0f;
		const float Gap = 6.0f;
		const float N = static_cast<float>(Pips.size());
		const float Pw = FMath::Min(30.0f, (Avail - Gap * (N - 1.0f)) / N);
		const float Ph = 26.0f;
		const float Total = Pw * N + Gap * (N - 1.0f);
		float Px = Rx + 16.0f + 0.5f * (Avail - Total);
		const float Py = Ry + 120.0f;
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
	// Top right (the gate count is in the top strip now): never over the middle of the picture where the aircraft is.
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

void FGTUIScreenKit::DrawBriefMap(FVector2f Pos, FVector2f Size)
{
	// Brief route map (2026-11-28, Jake: "pre mission brief doesnt show track"). The 3D hologram can drop out (no georeference yet, tiles not
	// loaded), so the 2D card always shows the plan: imagery, the suggested route, the gates numbered in flight order, the start and the target.
	using namespace GTUI;
	const FGTMissionBrief& M = S.Mission;
	// [Gemini GEM-UI] Skip expensive glass blur behind opaque Bing basemap imagery; keep flat dark backing as fallback.
	if (C.Logos.FindBasemap(U(M.MissionId)) != nullptr)
	{
		P.RoundRect(Pos, Size, kPanelRadius, WithAlpha(Night, 0.88f), GlassEdge, 1.5f);
	}
	else
	{
		P.Glass(Pos, Size);
	}
	double MinE = 0.0, MaxE = 0.0, MinN = 0.0, MaxN = 0.0;
	if (!BriefMapBounds(M, MinE, MaxE, MinN, MaxN)) { return; }
	const FVector2f Origin = Pos + FVector2f(1.0f, 1.0f);
	const FVector2f Box = Size - FVector2f(2.0f, 2.0f);
	GTUIFillBox(C.Logos, M, MinE, MaxE, MinN, MaxN, Box);
	const FMapFit Fit = FitMap(MinE, MaxE, MinN, MaxN, Box.X, Box.Y);
	auto At = [&](double E, double N) { return Origin + FVector2f(MapX(Fit, E, MinE), MapY(Fit, N, MaxN)); };
	P.ClipBegin(Origin, Box);
	const FGTUIBasemap* Basemap = GTUIDrawBasemap(P, C.Logos, M, At, 0xB8B8B8);
	if (M.Route.size() >= 2)
	{
		TArray<FVector2f> Pts;
		for (const FGTMapPoint& Pt : M.Route) { Pts.Add(At(Pt.EastM, Pt.NorthM)); }
		P.Poly(Pts, WithAlpha(Night, 0.55f), 9.0f);   // dark under-stroke so the line reads on bright imagery
		P.Poly(Pts, Amber, 5.0f);
	}
	const FVector2f Start = At(M.Route.empty() ? M.Start.EastM : M.Route.front().EastM, M.Route.empty() ? M.Start.NorthM : M.Route.front().NorthM);
	P.Dot(Start, 12.0f, WithAlpha(Night, 0.6f));
	P.Circle(Start, 12.0f, White, 3.0f, 24);
	P.Text(TEXT("START"), EGTUIFont::Mono, kMinTextPx, Start + FVector2f(0.0f, 18.0f), White, EGTUIAlign::Center, 0.08f, true);
	for (int32 I = 0; I < static_cast<int32>(M.Gates.size()); ++I)
	{
		const FVector2f G = At(M.Gates[I].EastM, M.Gates[I].NorthM);
		P.Dot(G, 22.0f, WithAlpha(Night, 0.8f));
		P.Circle(G, 22.0f, Cyan, 3.5f, 32);
		P.Text(FString::FromInt(I + 1), EGTUIFont::Mono, 30.0f, G + FVector2f(0.0f, -0.62f * 30.0f), White, EGTUIAlign::Center);
	}
	const FVector2f T = At(M.Relay.EastM, M.Relay.NorthM);
	P.Dot(T, 15.0f, WithAlpha(Night, 0.7f));
	P.RectOutline(T - FVector2f(13.0f, 13.0f), FVector2f(26.0f, 26.0f), Yellow, 4.0f);
	P.Text(TEXT("TARGET"), EGTUIFont::Mono, kMinTextPx, T + FVector2f(0.0f, -50.0f), Yellow, EGTUIAlign::Center, 0.08f, true);
	GTUIDrawBasemapCredit(P, Basemap, Origin, Box, false);
	P.ClipEnd();
	P.RoundRect(Pos, Size, kPanelRadius, WithAlpha(Night, 0.0f), GlassEdge, 1.5f);
}

void FGTUIScreenKit::DrawMiniMap(FVector2f Centre, float Radius, bool bSeen)
{
	using namespace GTUI;
	// Circular minimap (2026-12-02, Jake: "make minimap circular"). The imagery is cropped to the circle by the painter (a rounded box that samples the texture),
	// the route is clipped to it, the relay marker and the aircraft arrow are held inside it. The radar coverage overlay and its tier key are not drawn here: the radar is
	// not part of the game and they were drawn into the corners of the old rectangle.
	const FRgba Edge = bSeen ? Red : WithAlpha(White, 0.40f);
	const float Rim = 3.0f;
	const float Inner = Radius - Rim;
	const FVector2f Origin = Centre - FVector2f(Inner, Inner);
	const FVector2f Box(2.0f * Inner, 2.0f * Inner);
	P.Dot(Centre, Radius, WithAlpha(Night, 0.88f));   // the dark disc under the imagery, and the whole look without any

	double MinE = 0.0, MaxE = 0.0, MinN = 0.0, MaxN = 0.0;
	if (!GTUICircleMapBounds(S, MinE, MaxE, MinN, MaxN))
	{
		P.Circle(Centre, Radius - 0.5f * Rim, Edge, Rim, 72);
		return;
	}
	const FGTMissionBrief& M = S.Mission;
	GTUIFillBox(C.Logos, M, MinE, MaxE, MinN, MaxN, Box);
	const FMapFit Fit = FitMap(MinE, MaxE, MinN, MaxN, Box.X, Box.Y);
	auto At = [&](double E, double N) { return Origin + FVector2f(MapX(Fit, E, MinE), MapY(Fit, N, MaxN)); };

	// Imagery: the part of the mission's basemap that the square box shows, as a circle.
	const FGTUIBasemap* Basemap = C.Logos.FindBasemap(U(M.MissionId));
	if (Basemap && Basemap->Brush.IsValid())
	{
		const FVector2f ImgTL = At(Basemap->MinEastM, Basemap->MaxNorthM);   // the whole basemap image on screen
		const FVector2f ImgBR = At(Basemap->MaxEastM, Basemap->MinNorthM);
		if (ImgBR.X - ImgTL.X > 1.0f && ImgBR.Y - ImgTL.Y > 1.0f)
		{
			const FVector2f UV0((Origin.X - ImgTL.X) / (ImgBR.X - ImgTL.X), (Origin.Y - ImgTL.Y) / (ImgBR.Y - ImgTL.Y));
			const FVector2f UV1((Origin.X + Box.X - ImgTL.X) / (ImgBR.X - ImgTL.X), (Origin.Y + Box.Y - ImgTL.Y) / (ImgBR.Y - ImgTL.Y));
			P.ImageCircleUV(Basemap->Brush.Get(), UV0, UV1, Centre, Inner, Hex(0xA0A0A0, 1.0f));   // real imagery, dimmed
		}
	}

	// The route, clipped to the circle (a dark under-stroke so the amber line reads on bright imagery).
	if (M.Route.size() >= 2)
	{
		TArray<FVector2f> Run;
		auto Flush = [&]()
		{
			if (Run.Num() >= 2)
			{
				P.Poly(Run, WithAlpha(Night, 0.75f), 7.0f);
				P.Poly(Run, WithAlpha(Amber, 0.85f), 4.0f);
			}
			Run.Reset();
		};
		FVector2f Prev = At(M.Route[0].EastM, M.Route[0].NorthM);
		for (size_t I = 1; I < M.Route.size(); ++I)
		{
			const FVector2f Cur = At(M.Route[I].EastM, M.Route[I].NorthM);
			float T0 = 0.0f, T1 = 1.0f;
			if (ClipSegmentToCircle(Prev.X, Prev.Y, Cur.X, Cur.Y, Centre.X, Centre.Y, Inner - 2.0f, T0, T1))
			{
				const FVector2f SegA = Prev + (Cur - Prev) * T0;
				const FVector2f SegB = Prev + (Cur - Prev) * T1;
				if (Run.Num() == 0 || T0 > 0.0f) { Flush(); Run.Add(SegA); }
				Run.Add(SegB);
				if (T1 < 1.0f) { Flush(); }
			}
			else { Flush(); }
			Prev = Cur;
		}
		Flush();
	}
	for (const FGTStructureInfo& I : M.Structures)
	{
		const FVector2f Q = At(I.EastM, I.NorthM);
		if ((Q - Centre).Size() < Inner - 8.0f) { P.Dot(Q, 5.0f, StructureColor(I)); }
	}
	// The relay: the blue square marker; if it ever falls outside the circle it is pinned to the inside of the rim.
	{
		FVector2f G = At(M.Relay.EastM, M.Relay.NorthM);
		const FVector2f Off = G - Centre;
		if (Off.Size() > Inner - 16.0f) { G = Centre + Off.GetSafeNormal() * (Inner - 16.0f); }
		P.RectOutline(G - FVector2f(10.0f, 10.0f), FVector2f(20.0f, 20.0f), TileBlue, 3.0f);
	}
	// The aircraft: an arrowhead pointing along its heading (clockwise from north), cyan while hidden, red with a white edge and a ring while seen.
	// Off the zoomed map it is held on the inside of the rim, so it is never lost.
	{
		const float Keep = 26.0f;
		FVector2f Q = At(S.Live.Position.EastM, S.Live.Position.NorthM);
		const FVector2f Off = Q - Centre;
		if (Off.Size() > Inner - Keep) { Q = Centre + Off.GetSafeNormal() * (Inner - Keep); }
		const float H = FMath::DegreesToRadians(static_cast<float>(S.Live.HeadingDegrees));
		const FVector2f Fwd(FMath::Sin(H), -FMath::Cos(H));
		const FVector2f Side(-Fwd.Y, Fwd.X);
		const float Nose = 24.0f, Tail = 14.0f, Half = 16.0f, Rim2 = 2.5f;
		if (bSeen)
		{
			P.Dot(Q, 34.0f, WithAlpha(Red, 0.30f));
			P.Circle(Q, 39.0f, WithAlpha(White, 0.95f), 3.0f, 44);
			P.Circle(Q, 34.0f, WithAlpha(Red, 0.95f), 5.0f, 40);
		}
		P.FillTriangle(Q + Fwd * (Nose + Rim2 * 1.6f), Q - Fwd * (Tail + Rim2) + Side * (Half + Rim2 * 1.4f), Q - Fwd * (Tail + Rim2) - Side * (Half + Rim2 * 1.4f),
			bSeen ? White : WithAlpha(Hex(0x081018), 0.9f));
		P.FillTriangle(Q + Fwd * Nose, Q - Fwd * Tail + Side * Half, Q - Fwd * Tail - Side * Half, bSeen ? Red : Cyan);
	}
	P.Circle(Centre, Radius - 0.5f * Rim, Edge, Rim, 72);   // the rim, over the imagery

	// The imagery credit (licence requirement) as one small line above the circle, on a dark chip, right-aligned with it.
	if (Basemap && !Basemap->Credit.IsEmpty())
	{
		P.SetSmallTextAllowed(true);
		const float Px = kFooterPx;
		const float W = P.MeasureText(Basemap->Credit, EGTUIFont::Sans, Px, 0.0f).X + 16.0f;
		const FVector2f ChipPos(Centre.X + Radius - W, Centre.Y - Radius - 20.0f);
		P.RoundRect(ChipPos, FVector2f(W, 20.0f), 4.0f, WithAlpha(Night, 0.62f), WithAlpha(Night, 0.0f), 0.0f);
		P.Text(Basemap->Credit, EGTUIFont::Sans, Px, FVector2f(ChipPos.X + 8.0f, ChipPos.Y + 1.0f), WithAlpha(White, 0.90f), EGTUIAlign::Left, 0.0f, false);
		P.SetSmallTextAllowed(false);
	}
}

void FGTUIScreenKit::DrawNavPod(EGTAircraftId Aircraft, bool bSeen)
{
	// Bottom right (2026-12-02): the circular minimap with the relay distance merged into a pill on its lower rim (a bearing arrow, "RELAY", the distance) and the altitude
	// and speed in one line under it. It replaces the Objective panel (top left), the height panel and the speed card (left column).
	using namespace GTUI;
	const FGTLiveFlight& L = S.Live;
	const FPanelRect Pod = MiniMapPodRect();
	const float Radius = 0.5f * kMiniMapDiameter;
	const FVector2f Centre(Pod.X + Radius, Pod.Y + 20.0f + Radius);
	DrawMiniMap(Centre, Radius, bSeen);

	// The relay pill, centred on the rim at the bottom.
	{
		const FString Dist = U(FormatDistance(L.DistanceToGoalM)).ToUpper();
		constexpr float PillH = 52.0f, PadL = 14.0f, ArrowS = 26.0f, Gap = 10.0f, PadR = 18.0f;
		const float LabelW = P.MeasureText(TEXT("RELAY"), EGTUIFont::Mono, kLabelPx, kLabelTracking).X;
		const float DistW = P.MeasureText(Dist, EGTUIFont::Display, 44.0f).X;
		const float PillW = PadL + ArrowS + Gap + LabelW + Gap + DistW + PadR;
		const FVector2f PillPos(Centre.X - 0.5f * PillW, Centre.Y + Radius - 0.5f * PillH);
		P.Glass(PillPos, FVector2f(PillW, PillH));
		const float Bearing = static_cast<float>(GTCue::RelativeBearingDegrees(L.HeadingDegrees, L.Position.EastM, L.Position.NorthM, S.Mission.Relay.EastM, S.Mission.Relay.NorthM));
		const float Rad = FMath::DegreesToRadians(Bearing);
		const FVector2f Fwd(FMath::Sin(Rad), -FMath::Cos(Rad));   // up is straight ahead
		const FVector2f Side(-Fwd.Y, Fwd.X);
		const FVector2f Q(PillPos.X + PadL + 0.5f * ArrowS, PillPos.Y + 0.5f * PillH);
		P.FillTriangle(Q + Fwd * 13.0f, Q - Fwd * 10.0f + Side * 11.0f, Q - Fwd * 10.0f - Side * 11.0f, Amber);
		const float Tx = PillPos.X + PadL + ArrowS + Gap;
		P.Label(TEXT("Relay"), FVector2f(Tx, PillPos.Y + 15.0f), Label);
		P.Text(Dist, EGTUIFont::Display, 44.0f, FVector2f(Tx + LabelW + Gap, PillPos.Y + 4.0f), Amber, EGTUIAlign::Left, 0.0f, true);
	}

	// Altitude above the ground and speed, one line under the circle. Altitude warns like the old height panel did (amber, then red, near the ground); the speed is
	// metres a second for a multirotor, knots for a fixed wing (as the old speed card did). The line is centred under the circle and, when it is wider than the block
	// (the Halcyon with its Mach number), grows to the left from the right margin.
	{
		const bool bMulti = (Aircraft == EGTAircraftId::Lantern || Aircraft == EGTAircraftId::Moth || Aircraft == EGTAircraftId::Wren);
		const double WarnAglM = bMulti ? 15.0 : 40.0;
		const double DangerAglM = bMulti ? 7.0 : 18.0;
		const bool bAglDanger = L.bAglKnown && L.bClockRunning && !L.bCrashed && L.AglM < DangerAglM;
		const bool bAglWarn = !bAglDanger && L.bAglKnown && L.bClockRunning && !L.bCrashed && L.AglM < WarnAglM;
		const FRgba AglInk = bAglDanger ? Red : (bAglWarn ? Amber : White);
		const FString Alt = Aircraft == EGTAircraftId::Nightjar ? FString(TEXT("ALT ")) + UTF8_TO_TCHAR(GTArcade::FeetText(L.AltitudeM).c_str())   // ANTIPODE: feet above the ellipsoid
			: (L.bAglKnown ? FString::Printf(TEXT("ALT %d M"), FMath::Max(0, FMath::RoundToInt(static_cast<float>(L.AglM)))) : FString(TEXT("ALT --")));
		const FString Speed = bMulti ? FString::Printf(TEXT("%d M/S"), FMath::Max(0, FMath::RoundToInt(static_cast<float>(L.SpeedMps))))
			: FString::Printf(TEXT("%d KTS"), FMath::Max(0, FMath::RoundToInt(static_cast<float>(L.SpeedMps * 1.94384449))));
		// The Halcyon also shows its Mach number from M0.45 (amber), as the old speed card did.
		const double Mach = GTArcade::MachNumber(L.SpeedMps, L.AltitudeM);
		const FString MachText = ((Aircraft == EGTAircraftId::Halcyon || Aircraft == EGTAircraftId::Nightjar) && Mach >= 0.45) ? FString::Printf(TEXT("M%.2f"), Mach) : FString();
		constexpr float Px = 24.0f, Tracking = 0.06f, PadX = 16.0f, SepW = 34.0f, PillH = 34.0f;
		const float AltW = P.MeasureText(Alt, EGTUIFont::Mono, Px, Tracking).X;
		const float SpdW = P.MeasureText(Speed, EGTUIFont::Mono, Px, Tracking).X;
		const float MachW = MachText.IsEmpty() ? 0.0f : SepW + P.MeasureText(MachText, EGTUIFont::Mono, Px, Tracking).X;
		const float PillW = PadX + AltW + SepW + SpdW + MachW + PadX;
		float PillX = Centre.X - 0.5f * PillW;   // centred under the circle, but never past the right margin
		if (PillX + PillW > Pod.X + Pod.W) { PillX = Pod.X + Pod.W - PillW; }
		const FVector2f PillPos(PillX, Pod.Y + Pod.H - PillH);
		P.Glass(PillPos, FVector2f(PillW, PillH), false, bAglDanger ? &Red : (bAglWarn ? &Amber : nullptr), (bAglDanger || bAglWarn) ? 2.0f : 1.0f);
		const float Ty = PillPos.Y + 0.5f * (PillH - Px * 1.1f);
		P.Text(Alt, EGTUIFont::Mono, Px, FVector2f(PillPos.X + PadX, Ty), AglInk, EGTUIAlign::Left, Tracking);
		P.Text(U(kMiddleDot), EGTUIFont::Mono, Px, FVector2f(PillPos.X + PadX + AltW + 0.5f * SepW, Ty), Mute, EGTUIAlign::Center);
		P.Text(Speed, EGTUIFont::Mono, Px, FVector2f(PillPos.X + PadX + AltW + SepW, Ty), White, EGTUIAlign::Left, Tracking);
		if (!MachText.IsEmpty())
		{
			P.Text(U(kMiddleDot), EGTUIFont::Mono, Px, FVector2f(PillPos.X + PadX + AltW + SepW + SpdW + 0.5f * SepW, Ty), Mute, EGTUIAlign::Center);
			P.Text(MachText, EGTUIFont::Mono, Px, FVector2f(PillPos.X + PadX + AltW + SepW + SpdW + SepW, Ty), Amber, EGTUIAlign::Left, Tracking);
		}
	}
}

void FGTUIScreenKit::DrawNextGateReadout(const FString& Label, FVector2f Anchor, float ViewWidth, EGTUIAlign Align)
{
	using namespace GTUI;
	if (Label.IsEmpty()) { return; }
	constexpr float Px = 38.0f, Tracking = 0.04f, Margin = 12.0f;
	const FVector2f Pad(15.0f, 8.0f);
	const FVector2f Size = P.MeasureText(Label, EGTUIFont::Mono, Px, Tracking) + 2.0f * Pad;
	// Centre below the brackets, or vertically centre alongside the arrow, without crossing the view edge.
	const float Left = Align == EGTUIAlign::Center ? Anchor.X - 0.5f * Size.X : (Align == EGTUIAlign::Right ? Anchor.X - Size.X : Anchor.X);
	const FVector2f Pos(FMath::Clamp(Left, Margin, FMath::Max(Margin, ViewWidth - Size.X - Margin)),
		Align == EGTUIAlign::Center ? Anchor.Y : Anchor.Y - 0.5f * Size.Y);
	P.RoundRect(Pos, Size, 8.0f, WithAlpha(Night, 0.94f), WithAlpha(Amber, 0.5f), 1.5f);
	P.Text(Label, EGTUIFont::Mono, Px, Pos + Pad, White, EGTUIAlign::Left, Tracking);
}

void FGTUIScreenKit::DrawNextGateMarker()
{
	// The next gate (2026-12-02): corner brackets with "NEXT 34 M" under them while the whole ring is in view, the edge arrow with the same label when it is not (the chase
	// camera looks down, so the ring is often above or beside the frame). Both stay under the top strip, the point deltas and (when it is up) the terrain warning.
	using namespace GTUI;
	const FGTLiveFlight& L = S.Live;
	if (!L.bGates || L.NextGateIndex < 0) { return; }
	const FString NextText = U(NextGateText(L));
	const float Cx = 0.5f * kDesignWidth;
	const float Cy = 0.5f * kDesignHeight;
	const float MinY = L.bImpactWarning ? 430.0f : 340.0f;
	const float MinX = 430.0f, MaxX = kDesignWidth - 430.0f, MaxY = 780.0f;
	const FVector2f Target(Cx + static_cast<float>(L.NextGateNdcX) * Cx, Cy - static_cast<float>(L.NextGateNdcY) * Cy);
	const bool bInView = !L.bNextGateMarker && Target.X >= MinX && Target.X <= MaxX && Target.Y >= MinY && Target.Y <= MaxY;

	if (bInView)
	{
		const float D = static_cast<float>(FMath::Max(0.0, L.NextGateDistanceM));
		const float W = FMath::Clamp(240.0f - D * 0.55f, 110.0f, 230.0f);
		const float H = 0.7f * W;
		const float Arm = 34.0f;
		const FRgba Shade = WithAlpha(Night, 0.55f);
		for (int32 Sx = -1; Sx <= 1; Sx += 2)
		{
			for (int32 Sy = -1; Sy <= 1; Sy += 2)
			{
				const FVector2f Corner = Target + FVector2f(static_cast<float>(Sx) * 0.5f * W, static_cast<float>(Sy) * 0.5f * H);
				const FVector2f ArmX = Corner - FVector2f(static_cast<float>(Sx) * Arm, 0.0f);
				const FVector2f ArmY = Corner - FVector2f(0.0f, static_cast<float>(Sy) * Arm);
				P.Line(Corner, ArmX, Shade, 7.0f); P.Line(Corner, ArmY, Shade, 7.0f);
				P.Line(Corner, ArmX, Amber, 4.0f); P.Line(Corner, ArmY, Amber, 4.0f);
			}
		}
		DrawNextGateReadout(NextText, Target + FVector2f(0.0f, 0.5f * H + 14.0f), kDesignWidth, EGTUIAlign::Center);
		return;
	}

	FVector2f Dir(static_cast<float>(L.NextGateNdcX) * Cx, static_cast<float>(-L.NextGateNdcY) * Cy);
	const float Len = FMath::Max(1.0f, Dir.Size());
	Dir /= Len;
	const FVector2f Pos(FMath::Clamp(Target.X, MinX, MaxX), FMath::Clamp(Target.Y, MinY, MaxY));
	const FVector2f Perp(-Dir.Y, Dir.X);
	const FRgba MarkColour = WithAlpha(Amber, 0.95f);
	P.FillTriangle(Pos + Dir * 30.0f, Pos - Dir * 16.0f + Perp * 24.0f, Pos - Dir * 16.0f - Perp * 24.0f, MarkColour);
	// Below the arrow, the MISSION START banner covers the readout.
	const bool bRight = Pos.X < 1300.0f;
	DrawNextGateReadout(NextText, Pos + FVector2f(bRight ? 44.0f : -44.0f, 0.0f), kDesignWidth, bRight ? EGTUIAlign::Left : EGTUIAlign::Right);
}

void FGTUIScreenKit::DrawGamepadCard(FVector2f Pos, EGTAircraftId Aircraft)
{
	// The gamepad controls (2026-12-02, Jake: "a silhouette of an xbox controller, with lines pointing to the buttons/thumbsticks/etc calling out the controls ... minimal
	// text"; the first hand-drawn controller "looks terrible", so the drawing is now his own outline SVG, converted to point data by Tools/gamepad_outline/svg_to_cpp.py):
	// the body in white, the controls in use lit amber (sticks, Y, the shoulder bump that holds the bumper and trigger), each with a leader line to ONE word
	// (GamepadCallouts), the rest drawn faint.
	using namespace GTUI;
	const FPanelRect R = ControlsCardRect(true);
	P.Glass(Pos, FVector2f(R.W, R.H));
	const FVector2f O = Pos + FVector2f(170.0f, 28.0f);   // the controller's origin; its box is 360 x GamepadBoxHeight()
	auto At = [&](float Cx, float Cy) { return O + FVector2f(Cx, Cy); };
	auto ToPath = [&](const std::vector<FGamepadPoint>& Points)
	{
		TArray<FVector2f> Out;
		Out.Reserve(static_cast<int32>(Points.size()));
		for (const FGamepadPoint& Pt : Points) { Out.Add(At(Pt.X, Pt.Y)); }
		return Out;
	};

	const FRgba BodyInk = WithAlpha(White, 0.70f);
	const FRgba Faint = WithAlpha(White, 0.42f);
	const FRgba Soft = WithAlpha(Amber, 0.28f);
	for (const FGamepadShape& Shape : GamepadShapes())
	{
		const bool bBody = Shape.Role == "BODY";
		const bool bShoulder = Shape.Role == "SHOULDER_L" || Shape.Role == "SHOULDER_R";
		P.Poly(ToPath(Shape.Points), bShoulder ? Amber : (bBody ? BodyInk : Faint), bShoulder ? 3.5f : (bBody ? 3.0f : 2.0f), true);
	}
	for (const FGamepadCircle& Circle : GamepadCircles())
	{
		const bool bRing = Circle.Role == "LS_OUTER" || Circle.Role == "RS_OUTER";
		const bool bFill = Circle.Role == "LS" || Circle.Role == "RS" || Circle.Role == "Y" ||
			(Circle.Role == "X" && GTGetAircraftSpec(Aircraft).HasMultirotorBoost());
		const bool bLit = bRing || bFill;
		if (bFill) { P.Dot(At(Circle.X, Circle.Y), Circle.R, Soft); }
		P.Circle(At(Circle.X, Circle.Y), Circle.R, bLit ? Amber : Faint, bLit ? 3.0f : 2.0f, Circle.R > 20.0f ? 56 : 32);
	}

	// The leader lines and their one word each.
	for (const FGamepadCallout& Call : GamepadCallouts(Aircraft))
	{
		const FVector2f Anchor = At(Call.Anchor.X, Call.Anchor.Y);
		const float Ey = Pos.Y + Call.LabelY;
		const float Ex = Pos.X + (Call.bLeft ? 158.0f : 552.0f);
		const float Mx = Call.bLeft ? Ex + 36.0f : Ex - 36.0f;
		TArray<FVector2f> Leader;
		Leader.Add(Anchor); Leader.Add(FVector2f(Mx, Ey)); Leader.Add(FVector2f(Ex, Ey));
		P.Poly(Leader, Amber, 2.5f);
		P.Dot(Anchor, 5.0f, Amber);
		P.Text(U(Call.Label), EGTUIFont::Mono, 24.0f, FVector2f(Pos.X + (Call.bLeft ? 150.0f : 560.0f), Ey - 14.0f), White, Call.bLeft ? EGTUIAlign::Right : EGTUIAlign::Left, 0.06f);
	}
}

void FGTUIScreenKit::DrawControlsCard(EGTAircraftId Aircraft, float Fade)
{
	// Controls card, bottom left (Jake, 2026-11-30): one compact card at the start of each mission that lists the controls of the ACTIVE device only (gamepad buttons or
	// keyboard keys, never both), switching live when the visitor changes device. Gamepad: the controller silhouette (2026-12-02); keyboard: the amber cap list. Not
	// clickable (the cursor is hidden while flying). Fades out smoothly over 12..14 s of the clock (P2 declutter 2026-11-13); nothing about the controls stays on screen after.
	using namespace GTUI;
	if (Fade <= 0.005f) { return; }
	if (Fade < 0.999f) { P.SetGroup(P.GetGroupAlpha() * Fade, 0.0f); }
	if (!X.bKeyboardActive && !CabinetPrompts())   // ARCADE cabinet: the cap list with the cabinet's words, whichever device spoke last
	{
		const FPanelRect R = ControlsCardRect(true);
		DrawGamepadCard(FVector2f(R.X, R.Y), Aircraft);
		return;
	}
	const FGTLiveFlight& L = S.Live;
	const std::vector<FPrompt> Prompts = FlyPrompts(Aircraft, L.Prompts);
	if (Prompts.empty()) { return; }
	constexpr float CapPx = kMinTextPx, LabelPx = 24.0f, CapH = 32.0f, CapGap = 6.0f, CapPadX = 18.0f;
	constexpr float RowH = 40.0f, Pad = 20.0f, HeadH = 44.0f, ColGap = 18.0f;
	struct FControlRow { TArray<FString> Caps; FString Text; float CapsW = 0.0f; };
	TArray<FControlRow> Rows;
	float CapsColW = 0.0f, TextColW = 0.0f;
	for (const FPrompt& Pr : Prompts)
	{
		FControlRow Row;
		const std::string& Keys = (X.bKeyboardActive && !Pr.KeyGlyph.empty()) ? Pr.KeyGlyph : Pr.Glyph;
		U(Keys).ParseIntoArrayWS(Row.Caps);   // "SHIFT CTRL" -> two caps, "LB RB" -> two caps
		for (const FString& Cap : Row.Caps) { Row.CapsW += FMath::Max(CapH, P.MeasureText(Cap, EGTUIFont::Mono, CapPx).X + CapPadX) + CapGap; }
		Row.CapsW = FMath::Max(0.0f, Row.CapsW - CapGap);
		Row.Text = ((X.bKeyboardActive && !Pr.KeyLabel.empty()) ? U(Pr.KeyLabel) : U(Pr.Label)).ToUpper();
		CapsColW = FMath::Max(CapsColW, Row.CapsW);
		TextColW = FMath::Max(TextColW, P.MeasureText(Row.Text, EGTUIFont::Mono, LabelPx, 0.06f).X);
		Rows.Add(MoveTemp(Row));
	}
	const float CardW = Pad + CapsColW + ColGap + TextColW + Pad;
	const float CardH = HeadH + static_cast<float>(Rows.Num()) * RowH + 0.5f * Pad;
	const FVector2f CardPos(kMargin, GTUIFlightBottom - CardH);
	P.Glass(CardPos, FVector2f(CardW, CardH));
	P.Label(TEXT("Controls"), FVector2f(CardPos.X + Pad, CardPos.Y + 12.0f));
	P.Label(CabinetPrompts() ? TEXT("Cabinet") : TEXT("Keyboard"), FVector2f(CardPos.X + CardW - Pad, CardPos.Y + 12.0f), Label, EGTUIAlign::Right);
	const FRgba CapInk = Hex(0x10161C);
	for (int32 I = 0; I < Rows.Num(); ++I)
	{
		const FControlRow& Row = Rows[I];
		const float RowY = CardPos.Y + HeadH + static_cast<float>(I) * RowH;
		float CapX = CardPos.X + Pad;
		for (const FString& Cap : Row.Caps)
		{
			const FVector2f CapText = P.MeasureText(Cap, EGTUIFont::Mono, CapPx);
			const float CapW = FMath::Max(CapH, CapText.X + CapPadX);
			const FVector2f CapPos(CapX, RowY + 0.5f * (RowH - CapH));
			P.RoundRect(CapPos, FVector2f(CapW, CapH), 7.0f, Amber, Amber, 0.0f);
			P.Text(Cap, EGTUIFont::Mono, CapPx, FVector2f(CapPos.X + 0.5f * (CapW - CapText.X), CapPos.Y + 0.5f * (CapH - CapText.Y)), CapInk);
			CapX += CapW + CapGap;
		}
		const FVector2f TextSize = P.MeasureText(Row.Text, EGTUIFont::Mono, LabelPx, 0.06f);
		P.Text(Row.Text, EGTUIFont::Mono, LabelPx, FVector2f(CardPos.X + Pad + CapsColW + ColGap, RowY + 0.5f * (RowH - TextSize.Y)), White, EGTUIAlign::Left, 0.06f);
	}
}

// ---- 05 Fly ----------------------------------------------------------------------------------------------------------------

void FGTUIScreenKit::Fly()
{
	using namespace GTUI;
	if (!bSubView && S.bRivalLive && GTArcade::Versus::StatusRef().bSplit) { FlySplit(); return; }   // ARCADE Versus: two views (UI/GTUIScreensArcade.cpp)
	if (S.Session.bFreeFly) { FreeFlyHud(); return; }   // ARCADE Free Fly: no mission, so none of the panels below (UI/GTUIScreensArcade.cpp)
	const FGTLiveFlight& L = S.Live;
	const EGTAircraftId Aircraft = ResolveAircraft(S);
	const bool bSeen = L.bFloorKnown && L.bSeen;

	DrawRedEdge(A.SeenBlend);
	DrawFlightFx();   // speed streaks, terrain-proximity warning, crash beat, boost bar (UI/GTUIFlightFx.cpp, gt-flight3 2026-11-10)
	MissionStartBanner();   // the first GTMissionStartBannerSeconds of the flight (UI/GTUIScreensLoading.cpp)

	// The top strip (2026-12-02, Jake): the clock, the score and the gate count side by side, top centre. The radar warning (radar rules only) sits top right. The Objective panel, the height panel and the speed card are gone: the relay distance, the altitude and the speed are in the
	// minimap block, bottom right.
	Enter(1);
	DrawClockPanel();
	DrawScorePanel();
	DrawGatesPanel();
	DrawRadarWarning();
	if (L.bSkimActive)
	{
		// ARCADE terrain skim chip (Arcade/GTArcadeSkim.h): a fixed spot under the gate count, only while skimming. "SKIM x2.4" is the multiplier on the gate points.
		const FPanelRect GP = GatesPanelRect();
		const FString Chip = FString::Printf(TEXT("SKIM x%.1f"), L.SkimMultiplier);
		const FVector2f ChipSize(GP.W, 44.0f);
		const FVector2f ChipPos(GP.X, GP.Y + GP.H + 8.0f);
		P.RoundRect(ChipPos, ChipSize, 10.0f, WithAlpha(Night, 0.78f), Cyan, 2.0f);
		P.Text(Chip, EGTUIFont::Mono, 26.0f, FVector2f(ChipPos.X + 0.5f * ChipSize.X, ChipPos.Y + 8.0f), Cyan, EGTUIAlign::Center, 0.06f, true);
	}

	if (L.PowerUpDoubleSeconds > 0.0 || L.PowerUpWideSeconds > 0.0 || L.PowerUpToastKind >= 0)
	{
		// ARCADE power-ups (Arcade/GTArcadePowerUps.h): under the skim chip's spot. Right after a pickup a two-line toast in the pickup's colour: its NAME and what it DOES. Otherwise one chip with
		// the timers of the effects that are running ("2X SCORE 9s", "WIDE GATES 6s", both).
		const FPanelRect GP = GatesPanelRect();
		const bool bToast = L.PowerUpToastKind >= 0;
		const auto KindRgb = [](int Kind)
		{
			switch (static_cast<GTArcade::PowerUps::EKind>(Kind))
			{
			case GTArcade::PowerUps::EKind::Boost: return Hex(0x59FF8C);
			case GTArcade::PowerUps::EKind::Double: return Hex(0xFF59E6);
			case GTArcade::PowerUps::EKind::Wide: return Hex(0x59CCFF);
			default: return Hex(0xFFD133);
			}
		};
		const FVector2f ChipPos(GP.X, GP.Y + GP.H + 8.0f + 52.0f);
		if (bToast)
		{
			const GTArcade::PowerUps::EKind K = static_cast<GTArcade::PowerUps::EKind>(L.PowerUpToastKind);
			const FRgba Col = KindRgb(L.PowerUpToastKind);
			const FVector2f Size(640.0f, 84.0f);
			const FVector2f Pos(0.5f * (kDesignWidth - Size.X), 800.0f);   // low centre: clear of the top strip, the next-gate marker and the minimap
			P.RoundRect(Pos, Size, 10.0f, WithAlpha(Night, 0.86f), Col, 3.0f);
			P.Text(FString(UTF8_TO_TCHAR(GTArcade::PowerUps::Name(K))), EGTUIFont::Mono, 30.0f, FVector2f(Pos.X + 0.5f * Size.X, Pos.Y + 7.0f), Col, EGTUIAlign::Center, 0.06f, true);
			P.Text(FString(UTF8_TO_TCHAR(GTArcade::PowerUps::Benefit(K))), EGTUIFont::Mono, 22.0f, FVector2f(Pos.X + 0.5f * Size.X, Pos.Y + 50.0f), Col, EGTUIAlign::Center, 0.04f, true);
		}
		else
		{
			const bool bBoth = L.PowerUpDoubleSeconds > 0.0 && L.PowerUpWideSeconds > 0.0;
			const FString Chip = bBoth ? FString::Printf(TEXT("2X %.0fs  WIDE %.0fs"), L.PowerUpDoubleSeconds, L.PowerUpWideSeconds)
				: (L.PowerUpDoubleSeconds > 0.0 ? FString::Printf(TEXT("2X SCORE %.0fs"), L.PowerUpDoubleSeconds) : FString::Printf(TEXT("WIDE GATES %.0fs"), L.PowerUpWideSeconds));
			const FRgba Col = KindRgb(L.PowerUpDoubleSeconds > 0.0 ? static_cast<int>(GTArcade::PowerUps::EKind::Double) : static_cast<int>(GTArcade::PowerUps::EKind::Wide));
			const FVector2f ChipSize(GP.W, 44.0f);
			P.RoundRect(ChipPos, ChipSize, 10.0f, WithAlpha(Night, 0.78f), Col, 2.0f);
			P.Text(Chip, EGTUIFont::Mono, bBoth ? 20.0f : 24.0f, FVector2f(ChipPos.X + 0.5f * ChipSize.X, ChipPos.Y + 9.0f), Col, EGTUIAlign::Center, 0.06f, true);
		}
	}

	// The radar margin: the one number that matters when the radar is part of the run (radar rules only), above the minimap.
	Enter(3);
	if (GTRadarRules())
	{
		const FPanelRect MR = MarginIndicatorRect();
		DrawMarginPanel(FVector2f(MR.X, MR.Y), MR.W, Aircraft);
	}

	// The next gate's marker (corner brackets in view, an edge arrow off the frame).
	DrawNextGateMarker();
	if (!bSubView) { DrawVersusHud(); }   // ARCADE Versus Battle score bar, lives and pause (nothing outside a Versus round)

	// The circular minimap with the relay distance, altitude and speed, bottom right.
	Enter(4);
	DrawNavPod(Aircraft, bSeen);

	// 2026-12-02 (Jake): no "stand by to acquire" plate and no radio line before the last gate; they were clutter. The last two gates' green tint and the four pips on the last gate stay.

	// Controls card, bottom left: the first seconds of each mission (fades out over 12..14 s of the clock), the active device only.
	const float PromptFade = L.bClockRunning ? (1.0f - SmoothStep(Clamp01(static_cast<float>((L.ClockSeconds - 12.0) / 2.0)))) : 1.0f;
	Enter(5);
	DrawControlsCard(Aircraft, PromptFade);
	EndEnter();

	// The point deltas come last, over everything (+points on a gate, GATE MISSED, COMBO LOST; UI/GTUIScoreHud.cpp).
	DrawScorePops();
}

// ---- 05C Relay scan --------------------------------------------------------------------------------------------------------

void FGTUIScreenKit::Scan()
{
	using namespace GTUI;
	const FGTScanState& Sc = S.Scan;
	P.FullBleedGradient(FVector2f(0.0f, 0.0f), FVector2f(700.0f, 1080.0f), WithAlpha(Night, 0.45f), WithAlpha(Night, 0.0f), false);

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
	// [Gemini GEM-UI] Vertical full-bleed top scrim (bVertical was mistakenly false, producing a horizontal fade).
	P.FullBleedGradient(FVector2f(0.0f, 0.0f), FVector2f(kDesignWidth, 420.0f), WithAlpha(Night, 0.55f), WithAlpha(Night, 0.0f), true);

	// 2026-12-02 (Jake): the "TARGET ACQUISITION / Objective complete / hint" box that was top left is gone; the ring and its glowing active tile say what to do.
	Enter(0);

	// The ring (Jake, 2026-11-13): four icons around the locked target at screen centre, in clockwise sequence order from the top. While Showing
	// they are previewed one by one clockwise; while Entering the active one pulses yellow, a correct press goes green, a wrong one red, and the next
	// slot becomes active either way (Jake, 2026-11-28: try all four, partial credit).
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
	const bool bFailedWrong = Q.bFinished && !R.bFullSuccess && R.Fail == EGTAcqFail::WrongInput && R.Entered == 0;   // a partial result is not drawn as a failure
	const bool bFailedTime = Q.bFinished && !R.bFullSuccess && R.Fail != EGTAcqFail::WrongInput;

	if (LastCue == EGTAcqCue::InputWrong) { P.FullBleed(WithAlpha(Red, 0.38f * Fade(0.45f))); }
	if (LastCue == EGTAcqCue::Success)
	{
		P.FullBleed(WithAlpha(Green, 0.30f * Fade(0.70f)));
		P.FullBleedGradient(FVector2f(0.0f, kDesignHeight * 0.5f), FVector2f(kDesignWidth, kDesignHeight * 0.5f), WithAlpha(Green, 0.0f), WithAlpha(Green, 0.35f * Fade(1.4f)), true);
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
		const bool bDone = Q.SlotOutcome[static_cast<size_t>(I)] > 0 || (Q.bFinished && R.bFullSuccess);
		const bool bActive = Q.State == EGTAcqState::Entering && I == Q.Active;
		const bool bWrong = Q.SlotOutcome[static_cast<size_t>(I)] < 0;
		const bool bCueSlot = I == CueIdx;
		const bool bShownGlyph = I < Revealed;
		if (bWrong && bCueSlot && LastCue == EGTAcqCue::InputWrong) { Pos.X += FMath::Sin(Age * 70.0f) * 14.0f * Fade(0.40f); }   // the wrong icon shakes
		const FVector2f Mid = Pos + FVector2f(Slot * 0.5f, Slot * 0.5f);
		// [Gemini GEM-UI] Drive active slot pulse from live UI animation clock A.TimeSeconds (flight clock is frozen during Acquire).
		const float Breath = 0.5f + 0.5f * FMath::Sin(A.TimeSeconds * 7.0f);
		const FRgba Edge = bDone ? Green : (bWrong ? Red : (bActive ? Yellow : (bShownGlyph ? White : Mute)));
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
		// 2026-12-02 (Jake: the bonus must be clear and celebrated): a gold "+250 FAST" rises off every correct press inside the timing window.
		if (LastCue == EGTAcqCue::InputOk && bCueSlot && S.AcquisitionTimingPerInput > 0)
		{
			const double Resp = R.ResponseSeconds[static_cast<size_t>(I)];
			if (Resp >= 0.0 && Resp <= S.AcquisitionTimingWindowSeconds)
			{
				const float F = Fade(0.80f);
				P.Text(U(AcquirePopText(S.AcquisitionTimingPerInput)), EGTUIFont::Display, 44.0f, FVector2f(Mid.X, Pos.Y - 62.0f - (1.0f - F) * 34.0f), WithAlpha(Yellow, F), EGTUIAlign::Center);
			}
		}
		if (bActive) { P.Rect(Pos, FVector2f(Slot, Slot), WithAlpha(Yellow, 0.16f + 0.10f * Breath)); }   // the slot to press now: a yellow fill that breathes
		if (LastCue == EGTAcqCue::InputWrong && bWrong && bCueSlot) { P.Rect(Pos, FVector2f(Slot, Slot), WithAlpha(Red, 0.50f * Fade(0.45f))); }
		if (LastCue == EGTAcqCue::Success)
		{
			const float Stagger = static_cast<float>(I) * 0.08f;   // the four icons light in order, clockwise
			P.Rect(Pos, FVector2f(Slot, Slot), WithAlpha(Green, 0.50f * FMath::Clamp(1.0f - (Age - Stagger) / 0.5f, 0.0f, 1.0f) * (Age >= Stagger ? 1.0f : 0.0f)));
		}
		if (bFailedTime && !bDone) { P.Rect(Pos, FVector2f(Slot, Slot), WithAlpha(Night, 0.35f)); }   // a timeout leaves the remaining icons dimmed

		GTUIDrawInputGlyph(P, C.Logos, S.AcquisitionLabels[static_cast<size_t>(I)], Mid, bDone ? Green : (bWrong ? Red : (bActive ? Yellow : White)));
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
		const bool bPassed = I + 1 <= Q.Attempted;
		P.FillTriangle(Tip + Tan * 14.0f, Tip - Tan * 10.0f + Nrm * 12.0f, Tip - Tan * 10.0f - Nrm * 12.0f, WithAlpha(White, bPassed ? 0.9f : 0.55f));
	}

	// Lock-on brackets at the corners of the ring, snapping in from wide when the first icon is previewed.
	if (bShown)
	{
		const float Snap = 1.0f + ((LastCue == EGTAcqCue::Reveal && CueIdx == 0) ? 0.35f * Fade(0.50f) : 0.0f);
		const float Half = 300.0f * Snap;
		const float Arm = 46.0f;
		const FRgba Lock = bFailedWrong ? Red : (bFailedTime ? Amber : (Q.bFinished && R.bFullSuccess ? Green : (Q.bFinished ? Yellow : White)));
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
		const bool bPartial = !bOk && R.Entered > 0;
		// [Gemini GEM-UI] Raised result lines (820 / 890) so the label stays cleanly above kContentBottom (910).
		// 2026-12-02 (Jake, after a captured run): the green title was nearly unreadable on the green success bloom and overlapped the bottom tile, so it sits on a dark plate under the ring.
		// Then (Jake): the plate says only the outcome, the rest (N of 4, the points) is shown elsewhere in the UI: SCAN SUCCESS, PARTIAL SCAN (some but not all four right), SCAN FAILED (none).
		P.Glass(FVector2f(kDesignWidth * 0.5f - 270.0f, 836.0f), FVector2f(540.0f, 76.0f));
		P.Text(bOk ? TEXT("SCAN SUCCESS") : (bPartial ? TEXT("PARTIAL SCAN") : TEXT("SCAN FAILED")), EGTUIFont::Display, 52.0f, FVector2f(kDesignWidth * 0.5f, 846.0f), bOk ? Green : (bPartial ? Yellow : Amber), EGTUIAlign::Center);

		// 2026-12-02 (Jake: the bonus must be clear and celebratory): the middle of the ring is the payoff. A full success counts the bonus up in gold (about a second) with a gold burst,
		// then the speed extra as a chip; a miss shows the same slot in grey with what was left behind. The numbers are the scoring data's (S.AcquisitionBonusPoints, R.Points).
		if (bOk && S.AcquisitionBonusPoints > 0)
		{
			const bool bFromSuccess = LastCue == EGTAcqCue::Success;
			const double CountAge = bFromSuccess ? static_cast<double>(Age) : 100.0;
			const float Burst = bFromSuccess ? Age : 10.0f;
			if (bFromSuccess)
			{
				P.Circle(Ctr, 90.0f + Burst * 360.0f, WithAlpha(Yellow, 0.75f * Fade(0.9f)), 6.0f, 72);
				for (int32 Ray = 0; Ray < 12; ++Ray)
				{
					const float Th = (30.0f * static_cast<float>(Ray) + 15.0f) * (PI / 180.0f);
					const float R0 = 110.0f + Burst * 300.0f;
					P.Line(Ctr + FVector2f(FMath::Cos(Th), FMath::Sin(Th)) * R0, Ctr + FVector2f(FMath::Cos(Th), FMath::Sin(Th)) * (R0 + 44.0f), WithAlpha(Yellow, 0.85f * Fade(0.8f)), 5.0f);
				}
			}
			// The payoff sits on its own dark plate in the middle of the ring (Jake: it was cramped and hard to read over the scene): label on top, the number, then the speed extra.
			// The plate is 316 px wide (10 px clear of the left and right tiles) and 214 tall (clear of the top and bottom tiles).
			const FVector2f PlatePos(Ctr.X - 158.0f, Ctr.Y - 107.0f);
			P.Glass(PlatePos, FVector2f(316.0f, 214.0f));
			P.Label(TEXT("Acquisition bonus"), FVector2f(Ctr.X, PlatePos.Y + 18.0f), Yellow, EGTUIAlign::Center, kMinTextPx);
			const int32 Shown = AcquireCountUp(S.AcquisitionBonusPoints, CountAge);
			P.Text(U("+" + FormatCount(Shown)), EGTUIFont::Display, 88.0f, FVector2f(Ctr.X, PlatePos.Y + 50.0f), Yellow, EGTUIAlign::Center);
			const int32 Speed = R.Points - S.AcquisitionBonusPoints;
			if (Speed > 0 && CountAge >= 0.9)
			{
				P.Text(U("+" + FormatCount(Speed) + " SPEED"), EGTUIFont::Mono, 26.0f, FVector2f(Ctr.X, PlatePos.Y + 158.0f), White, EGTUIAlign::Center, 0.04f);
			}
		}
		else if (!bOk)
		{
			// The same plate and slots as a success, in grey, with what was left behind at the bottom.
			const FVector2f PlatePos(Ctr.X - 158.0f, Ctr.Y - 107.0f);
			P.Glass(PlatePos, FVector2f(316.0f, 214.0f));
			P.Label(TEXT("Acquisition bonus"), FVector2f(Ctr.X, PlatePos.Y + 18.0f), Mute, EGTUIAlign::Center, kMinTextPx);
			P.Text(U("+" + FormatCount(R.Points)), EGTUIFont::Display, 88.0f, FVector2f(Ctr.X, PlatePos.Y + 50.0f), Mute, EGTUIAlign::Center);
			const FString Missed = U(AcquireMissedText(S.AcquisitionBonusPoints));
			if (!Missed.IsEmpty()) { P.Text(Missed, EGTUIFont::Mono, kMinTextPx, FVector2f(Ctr.X, PlatePos.Y + 160.0f), Amber, EGTUIAlign::Center, 0.0f); }   // 22 px, 22 characters: about 290 px, inside the 316 px plate
		}
	}
	EndEnter();
}

// ---- 06 Debrief ------------------------------------------------------------------------------------------------------------

void FGTUIScreenKit::Debrief()
{
	using namespace GTUI;
	const FGTDebriefData& D = S.Debrief;
	if (S.Session.bVersus && GTArcade::Versus::StatusRef().bRoundOver) { DrawVersusWinScreen(); return; }   // ARCADE Versus: the win screen over the orbit camera
	P.FullBleed(WithAlpha(Night, C.bGalleryBackdrop ? 0.86f : 0.92f));

	Enter(0);
	const EGTAircraftId Aircraft = ResolveAircraft(S);
	P.Label(U(GTAircraftName(Aircraft)), FVector2f(kMargin, kMargin), Amber);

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
		// [Gemini GEM-UI] Narrowed PlayPause hit/hover rect (166 -> 146 px) so it clears the 1X button at Rx + 142.
		if (bPlayHover) { P.RoundRect(FVector2f(Rx - 12.0f, Sy + 14.0f), FVector2f(146.0f, 44.0f), 8.0f, WithAlpha(Amber, 0.12f), WithAlpha(Amber, 0.8f), 2.0f); }
		if (D.bReplayPlaying) { P.FillTriangle(FVector2f(Rx, Sy + 24.0f), FVector2f(Rx, Sy + 48.0f), FVector2f(Rx + 20.0f, Sy + 36.0f), Amber); }
		else { P.Rect(FVector2f(Rx, Sy + 24.0f), FVector2f(7.0f, 24.0f), Amber); P.Rect(FVector2f(Rx + 13.0f, Sy + 24.0f), FVector2f(7.0f, 24.0f), Amber); }
		P.Label(TEXT("Replay"), FVector2f(Rx + 34.0f, Sy + 22.0f), White);
		P.RegisterTarget(PlayPause, FVector2f(Rx - 12.0f, Sy + 14.0f), FVector2f(146.0f, 44.0f));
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
	if (!D.AcquisitionLine.empty())
	{
		// [Gemini GEM-UI] Wrap AcquisitionLine inside Rw so long lines never clip or collide with the stats grid.
		for (const FString& AcqLine : P.Wrap(U(D.AcquisitionLine), EGTUIFont::Sans, 24.0f, Rw))
		{
			P.Text(AcqLine, EGTUIFont::Sans, 24.0f, FVector2f(Rx0, Yl), D.bAcquisitionSuccess ? Cyan : Amber);
			Yl += 30.0f;
		}
	}

	Enter(3);
	const float Gy = FMath::Max(240.0f, Yl + 8.0f);
	const float ColW = 0.5f * Rw;
	// With the valley-run score lines (D.bScore) the two stat rows are a little smaller, so the score cells fit above the initials.
	const std::vector<FScoreCell> Cells = DebriefScoreCells(D);
	const bool bScoreLines = !Cells.empty();
	const float StatPx = bScoreLines ? 56.0f : 72.0f;
	const float Row2 = bScoreLines ? 100.0f : 125.0f;
	DrawStatBlock(FVector2f(Rx0, Gy), TEXT("Flight time"), U(FormatClock(D.FlightSeconds)), White, StatPx);
	const bool bHasRank = D.bRankKnown && D.Rank > 0;
	const bool bShowScoreTop = bScoreLines && (!GTRadarRules() || (bHasRank && D.bHasClosestCall));
	if (bShowScoreTop)
	{
		DrawStatBlock(FVector2f(Rx0 + ColW, Gy), TEXT("Score"), U(DebriefScoreTotal(D)), Amber, StatPx);
	}
	else if (GTRadarRules())
	{
		DrawStatBlock(FVector2f(Rx0 + ColW, Gy), TEXT("Seen"), U(FormatSeconds1(D.ExposureSeconds)), D.ExposureSeconds > 0.05 ? Red : Cyan, StatPx);
	}
	else if (D.ParSeconds > 0.0)
	{
		DrawStatBlock(FVector2f(Rx0 + ColW, Gy), TEXT("Par time"), U(FormatPar(D.ParSeconds)), White, StatPx);
	}
	if (D.bHasClosestCall)
	{
		DrawStatBlock(FVector2f(Rx0, Gy + Row2), TEXT("Closest call"), U(FormatMargin(D.ClosestCallM)), D.ClosestCallM >= 0.0 ? Cyan : Red, StatPx);
	}
	else if (GTRadarRules() && bScoreLines && bHasRank)
	{
		DrawStatBlock(FVector2f(Rx0, Gy + Row2), TEXT("Score"), U(DebriefScoreTotal(D)), Amber, StatPx);
	}
	else if (!GTRadarRules() && bScoreLines && D.ParSeconds > 0.0)
	{
		DrawStatBlock(FVector2f(Rx0, Gy + Row2), TEXT("Par time"), U(FormatPar(D.ParSeconds)), White, StatPx);
	}
	if (bHasRank)
	{
		// ARCADE: the rank on this mission's all-time board (the one the Wall lists), so the label is "Rank", not the booth's "Rank today".
		// ARCADE (2026-12-07): the rank on both of the mission's boards, "WEEK #n / ALL TIME #m" (the cabinet's own scores, Arcade/GTArcadeBoards.h).
		DrawStatBlock(FVector2f(Rx0 + ColW, Gy + Row2), TEXT("Week / all time"), FString::Printf(TEXT("#%d / #%d"), D.RankWeek > 0 ? D.RankWeek : D.Rank, D.Rank), Amber, FMath::Min(StatPx, 44.0f));
	}
	else if (GTRadarRules() && bScoreLines)
	{
		DrawStatBlock(FVector2f(Rx0 + ColW, Gy + Row2), TEXT("Score"), U(DebriefScoreTotal(D)), Amber, StatPx);
	}
	else if (GTRadarRules() && D.ParSeconds > 0.0)
	{
		DrawStatBlock(FVector2f(Rx0 + ColW, Gy + Row2), TEXT("Par time"), U(FormatPar(D.ParSeconds)), White, StatPx);
	}
	if (bScoreLines)
	{
		// Score lines, two to a row with points right-aligned in each half.
		const float Sy = Gy + 2.0f * Row2;
		P.Label(D.ParSeconds > 0.0 ? TEXT("How the score adds up ") + U(kMiddleDot) + TEXT(" par ") + U(FormatPar(D.ParSeconds)) : FString(TEXT("How the score adds up")), FVector2f(Rx0, Sy));
		for (size_t I = 0; I < Cells.size(); ++I)
		{
			const float Cx = Rx0 + (I % 2 == 0 ? 0.0f : ColW + 10.0f);
			const float Cy = Sy + 30.0f + 28.0f * static_cast<float>(I / 2);
			const float Cw = ColW - 10.0f;
			if (Cells[I].bHighlight) { P.Rect(FVector2f(Cx - 10.0f, Cy - 4.0f), FVector2f(Cw + 20.0f, 32.0f), WithAlpha(Yellow, 0.20f)); }   // the acquisition bonus: a gold band (2026-12-02)
			P.Text(U(Cells[I].Text), EGTUIFont::Mono, kMinTextPx, FVector2f(Cx, Cy), Cells[I].bHighlight ? Yellow : Text, EGTUIAlign::Left, 0.02f);
			P.Text(U(Cells[I].Points), EGTUIFont::Mono, kMinTextPx, FVector2f(Cx + Cw, Cy), Cells[I].bHighlight ? Yellow : (Cells[I].bPenalty ? Red : Cyan), EGTUIAlign::Right, 0.02f);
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
	// [Gemini GEM-UI] Compact initials box on crashed Debrief to fit stacked "Fly again" + "Flight video & QR" pills cleanly inside Rw;
	// also show subtle remaining auto-advance countdown and device-aware initials hint.
	// ARCADE (Arcade/GTArcadeScores.h): only a ranked (completed) run has initials to enter; after a crash, a lock or a time-out the entry is not drawn (nothing else moves).
	Enter(4);
	if (GTArcade::ShowsInitials(D.Outcome == EGTRunOutcome::Complete))
	{
		const bool bCompactInitials = D.bCrashed;
		const float Iy = bCompactInitials ? 594.0f : 640.0f;
		const float BoxH = bCompactInitials ? 104.0f : 150.0f;
		const float LetterPx = bCompactInitials ? 54.0f : 72.0f;
		const float LetterOffsetY = bCompactInitials ? 23.0f : 38.0f;
		P.Label(TEXT("Initials"), FVector2f(Rx0, Iy));
		if (D.RemainingSeconds > 0.0)
		{
			const int32 SecsLeft = FMath::Max(1, FMath::CeilToInt(static_cast<float>(D.RemainingSeconds)));
			P.Label(FString::Printf(TEXT("Continuing in %ds"), SecsLeft), FVector2f(Rx0 + Rw, Iy), Mute, EGTUIAlign::Right);
		}
		const float BoxY = Iy + 30.0f;
		for (int32 I = 0; I < 3; ++I)
		{
			const float Bx = Rx0 + 78.0f * static_cast<float>(I);
			const bool bCursor = I == D.InitialsCursor;
			P.RoundRect(FVector2f(Bx, BoxY), FVector2f(66.0f, BoxH), 6.0f, WithAlpha(White, 0.05f), bCursor ? Amber : WithAlpha(White, 0.25f), bCursor ? 3.0f : 1.5f);
			P.RegisterTarget(GTUIMakeTarget(EGTUITargetKind::InitialLetter, I, 0), FVector2f(Bx, BoxY), FVector2f(66.0f, BoxH));
			const char Letter[2] = { D.Initials[I] ? D.Initials[I] : '-', 0 };
			P.Text(U(Letter), EGTUIFont::Display, LetterPx, FVector2f(Bx + 33.0f, BoxY + LetterOffsetY), White, EGTUIAlign::Center);
			for (int32 Dir = 1; Dir >= -1; Dir -= 2)
			{
				const FGTUITarget Arrow = GTUIMakeTarget(EGTUITargetKind::InitialLetter, I, Dir);
				const bool bHover = P.IsHovered(Arrow);
				const float ArrowH = bCompactInitials ? 14.0f : 18.0f;
				const float Ay = Dir > 0 ? BoxY + 5.0f : BoxY + BoxH - (bCompactInitials ? 24.0f : 34.0f);
				P.RegisterTarget(Arrow, FVector2f(Bx, Ay - 2.0f), FVector2f(66.0f, bCompactInitials ? 24.0f : 32.0f));
				const FRgba ArrowColor = bHover ? Amber : WithAlpha(White, 0.55f);
				if (Dir > 0) { P.FillTriangle(FVector2f(Bx + 33.0f, Ay), FVector2f(Bx + 23.0f, Ay + ArrowH), FVector2f(Bx + 43.0f, Ay + ArrowH), ArrowColor); }
				else { P.FillTriangle(FVector2f(Bx + 23.0f, Ay + 4.0f), FVector2f(Bx + 43.0f, Ay + 4.0f), FVector2f(Bx + 33.0f, Ay + 4.0f + ArrowH), ArrowColor); }
			}
		}
	}

	Enter(6);
	{
		FPrompt Next = ActionPrompt("confirm");
		if (S.Session.bVersus && GTArcade::Versus::StatusRef().bRoundOver)
		{
			DrawVersusResult(Rx0, Rw);   // ARCADE Versus Battle: PLAYER N WINS, the scores, A = rematch, B = exit
		}
		else if (D.bCrashed)
		{
			// ARCADE (ARCADE.md feature 11: no QR, no upload): the crashed Debrief offers one thing (the other unfinished ends have no retry): TRY AGAIN? PRESS [BUTTON 1] (the cabinet's word for the
			// confirm button), in a fixed place in the right column; the retry is the existing instant Fly again.
			constexpr float TryH = 150.0f;
			const float TryY = 620.0f;
			P.RoundRect(FVector2f(Rx0, TryY), FVector2f(Rw, TryH), 18.0f, WithAlpha(Night, 0.80f), WithAlpha(Amber, 0.90f), 2.0f);
			P.Text(TEXT("TRY AGAIN?"), EGTUIFont::Display, 64.0f, FVector2f(Rx0 + 0.5f * Rw, TryY + 10.0f), Amber, EGTUIAlign::Center, 0.02f, true);
			P.Text(TEXT("PRESS"), EGTUIFont::Mono, 32.0f, FVector2f(Rx0 + 30.0f, TryY + TryH - 66.0f), White, EGTUIAlign::Left, 0.08f);
			PromptPill(Next, FString(), FVector2f(Rx0 + 150.0f, TryY + TryH - 82.0f), GTUIMakeTarget(EGTUITargetKind::PromptA), false, true);
			// Back always exits; only confirm retries.
			const float ExitY = TryY + TryH + 14.0f;
			P.RoundRect(FVector2f(Rx0, ExitY), FVector2f(Rw, 96.0f), 18.0f, WithAlpha(Night, 0.80f), WithAlpha(White, 0.45f), 2.0f);
			P.Text(TEXT("EXIT"), EGTUIFont::Display, 44.0f, FVector2f(Rx0 + 0.5f * Rw, ExitY + 8.0f), White, EGTUIAlign::Center, 0.02f, true);
			P.Text(TEXT("PRESS"), EGTUIFont::Mono, 28.0f, FVector2f(Rx0 + 30.0f, ExitY + 58.0f), White, EGTUIAlign::Left, 0.08f);
			FPrompt ExitPr = ActionPrompt("back");
			PromptPill(ExitPr, FString(), FVector2f(Rx0 + 120.0f, ExitY + 46.0f), GTUIMakeTarget(EGTUITargetKind::PromptB), false, false);
		}
		else
		{
			// ARCADE: no Recap follows, so the booth's "What you just saw" is gone. One short label that is the same for every letter of the initials and for the last press.
			const float PromptY = GTUIFlightBottom - 80.0f;
			const FVector2f NextSize = PromptPill(Next, U(GTArcade::kResultConfirmLabel), FVector2f(Rx0, PromptY), GTUIMakeTarget(EGTUITargetKind::PromptA), false, true);
			const bool bPreviousLetter = GTArcade::ShowsInitials(D.Outcome == EGTRunOutcome::Complete) && D.InitialsCursor > 0;
			PromptPill(ActionPrompt("back"), bPreviousLetter ? TEXT("Back") : TEXT("Exit"), FVector2f(Rx0 + NextSize.X + 18.0f, PromptY), GTUIMakeTarget(EGTUITargetKind::PromptB), false, false);
		}
	}
	// ARCADE unlock (Arcade/GTArcadeUnlocks.h): the run that earned the locked aircraft says so in one line, in a fixed place over the top of the map. Drawn last; nothing
	// else on the screen moves or resizes for it.
	if (S.Unlock.bJustUnlocked && !S.Unlock.AircraftName.empty())
	{
		// Jake, 2026-12-15: NEW AIRCRAFT UNLOCKED. The result opens on the CLASSIFIED stamp over a redacted name; the stamp slides away and the redaction wipes off the name
		// (GTArcade::FlourishReveal), the banner holds, then settles into the old small line (FlourishBig). Every phase is a function of the result screen's age.
		const double Age = S.StateSeconds;
		const float Reveal = static_cast<float>(GTArcade::FlourishReveal(Age));
		const float Big = static_cast<float>(GTArcade::FlourishBig(Age));
		const FString Line = U(GTArcade::kUnlockedLine) + TEXT("   ") + U(S.Unlock.AircraftName);
		constexpr float UnlockPx = 30.0f, UnlockTracking = 0.08f, UnlockPadX = 30.0f, UnlockH = 58.0f;
		const float UnlockW = P.MeasureText(Line, EGTUIFont::Mono, UnlockPx, UnlockTracking).X + 2.0f * UnlockPadX;
		const FVector2f UnlockPos(Mx + 0.5f * (Mw - UnlockW), My + 22.0f);
		if (Big < 1.0f)   // the settled line, fading in as the banner leaves
		{
			const float Fade = 1.0f - Big;
			P.RoundRect(UnlockPos, FVector2f(UnlockW, UnlockH), 0.5f * UnlockH, WithAlpha(Night, 0.94f * Fade), WithAlpha(Amber, Fade), 2.0f);
			P.Text(Line, EGTUIFont::Mono, UnlockPx, FVector2f(UnlockPos.X + UnlockPadX, UnlockPos.Y + 0.5f * (UnlockH - UnlockPx) - 4.0f), WithAlpha(Amber, Fade), EGTUIAlign::Left, UnlockTracking);
		}
		if (Big > 0.0f)
		{
			constexpr float BW = 940.0f, BH = 230.0f;
			const FVector2f Bp(Mx + 0.5f * (Mw - BW), My + 22.0f);
			const float Pulse = 0.5f + 0.5f * FMath::Sin(static_cast<float>(Age) * 7.0f);
			P.RoundRect(Bp, FVector2f(BW, BH), 18.0f, WithAlpha(Night, 0.96f * Big), WithAlpha(Amber, (0.55f + 0.45f * Pulse * Reveal) * Big), 3.0f);
			P.Text(U(GTArcade::kNewAircraftLine), EGTUIFont::Mono, 34.0f, FVector2f(Bp.X + 0.5f * BW, Bp.Y + 22.0f), WithAlpha(Amber, Big * (0.35f + 0.65f * Reveal)), EGTUIAlign::Center, 0.12f);
			const FString Name = U(S.Unlock.AircraftName);
			constexpr float NamePx = 104.0f;
			const FVector2f NameSize = P.MeasureText(Name, EGTUIFont::Display, NamePx, 0.04f);
			const FVector2f NamePos(Bp.X + 0.5f * BW, Bp.Y + 78.0f);
			const float NameX0 = NamePos.X - 0.5f * NameSize.X;
			P.Text(Name, EGTUIFont::Display, NamePx, NamePos, WithAlpha(White, Big), EGTUIAlign::Center, 0.04f, true);
			// the redaction: a black bar over the name that wipes off to the right as the reveal runs, with the red stamp sliding away over it
			if (Reveal < 1.0f)
			{
				const float Pad = 14.0f;
				const float Covered = (NameSize.X + 2.0f * Pad) * (1.0f - Reveal);
				P.Rect(FVector2f(NameX0 - Pad + (NameSize.X + 2.0f * Pad) - Covered, NamePos.Y + 6.0f), FVector2f(Covered, NameSize.Y - 8.0f), WithAlpha(Hex(0x000000), 0.98f * Big));
				const float StampA = (1.0f - Reveal) * Big;
				const FVector2f Sp(Bp.X + 0.5f * (BW - 560.0f) + 260.0f * Reveal, Bp.Y + 112.0f);
				P.RoundRect(Sp, FVector2f(560.0f, 84.0f), 6.0f, WithAlpha(Hex(0xD8333A), 0.92f * StampA), WithAlpha(White, StampA), 3.0f);
				P.Text(U(GTArcade::kClassifiedStamp), EGTUIFont::Display, 62.0f, FVector2f(Sp.X + 280.0f, Sp.Y + 8.0f), WithAlpha(White, StampA), EGTUIAlign::Center, 0.08f, true);
			}
			else
			{
				P.Text(U(GTArcade::kUnlockedLine), EGTUIFont::Mono, 26.0f, FVector2f(Bp.X + 0.5f * BW, Bp.Y + BH - 38.0f), WithAlpha(Amber, Big), EGTUIAlign::Center, 0.1f);
			}
		}
	}
	EndEnter();
}

// ---- Post-mission walk-away countdown ---------------------------------------------------------------------------------------

void FGTUIScreenKit::PostMissionCountdown()
{
	using namespace GTUI;
	if (S.PostMissionReturnSecondsRemaining < 0.0) { return; }
	// Jake, 2026-12-02: very minimal. One small line and a thin bar, centred in the band between the content (kContentBottom) and the credit strip, which is empty on the
	// Debrief and the Recap (no data credit, no disclaimer there). Not part of any entrance group, so it never fades in or out with a screen's elements.
	P.ClearGroup();
	const double Left = S.PostMissionReturnSecondsRemaining;
	const int32 SecsLeft = FMath::Max(1, FMath::CeilToInt(static_cast<float>(Left)));
	const float Frac = Clamp01(static_cast<float>(Left / FMath::Max(S.PostMissionWarnSeconds, 0.001)));
	constexpr float BarW = 420.0f;
	constexpr float BarH = 6.0f;
	const float Cx = 0.5f * kDesignWidth;
	const float BarY = kContentBottom + 62.0f;
	P.Text(FString::Printf(TEXT("Returning to start in %d s"), SecsLeft), EGTUIFont::Mono, kMinTextPx, FVector2f(Cx, BarY - 38.0f), Mute, EGTUIAlign::Center, 0.04f);
	P.Rect(FVector2f(Cx - 0.5f * BarW, BarY), FVector2f(BarW, BarH), WithAlpha(White, 0.14f));
	P.Rect(FVector2f(Cx - 0.5f * BarW, BarY), FVector2f(BarW * Frac, BarH), Amber);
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
	P.Text(TEXT("Cesium was doing all of this, live."), EGTUIFont::Sans, 30.0f, FVector2f(kMargin + 4.0f, 226.0f), Text);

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
		// Simple on purpose (Jake 2026-11-28): number, name on one line, one short sentence under it. No times or numbers on the card.
		// The name shrinks to fit one line so it can never run into the sentence below it.
		const FString Name = U(K.Name).ToUpper();
		const float NameAvail = Cw - 118.0f - 24.0f;
		const float NameWide = P.MeasureText(Name, EGTUIFont::Display, 44.0f, 0.0f).X;
		const float NamePx = NameWide > NameAvail ? 44.0f * NameAvail / NameWide : 44.0f;
		P.Text(Name, EGTUIFont::Display, NamePx, FVector2f(Cx + 118.0f, Cy + 12.0f), White);
		float Xd = Cx + 118.0f;
		const float Yd = Cy + Rows.RowHeight - 44.0f;
		P.Text(U(K.Sentence), EGTUIFont::Sans, 28.0f, FVector2f(Cx + 118.0f, Cy + 12.0f + NamePx + 10.0f), Text);
		if (K.bTechnologyPreview)
		{
			const FString Tag = U(kTechnologyPreview).ToUpper();
			const float Tw = P.MeasureText(Tag, EGTUIFont::Mono, kMinTextPx, 0.06f).X + 26.0f;
			P.RoundRect(FVector2f(Xd, Yd - 4.0f), FVector2f(Tw, 34.0f), 17.0f, FRgba{ 0.0f, 0.0f, 0.0f, 0.0f }, Amber, 2.0f);
			P.Text(Tag, EGTUIFont::Mono, kMinTextPx, FVector2f(Xd + 13.0f, Yd), Amber, EGTUIAlign::Left, 0.06f);
		}
	}

	// Take it with you: the flight code as text, and the same code as a QR link.
	// Jake, 2026-11-29: the QR is TWICE as big (it was about 150 px; a visitor has to scan it from 7 to 8 feet away). It no longer fits beside the code, so the code
	// sits above it and the QR below, centred, in a taller panel; the title is two lines and the Next flight pill moved down to make room (logos stay clear below it).
	Enter(2);
	const float Rx0 = Cx + Cw + 46.0f;
	const float Rw = kDesignWidth - kMargin - Rx0;
	P.Label(TEXT("Take it with you"), FVector2f(Rx0, kMargin), Amber);
	constexpr float TitlePx = 64.0f;
	P.Text(TEXT("YOUR FLIGHT,"), EGTUIFont::Display, TitlePx, FVector2f(Rx0, 84.0f), White, EGTUIAlign::Left, 0.0f, true);
	P.Text(TEXT("AND THE"), EGTUIFont::Display, TitlePx, FVector2f(Rx0, 84.0f + 60.0f), White, EGTUIAlign::Left, 0.0f, true);
	P.Text(TEXT("DETAILS"), EGTUIFont::Display, TitlePx, FVector2f(Rx0 + P.MeasureText(TEXT("AND THE "), EGTUIFont::Display, TitlePx, 0.0f).X, 84.0f + 60.0f), Amber, EGTUIAlign::Left, 0.0f, true);
	Enter(3);
	// Every flight shows its code and QR, crashed ones too (Jake 2026-11-19): AGTFlowDirector::RecordBoardRow writes each valid flight to
	// flights.tsv (ranked board only for Complete) and the booth script uploads that row.
	if (!S.ShortCode.empty())
	{
		// The follow-up link as a QR code: dark modules on a white tile with a 4-module quiet zone, whole pixels per module, about 340 design px a side.
		// [Gemini GEM-UI] Cache QR encoding per ShortCode (avoid re-encoding 60x/s) and polish vertical spacing around the 340 px R7 QR tile.
		const float By = 212.0f;
		const float PanelH = 524.0f;
		static std::string CachedQrCodeKey;
		static FGTQrCode CachedQr;
		if (CachedQrCodeKey != S.ShortCode)
		{
			CachedQr = GTQrEncode(GTFollowUpUrl(S.ShortCode));
			CachedQrCodeKey = S.ShortCode;
		}
		const FGTQrCode& Qr = CachedQr;
		const int QrTotal = Qr.Size + 8;
		const int QrPx = Qr.IsValid() ? FMath::Max<int>(3, 316 / QrTotal) : 0;
		const float QrSide = static_cast<float>(QrTotal * QrPx);
		const float QrLeft = Rx0 + 0.5f * (Rw - QrSide);
		const float QrTop = By + 122.0f;
		P.Glass(FVector2f(Rx0, By), FVector2f(Rw, PanelH));
		P.Brackets(FVector2f(Rx0 + 12.0f, By + 12.0f), FVector2f(Rw - 24.0f, PanelH - 24.0f), WithAlpha(Amber, 0.9f), 28.0f, 2.0f);
		P.Label(TEXT("Your flight code"), FVector2f(Rx0 + 30.0f, By + 22.0f));
		const FString CodeText = U(S.ShortCode).ToUpper();
		const float CodeAvail = Rw - 60.0f;
		const float CodeWide = P.MeasureText(CodeText, EGTUIFont::Mono, 62.0f, 0.1f).X;
		const float CodePx = CodeWide > CodeAvail ? 62.0f * CodeAvail / CodeWide : 62.0f;
		P.Text(CodeText, EGTUIFont::Mono, CodePx, FVector2f(Rx0 + 30.0f, By + 50.0f), White, EGTUIAlign::Left, 0.1f);
		if (Qr.IsValid())
		{
			P.RoundRect(FVector2f(QrLeft, QrTop), FVector2f(QrSide, QrSide), 14.0f, White, FRgba{ 0.0f, 0.0f, 0.0f, 0.0f }, 1.0f);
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
			P.Text(TEXT("Scan to get your flight"), EGTUIFont::Sans, kMinTextPx, FVector2f(Rx0 + 0.5f * Rw, QrTop + QrSide + 10.0f), Label, EGTUIAlign::Center);
		}
		// [Gemini GEM-31] Live upload status pill from %LOCALAPPDATA%\TerrainRun\upload_status.json (polled max once per 0.5 s).
		{
			static double LastStatusPollSec = -10.0;
			static FString CachedUploadCode;
			static FString CachedUploadState;
			const double NowSec = FPlatformTime::Seconds();
			if (NowSec - LastStatusPollSec >= 0.5)
			{
				LastStatusPollSec = NowSec;
				CachedUploadCode.Reset();
				CachedUploadState.Reset();
				FString StatusPath;
#if PLATFORM_WINDOWS
				const FString LocalAppData = FPlatformMisc::GetEnvironmentVariable(TEXT("LOCALAPPDATA"));
				if (!LocalAppData.IsEmpty())
				{
					StatusPath = FPaths::Combine(LocalAppData, TEXT("TerrainRun"), TEXT("upload_status.json"));
				}
#endif
				FString JsonText;
				if (!StatusPath.IsEmpty() && FFileHelper::LoadFileToString(JsonText, *StatusPath))
				{
					TSharedPtr<FJsonObject> Obj;
					const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonText);
					if (FJsonSerializer::Deserialize(Reader, Obj) && Obj.IsValid())
					{
						CachedUploadCode = Obj->GetStringField(TEXT("code")).ToUpper();
						CachedUploadState = Obj->GetStringField(TEXT("state")).ToLower();
					}
				}
			}
			FString StatusLabel = TEXT("UPLOADING FLIGHT...");
			FRgba StatusColor = Mute;
			if (!CachedUploadState.IsEmpty() && (CachedUploadCode.IsEmpty() || CachedUploadCode == CodeText))
			{
				if (CachedUploadState == TEXT("ok"))
				{
					StatusLabel = TEXT("UPLOADED LIVE");
					StatusColor = Cyan;
				}
				else if (CachedUploadState == TEXT("auth_error") || CachedUploadState == TEXT("no_key"))
				{
					StatusLabel = TEXT("UPLOAD BLOCKED: CHECK BOOTH KEY");
					StatusColor = Red;
				}
				else if (CachedUploadState == TEXT("error"))
				{
					StatusLabel = TEXT("UPLOAD RETRYING (OFFLINE?)");
					StatusColor = Amber;
				}
			}
			P.Text(StatusLabel, EGTUIFont::Mono, kMinTextPx, FVector2f(Rx0 + 0.5f * Rw, By + PanelH - 34.0f), StatusColor, EGTUIAlign::Center, 0.04f);
		}
	}

	Enter(3);
	{
		FPrompt Done = ActionPrompt("confirm");
		PromptPill(Done, TEXT("Next flight"), FVector2f(Rx0, 752.0f), GTUIMakeTarget(EGTUITargetKind::PromptA));
	}

	// The two logos, unmodified and reversed on dark, bottom right and clear of the credits strip.
	Enter(4);
	DrawLogoPair(FVector2f(kDesignWidth - kMargin, GTUIFlightBottom - 67.0f), 67.0f, 54.0f, EGTUIAlign::Right);
	EndEnter();
}
