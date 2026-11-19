#include "UI/GTUIScreens.h"

#include "UI/GTUIScreenKit.h"
#include "Scoring/GTScoring.h"

#include <vector>

#include "Look/GTGlobePicker.h"

// Layout is in design pixels on a 1920 x 1080 canvas (see GTUIPainter.h). Rules that hold on every screen:
//  - Content stays between y = 54 and y = 940. The footer (the illustrative line) sits just under it, and the bottom 64 px
//    (GTUI::kCreditKeepOutPx) stay empty for the data credits that Cesium for Unreal draws.
//  - Amber is you and actions, cyan is hidden and safe, red is seen and danger. Everything else is white or grey.
//  - Text is 22 px or larger; labels are mono capitals with wide spacing, numbers are big and condensed.

namespace
{
	constexpr float GTUIContentBottom = GTUI::kContentBottom;
	constexpr float GTUIAutoPickSeconds = 6.0f;   // FGTFlowSnapshot::AutoPickSecondsRemaining counts down from this

	FString GTUIJoin(const TCHAR* A, const FString& B) { return FString(A) + B; }
}

FGTUIScreenKit::FGTUIScreenKit(FGTUIPainter& InPainter, const FGTUIPaintContext& InContext)
	: P(InPainter)
	, C(InContext)
	, S(InContext.Snapshot)
	, X(InContext.Extras)
	, A(InContext.Anim)
{
}

void FGTUIScreenKit::Enter(int32 Group)
{
	using namespace GTUI;
	const float T = EnterProgress(A.EnterSeconds, Group);
	P.SetGroup(T, (1.0f - T) * kEnterRisePx);
}

void FGTUIScreenKit::EndEnter()
{
	using namespace GTUI;
	P.ClearGroup();
}

// ---- shared ----------------------------------------------------------------------------------------------------------------

void FGTUIScreenKit::Backdrop()
{
	using namespace GTUI;
	if (!C.bGalleryBackdrop) { return; }
	// A placeholder dusk landscape so scrims and glass can be judged in the gallery. The game draws over the live 3D world instead.
	P.FullBleedGradient(Hex(0x0A1422), Hex(0x1E2F40));
	P.Gradient(FVector2f(0.0f, 420.0f), FVector2f(1920.0f, 120.0f), Hex(kRedHex, 0.0f), Hex(kRedHex, 0.20f), true);   // a stand-in for the red radar floor
	const FRgba Ridge[3] = { Hex(0x18242F), Hex(0x111B25), Hex(0x0B121A) };
	for (int32 Layer = 0; Layer < 3; ++Layer)
	{
		const float Base = 650.0f + 90.0f * static_cast<float>(Layer);
		const float Amp = 120.0f - 22.0f * static_cast<float>(Layer);
		for (float Xp = 0.0f; Xp < 1920.0f; Xp += 16.0f)
		{
			const float Phase = static_cast<float>(Layer);
			const float H = Base - Amp * (0.55f * FMath::Sin(Xp * 0.0041f + Phase * 1.7f) + 0.30f * FMath::Sin(Xp * 0.0113f + Phase * 0.6f) + 0.15f * FMath::Sin(Xp * 0.0271f + Phase));
			P.Rect(FVector2f(Xp, H), FVector2f(16.6f, 1080.0f - H), Ridge[Layer]);
		}
	}
	for (int32 I = 0; I < 16; ++I)   // faint tile outlines
	{
		const float Xp = 120.0f * static_cast<float>(I);
		P.Line(FVector2f(Xp, 700.0f), FVector2f(Xp * 0.6f + 380.0f, 1080.0f), Hex(kCyanHex, 0.07f), 2.0f);
	}
}

void FGTUIScreenKit::Footer()
{
	using namespace GTUI;
	P.ClearGroup();
	// Bottom of the screen, from the credit band up: the credit band (72 px, the engine's widget, never touched), the ILLUSTRATIVE line on
	// its own line, then up to three small low-contrast lines of data attribution. Content stays above kContentBottom.
	// No disclaimer line on the globe picker (Choose, Drop): Jake, 2026-11-12, no disclaimer labels in the experience UI. Other screens keep it for now.
	// 2026-11-13: Jake, no disclaimer labels anywhere in the experience: the line is gone on every screen (FooterText is empty).
	const FString Disclaimer = U(S.FooterText);
	const TArray<FString> DisclaimerLines = P.Wrap(Disclaimer, EGTUIFont::Sans, kMinTextPx, 1800.0f);
	const float DisclaimerLine = 26.0f;
	float Y = kDisclaimerY + DisclaimerLine - DisclaimerLine * static_cast<float>(FMath::Max(1, DisclaimerLines.Num()));
	for (const FString& Line : DisclaimerLines)
	{
		P.Text(Line, EGTUIFont::Sans, kMinTextPx, FVector2f(0.5f * kDesignWidth, Y), WithAlpha(Label, 0.9f), EGTUIAlign::Center, 0.0f, true);
		Y += DisclaimerLine;
	}
	const float AttributionTop = kDisclaimerY - 4.0f - DisclaimerLine * static_cast<float>(FMath::Max(0, DisclaimerLines.Num() - 1));

	// The data credit that must stay on screen with real terrain (empty for a synthetic mission): small, wrapped, low contrast, and
	// shrunk (never cut) until it fits the three lines above the disclaimer.
	// (The baked Sentinel-2 basemap credit is drawn once, inside the map's bottom edge, not repeated here: map pass 2026-11-12.)
	const FString Credit = S.Mission.bValid ? U(S.Mission.Attribution) : FString();
	if (!Credit.IsEmpty())
	{
		P.SetSmallTextAllowed(true);
		TArray<FString> Lines;
		float Px = kFooterPx;
		for (; Px >= 12.0f; Px -= 1.0f)
		{
			Lines = P.Wrap(Credit, EGTUIFont::Sans, Px, 1800.0f);
			if (Lines.Num() <= kFooterMaxLines) { break; }
		}
		float Ya = AttributionTop - kFooterLine * static_cast<float>(Lines.Num());
		for (const FString& Line : Lines)
		{
			P.Text(Line, EGTUIFont::Sans, Px, FVector2f(0.5f * kDesignWidth, Ya), WithAlpha(Mute, 0.78f), EGTUIAlign::Center);
			Ya += kFooterLine;
		}
		P.SetSmallTextAllowed(false);
	}
	// A problem the loop could not recover from (the flow puts it in the snapshot): staff see it at the top, visitors see the Wall.
	if (!S.ErrorText.empty())
	{
		P.Text(U(S.ErrorText), EGTUIFont::Mono, kMinTextPx, FVector2f(0.5f * kDesignWidth, 12.0f), Amber, EGTUIAlign::Center, 0.04f, true);
	}
}

void FGTUIScreenKit::DevHints()
{
	using namespace GTUI;
	if (!X.bShowQuitHint) { return; }
	P.ClearGroup();
	const FVector2f Sz = P.Text(TEXT("ESC TO QUIT"), EGTUIFont::Mono, kMinTextPx, FVector2f(14.0f, 10.0f), WithAlpha(Mute, 0.9f), EGTUIAlign::Left, 0.06f);
	P.RegisterTarget(GTUIMakeTarget(EGTUITargetKind::QuitHint), FVector2f(6.0f, 4.0f), FVector2f(Sz.X + 16.0f, Sz.Y + 10.0f));
}

void FGTUIScreenKit::Cursor()
{
	if (!X.bGalleryCursor) { return; }
	P.ClearGroup();
	P.DrawCursor(FVector2f(X.GalleryCursorX, X.GalleryCursorY));
}

FVector2f FGTUIScreenKit::PromptPill(const GTUI::FPrompt& Prompt, const FString& Label, FVector2f Pos, const FGTUITarget& Target, bool bPulse, bool bAmberEdge)
{
	std::string Glyph, Second;
	GTUI::PromptFaces(Prompt, X.bKeyboardActive, Glyph, Second);
	Second = GTUI::KioskSecondLine(Second, X.bKeyboardActive, X.bHideSecondaryHints);   // kiosk: no keyboard words under the pad glyph
	FGTUIPromptOpts Opts;
	const GTUI::FRgba Amber = GTUI::Amber;
	Opts.Edge = bAmberEdge ? &Amber : nullptr;
	Opts.bPulse = bPulse;
	Opts.Phase = GTUI::Pulse(A.TimeSeconds, GTUI::kPulseSeconds);
	Opts.SecondLine = U(Second);
	Opts.Target = Target;
	return P.Prompt(U(Glyph), Label, Pos, Opts);
}

void FGTUIScreenKit::GalleryTag()
{
	using namespace GTUI;
	if (X.GalleryTag.empty()) { return; }
	P.ClearGroup();
	P.Text(TEXT("GALLERY SAMPLE DATA  ") + U(kMiddleDot) + TEXT("  ") + U(X.GalleryTag), EGTUIFont::Mono, kMinTextPx, FVector2f(kDesignWidth - 14.0f, 10.0f), WithAlpha(Amber, 0.85f), EGTUIAlign::Right, 0.04f);
}

void FGTUIScreenKit::Swatches()
{
	using namespace GTUI;
	P.FullBleed(Hex(0x808080));
	const FRgba Colors[5] = { Night, Amber, Cyan, Red, White };
	const TCHAR* Names[5] = { TEXT("Night #070B10"), TEXT("Amber #FFB13B"), TEXT("Cyan #3FE0D2"), TEXT("Red #FF4A57"), TEXT("White #FFFFFF") };
	for (int32 I = 0; I < 5; ++I)
	{
		const float Cx = 300.0f + 330.0f * static_cast<float>(I);
		P.Rect(FVector2f(Cx - 100.0f, 360.0f), FVector2f(200.0f, 200.0f), Colors[I]);
		P.Text(Names[I], EGTUIFont::Mono, 24.0f, FVector2f(Cx, 580.0f), I == 0 ? White : Night, EGTUIAlign::Center);
	}
	P.Text(TEXT("COLOUR SWATCHES (sample the centre of each square)"), EGTUIFont::Mono, 26.0f, FVector2f(960.0f, 250.0f), Night, EGTUIAlign::Center, 0.06f);
	P.Rect(FVector2f(300.0f, 700.0f), FVector2f(1320.0f, 100.0f), White);
	P.Glass(FVector2f(960.0f, 700.0f), FVector2f(660.0f, 100.0f));
	P.Text(TEXT("Glass over white (right half)"), EGTUIFont::Mono, 24.0f, FVector2f(960.0f, 830.0f), Night, EGTUIAlign::Center);
	P.Text(TEXT("Display: ONE WORLD 0123456789   Mono: HIDDEN +38 M   Sans: the one sentence a brief needs"), EGTUIFont::Sans, 30.0f, FVector2f(960.0f, 900.0f), Night, EGTUIAlign::Center);
}

float FGTUIScreenKit::DrawLogoPair(FVector2f Pos, float CesiumHeight, float BentleyHeight, EGTUIAlign Align)
{
	using namespace GTUI;
	const FGTUILogo& Cesium = C.Logos.CesiumReversed;
	const FGTUILogo& Bentley = C.Logos.BentleyWhite;
	const float CesiumW = Cesium.IsValid() ? Cesium.Aspect * CesiumHeight : 0.0f;
	const float BentleyW = Bentley.IsValid() ? Bentley.Aspect * BentleyHeight : 0.0f;
	const float Gap = 27.0f;
	const bool bBoth = CesiumW > 0.0f && BentleyW > 0.0f;
	const float Total = CesiumW + BentleyW + (bBoth ? 2.0f * Gap + 2.0f : 0.0f);
	float Xp = Pos.X;
	if (Align == EGTUIAlign::Right) { Xp = Pos.X - Total; }
	else if (Align == EGTUIAlign::Center) { Xp = Pos.X - 0.5f * Total; }
	const float RowH = FMath::Max(CesiumHeight, BentleyHeight);
	if (CesiumW > 0.0f)
	{
		// Unmodified artwork, reversed on dark: no tint, no outline, no shadow, no stretch.
		P.Image(Cesium.Brush.Get(), FVector2f(Xp, Pos.Y + 0.5f * (RowH - CesiumHeight)), FVector2f(CesiumW, CesiumHeight), White);
		Xp += CesiumW;
	}
	if (bBoth)
	{
		Xp += Gap;
		P.Rect(FVector2f(Xp, Pos.Y + 0.5f * RowH - 25.0f), FVector2f(2.0f, 50.0f), WithAlpha(White, 0.4f));
		Xp += 2.0f + Gap;
	}
	if (BentleyW > 0.0f)
	{
		P.Image(Bentley.Brush.Get(), FVector2f(Xp, Pos.Y + 0.5f * (RowH - BentleyHeight)), FVector2f(BentleyW, BentleyHeight), White);
	}
	return Total;
}

void FGTUIScreenKit::DrawSilhouette(EGTAircraftId Aircraft, FVector2f Pos, FVector2f Size, const GTUI::FRgba& Color)
{
	using namespace GTUI;
	// Placeholder line art in a 64 x 40 box, until the aircraft models give real thumbnails. Generic shapes, not a real aircraft.
	const float Sc = FMath::Min(Size.X / 64.0f, Size.Y / 40.0f);
	const FVector2f Origin = Pos + FVector2f(0.5f * (Size.X - 64.0f * Sc), 0.5f * (Size.Y - 40.0f * Sc));
	auto Pt = [&](float Xp, float Yp) { return Origin + FVector2f(Xp, Yp) * Sc; };
	const float W = FMath::Max(2.0f, 1.9f * Sc);
	auto Poly = [&](std::initializer_list<FVector2f> Pts, bool bClosed)
	{
		TArray<FVector2f> A2;
		for (const FVector2f& V : Pts) { A2.Add(Pt(V.X, V.Y)); }
		P.Poly(A2, Color, W, bClosed);
	};
	switch (Aircraft)
	{
	case EGTAircraftId::Lantern:
	{
		const FVector2f Rotors[6] = { { 46, 20 }, { 39, 32 }, { 25, 32 }, { 18, 20 }, { 25, 8 }, { 39, 8 } };
		for (const FVector2f& R : Rotors)
		{
			P.Line(Pt(32, 20), Pt(R.X, R.Y), Color, W);
			P.Circle(Pt(R.X, R.Y), 5.5f * Sc, Color, W);
		}
		P.Dot(Pt(32, 20), 4.0f * Sc, Color);
		break;
	}
	case EGTAircraftId::Moth:
	{
		const FVector2f Rotors[4] = { { 46, 8 }, { 46, 32 }, { 18, 32 }, { 18, 8 } };
		for (const FVector2f& R : Rotors)
		{
			P.Line(Pt(32, 20), Pt(R.X, R.Y), Color, W);
			P.Circle(Pt(R.X, R.Y), 6.5f * Sc, Color, W);
		}
		P.Dot(Pt(32, 20), 4.0f * Sc, Color);
		break;
	}
	case EGTAircraftId::Halcyon:
		Poly({ { 32, 3 }, { 34.5f, 12 }, { 35, 20 }, { 50, 31 }, { 51, 35 }, { 36, 31 }, { 35.5f, 36 }, { 40, 38.5f }, { 40, 40 }, { 32, 39 }, { 24, 40 }, { 24, 38.5f },
			{ 28.5f, 36 }, { 28, 31 }, { 13, 35 }, { 14, 31 }, { 29, 20 }, { 29.5f, 12 } }, true);
		break;
	case EGTAircraftId::Petrel:
	default:
		Poly({ { 32, 5 }, { 37, 18 }, { 60, 31 }, { 60, 34 }, { 44, 30 }, { 32, 35 }, { 20, 30 }, { 4, 34 }, { 4, 31 }, { 27, 18 } }, true);
		break;
	}
}

void FGTUIScreenKit::DrawTerrainThumb(const std::string& TerrainText, FVector2f Pos, FVector2f Size)
{
	using namespace GTUI;
	// A generated illustration of the kind of terrain (ridge layers, a river for a gorge), NOT a photograph or a map of the real place.
	const EThumbStyle Style = ThumbStyleFor(TerrainText);
	P.Gradient(Pos, Size, Hex(0x2F5578), Hex(0x86A8C6), true);
	const float Colw = 3.0f;
	const int32 Columns = FMath::Max(1, FMath::FloorToInt(Size.X / Colw));
	const FRgba LayerFill[3] = { Hex(0x4A5F73), Hex(0x2F4153), Hex(0x142029) };
	for (int32 L = 0; L < 3; ++L)
	{
		const std::vector<float> Ridge = ThumbRidge(Style, L, Columns);
		TArray<FVector2f> Edge;
		for (int32 I = 0; I < Columns; ++I)
		{
			const float H = Ridge[static_cast<size_t>(I)] * Size.Y;
			const float ColX = Pos.X + static_cast<float>(I) * Colw;
			P.Rect(FVector2f(ColX, Pos.Y + Size.Y - H), FVector2f(FMath::Min(Colw + 1.0f, Pos.X + Size.X - ColX), H), LayerFill[L]);   // 1 px overlap: no seams between columns
			Edge.Add(FVector2f(ColX + 0.5f * Colw, Pos.Y + Size.Y - H));
		}
		P.Poly(Edge, WithAlpha(White, L == 2 ? 0.30f : 0.20f), 1.5f, false);
	}
	if (Style == EThumbStyle::Gorge)
	{
		// The river at the bottom of the V, in the colour the tiles use for anything read from the world.
		const float Ry = Pos.Y + Size.Y - 0.24f * Size.Y + 3.0f;
		P.Rect(FVector2f(Pos.X + 0.42f * Size.X, Ry), FVector2f(0.16f * Size.X, 3.0f), WithAlpha(Hex(kTileBlueHex), 0.85f));
	}
	P.RectOutline(Pos, Size, WithAlpha(White, 0.16f), 1.0f);
}

void FGTUIScreenKit::DrawBar(FVector2f Pos, float Fraction, const GTUI::FRgba& On, const GTUI::FRgba& Off)
{
	using namespace GTUI;
	// Ten segments: plain-language bars, not numbers.
	const int32 Filled = FMath::Clamp(FMath::RoundToInt(Clamp01(Fraction) * 10.0f), 0, 10);
	for (int32 I = 0; I < 10; ++I)
	{
		P.Rect(Pos + FVector2f(static_cast<float>(I) * 19.0f, 0.0f), FVector2f(15.0f, 16.0f), I < Filled ? On : Off);
	}
}

void FGTUIScreenKit::DrawStatBlock(FVector2f Pos, const FString& LabelText, const FString& Value, const GTUI::FRgba& ValueColor, float ValuePx)
{
	using namespace GTUI;
	P.Label(LabelText, Pos);
	P.Text(Value.ToUpper(), EGTUIFont::Display, ValuePx, Pos + FVector2f(0.0f, 28.0f), ValueColor);
}

GTUI::FRgba FGTUIScreenKit::StructureColor(const FGTStructureInfo& Info) const
{
	using namespace GTUI;
	switch (S.Mission.Lens)
	{
	case EGTLens::Exposure:
		if (!Info.bFloorKnown) { return Label; }
		return Info.bSeen ? Red : Cyan;
	case EGTLens::Category:
		switch (Info.Category)
		{
		case EGTStructureCategory::Comms: return TileBlue;
		case EGTStructureCategory::Power: return Amber;
		case EGTStructureCategory::Storage: return Hex(0xB9A3FF);
		case EGTStructureCategory::Shelter: return Hex(0xDDE6EE);
		}
		return White;
	case EGTLens::Off: break;
	}
	return WithAlpha(White, 0.85f);
}

// ---- 01 The wall -----------------------------------------------------------------------------------------------------------

void FGTUIScreenKit::Wall()
{
	using namespace GTUI;
	// A click anywhere wakes the Wall, as A does. Registered first so everything else sits on top of it.
	P.RegisterTarget(GTUIMakeTarget(EGTUITargetKind::WallStart), FVector2f(0.0f, 0.0f), FVector2f(kDesignWidth, kDesignHeight));
	// Legibility scrims over the live flythrough: left for the headline, bottom for the prompt.
	P.Gradient(FVector2f(0.0f, 0.0f), FVector2f(1180.0f, 1080.0f), WithAlpha(Night, 0.84f), WithAlpha(Night, 0.0f), false);
	P.Gradient(FVector2f(0.0f, 720.0f), FVector2f(1920.0f, 360.0f), WithAlpha(Night, 0.0f), WithAlpha(Night, 0.78f), true);

	Enter(0);
	DrawLogoPair(FVector2f(58.0f, 50.0f), 67.0f, 54.0f, EGTUIAlign::Left);
	P.Label(TEXT("Cesium ") + U(kMiddleDot) + TEXT(" Bentley ") + U(kMiddleDot) + TEXT(" I/ITSEC 2026"), FVector2f(58.0f, 140.0f));

	Enter(1);
	P.Text(TEXT("TERRAIN"), EGTUIFont::Display, 190.0f, FVector2f(58.0f, 210.0f), White, EGTUIAlign::Left, 0.0f, true);
	P.Text(TEXT("RUN"), EGTUIFont::Display, 190.0f, FVector2f(58.0f, 210.0f + 168.0f), Amber, EGTUIAlign::Left, 0.0f, true);

	Enter(2);
	P.Text(TEXT("Fly the real world. Stay off the radar."), EGTUIFont::Sans, 44.0f, FVector2f(58.0f, 604.0f), Text, EGTUIAlign::Left, 0.0f, true);
	P.Text(TEXT("Real terrain, streamed live."), EGTUIFont::Sans, 30.0f, FVector2f(58.0f, 668.0f), Text, EGTUIAlign::Left, 0.0f, true);

	Enter(3);
	{
		FPrompt Start = ActionPrompt("confirm");
		Start.KeyHint = "Enter, Space or click";
		PromptPill(Start, TEXT("Press A to fly"), FVector2f(58.0f, kContentBottom - 80.0f), GTUIMakeTarget(EGTUITargetKind::PromptA), true);
	}

	// Today's best, by aircraft: real leaderboard rows only. No rows, no panel.
	if (!X.TodaysBest.empty())
	{
		Enter(2);
		const float Rows = static_cast<float>(FMath::Min<int32>(static_cast<int32>(X.TodaysBest.size()), 5));
		const float Pw = 600.0f;
		const float Ph = 84.0f + 46.0f * Rows;
		const float Px0 = RightX(Pw);
		P.Glass(FVector2f(Px0, 54.0f), FVector2f(Pw, Ph));
		P.Label(TEXT("Today's best, by aircraft"), FVector2f(Px0 + 28.0f, 78.0f));
		float Yr = 126.0f;
		for (int32 I = 0; I < static_cast<int32>(Rows); ++I)
		{
			const FGTUILeaderEntry& E = X.TodaysBest[static_cast<size_t>(I)];
			const FRgba SeenColor = E.SeenSeconds <= 1.0 ? Cyan : Red;
			P.Text(U(GTAircraftName(E.Aircraft)), EGTUIFont::Mono, 26.0f, FVector2f(Px0 + 28.0f, Yr), Amber);
			P.Text(U(E.Initials), EGTUIFont::Mono, 26.0f, FVector2f(Px0 + 210.0f, Yr), White);
			P.Text(U(FormatClockTenths(E.FlightSeconds)), EGTUIFont::Mono, 26.0f, FVector2f(Px0 + 310.0f, Yr), White);
			P.Text(U(FormatSeconds1(E.SeenSeconds)) + TEXT(" seen"), EGTUIFont::Mono, 26.0f, FVector2f(Px0 + 450.0f, Yr), SeenColor);
			Yr += 46.0f;
		}
	}

	if (X.bShowEcosystemLine)
	{
		Enter(3);
		const TCHAR* Names[3] = { TEXT("Unreal"), TEXT("Unity"), TEXT("CesiumJS") };
		float Xr = kDesignWidth - kMargin;
		for (int32 I = 2; I >= 0; --I)
		{
			const float W = P.MeasureText(FString(Names[I]).ToUpper(), EGTUIFont::Mono, 24.0f, 0.06f).X + 44.0f;
			Xr -= W;
			P.RoundRect(FVector2f(Xr, 842.0f), FVector2f(W, 50.0f), 25.0f, PillFill, PillEdge, 2.0f);
			P.Text(FString(Names[I]).ToUpper(), EGTUIFont::Mono, 24.0f, FVector2f(Xr + 22.0f, 853.0f), White, EGTUIAlign::Left, 0.06f);
			Xr -= 12.0f;
		}
		P.Label(TEXT("Streaming the same 3D Tiles to"), FVector2f(kDesignWidth - kMargin, 800.0f), Label, EGTUIAlign::Right);
	}
	EndEnter();
}

// ---- 02 Choose your aircraft -----------------------------------------------------------------------------------------------

void FGTUIScreenKit::Choose()
{
	using namespace GTUI;
	// Globe picker (Docs/GroundTruth/GLOBE_PICKER.md): the real Cesium globe is the picture; this draws the pins over it. Unlocked pins are the
	// ChooseCard targets (index = the aircraft's index in S.Aircraft, so keys, pointer and autopilot work as before); locked pins show a name and a lock.
	P.Gradient(FVector2f(0.0f, 0.0f), FVector2f(560.0f, 1080.0f), WithAlpha(Night, 0.55f), WithAlpha(Night, 0.0f), false);

	TArray<int32> Listed;
	for (int32 I = 0; I < static_cast<int32>(S.Aircraft.size()); ++I)
	{
		if (S.Aircraft[static_cast<size_t>(I)].bFinished) { Listed.Add(I); }
	}
	if (Listed.Num() == 0) { return; }
	int32 SelIndex = Listed[0];
	for (int32 I : Listed) { if (I == S.SelectedIndex) { SelIndex = I; } }
	const FGTAircraftChoice& Sel = S.Aircraft[static_cast<size_t>(SelIndex)];

	Enter(0);
	P.Label(TEXT("Missions ") + U(kMiddleDot) + TEXT(" each aircraft flies its own"), FVector2f(kMargin + 4.0f, 54.0f));
	P.Text(TEXT("CHOOSE A MISSION"), EGTUIFont::Display, 62.0f, FVector2f(kMargin + 4.0f, 82.0f), White);

	// No altitude readout on the picker (Jake 2026-11-18): the orbit radius is constant here; the Drop screen shows the altitude during the dive.

	// Which row is highlighted: the director's cursor (stick, arrows, pointer); a locked row is allowed. Without one (gallery) the selected aircraft's pin.
	const int PinCount = static_cast<int>(S.Globe.Pins.size());
	int Cursor = S.Globe.CursorPin;
	if (Cursor < 0 || Cursor >= PinCount)
	{
		Cursor = -1;
		for (int32 I = 0; I < PinCount; ++I) { if (!S.Globe.Pins[static_cast<size_t>(I)].bLocked && S.Globe.Pins[static_cast<size_t>(I)].AircraftIndex == SelIndex) { Cursor = I; break; } }
	}
	const FGTGlobePin* CursorPin = Cursor >= 0 ? &S.Globe.Pins[static_cast<size_t>(Cursor)] : nullptr;
	const bool bCursorLocked = CursorPin && CursorPin->bLocked;
	const FGTGlobePin* SelPin = nullptr;

	// Location list strip (left): one row per pin, unlocked and locked. Thumbstick or arrows move the highlight; the globe turns to the row.
	constexpr float kStripX = kMargin, kStripY = 176.0f, kRowH = 58.0f, kStripW = 420.0f;
	constexpr int32 kMaxRows = 6;
	const int32 Rows = FMath::Min<int32>(PinCount, kMaxRows);
	const int32 FirstRow = GTGlobePicker::StripFirstRow(PinCount, FMath::Max(Cursor, 0), kMaxRows, 0);
	const float StripH = Rows * kRowH;
	Enter(1);
	for (int32 R = 0; R < Rows; ++R)
	{
		const int32 PinIdx = FirstRow + R;
		const FGTGlobePin& Pin = S.Globe.Pins[static_cast<size_t>(PinIdx)];
		const bool bCur = PinIdx == Cursor;
		float Shake = 0.0f;
		if (bCur && Pin.bLocked && S.Globe.LockedShakeAgeSeconds >= 0.0)
		{
			const float Age = static_cast<float>(S.Globe.LockedShakeAgeSeconds);
			Shake = FMath::Sin(Age * 70.0f) * 9.0f * (1.0f - Age / 0.5f);
		}
		const FVector2f Pos(kStripX + Shake, kStripY + R * kRowH);
		const FGTUITarget RowTarget = GTUIMakeTarget(EGTUITargetKind::ChoosePin, PinIdx);
		const bool bHot = bCur || P.IsHovered(RowTarget);
		const FRgba Ink = Pin.bLocked ? WithAlpha(White, bCur ? 0.9f : 0.5f) : (bHot ? Amber : White);
		P.RoundRect(Pos, FVector2f(kStripW, kRowH - 6.0f), 6.0f, WithAlpha(bCur ? Amber : Night, bCur ? 0.16f : 0.5f), bCur ? WithAlpha(Amber, Pin.bLocked ? 0.55f : 0.95f) : WithAlpha(White, 0.14f), bCur ? 2.0f : 1.0f);
		const float Cy2 = Pos.Y + 0.5f * (kRowH - 6.0f);
		if (Pin.bLocked)
		{
			const float Gx = Pos.X + 16.0f, Gy = Cy2 - 8.0f, LockW = 14.0f;
			P.RoundRect(FVector2f(Gx, Gy + 8.0f), FVector2f(LockW, 11.0f), 2.0f, Ink, Ink, 1.0f);
			P.Line(FVector2f(Gx + 2.5f, Gy + 8.0f), FVector2f(Gx + 2.5f, Gy + 3.0f), Ink, 2.0f);
			P.Line(FVector2f(Gx + LockW - 2.5f, Gy + 8.0f), FVector2f(Gx + LockW - 2.5f, Gy + 3.0f), Ink, 2.0f);
			P.Line(FVector2f(Gx + 2.5f, Gy + 3.0f), FVector2f(Gx + LockW - 2.5f, Gy + 3.0f), Ink, 2.0f);
		}
		else
		{
			P.Dot(FVector2f(Pos.X + 23.0f, Cy2), 6.0f, Ink);
		}
		P.Text(U(Pin.Label).ToUpper(), EGTUIFont::Mono, kMinTextPx, FVector2f(Pos.X + 46.0f, Cy2 - 13.0f), Ink, EGTUIAlign::Left, 0.04f);
		const FString Tag = Pin.bLocked ? FString(TEXT("LOCKED")) : U(Pin.AircraftName).ToUpper();
		P.Text(Tag, EGTUIFont::Mono, kMinTextPx, FVector2f(Pos.X + kStripW - 16.0f, Cy2 - 13.0f), Pin.bLocked ? WithAlpha(White, bCur ? 0.7f : 0.38f) : WithAlpha(Ink, 0.75f), EGTUIAlign::Right, 0.06f);
		P.RegisterTarget(RowTarget, FVector2f(kStripX, Pos.Y), FVector2f(kStripW, kRowH - 6.0f));
	}
	if (PinCount > Rows)
	{
		P.Text(FString::Printf(TEXT("%d / %d"), Cursor + 1, PinCount), EGTUIFont::Mono, kMinTextPx, FVector2f(kStripX + kStripW, kStripY + StripH + 2.0f), Label, EGTUIAlign::Right, 0.06f);
	}

	// Pins. The picture is the real globe; a pin whose marker would sit under the strip, the card or a readout is not drawn (its row stands for it).
	// Labels are placed by GTGlobePicker::LayoutLabels so none covers another pin's marker or another label.
	const float CardX = kMargin, CardW = 440.0f, CardH = 330.0f, CardY = kContentBottom - CardH;
	GTGlobePicker::FLayoutConfig Lay;
	Lay.ScreenW = kDesignWidth;
	Lay.ScreenH = kDesignHeight;
	Lay.Blocked.push_back({kStripX - 12.0f, kStripY - 12.0f, kStripX + kStripW + 16.0f, kStripY + StripH + 44.0f});
	Lay.Blocked.push_back({CardX - 12.0f, CardY - 40.0f, CardX + CardW + 12.0f, CardY + CardH + 12.0f});   // 40 up: a wrapped handling line grows the card
	Lay.Blocked.push_back({CardX + CardW, kContentBottom - 110.0f, CardX + CardW + 480.0f, kContentBottom});   // the Choose pill
	Lay.Blocked.push_back({0.0f, 40.0f, 900.0f, 168.0f});
	Lay.Blocked.push_back({kDesignWidth - 520.0f, 40.0f, kDesignWidth, 150.0f});
	std::vector<GTGlobePicker::FPinMark> Marks(static_cast<size_t>(PinCount));
	for (int32 I = 0; I < PinCount; ++I)
	{
		const FGTGlobePin& Pin = S.Globe.Pins[static_cast<size_t>(I)];
		GTGlobePicker::FPinMark& M = Marks[static_cast<size_t>(I)];
		M.X = Pin.X * kDesignWidth;
		M.Y = Pin.Y * kDesignHeight;
		const float NameW = P.MeasureText(U(Pin.Label).ToUpper(), EGTUIFont::Mono, kMinTextPx, 0.04f).X;
		const float SubW = Pin.bLocked ? 0.0f : P.MeasureText(U(Pin.AircraftName).ToUpper(), EGTUIFont::Display, 30.0f, 0.02f).X;
		M.LabelW = FMath::Max(NameW + (Pin.bLocked ? 30.0f : 0.0f), SubW) + 24.0f;
		bool bHidden = !Pin.bVisible;
		const GTGlobePicker::FRect Box = {M.X - Lay.MarkerReach, M.Y - Lay.MarkerReach, M.X + Lay.MarkerReach, M.Y + Lay.MarkerReach};
		for (const GTGlobePicker::FRect& B : Lay.Blocked) { if (Box.Overlaps(B)) { bHidden = true; } }
		M.bVisible = !bHidden;
	}
	const std::vector<GTGlobePicker::FLabelPlacement> Place = GTGlobePicker::LayoutLabels(Marks, Cursor, Lay);
	const bool bSettled = true;
	for (int32 I = 0; I < PinCount; ++I)
	{
		const FGTGlobePin& Pin = S.Globe.Pins[static_cast<size_t>(I)];
		if (!Marks[static_cast<size_t>(I)].bVisible) { continue; }
		const FVector2f At(Marks[static_cast<size_t>(I)].X, Marks[static_cast<size_t>(I)].Y);
		const bool bCur = I == Cursor;
		if (bCur && !Pin.bLocked) { SelPin = &Pin; }
		const float Fade = Clamp01(Pin.Facing * 6.0f);   // fades out toward the limb
		const FString Name = U(Pin.Label).ToUpper();
		const FString Sub = U(Pin.AircraftName).ToUpper();
		const float NameW = P.MeasureText(Name, EGTUIFont::Mono, kMinTextPx, 0.04f).X;
		const GTGlobePicker::FLabelPlacement& Pl = Place[static_cast<size_t>(I)];
		const bool bLabelLeft = Pl.bLeft;
		const float Ly = At.Y + Pl.Dy;
		const float Lx = bLabelLeft ? At.X - 26.0f : At.X + 26.0f;
		const EGTUIAlign Al = bLabelLeft ? EGTUIAlign::Right : EGTUIAlign::Left;
		// The highlighted pin pulses: two rings growing outward and fading, half a cycle apart (the same for a locked pin, in white).
		auto PulseRings = [&](const FRgba& Colour)
		{
			for (int32 K = 0; K < 2; ++K)
			{
				const float T = FMath::Fmod(A.TimeSeconds / 1.8f + 0.5f * K, 1.0f);
				P.Circle(At, 16.0f + 46.0f * T, WithAlpha(Colour, 0.75f * (1.0f - T) * Fade), 3.0f);
			}
		};
		if (Pin.bLocked)
		{
			const float Strength = bCur ? 1.0f : 0.55f;
			const FRgba Grey = WithAlpha(White, Strength * Fade * (bCur ? 0.95f : 1.0f));
			P.Dot(At, bCur ? 8.0f : 7.0f, WithAlpha(White, 0.35f * Fade * (bCur ? 1.8f : 1.0f)));
			P.Circle(At, 13.0f, Grey, bCur ? 3.0f : 2.0f);
			if (bCur) { PulseRings(White); }
			if (Pl.bShown)
			{
				P.Text(Name, EGTUIFont::Mono, kMinTextPx, FVector2f(Lx, Ly - 20.0f), Grey, Al, 0.04f);
				// Lock glyph after the name, then "LOCKED".
				const float LockW = 14.0f;
				const float Gx = bLabelLeft ? Lx - NameW - 12.0f - LockW : Lx + NameW + 12.0f;
				const float Gy = Ly - 16.0f;
				P.RoundRect(FVector2f(Gx, Gy + 8.0f), FVector2f(LockW, 11.0f), 2.0f, Grey, Grey, 1.0f);
				P.Line(FVector2f(Gx + 2.5f, Gy + 8.0f), FVector2f(Gx + 2.5f, Gy + 3.0f), Grey, 2.0f);
				P.Line(FVector2f(Gx + LockW - 2.5f, Gy + 8.0f), FVector2f(Gx + LockW - 2.5f, Gy + 3.0f), Grey, 2.0f);
				P.Line(FVector2f(Gx + 2.5f, Gy + 3.0f), FVector2f(Gx + LockW - 2.5f, Gy + 3.0f), Grey, 2.0f);
				P.Text(TEXT("LOCKED"), EGTUIFont::Mono, kMinTextPx, FVector2f(Lx, Ly + 6.0f), WithAlpha(White, (bCur ? 0.6f : 0.38f) * Fade), Al, 0.06f);
			}
			if (bSettled) { P.RegisterTarget(GTUIMakeTarget(EGTUITargetKind::ChoosePin, I), At - FVector2f(30.0f, 30.0f), FVector2f(60.0f, 60.0f)); }
			continue;
		}
		const FGTUITarget Target = GTUIMakeTarget(EGTUITargetKind::ChooseCard, Pin.AircraftIndex);
		const bool bHover = P.IsHovered(Target);
		const FRgba Ink = (bCur || bHover) ? Amber : White;
		P.Dot(At, 9.0f, WithAlpha(Ink, Fade));
		P.Circle(At, 17.0f, WithAlpha(Ink, 0.9f * Fade), bCur ? 3.0f : 2.0f);
		if (bCur) { P.Circle(At, 26.0f, WithAlpha(Amber, 0.45f * Fade), 2.0f); PulseRings(Amber); }
		if (Pl.bShown)
		{
			P.Text(Name, EGTUIFont::Mono, kMinTextPx, FVector2f(Lx + (bLabelLeft ? -10.0f : 10.0f), Ly - 20.0f), WithAlpha(Ink, Fade), Al, 0.04f);
			P.Text(Sub, EGTUIFont::Display, 30.0f, FVector2f(Lx + (bLabelLeft ? -10.0f : 10.0f), Ly + 4.0f), WithAlpha(Ink, Fade), Al, 0.02f);
		}
		if (bSettled)
		{
			const float Hw = Pl.bShown ? NameW + 60.0f : 0.0f;
			const float Hx = bLabelLeft ? At.X - Hw - 8.0f : At.X - 30.0f;
			P.RegisterTarget(Target, FVector2f(Hx, At.Y - 34.0f), FVector2f(Hw + 38.0f, 72.0f));
		}
	}

	// The highlighted row: for an unlocked one a compact aircraft card at the bottom left (the globe stays clear in the middle); for a locked one a short note.
	Enter(2);
	const float Cx = CardX, Cw = CardW;
	// The handling sentence wraps inside the card (it was running past the edge); a second line makes the card 28 px taller.
	const TArray<FString> HandlingLines = bCursorLocked ? TArray<FString>() : P.Wrap(U(Sel.HandlingText), EGTUIFont::Sans, 24.0f, CardW - 48.0f);
	const float Extra = bCursorLocked ? 0.0f : 28.0f * static_cast<float>(FMath::Max(0, HandlingLines.Num() - 1));
	const float Ch = bCursorLocked ? 200.0f : CardH + Extra, Cy = kContentBottom - Ch;
	P.Glass(FVector2f(Cx, Cy), FVector2f(Cw, Ch));
	const float Ix = Cx + 24.0f;
	if (bCursorLocked)
	{
		P.Text(U(CursorPin->Label).ToUpper(), EGTUIFont::Display, 44.0f, FVector2f(Ix, Cy + 14.0f), WithAlpha(White, 0.9f));
		P.Text(TEXT("LOCKED"), EGTUIFont::Mono, kMinTextPx, FVector2f(Ix, Cy + 66.0f), Label, EGTUIAlign::Left, 0.06f);
		P.Text(TEXT("Not flyable yet. Pick another site."), EGTUIFont::Sans, 24.0f, FVector2f(Ix, Cy + 100.0f), Text);
	}
	else
	{
	P.Text(U(Sel.Name).ToUpper(), EGTUIFont::Display, 50.0f, FVector2f(Ix, Cy + 14.0f), Amber);
	P.Text(U(Sel.ClassText).ToUpper(), EGTUIFont::Mono, kMinTextPx, FVector2f(Ix, Cy + 70.0f), Label, EGTUIAlign::Left, 0.06f);
	for (int32 L = 0; L < HandlingLines.Num(); ++L) { P.Text(HandlingLines[L], EGTUIFont::Sans, 24.0f, FVector2f(Ix, Cy + 102.0f + 28.0f * static_cast<float>(L)), Text); }
	P.Label(TEXT("Agility"), FVector2f(Ix, Cy + 140.0f + Extra), Label, EGTUIAlign::Left, kMinTextPx);
	DrawBar(FVector2f(Ix + 124.0f, Cy + 144.0f + Extra), Sel.ControlBar, Amber, WithAlpha(White, 0.14f));
	P.Label(TEXT("Speed"), FVector2f(Ix, Cy + 168.0f + Extra), Label, EGTUIAlign::Left, kMinTextPx);
	DrawBar(FVector2f(Ix + 124.0f, Cy + 172.0f + Extra), Sel.SpeedBar, Amber, WithAlpha(White, 0.14f));
	if (S.AutoPickSecondsRemaining >= 0.0)
	{
		const int32 Left = FMath::CeilToInt(static_cast<float>(S.AutoPickSecondsRemaining));
		P.Text(GTUIJoin(TEXT("Starting "), U(Sel.Name)) + FString::Printf(TEXT(" in %d s"), Left), EGTUIFont::Mono, kMinTextPx, FVector2f(Ix, Cy + 204.0f + Extra), Amber, EGTUIAlign::Left, 0.04f);
		const float Frac = Clamp01(static_cast<float>(S.AutoPickSecondsRemaining) / GTUIAutoPickSeconds);
		P.Rect(FVector2f(Ix, Cy + 236.0f + Extra), FVector2f(Cw - 48.0f, 6.0f), WithAlpha(White, 0.14f));
		P.Rect(FVector2f(Ix, Cy + 236.0f + Extra), FVector2f((Cw - 48.0f) * Frac, 6.0f), Amber);
	}
	}
	const float PromptY = Cy + Ch - 20.0f - 64.0f;
	Enter(3);
	if (!bCursorLocked)
	{
		PromptPill(ActionPrompt("confirm"), TEXT("Fly ") + U(Sel.Name), FVector2f(Ix, PromptY), GTUIMakeTarget(EGTUITargetKind::PromptA), false, true);
	}
	FPrompt Choose = ActionPrompt("choose");
	Choose.KeyHint = "Up / down or click";
	PromptPill(Choose, TEXT("Choose"), FVector2f(Cx + Cw + 20.0f, PromptY), FGTUITarget(), false, false);   // beside the card: both pills together were wider than it
	(void)SelPin;
	EndEnter();
}

// ---- 03 The drop -----------------------------------------------------------------------------------------------------------

void FGTUIScreenKit::Drop()
{
	using namespace GTUI;
	P.Gradient(FVector2f(0.0f, 0.0f), FVector2f(1920.0f, 260.0f), WithAlpha(Night, 0.65f), WithAlpha(Night, 0.0f), true);
	P.Gradient(FVector2f(0.0f, 700.0f), FVector2f(1920.0f, 380.0f), WithAlpha(Night, 0.0f), WithAlpha(Night, 0.78f), true);

	Enter(0);
	const FString Aircraft = S.Mission.bValid ? U(S.Mission.AircraftName) : FString();
	P.Label(FString(TEXT("Dropping into")), FVector2f(58.0f, 54.0f));
	if (S.Mission.bValid)
	{
		P.Text((Aircraft + TEXT(" ") + U(kMiddleDot) + TEXT(" ") + U(VisitorMissionName(S))).ToUpper(), EGTUIFont::Display, 72.0f, FVector2f(58.0f, 82.0f), White, EGTUIAlign::Left, 0.0f, true);
	}

	// The live altitude of the drop path: the gallery supplies it through the extras, the game through the snapshot.
	const bool bAltitude = X.bHasDropCamera || !S.Drop.Stage.empty();
	if (bAltitude)
	{
		Enter(1);
		const double AltM = X.bHasDropCamera ? X.DropCameraAltitudeM : S.Drop.AltitudeM;
		P.Label(TEXT("Camera altitude"), FVector2f(58.0f, 740.0f));
		P.Text(U(FormatAltitude(AltM)).ToUpper(), EGTUIFont::Display, 150.0f, FVector2f(58.0f, 770.0f), Amber, EGTUIAlign::Left, 0.0f, true);
	}

	// Subtitle under the altitude, only the counters that have real numbers.
	const bool bTiles = S.TilesLoadedPeak > 0;
	const bool bVector = X.DropVectorFeatures > 0;
	if (bTiles || bVector)
	{
		Enter(2);
		FString Sub;
		if (bTiles) { Sub = U(FormatCount(S.TilesLoadedPeak)) + TEXT(" tiles loaded"); }
		if (bVector) { Sub += (bTiles ? TEXT("  ") + U(kMiddleDot) + TEXT("  ") : FString()) + U(FormatCount(X.DropVectorFeatures)) + TEXT(" vector features"); }
		P.Text(Sub.ToUpper(), EGTUIFont::Mono, 28.0f, FVector2f(62.0f, 932.0f), Label, EGTUIAlign::Left, 0.06f);
	}
	EndEnter();
}

// ---- 04 Mission brief ------------------------------------------------------------------------------------------------------

void FGTUIScreenKit::DrawStructurePlan(FVector2f Pos, FVector2f Size)
{
	using namespace GTUI;
	const std::vector<FGTStructureInfo>& Structs = S.Mission.Structures;
	if (Structs.empty()) { return; }
	double MinE = Structs[0].EastM, MaxE = MinE, MinN = Structs[0].NorthM, MaxN = MinN;
	for (const FGTStructureInfo& I : Structs)
	{
		MinE = FMath::Min(MinE, I.EastM); MaxE = FMath::Max(MaxE, I.EastM);
		MinN = FMath::Min(MinN, I.NorthM); MaxN = FMath::Max(MaxN, I.NorthM);
	}
	const double PadM = FMath::Max(8.0, 0.25 * FMath::Max(MaxE - MinE, MaxN - MinN));
	MinE -= PadM; MaxE += PadM; MinN -= PadM; MaxN += PadM;
	const FMapFit Fit = FitMap(MinE, MaxE, MinN, MaxN, Size.X, Size.Y);

	// Labels go beside their dots. For each one, try its full name on the right, then on the left, then its last word (SHED, MAST) on the
	// right and the left, and take the first that touches no marker and no label already placed; if none does, the vertical separation below
	// pushes it clear. Markers are fixed obstacles.
	std::vector<FLabelBox> Boxes;
	std::vector<FVector2f> Dots;
	std::vector<bool> bOnLeft;
	std::vector<FString> Shown;
	std::vector<FLabelBox> Markers;
	for (const FGTStructureInfo& I : Structs)
	{
		const FVector2f Pt(MapX(Fit, I.EastM, MinE), MapY(Fit, I.NorthM, MaxN));
		Dots.push_back(Pt);
		FLabelBox M;
		M.X = Pt.X - 15.0f; M.Y = Pt.Y - 15.0f; M.W = 30.0f; M.H = 30.0f;
		Markers.push_back(M);
	}
	auto Hit = [](const FLabelBox& A, const FLabelBox& B, float Gap)
	{
		return A.X < B.X + B.W + Gap && B.X < A.X + A.W + Gap && A.Y < B.Y + B.H + Gap && B.Y < A.Y + A.H + Gap;
	};
	for (size_t K = 0; K < Structs.size(); ++K)
	{
		const FString Full = U(Structs[K].Name).ToUpper();
		FString Last = Full;
		{
			TArray<FString> Words;
			Full.ParseIntoArray(Words, TEXT(" "), true);
			if (Words.Num() > 1) { Last = Words[Words.Num() - 1]; }
		}
		const FString Options[2] = { Full, Last };
		bool bPlaced = false;
		for (int32 Opt = 0; Opt < 2 && !bPlaced; ++Opt)
		{
			const FVector2f Sz = P.MeasureText(Options[Opt], EGTUIFont::Mono, kMinTextPx, 0.04f);
			for (int32 Side = 0; Side < 2 && !bPlaced; ++Side)
			{
				const bool bLeft = Side == 1;
				FLabelBox B;
				B.W = Sz.X; B.H = Sz.Y * 0.9f;
				B.X = bLeft ? Dots[K].X - 22.0f - Sz.X : Dots[K].X + 22.0f;
				B.Y = Dots[K].Y - 13.0f;
				bool bClear = B.X >= 0.0f && B.X + B.W <= Size.X;
				for (size_t J = 0; J < Markers.size() && bClear; ++J) { if (J != K && Hit(B, Markers[J], 2.0f)) { bClear = false; } }
				for (size_t J = 0; J < Boxes.size() && bClear; ++J) { if (Hit(B, Boxes[J], 4.0f)) { bClear = false; } }
				if (bClear)
				{
					Boxes.push_back(B); bOnLeft.push_back(bLeft); Shown.push_back(Options[Opt]); bPlaced = true;
				}
			}
		}
		if (!bPlaced)
		{
			const FVector2f Sz = P.MeasureText(Last, EGTUIFont::Mono, kMinTextPx, 0.04f);
			const bool bLeft = Dots[K].X > 0.62f * Size.X;
			FLabelBox B;
			B.W = Sz.X; B.H = Sz.Y * 0.9f;
			B.X = bLeft ? Dots[K].X - 22.0f - Sz.X : Dots[K].X + 22.0f;
			B.Y = Dots[K].Y - 13.0f;
			Boxes.push_back(B); bOnLeft.push_back(bLeft); Shown.push_back(Last);
		}
	}
	SeparateLabels(Boxes, 4.0f, 0.0f, Size.Y, Markers);

	P.ClipBegin(Pos, Size);
	for (size_t K = 0; K < Structs.size(); ++K)
	{
		const FGTStructureInfo& I = Structs[K];
		const FVector2f Pt = Pos + Dots[K];
		const FRgba Col = StructureColor(I);
		const FVector2f LabelPos = Pos + FVector2f(Boxes[K].X, Boxes[K].Y);
		if (FMath::Abs(Boxes[K].Y - (Dots[K].Y - 13.0f)) > 6.0f)
		{
			// The label was moved: a thin leader from the dot to it.
			P.Line(Pt, FVector2f(bOnLeft[K] ? LabelPos.X + Boxes[K].W + 4.0f : LabelPos.X - 4.0f, LabelPos.Y + 13.0f), WithAlpha(Col, 0.7f), 2.0f);
		}
		P.Dot(Pt, 13.0f, WithAlpha(Col, 0.28f));
		P.Circle(Pt, 13.0f, Col, 3.0f, 24);
		P.Dot(Pt, 5.0f, Col);
		P.Text(Shown[K], EGTUIFont::Mono, kMinTextPx, LabelPos, White, EGTUIAlign::Left, 0.04f);
	}
	P.ClipEnd();
}

void FGTUIScreenKit::Brief()
{
	using namespace GTUI;
	const FGTMissionBrief& M = S.Mission;
	// 2D Brief (2026-11-19): the world behind the card dims in over 0.8 s (smoothstep, no black or white frame); Launch fades the same wash out.
	{
		const float T = FMath::Clamp(static_cast<float>(S.StateSeconds) / 0.8f, 0.0f, 1.0f);
		P.Rect(FVector2f(0.0f, 0.0f), FVector2f(1920.0f, 1080.0f), WithAlpha(Night, 0.45f * T * T * (3.0f - 2.0f * T)));
	}
	P.Gradient(FVector2f(0.0f, 0.0f), FVector2f(900.0f, 1080.0f), WithAlpha(Night, 0.35f), WithAlpha(Night, 0.0f), false);
	P.Gradient(FVector2f(0.0f, 800.0f), FVector2f(1920.0f, 280.0f), WithAlpha(Night, 0.0f), WithAlpha(Night, 0.7f), true);

	// The mission card.
	const float Cx = kMargin;
	const float Cy = kMargin;
	const float Cw = 770.0f;
	const float Ch = 740.0f;
	Enter(0);
	P.Glass(FVector2f(Cx, Cy), FVector2f(Cw, Ch));
	const EGTAircraftId Aircraft = ResolveAircraft(S);
	float TitleBottom = Cy + 56.0f + 104.0f;
	P.Label(TEXT("Mission ") + U(kMiddleDot) + TEXT(" ") + U(M.AircraftName.empty() ? std::string(GTAircraftName(Aircraft)) : M.AircraftName), FVector2f(Cx + 30.0f, Cy + 26.0f), Amber);
	{
		// A short visitor-facing name on one line, shrunk to fit the card (never a developer label).
		const FString Title = U(VisitorMissionName(S)).ToUpper();
		float TitlePx = 104.0f;
		while (TitlePx > 56.0f && P.MeasureText(Title, EGTUIFont::Display, TitlePx).X > Cw - 60.0f) { TitlePx -= 4.0f; }
		// Still too wide at the smallest size: drop words from the end and finish with an ellipsis, so it is always one line.
		FString Fit = Title;
		if (P.MeasureText(Fit, EGTUIFont::Display, TitlePx).X > Cw - 60.0f)
		{
			TArray<FString> Words;
			Title.ParseIntoArray(Words, TEXT(" "), true);
			while (Words.Num() > 1)
			{
				Words.RemoveAt(Words.Num() - 1);
				FString Joined;
				for (int32 W = 0; W < Words.Num(); ++W) { Joined += (W > 0 ? FString(TEXT(" ")) : FString()) + Words[W]; }
				Fit = Joined + TEXT("...");
				if (P.MeasureText(Fit, EGTUIFont::Display, TitlePx).X <= Cw - 60.0f) { break; }
			}
		}
		P.Text(Fit, EGTUIFont::Display, TitlePx, FVector2f(Cx + 30.0f, Cy + 56.0f), White);
		TitleBottom = Cy + 56.0f + TitlePx * 1.08f;
	}

	Enter(1);
	float Yt = Cy + 196.0f;
	// The longer terrain description as a wrapped sub-line under the short title (never truncated), and the text below it moves down to make room.
	{
		const std::string Sub = MissionTerrainSubline(S);
		if (!Sub.empty())
		{
			float Ys = TitleBottom + 4.0f;
			for (const FString& Line : P.Wrap(U(Sub), EGTUIFont::Sans, 26.0f, Cw - 60.0f))
			{
				P.Text(Line, EGTUIFont::Sans, 26.0f, FVector2f(Cx + 30.0f, Ys), Mute);
				Ys += 32.0f;
			}
			Yt = FMath::Max(Yt, Ys + 14.0f);
		}
		// What this route measures (bends, crest, drop, exposed stretches, gates), from the baked mission only; nothing when nothing is measured.
		const std::string Route = BriefRouteLine(S);
		if (!Route.empty())
		{
			float Yr = FMath::Max(TitleBottom + 4.0f, Yt - 14.0f);
			for (const FString& Line : P.Wrap(U(Route), EGTUIFont::Sans, 24.0f, Cw - 60.0f))
			{
				P.Text(Line, EGTUIFont::Sans, 24.0f, FVector2f(Cx + 30.0f, Yr), Mute);
				Yr += 30.0f;
			}
			Yt = FMath::Max(Yt, Yr + 14.0f);
		}
	}
	if (!M.ObjectiveText.empty())
	{
		for (const FString& Line : P.Wrap(U(M.ObjectiveText), EGTUIFont::Sans, 30.0f, Cw - 60.0f))
		{
			P.Text(Line, EGTUIFont::Sans, 30.0f, FVector2f(Cx + 30.0f, Yt), Text);
			Yt += 40.0f;
		}
	}
	for (const FString& Line : P.Wrap(TEXT("A radar sees everything above its horizon. Stay under it."), EGTUIFont::Sans, 30.0f, Cw - 60.0f))
	{
		if (!GTRadarRules()) { break; }   // 2026-11-19 freeze: no radar copy
		P.Text(Line, EGTUIFont::Sans, 30.0f, FVector2f(Cx + 30.0f, Yt), Text);
		Yt += 40.0f;
	}

	// Legend: what the colours in the world mean. Vector layers only when the mission really has them.
	Enter(2);
	Yt += 22.0f;
	struct FLegend { const TCHAR* Text; FRgba Color; bool bPreview; };
	TArray<FLegend> Legend;
	if (GTRadarRules())
	{
		Legend.Add({ TEXT("Radar floor. Above this, you are seen."), Red, false });
		Legend.Add({ TEXT("Masked. Terrain hides you, and the structures beside you."), Cyan, false });
	}
	Legend.Add({ TEXT("Suggested route. Not the only one."), Amber, false });
	bool bVectorReady = false;
	for (const FGTAircraftChoice& Ac : S.Aircraft) { if (Ac.Id == Aircraft && Ac.bVectorLayersReady) { bVectorReady = true; } }
	if (bVectorReady) { Legend.Add({ TEXT("Vector layers. Lines and areas draped on the terrain."), Hex(0xF2D16B), true }); }
	for (const FLegend& L : Legend)
	{
		P.Rect(FVector2f(Cx + 30.0f, Yt + 13.0f), FVector2f(34.0f, 8.0f), L.Color);
		const TArray<FString> Lines = P.Wrap(FString(L.Text), EGTUIFont::Sans, 26.0f, Cw - 60.0f - 56.0f);
		float Yl = Yt;
		for (const FString& Line : Lines)
		{
			P.Text(Line, EGTUIFont::Sans, 26.0f, FVector2f(Cx + 30.0f + 56.0f, Yl), Text);
			Yl += 33.0f;
		}
		if (L.bPreview)
		{
			P.Label(U(kTechnologyPreview), FVector2f(Cx + 30.0f + 56.0f, Yl), Mute, EGTUIAlign::Left, kMinTextPx);
			Yl += 30.0f;
		}
		Yt = Yl + 10.0f;
	}

	// Three numbers.
	Enter(3);
	const float Ny = Cy + Ch - 128.0f;
	// (2026-11-12: the synthetic-mission label that used to sit here is gone: no disclaimer copy in the experience, Jake's call.)
	P.Rect(FVector2f(Cx + 30.0f, Ny - 16.0f), FVector2f(Cw - 60.0f, 1.0f), WithAlpha(White, 0.18f));
	DrawStatBlock(FVector2f(Cx + 30.0f, Ny), TEXT("Distance"), U(FormatKm(M.RouteLengthM)), White, 70.0f);
	{
		// A mission with a radar max range shows it. A real mission has none (gt-radar did not invent one), so the tile says what we can compute
		// from mission data: the straight-line distance from the radar to the middle of the route. No radar: no number.
		const double ToRoute = M.bHasRadar ? RadarToRouteMiddleM(M.Route, M.Radar) : 0.0;
		if (!GTRadarRules()) {}
		else if (M.bHasRadar && M.RadarMaxRangeM > 0.0) { DrawStatBlock(FVector2f(Cx + 270.0f, Ny), TEXT("Radar range"), U(FormatKm(M.RadarMaxRangeM)), White, 70.0f); }
		else if (ToRoute > 0.0) { DrawStatBlock(FVector2f(Cx + 270.0f, Ny), TEXT("Radar to route"), U(FormatDistance(ToRoute)), White, 70.0f); }
	}
	DrawStatBlock(FVector2f(Cx + 570.0f, Ny), TEXT("Par time"), U(FormatPar(M.ParSeconds)), Amber, 70.0f);

	// Hologram HUD: thin cyan corner brackets on the mission card, matching the 3D slab behind it.
	P.Brackets(FVector2f(Cx - 6.0f, Cy - 6.0f), FVector2f(Cw + 12.0f, Ch + 12.0f), WithAlpha(Cyan, 0.85f), 34.0f, 3.0f);

	// Prompts: one row under the card.
	Enter(4);
	float Xp = Cx;
	const float Yp = Cy + Ch + 20.0f;
	Xp += PromptPill(ActionPrompt("confirm"), TEXT("Launch"), FVector2f(Xp, Yp), GTUIMakeTarget(EGTUITargetKind::PromptA), false, true).X + 14.0f;
	// (2026-11-13 r7: the Radar floor and Lens buttons are gone from the Brief, Jake's call; the radar coverage stays drawn in the hologram.)
	(void)Xp;

	// Auto-launch.
	Enter(1);
	{
		const float Aw = 300.0f;
		const float Ax = RightX(Aw);
		P.Glass(FVector2f(Ax, kMargin), FVector2f(Aw, 108.0f));
		P.Label(TEXT("Auto-launch"), FVector2f(Ax + 24.0f, kMargin + 16.0f));
		P.Text(U(FormatClock(FMath::CeilToDouble(M.AutoLaunchSecondsRemaining))), EGTUIFont::Display, 66.0f, FVector2f(Ax + 24.0f, kMargin + 38.0f), White);
	}

	// (2026-11-13 r7: the relay-site plan window is gone from the Brief, Jake's call.)
	EndEnter();
}

void GTUIPaintScreen(FGTUIPainter& Painter, const FGTUIPaintContext& Context)
{
	FGTUIScreenKit Kit(Painter, Context);
	if (Context.Extras.bGallerySwatches)
	{
		Kit.Swatches();
		Kit.GalleryTag();
		return;
	}
	Painter.SetHitList(Context.Hits);
	Painter.SetHovered(Context.Hovered);
	Kit.Backdrop();
	// While the world loads and the loading screen is fully up, the state's own screen is not drawn at all (no prompt, no hit target: nothing
	// to press until the picture is ready). During the fade-out it is drawn underneath, so the loading screen dissolves into it.
	const FGTLoadingState& Loading = Context.Snapshot.Loading;
	const bool bCovered = Loading.bActive && Loading.RevealSeconds < 0.0;
	if (!bCovered)
	{
		switch (Context.Snapshot.State)
		{
		case EGTFlowState::Wall: Kit.Wall(); break;
		case EGTFlowState::Choose: Kit.Choose(); break;
		case EGTFlowState::Drop: Kit.Drop(); break;
		case EGTFlowState::Brief: Kit.Brief(); break;
		case EGTFlowState::Launch: Kit.Launch(); break;
		case EGTFlowState::Fly: Kit.Fly(); break;
		case EGTFlowState::Acquire: Kit.Acquire(); break;
		case EGTFlowState::Scan: Kit.Scan(); break;
		case EGTFlowState::Debrief: Kit.Debrief(); break;
		case EGTFlowState::Recap: Kit.Recap(); break;
		}
	}
	Kit.Loading();
	Kit.Footer();
	Kit.DevHints();
	Kit.GalleryTag();
	Kit.Cursor();
}
