#include "UI/GTUIScreens.h"
#include "Arcade/GTArcadeCreditFade.h"
#include "Arcade/GTArcadeDifficulty.h"

#include "UI/GTUIScreenKit.h"
#include "Scoring/GTScoring.h"
#include "Arcade/GTArcadeGuest.h"
#include "Arcade/GTArcadeModes.h"
#include "Arcade/GTArcadeStickTuning.h"
#include "Arcade/GTArcadeTitle.h"
#include "Arcade/GTArcadeBios.h"
#include "Arcade/GTArcadeUnlocks.h"
#include "Arcade/GTArcadePressStart.h"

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

	FString GTUIJoin(const TCHAR* A, const FString& B) { return FString(A) + B; }

	/** A small top-view icon of an aircraft kind, nose up, in one colour (the Choose list and card; Jake, 2026-11-29): a hexacopter (six arms, a rotor ring at each
	 *  tip), a straight-winged propeller aircraft with a tailplane and a pusher propeller disc (PETREL), or a swept jet with twin tail fins (HALCYON). Size is the full width. */
	void GTUIDrawAircraftGlyph(FGTUIPainter& P, GTUI::EAircraftGlyph Kind, FVector2f Centre, float Size, const GTUI::FRgba& Ink)
	{
		const float U = 0.5f * Size;
		auto At = [&](float X, float Y) { return Centre + FVector2f(X * U, Y * U); };
		const float Stroke = FMath::Max(1.5f, 0.07f * Size);
		switch (Kind)
		{
		case GTUI::EAircraftGlyph::Hexacopter:
			for (int32 I = 0; I < 6; ++I)
			{
				const float Angle = FMath::DegreesToRadians(30.0f + 60.0f * static_cast<float>(I));
				const FVector2f Tip = At(FMath::Cos(Angle) * 0.64f, FMath::Sin(Angle) * 0.64f);
				P.Line(Centre, Tip, Ink, Stroke);
				P.Circle(Tip, 0.30f * U, Ink, FMath::Max(1.5f, 0.05f * Size), 20);
			}
			P.Dot(Centre, 0.24f * U, Ink);
			break;
		case GTUI::EAircraftGlyph::FixedWingProp:
			P.Line(At(0.0f, -0.92f), At(0.0f, 0.78f), Ink, Stroke * 1.3f);
			for (const float Side : {-1.0f, 1.0f})
			{
				P.FillTriangle(At(0.0f, -0.2f), At(Side * 0.98f, -0.04f), At(Side * 0.98f, 0.14f), Ink);       // the long straight wing
				P.FillTriangle(At(0.0f, -0.2f), At(Side * 0.98f, 0.14f), At(0.0f, 0.2f), Ink);
				P.FillTriangle(At(0.0f, 0.5f), At(Side * 0.42f, 0.62f), At(Side * 0.42f, 0.74f), Ink);          // the tailplane
				P.FillTriangle(At(0.0f, 0.5f), At(Side * 0.42f, 0.74f), At(0.0f, 0.72f), Ink);
			}
			P.Circle(At(0.0f, 0.88f), 0.2f * U, Ink, FMath::Max(1.5f, 0.04f * Size), 16);                       // the pusher propeller disc
			break;
		case GTUI::EAircraftGlyph::FixedWingJet:
			P.FillTriangle(At(0.0f, -1.0f), At(-0.17f, 0.5f), At(0.17f, 0.5f), Ink);                            // the fuselage
			for (const float Side : {-1.0f, 1.0f})
			{
				P.FillTriangle(At(Side * 0.08f, -0.25f), At(Side * 1.0f, 0.62f), At(Side * 0.2f, 0.46f), Ink);  // the swept wing
				P.FillTriangle(At(Side * 0.1f, 0.34f), At(Side * 0.46f, 0.92f), At(Side * 0.04f, 0.8f), Ink);   // the tail fin
			}
			break;
		case GTUI::EAircraftGlyph::Quadcopter:
			// ARCADE (2026-12-07): WREN, the camera quad: four arms in an X with a rotor ring at each tip, and a small camera dot at the nose (up).
			for (int32 I = 0; I < 4; ++I)
			{
				const float Angle = FMath::DegreesToRadians(45.0f + 90.0f * static_cast<float>(I));
				const FVector2f Tip = At(FMath::Cos(Angle) * 0.62f, FMath::Sin(Angle) * 0.62f);
				P.Line(Centre, Tip, Ink, Stroke);
				P.Circle(Tip, 0.34f * U, Ink, FMath::Max(1.5f, 0.05f * Size), 20);
			}
			P.Dot(Centre, 0.24f * U, Ink);
			P.Dot(At(0.0f, -0.34f), 0.11f * U, Ink);
			break;
		}
	}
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
	// Jake, 2026-11-29: no data-credit line during the mission or after it (takeoff beat to Recap). The menu screens keep it, as does the engine's band there.
	// ARCADE Free Fly shows Google Photorealistic 3D Tiles: their data attribution is a condition of the terms, so a free flight keeps the credit line in Launch and Fly (2026-12-08).
	// 2026-12-08 (Jake): the credit is quiet in the flight screens (Arcade/GTArcadeCreditFade.h): very small, faint, bottom-right, no box; a free flight shows it for the first seconds, then
	// 3 s every minute (a mission only that periodic show); it is always up on the Choose screens; none on the Debrief (Jake, 2026-12-08: hidden again).
	const bool bQuietCredit = S.State == EGTFlowState::Fly || (S.State == EGTFlowState::Launch && S.Session.bFreeFly);
	const bool bNoCreditLine = (S.State == EGTFlowState::Launch && !S.Session.bFreeFly) || S.State == EGTFlowState::Acquire || S.State == EGTFlowState::Scan
		|| S.State == EGTFlowState::Recap || S.State == EGTFlowState::Debrief || bQuietCredit
		|| S.FreeFly.bAircraftActive;   // ARCADE aircraft select: the hangar picture covers the globe, so no Cesium data is on screen
	const FString Credit = (S.Mission.bValid && !bNoCreditLine) ? U(S.Mission.Attribution) : FString();
	if (bQuietCredit && S.Mission.bValid && !S.Mission.Attribution.empty() && !S.FreeFly.bAircraftActive)
	{
		const double Fade = S.State == EGTFlowState::Fly ? GTArcade::QuietCreditFade(S.StateSeconds, S.Session.bFreeFly) : 1.0;
		if (Fade > 0.004)
		{
			P.SetSmallTextAllowed(true);
			const TArray<FString> Lines = P.Wrap(U(S.Mission.Attribution), EGTUIFont::Sans, GTArcade::kCreditPx, 700.0f);
			float Yq = kDesignHeight - 12.0f - 16.0f * static_cast<float>(Lines.Num());
			for (const FString& Line : Lines)
			{
				P.Text(Line, EGTUIFont::Sans, GTArcade::kCreditPx, FVector2f(kDesignWidth - 14.0f, Yq), WithAlpha(White, GTArcade::kCreditOpacity * static_cast<float>(Fade)), EGTUIAlign::Right);
				Yq += 16.0f;
			}
			P.SetSmallTextAllowed(false);
		}
	}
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
		// Credit at about 50 percent over a subtle bottom vignette: legible, but it does not compete with the UI (legal wording unchanged).
		P.Gradient(FVector2f(0.0f, kDesignHeight - 230.0f), FVector2f(kDesignWidth, 230.0f), WithAlpha(Night, 0.0f), WithAlpha(Night, 0.40f), true);
		// Over live terrain (Fly, Acquire, Scan) the credit sits on the scene: a dark strip behind it and brighter text keep the ODbL/data credit readable.
		const EGTFlowState Fs = S.State;
		const bool bOverScene = Fs == EGTFlowState::Fly || Fs == EGTFlowState::Acquire || Fs == EGTFlowState::Scan;
		if (bOverScene)
		{
			P.Rect(FVector2f(0.0f, Ya - 4.0f), FVector2f(kDesignWidth, kFooterLine * static_cast<float>(Lines.Num()) + 8.0f), WithAlpha(Night, 0.62f));
		}
		for (const FString& Line : Lines)
		{
			P.Text(Line, EGTUIFont::Sans, Px, FVector2f(0.5f * kDesignWidth, Ya), WithAlpha(bOverScene ? Label : Mute, 0.5f), EGTUIAlign::Center);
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
	if (X.bCabinetSettingsChip)
	{
		// ARCADE cabinet: a small SETTINGS item in the bottom left corner (gear and word) and the footer hint. With the stick down on the Wall and the mode cards it takes the focus (amber frame), A opens it.
		const bool bMenu = S.State == EGTFlowState::Wall || S.State == EGTFlowState::Choose || S.State == EGTFlowState::Debrief || S.State == EGTFlowState::Recap;
		if (!(bMenu && !S.Loading.bActive && !S.bAttractDemo && !S.bSettingsOpen)) { return; }
		P.ClearGroup();
		const bool bFocus = X.bSettingsChipFocus;
		const FVector2f Pos(kDesignWidth - 40.0f - 232.0f, kDesignHeight - 104.0f);   // bottom right, in the clear row between the two data-credit lines
		const FVector2f Size(232.0f, 52.0f);
		P.RoundRect(Pos, Size, 12.0f, bFocus ? WithAlpha(Amber, 0.28f) : WithAlpha(Night, 0.78f), bFocus ? Amber : WithAlpha(Amber, 0.55f), bFocus ? 3.5f : 1.5f);
		const FVector2f Gear(Pos.X + 30.0f, Pos.Y + 26.0f);
		for (int32 Tooth = 0; Tooth < 8; ++Tooth)
		{
			const float Ang = Tooth * (PI / 4.0f);
			P.Dot(Gear + FVector2f(FMath::Cos(Ang), FMath::Sin(Ang)) * 15.0f, 3.5f, bFocus ? White : Label);
		}
		P.Circle(Gear, 11.0f, bFocus ? White : Label, 3.5f, 24);
		P.Dot(Gear, 4.0f, bFocus ? White : Label);
		P.Text(TEXT("SETTINGS"), EGTUIFont::Mono, kMinTextPx, FVector2f(Pos.X + 62.0f, Pos.Y + 13.0f), bFocus ? White : Label, EGTUIAlign::Left, 0.08f);
		P.Text(bFocus ? TEXT("A  OPEN     STICK UP  BACK") : (X.bSettingsChipFocusable ? TEXT("START+COIN  SETTINGS     STICK DOWN  SELECT") : TEXT("START+COIN  SETTINGS")), EGTUIFont::Mono, kMinTextPx, FVector2f(Pos.X - 20.0f, Pos.Y + 13.0f), bFocus ? Amber : WithAlpha(Label, 0.9f), EGTUIAlign::Right, 0.04f);
		return;
	}
	if (!X.bShowSettingsHint) { return; }   // ARCADE: the chip is the settings chip only (there is no separate quit hint); the cabinet profile turns it off
	P.ClearGroup();
	// One button, only where the menu can open (the menu screens, not loading, not the idle demo): "SETTINGS" and the key that opens it (TAB, or the
	// pad's menu button drawn as three bars). Quit lives inside Settings now, so there is no separate quit hint.
	const bool bMenuScreen = S.State == EGTFlowState::Wall || S.State == EGTFlowState::Choose || S.State == EGTFlowState::Brief || S.State == EGTFlowState::Debrief || S.State == EGTFlowState::Recap;
	if (!(bMenuScreen && !S.Loading.bActive && !S.bAttractDemo && !S.bSettingsOpen)) { return; }
	const FGTUITarget OpenT = GTUIMakeTarget(EGTUITargetKind::OpenSettings);
	const bool bHov = C.Hovered.Same(OpenT);
	const FVector2f Pos(14.0f, 10.0f);
	const FVector2f Size(X.bKeyboardActive ? 250.0f : 214.0f, 46.0f);
	P.RegisterTarget(OpenT, Pos, Size);
	P.RoundRect(Pos, Size, 10.0f, bHov ? WithAlpha(Amber, 0.30f) : WithAlpha(Night, 0.78f), bHov ? Amber : WithAlpha(Amber, 0.70f), bHov ? 2.5f : 1.5f);
	P.Text(TEXT("SETTINGS"), EGTUIFont::Mono, kMinTextPx, FVector2f(Pos.X + 18.0f, Pos.Y + 11.0f), bHov ? White : Label, EGTUIAlign::Left, 0.08f);
	if (X.bKeyboardActive)
	{
		const FVector2f KeyPos(Pos.X + Size.X - 78.0f, Pos.Y + 8.0f);
		P.RoundRect(KeyPos, FVector2f(64.0f, 30.0f), 6.0f, WithAlpha(White, 0.10f), WithAlpha(Label, 0.8f), 1.0f);
		P.Text(TEXT("TAB"), EGTUIFont::Mono, kMinTextPx, FVector2f(KeyPos.X + 32.0f, KeyPos.Y + 3.0f), White, EGTUIAlign::Center, 0.06f);
	}
	else
	{
		const float Bx = Pos.X + Size.X - 48.0f;
		for (int32 Bar = 0; Bar < 3; ++Bar) { P.Rect(FVector2f(Bx, Pos.Y + 13.0f + 8.0f * static_cast<float>(Bar)), FVector2f(28.0f, 4.0f), bHov ? White : Label); }
	}
}

void FGTUIScreenKit::SettingsMenu()
{
	if (!S.bSettingsOpen) { return; }
	if (S.ArcadeSettings.bActive) { ArcadeSettingsMenu(); return; }   // ARCADE: the cabinet's Updates page (UI/GTUIArcadeSettings.cpp)
	using namespace GTUI;
	P.ClearGroup();
	P.FullBleed(WithAlpha(Night, 0.80f));
	P.RegisterTarget(GTUIMakeTarget(EGTUITargetKind::SettingsClose), FVector2f(0.0f, 0.0f), FVector2f(kDesignWidth, kDesignHeight));   // a click outside the panel closes it
	constexpr float BoxW = 1180.0f, BoxH = 885.0f;   // 11 rows: they end 794 below BoxY, the footer starts 815 below it
	const float BoxX = 0.5f * (kDesignWidth - BoxW);
	const float BoxY = 60.0f;
	P.RoundRect(FVector2f(BoxX, BoxY), FVector2f(BoxW, BoxH), kPanelRadius, WithAlpha(Night, 0.96f), WithAlpha(Amber, 0.85f), 2.0f);
	P.RegisterTarget(GTUIMakeTarget(EGTUITargetKind::SettingsRow, -1, 0), FVector2f(BoxX, BoxY), FVector2f(BoxW, BoxH));   // the panel itself: a click on it does nothing
	P.Text(TEXT("SETTINGS"), EGTUIFont::Display, 46.0f, FVector2f(BoxX + 40.0f, BoxY + 28.0f), White, EGTUIAlign::Left, 0.04f);
	P.Text(TEXT("Changes apply at once and are saved when you close this."), EGTUIFont::Sans, 24.0f, FVector2f(BoxX + 40.0f, BoxY + 86.0f), Label, EGTUIAlign::Left);
	{
		// "QUIT [ESC]" at the top right of the panel: closes the menu and asks the quit question, exactly as Esc does.
		if (!(S.ArcadeSettings.bOpenAny && !S.ArcadeSettings.bStaff))   // ARCADE: a player's Settings has no QUIT (only the hidden staff combo shows it)
		{
		constexpr float QuitW = 250.0f, QuitH = 54.0f;
		const FVector2f QuitPos(BoxX + BoxW - QuitW - 40.0f, BoxY + 30.0f);
		const FGTUITarget QuitT = GTUIMakeTarget(EGTUITargetKind::SettingsQuit);
		const bool bQuitHov = C.Hovered.Same(QuitT);
		P.RegisterTarget(QuitT, QuitPos, FVector2f(QuitW, QuitH));
		P.RoundRect(QuitPos, FVector2f(QuitW, QuitH), 10.0f, bQuitHov ? WithAlpha(Amber, 0.30f) : WithAlpha(White, 0.06f), bQuitHov ? Amber : WithAlpha(Amber, 0.80f), bQuitHov ? 2.5f : 1.5f);
		P.Text(TEXT("QUIT [ESC]"), EGTUIFont::Mono, 24.0f, FVector2f(QuitPos.X + 0.5f * QuitW, QuitPos.Y + 14.0f), bQuitHov ? White : Label, EGTUIAlign::Center, 0.08f);
		}
	}

	constexpr float RowH = 54.0f, RowPitch = 60.0f;
	const float RowX = BoxX + 40.0f, RowW = BoxW - 80.0f;
	const float RowsTop = BoxY + 140.0f;
	const float ValueCx = RowX + RowW - 300.0f;
	for (int32 Row = 0; Row < GTSettingsRowCount; ++Row)
	{
		const float RowY = RowsTop + RowPitch * static_cast<float>(Row);
		const bool bSel = Row == S.SettingsCursor;
		const bool bAction = GTSettingsRowIsAction(Row);
		P.RegisterTarget(GTUIMakeTarget(EGTUITargetKind::SettingsRow, Row, 0), FVector2f(RowX, RowY), FVector2f(RowW, RowH));
		P.RoundRect(FVector2f(RowX, RowY), FVector2f(RowW, RowH), 10.0f, bSel ? WithAlpha(Amber, 0.16f) : WithAlpha(White, 0.04f), bSel ? Amber : GlassEdge, bSel ? 2.0f : 1.0f);
		P.Text(U(GTSettingsRowLabel(Row)), EGTUIFont::Mono, 24.0f, FVector2f(RowX + 24.0f, RowY + 13.0f), bSel ? White : Label, EGTUIAlign::Left, 0.08f);
		P.Text(U(GTSettingsRowValue(S.PlayerSettings, Row)), EGTUIFont::Mono, 24.0f, FVector2f(ValueCx, RowY + 13.0f), bAction ? Label : Amber, EGTUIAlign::Center, 0.06f);
		if (!bAction)
		{
			const FGTUITarget LeftT = GTUIMakeTarget(EGTUITargetKind::SettingsRow, Row, -1);
			const FGTUITarget RightT = GTUIMakeTarget(EGTUITargetKind::SettingsRow, Row, 1);
			P.RegisterTarget(LeftT, FVector2f(ValueCx - 290.0f, RowY), FVector2f(64.0f, RowH));
			P.RegisterTarget(RightT, FVector2f(ValueCx + 226.0f, RowY), FVector2f(64.0f, RowH));
			P.Text(TEXT("<"), EGTUIFont::Mono, 28.0f, FVector2f(ValueCx - 258.0f, RowY + 11.0f), C.Hovered.Same(LeftT) ? White : Label, EGTUIAlign::Center);
			P.Text(TEXT(">"), EGTUIFont::Mono, 28.0f, FVector2f(ValueCx + 258.0f, RowY + 11.0f), C.Hovered.Same(RightT) ? White : Label, EGTUIAlign::Center);
		}
	}

	const float FootY = BoxY + BoxH - 70.0f;
	P.Text(TEXT("UP DOWN  SELECT    LEFT RIGHT  CHANGE    A  SWITCH    B  CLOSE"), EGTUIFont::Mono, 22.0f, FVector2f(BoxX + 40.0f, FootY + 14.0f), Label, EGTUIAlign::Left, 0.04f);
	constexpr float BtnW = 180.0f, BtnH = 54.0f;
	const float BtnX = BoxX + BoxW - BtnW - 40.0f;
	const FGTUITarget DoneT = GTUIMakeTarget(EGTUITargetKind::SettingsClose);
	const bool bDoneHov = C.Hovered.Same(DoneT);
	P.RegisterTarget(DoneT, FVector2f(BtnX, FootY), FVector2f(BtnW, BtnH));
	P.RoundRect(FVector2f(BtnX, FootY), FVector2f(BtnW, BtnH), 10.0f, bDoneHov ? Amber : WithAlpha(Amber, 0.85f), White, bDoneHov ? 2.5f : 1.0f);
	P.Text(TEXT("DONE"), EGTUIFont::Mono, 24.0f, FVector2f(BtnX + 0.5f * BtnW, FootY + 14.0f), Night, EGTUIAlign::Center, 0.08f);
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

void FGTUIScreenKit::DrawSilhouette(EGTAircraftId Aircraft, FVector2f Pos, FVector2f Size, const GTUI::FRgba& Color, float RotateDeg)
{
	using namespace GTUI;
	// Placeholder line art in a 64 x 40 box, until the aircraft models give real thumbnails. Generic shapes, not a real aircraft.
	const float Sc = FMath::Min(Size.X / 64.0f, Size.Y / 40.0f);
	const FVector2f Origin = Pos + FVector2f(0.5f * (Size.X - 64.0f * Sc), 0.5f * (Size.Y - 40.0f * Sc));
	const float RotRad = FMath::DegreesToRadians(RotateDeg), RotC = FMath::Cos(RotRad), RotS = FMath::Sin(RotRad);
	auto Pt = [&](float Xp, float Yp)
	{
		const float Dx = Xp - 32.0f, Dy = Yp - 20.0f;   // about the centre of the 64 x 40 box
		return Origin + FVector2f(32.0f + Dx * RotC - Dy * RotS, 20.0f + Dx * RotS + Dy * RotC) * Sc;
	};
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
	case EGTAircraftId::Wren:   // ARCADE: the camera quad, four rotors like MOTH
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
	case EGTAircraftId::Nightjar:   // ARCADE: the unlock jet, the jet's planform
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
	// The hero render fills the frame when its file is present (the jet sits right, the headline on open terrain); without it the live
	// flythrough shows through as before. Scrims for legibility: left for the headline, bottom for the prompt.
	// The Wall loop movie (UI/GTWallMovie.h, WALL_LOOP.md section 4) replaces the hero still while its frames are arriving; the UI below stays live over it.
	// KEY ART (ArtSource/KeyArt, UI/Splash/terrain_run_key_art_4k.jpg) is the still when present, else the old hero render. It only replaces that still (Jake, 2026-12-09): it is never layered over the loop movie.
	const FGTUILogo& Hero = C.Logos.KeyArt.IsValid() ? C.Logos.KeyArt : C.Logos.WallHero;
	const bool bMovie = C.Logos.WallMovieBrush != nullptr;
	const bool bHero = bMovie || Hero.IsValid();
	if (bMovie)
	{
		P.ImageCover(C.Logos.WallMovieBrush, C.Logos.WallMovieAspect, White);
	}
	else if (bHero)
	{
		P.ImageCover(Hero.Brush.Get(), Hero.Aspect, White);   // WINDOWS-FIX: cover the whole window, no top/bottom bars (see WINDOWS_FIXES.md)
	}
	// [Gemini GEM-UI] Full-bleed scrims cover ultrawide/16:10 margins beyond the 16:9 design frame.
	P.FullBleedGradient(FVector2f(0.0f, 0.0f), FVector2f(bHero ? 1000.0f : 1180.0f, 1080.0f), WithAlpha(Night, bHero ? 0.62f : 0.84f), WithAlpha(Night, 0.0f), false);
	P.FullBleedGradient(FVector2f(0.0f, 720.0f), FVector2f(1920.0f, 360.0f), WithAlpha(Night, 0.0f), WithAlpha(Night, 0.78f), true);

	Enter(0);
	DrawLogoPair(FVector2f(58.0f, 50.0f), 67.0f, 54.0f, EGTUIAlign::Left);

	Enter(1);
	P.Text(TEXT("TERRAIN"), EGTUIFont::Display, 190.0f, FVector2f(58.0f, 210.0f), White, EGTUIAlign::Left, 0.0f, true);
	P.Text(TEXT("RUN"), EGTUIFont::Display, 190.0f, FVector2f(58.0f, 210.0f + 168.0f), Amber, EGTUIAlign::Left, 0.0f, true);
	GTArcade::DrawWordmarkBesideText(P, FString(TEXT("RUN")), EGTUIFont::Display, 190.0f, FVector2f(58.0f, 210.0f + 168.0f));   // ARCADE in pixel italics

	Enter(2);
	P.Text(TEXT("Thread the gates. Hug the ridges. Own the target."), EGTUIFont::Sans, 44.0f, FVector2f(58.0f, 604.0f), Text, EGTUIAlign::Left, 0.0f, true);

	Enter(3);
	{
		const FString StartPrompt = CabinetPrompts() ? U(GTArcade::kWallPrompt) : FString(TEXT("PRESS CONFIRM TO START"));
		GTArcade::DrawPressStart(P, StartPrompt, EGTUIFont::Mono, S.StateSeconds, FVector2f(58.0f, kContentBottom - 112.0f), false);
	}

	// Leaderboard (Jake, 2026-12-02; ARCADE 2026-12-07): one page per mission, because a hard mission's score should not rank beside an easy one's. The page is the mission's two boards
	// side by side, THIS WEEK (left) and ALL TIME (right), top 10 each (rank, initials, score), from the cabinet's own scores. The pages rotate every kLeaderPageSeconds. The panel is
	// ALWAYS the same size (ten rows, two columns), so nothing moves when scores come in; an empty board says NO SCORES YET.
	if (!X.LeaderPages.empty())
	{
		Enter(2);
		const int32 PageCount = static_cast<int32>(X.LeaderPages.size());
		const int32 Cur = LeaderPageIndex(S.StateSeconds, PageCount);
		const FGTUILeaderPage& Page = X.LeaderPages[static_cast<size_t>(Cur)];
		const float RowH = 40.0f;
		const float ColW = 344.0f;
		const float Pw = 2.0f * ColW + 56.0f;
		const float Ph = 172.0f + RowH * 10.0f + 36.0f;
		const float Px0 = RightX(Pw);
		P.Glass(FVector2f(Px0, 54.0f), FVector2f(Pw, Ph));
		P.Label(U(Page.Title), FVector2f(Px0 + 28.0f, 78.0f));
		for (int32 Col = 0; Col < 2; ++Col)
		{
			const std::vector<FGTUILeaderEntry>& Rows = Col == 0 ? Page.Rows : Page.Rows2;
			const float X0 = Px0 + 28.0f + ColW * static_cast<float>(Col);
			P.Label(Col == 0 ? TEXT("THIS WEEK") : TEXT("ALL TIME"), FVector2f(X0, 124.0f), Amber);
			float Yr = 172.0f;
			const int32 N = FMath::Min<int32>(static_cast<int32>(Rows.size()), 10);
			if (N == 0) { P.Label(TEXT("NO SCORES YET"), FVector2f(X0, Yr + 6.0f), Label); }
			for (int32 I = 0; I < N; ++I)
			{
				const FGTUILeaderEntry& E = Rows[static_cast<size_t>(I)];
				P.Text(FString::FromInt(I + 1), EGTUIFont::Mono, 26.0f, FVector2f(X0 + 36.0f, Yr), I == 0 ? Amber : Label, EGTUIAlign::Right);
				P.Text(U(E.Initials), EGTUIFont::Mono, 26.0f, FVector2f(X0 + 58.0f, Yr), White);
				P.Text(U(FormatCount(E.Points)), EGTUIFont::Mono, 26.0f, FVector2f(X0 + ColW - 40.0f, Yr), White, EGTUIAlign::Right);
				Yr += RowH;
			}
		}
		if (PageCount > 1)
		{
			// One dot per mission, the current one amber, centred along the panel's bottom edge.
			const float DotD = 8.0f, DotGap = 10.0f;
			float Dx = Px0 + (Pw - (DotD * PageCount + DotGap * (PageCount - 1))) * 0.5f;
			const float Dy = 54.0f + Ph - 22.0f;
			for (int32 I = 0; I < PageCount; ++I)
			{
				const FRgba DotInk = I == Cur ? Amber : WithAlpha(Label, 0.45f);
				P.RoundRect(FVector2f(Dx, Dy), FVector2f(DotD, DotD), DotD * 0.5f, DotInk, DotInk, 1.0f);
				Dx += DotD + DotGap;
			}
		}
	}

	// ARCADE FUN FACTS (Jake, 2026-12-08): every few minutes a card for about ten seconds (GTArcade::kFunFactIntervalSeconds / kFunFactShowSeconds, Arcade/GTArcadeStats.h), from the cabinet's
	// own usage statistics. FIXED layout: the same panel under the leaderboard (never over PRESS START or the board's rows), a small FUN FACT label, the large line (a number or a short
	// name) and the short label under it. Only the text changes between facts, and the large line shrinks only if a name would not fit the panel.
	if (S.FunFact.bShow && !S.FunFact.Big.empty())
	{
		const float Pw = 2.0f * 344.0f + 56.0f;
		const float Px0 = RightX(Pw);
		const float Py = 698.0f, Ph = 190.0f;
		P.Glass(FVector2f(Px0, Py), FVector2f(Pw, Ph));
		P.Label(TEXT("FUN FACT"), FVector2f(Px0 + 28.0f, Py + 20.0f), Amber);
		const FString Big = U(S.FunFact.Big);
		float BigPx = 84.0f;
		while (BigPx > 40.0f && P.MeasureText(Big, EGTUIFont::Display, BigPx, 0.02f).X > Pw - 56.0f) { BigPx -= 4.0f; }
		P.Text(Big, EGTUIFont::Display, BigPx, FVector2f(Px0 + 28.0f, Py + 54.0f), White, EGTUIAlign::Left, 0.02f, true);
		P.Text(U(S.FunFact.Label), EGTUIFont::Mono, 28.0f, FVector2f(Px0 + 28.0f, Py + 146.0f), Label, EGTUIAlign::Left, 0.06f);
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

// ---- ARCADE mode screen (Jake, 2026-12-07) --------------------------------------------------------------------------------------

void FGTUIScreenKit::ModeSelect()
{
	using namespace GTUI;
	// After the Wall: three clear modes on big tall cards, in the manner of a "select stage" screen. Every card has the SAME fixed size and layout, and the text in it never changes size or
	// position when the highlight moves (Jake, 2026-12-07); the highlight is only the amber border, its glow, the corner brackets and the other cards dimming. Each card is an in-game render
	// (UI/Modes, FGTUILogos::FindModeCard) over the mode's name in its colour, a short description and a tag. A mode that is not built yet (GTArcade::ModeInfo(i).bAvailable) says
	// COMING SOON and only shakes when it is chosen. The globe stays behind everything, dimmed.
	P.FullBleedGradient(WithAlpha(Night, 0.55f), WithAlpha(Night, 0.84f));

	Enter(0);
	{
		const FVector2f TitlePos(0.5f * kDesignWidth, 44.0f);
		const float Glow = 3.0f;
		for (const FVector2f& Off : {FVector2f(-Glow, 0.0f), FVector2f(Glow, 0.0f), FVector2f(0.0f, -Glow), FVector2f(0.0f, Glow)})
		{
			P.Text(TEXT("SELECT MODE"), EGTUIFont::Display, 96.0f, TitlePos + Off, WithAlpha(Cyan, 0.28f), EGTUIAlign::Center, 0.02f);
		}
		P.Text(TEXT("SELECT MODE"), EGTUIFont::Display, 96.0f, TitlePos, White, EGTUIAlign::Center, 0.02f, true);
	}

	Enter(1);
	constexpr float kCardW = GTArcade::kCardWidth, kCardH = GTArcade::kCardHeight, kArtH = GTArcade::kArtHeight, kCentreY = 500.0f;
	constexpr float kInnerW = kCardW - 56.0f;
	// One name size for all three cards (the longest name sets it), so no name is bigger than another and none changes with the highlight.
	float NamePx = 56.0f;
	for (bool bFits = false; !bFits && NamePx > 30.0f;)
	{
		bFits = true;
		for (int32 I = 0; I < GTArcade::kModeCount; ++I) { if (P.MeasureText(U(GTArcade::ModeInfo(I).Name), EGTUIFont::Display, NamePx, 0.02f).X > kInnerW) { bFits = false; } }
		if (!bFits) { NamePx -= 2.0f; }
	}
	const float RowW = GTArcade::kModeCount * kCardW + (GTArcade::kModeCount - 1) * GTArcade::kCardGap;
	float CardX = 0.5f * (kDesignWidth - RowW);
	const FRgba Accents[GTArcade::kModeCount] = {Cyan, Hex(0xFF7A59), Green};
	const EAircraftGlyph Glyphs[GTArcade::kModeCount] = {EAircraftGlyph::FixedWingJet, EAircraftGlyph::FixedWingProp, EAircraftGlyph::Hexacopter};
	const TCHAR* ArtKeys[GTArcade::kModeCount] = {TEXT("mode_single"), TEXT("mode_versus"), TEXT("mode_freefly")};
	for (int32 I = 0; I < GTArcade::kModeCount; ++I)
	{
		const GTArcade::FModeInfo& Info = GTArcade::ModeInfo(I);
		const float Fo = Clamp01(S.Mode.Focus[I]);   // 0..1 highlight, eased by the controller: it fades the border, glow and dimming, never the layout
		const bool bSel = I == S.Mode.Index;
		const bool bLocked = !(S.Mode.bAvailable[I] || Info.bAvailable);   // the snapshot also opens a card for a preview (Versus Battle under -GTArcadeVersusPreview)
		const FGTUITarget Target = GTUIMakeTarget(EGTUITargetKind::ChooseMode, I);
		float Shake = 0.0f;
		if (bSel && bLocked && S.Mode.ShakeAgeSeconds >= 0.0)
		{
			const float Age = static_cast<float>(S.Mode.ShakeAgeSeconds);
			Shake = FMath::Sin(Age * 70.0f) * 9.0f * (1.0f - Age / 0.5f);
		}
		const FVector2f Pos(CardX + Shake, kCentreY - 0.5f * kCardH);
		const FVector2f Size(kCardW, kCardH);
		const FRgba Accent = Accents[I];
		const float Dim = 0.55f + 0.45f * Fo;   // the cards that are not highlighted recede
		const float Cx = Pos.X + 0.5f * Size.X;

		// The card: glass fill, a faint white edge, and over it the amber edge and glow that fade in with the highlight.
		for (int32 G = 3; G >= 1; --G)
		{
			const float Gf = static_cast<float>(G);
			P.RoundRect(Pos - FVector2f(4.0f * Gf, 4.0f * Gf), Size + FVector2f(8.0f * Gf, 8.0f * Gf), 16.0f + 4.0f * Gf, WithAlpha(Night, 0.0f), WithAlpha(Amber, 0.16f * Fo / Gf), 3.0f);
		}
		P.RoundRect(Pos, Size, 16.0f, WithAlpha(Night, 0.78f), WithAlpha(White, 0.2f), 2.0f);
		P.RoundRect(Pos, Size, 16.0f, WithAlpha(Night, 0.0f), WithAlpha(Amber, Fo), 4.0f);

		// The picture, an in-game render, clipped to the card's top; a dim veil lies over it on the cards that are not highlighted.
		const FVector2f ArtPos = Pos + FVector2f(14.0f, 14.0f);
		const FVector2f ArtSize(Size.X - 28.0f, kArtH);
		P.ClipBegin(ArtPos, ArtSize);
		if (const FGTUILogo* Art = C.Logos.FindModeCard(FString(ArtKeys[I])))
		{
			const float DrawH = ArtSize.X / FMath::Max(Art->Aspect, 0.1f);
			P.Image(Art->Brush.Get(), FVector2f(ArtPos.X, ArtPos.Y + 0.5f * (ArtSize.Y - DrawH)), FVector2f(ArtSize.X, DrawH), White);
		}
		else   // no picture file: a plain gradient and the aircraft's icon
		{
			P.Gradient(ArtPos, ArtSize, WithAlpha(Night, 0.92f), WithAlpha(Accent, 0.34f), true);
			GTUIDrawAircraftGlyph(P, Glyphs[I], ArtPos + 0.5f * ArtSize, 0.6f * ArtSize.Y, WithAlpha(White, 0.9f));
		}
		P.Rect(ArtPos, ArtSize, WithAlpha(Night, 0.36f * (1.0f - Fo)));
		P.ClipEnd();
		P.RoundRect(ArtPos, ArtSize, 6.0f, WithAlpha(Night, 0.0f), WithAlpha(White, 0.18f * Dim), 1.0f);
		// How many pilots: a small tag in the picture's top left.
		{
			const FString Tag = U(Info.Pilots);
			const float TagW = P.MeasureText(Tag, EGTUIFont::Mono, kMinTextPx, 0.06f).X + 28.0f;
			P.RoundRect(ArtPos + FVector2f(12.0f, 12.0f), FVector2f(TagW, 36.0f), 18.0f, WithAlpha(Night, 0.86f), WithAlpha(Accent, 0.9f * Dim), 2.0f);
			P.Text(Tag, EGTUIFont::Mono, kMinTextPx, ArtPos + FVector2f(26.0f, 17.0f), WithAlpha(White, Dim), EGTUIAlign::Left, 0.06f);
		}

		// The name, big and in the mode's colour, then the description: one size, one place on every card.
		float Y = ArtPos.Y + kArtH + 26.0f;
		P.Text(U(Info.Name), EGTUIFont::Display, NamePx, FVector2f(Cx, Y), WithAlpha(Accent, Dim), EGTUIAlign::Center, 0.02f, true);
		Y += NamePx + 14.0f;
		const TArray<FString> Lines = P.Wrap(U(Info.Description), EGTUIFont::Sans, 24.0f, kInnerW);
		for (const FString& Line : Lines)
		{
			P.Text(Line, EGTUIFont::Sans, 24.0f, FVector2f(Cx, Y), WithAlpha(Text, 0.9f * Dim), EGTUIAlign::Center);
			Y += 30.0f;
		}
		if (bLocked)   // not built yet: the same place on the card every time
		{
			const FString Soon = TEXT("COMING SOON");
			const float SoonW = P.MeasureText(Soon, EGTUIFont::Mono, kMinTextPx, 0.08f).X + 40.0f;
			const FVector2f SoonPos(Cx - 0.5f * SoonW, Pos.Y + Size.Y - 66.0f);
			P.RoundRect(SoonPos, FVector2f(SoonW, 44.0f), 22.0f, WithAlpha(Amber, 0.14f), WithAlpha(Amber, 0.6f + 0.4f * Fo), 2.0f);
			P.Text(Soon, EGTUIFont::Mono, kMinTextPx, SoonPos + FVector2f(0.5f * SoonW, 10.0f), WithAlpha(Amber, 0.7f + 0.3f * Fo), EGTUIAlign::Center, 0.08f);
		}
		P.Brackets(Pos + FVector2f(-12.0f, -12.0f), Size + FVector2f(24.0f, 24.0f), WithAlpha(Amber, Fo), 36.0f, 3.0f);
		P.RegisterTarget(Target, Pos, Size);
		CardX += kCardW + GTArcade::kCardGap;
	}

	// Under the cards: move and select, centred (the glyph and the keyboard word follow the device in use).
	Enter(2);
	{
		FPrompt MovePr = ActionPrompt("choose");
		MovePr.KeyHint = "Left / right or click";
		const FPrompt ConfirmPr = ActionPrompt("confirm");
		const FPrompt BackPr = ActionPrompt("back");
		auto PillWidth = [&](const FPrompt& Pr, const FString& Lab)
		{
			std::string G, Sc;
			PromptFaces(Pr, X.bKeyboardActive, G, Sc);
			Sc = KioskSecondLine(Sc, X.bKeyboardActive, X.bHideSecondaryHints);
			return P.MeasurePrompt(U(G), Lab, U(Sc)).X;
		};
		const FString MoveLab = TEXT("Choose"), GoLab = TEXT("Select"), BackLab = TEXT("Back");
		const float W1 = PillWidth(MovePr, MoveLab), W2 = PillWidth(ConfirmPr, GoLab), Gap = 28.0f;
		const float X0 = 0.5f * (kDesignWidth - (W1 + W2 + PillWidth(BackPr, BackLab) + 2.0f * Gap));
		const float PillY = kContentBottom - 74.0f;
		PromptPill(MovePr, MoveLab, FVector2f(X0, PillY), FGTUITarget(), false, false);
		PromptPill(ConfirmPr, GoLab, FVector2f(X0 + W1 + Gap, PillY), GTUIMakeTarget(EGTUITargetKind::PromptA), false, true);
		PromptPill(BackPr, BackLab, FVector2f(X0 + W1 + W2 + 2.0f * Gap, PillY), GTUIMakeTarget(EGTUITargetKind::PromptB), false, false);
	}
	EndEnter();
}

void FGTUIScreenKit::Choose()
{
	using namespace GTUI;
	if (S.Mode.bActive) { ModeSelect(); return; }   // ARCADE: the mode cards come first
	if (S.FreeFly.bGlobeActive) { FreeFlyGlobe(); return; }       // ARCADE Free Fly: the globe with the list of places (UI/GTUIScreensArcade.cpp)
	if (S.FreeFly.bAircraftActive) { AircraftSelect(); return; }  // ARCADE Free Fly: the aircraft select
	// Globe picker (Docs/GroundTruth/GLOBE_PICKER.md): the real Cesium globe is the picture; this draws the pins over it. Unlocked pins are the
	// ChooseCard targets (index = the aircraft's index in S.Aircraft, so keys, pointer and autopilot work as before); locked pins show a name and a lock.
	// 2026-11-29 (Jake): the mission list on the left has three columns (location, aircraft with a drawn icon, difficulty); the pins carry only the place name;
	// the selected aircraft's portrait and its stats sit bottom right, like a character-select screen.
	// [Gemini GEM-UI] Full-bleed left scrim eliminates 16:10 / 21:9 edge seams.
	P.FullBleedGradient(FVector2f(0.0f, 0.0f), FVector2f(820.0f, 1080.0f), WithAlpha(Night, 0.6f), WithAlpha(Night, 0.0f), false);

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
	// ARCADE: the locked ANTIPODE row shows its panel CLASSIFIED (Arcade/GTArcadeUnlocks.h): silhouette and stamp, name and bio redacted, the stats readable.
	const bool bClassifiedPanel = bCursorLocked && CursorPin && S.Unlock.CardIndex >= 0 && S.Unlock.CardIndex < static_cast<int>(S.Aircraft.size()) && GTArcade::ClassifiedView(CursorPin->AircraftName, S.Unlock.bUnlocked).bClassified;
	const FGTAircraftChoice& ClassifiedCard = S.Aircraft[static_cast<size_t>(bClassifiedPanel ? S.Unlock.CardIndex : SelIndex)];

	// The selected aircraft's card (bottom right) and its portrait above it; sizes first, because the pins keep clear of both.
	constexpr float CardW = 600.0f;
	const float CardX = kDesignWidth - kMargin - CardW;
	// The handling sentence wraps inside the card; a second line makes the card 28 px taller.
	const TArray<FString> HandlingLines = bCursorLocked ? TArray<FString>() : P.Wrap(U(Sel.HandlingText), EGTUIFont::Sans, 24.0f, CardW - 48.0f);
	const TArray<FString> BioLines = bCursorLocked ? TArray<FString>() : P.Wrap(U(std::string(GTArcade::BioFor(Sel.Name))), EGTUIFont::Sans, kMinTextPx, CardW - 48.0f);   // the aircraft's bio (Arcade/GTArcadeBios.h) under the handling line
	const float Extra = bCursorLocked ? 0.0f : 28.0f * static_cast<float>(FMath::Max(0, HandlingLines.Num() - 1)) + (BioLines.Num() > 0 ? 8.0f + 26.0f * static_cast<float>(BioLines.Num()) : 0.0f);
	// [Gemini GEM-UI] Raised unlocked card height (330 -> 352) for a clean 16 px gap between countdown bar and Fly pill.
	const float Ch = bClassifiedPanel ? 404.0f : (bCursorLocked ? 200.0f : 352.0f + Extra);
	const float CardY = kContentBottom - Ch;
	const float ImgX = CardX, ImgW = CardW, ImgY = 128.0f, ImgH = CardY - 14.0f - ImgY;

	// Mission list (left), three columns: location, aircraft (icon and name), difficulty. Thumbstick or arrows move the highlight; the globe turns to the row.
	constexpr float kStripX = kMargin, kStripY = 214.0f, kRowH = 58.0f, kStripW = 790.0f;
	constexpr float kColAircraftIcon = 494.0f, kColAircraftName = 524.0f;
	constexpr int32 kMaxRows = kChooseStripRows;
	const int32 Rows = FMath::Min<int32>(PinCount, kMaxRows);
	// The director keeps the scroll window between frames (it only moves when the cursor would leave it); the gallery has none and works it out here.
	const int32 FirstRow = S.Globe.StripFirst >= 0 ? FMath::Clamp(S.Globe.StripFirst, 0, FMath::Max(0, PinCount - kMaxRows))
		: GTGlobePicker::StripFirstRow(PinCount, FMath::Max(Cursor, 0), kMaxRows, 0);
	const float StripH = Rows * kRowH;
	Enter(1);
	// A dark backing behind the list and its headings: the bright cloud tops of the globe otherwise show through and wash out the right-hand columns (2026-11-29).
	P.RoundRect(FVector2f(kStripX - 14.0f, kStripY - 54.0f), FVector2f(kStripW + 28.0f, StripH + 72.0f), 10.0f, WithAlpha(Night, 0.66f), WithAlpha(White, 0.08f), 1.0f);
	P.Label(TEXT("Location"), FVector2f(kStripX + 46.0f, kStripY - 36.0f), Label);
	P.Label(TEXT("Aircraft"), FVector2f(kStripX + kColAircraftIcon - 18.0f, kStripY - 36.0f), Label);
	P.Label(TEXT("Difficulty"), FVector2f(kStripX + kStripW - 20.0f, kStripY - 36.0f), Label, EGTUIAlign::Right);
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
		// Column 1: the place (clamped so long names never hit Column 2's aircraft icon).
		// [Gemini GEM-UI] Truncate place label cleanly with ellipsis when wider than Column 1.
		FString PlaceStr = U(Pin.Label).ToUpper();
		const float MaxPlaceW = kColAircraftIcon - 18.0f - 46.0f - 14.0f;
		if (P.MeasureText(PlaceStr, EGTUIFont::Mono, kMinTextPx, 0.04f).X > MaxPlaceW)
		{
			while (PlaceStr.Len() > 1 && P.MeasureText(PlaceStr + TEXT("..."), EGTUIFont::Mono, kMinTextPx, 0.04f).X > MaxPlaceW)
			{
				PlaceStr.LeftChopInline(1);
			}
			PlaceStr = PlaceStr.TrimEnd() + TEXT("...");
		}
		P.Text(PlaceStr, EGTUIFont::Mono, kMinTextPx, FVector2f(Pos.X + 46.0f, Cy2 - 13.0f), Ink, EGTUIAlign::Left, 0.04f);
		// Column 2: the aircraft, with an icon of its kind (hexacopter, propeller wing, jet).
		const FRgba AirInk = Pin.bLocked ? WithAlpha(White, bCur ? 0.75f : 0.42f) : (bHot ? Amber : White);
		if (!Pin.AircraftName.empty())
		{
			GTUIDrawAircraftGlyph(P, AircraftGlyphOf(Pin.AircraftName), FVector2f(Pos.X + kColAircraftIcon, Cy2), 36.0f, AirInk);
			P.Text(U(Pin.AircraftName).ToUpper(), EGTUIFont::Mono, kMinTextPx, FVector2f(Pos.X + kColAircraftName, Cy2 - 13.0f), AirInk, EGTUIAlign::Left, 0.04f);
			// Column 3: how hard it is (by aircraft: multirotors easy, the propeller wing medium, the jet hard).
			const FRgba Hard = Hex(0xFF7A59);
			const FRgba DiffInk = (NameIs(Pin.AircraftName, "HALCYON") || NameIs(Pin.AircraftName, "ANTIPODE")) ? Hard : (NameIs(Pin.AircraftName, "PETREL") ? Yellow : Green);
			// ARCADE unlock: the locked jet's row says what opens it (two words, in the difficulty's own place) instead of how hard it is.
			P.Text(U((Pin.bLocked && GTArcade::IsUnlockAircraft(Pin.AircraftName)) ? GTArcade::kLockedRowHint : DifficultyOf(Pin.AircraftName)), EGTUIFont::Mono, kMinTextPx, FVector2f(Pos.X + kStripW - 20.0f, Cy2 - 13.0f),
				Pin.bLocked ? WithAlpha(DiffInk, bCur ? 0.7f : 0.4f) : DiffInk, EGTUIAlign::Right, 0.06f);
		}
		P.RegisterTarget(RowTarget, FVector2f(kStripX, Pos.Y), FVector2f(kStripW, kRowH - 6.0f));
	}
	if (PinCount > Rows)
	{
		P.Text(FString::Printf(TEXT("%d / %d"), Cursor + 1, PinCount), EGTUIFont::Mono, kMinTextPx, FVector2f(kStripX + kStripW, kStripY + StripH + 2.0f), Label, EGTUIAlign::Right, 0.06f);
	}

	// Pins. The picture is the real globe; a pin whose marker would sit under the list, the portrait, the card or a readout is not drawn (its row stands for it).
	// Labels are placed by GTGlobePicker::LayoutLabels so none covers another pin's marker or another label. A pin carries only the place name (Jake, 2026-11-29).
	GTGlobePicker::FLayoutConfig Lay;
	Lay.ScreenW = kDesignWidth;
	Lay.ScreenH = kDesignHeight;
	Lay.Blocked.push_back({kStripX - 12.0f, kStripY - 46.0f, kStripX + kStripW + 16.0f, kStripY + StripH + 44.0f});
	if (!bCursorLocked) { Lay.Blocked.push_back({ImgX - 12.0f, ImgY - 12.0f, ImgX + ImgW + 12.0f, ImgY + ImgH + 12.0f}); }
	Lay.Blocked.push_back({CardX - 12.0f, CardY - 40.0f, CardX + CardW + 12.0f, CardY + Ch + 12.0f});
	Lay.Blocked.push_back({kMargin - 12.0f, kContentBottom - 110.0f, kMargin + 480.0f, kContentBottom});   // the Choose pill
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
		M.LabelW = NameW + (Pin.bLocked ? 30.0f : 0.0f) + 24.0f;
		bool bHidden = !Pin.bVisible || GTArcade::IsShadowedPin(S.Globe.Pins, I, Cursor);   // ARCADE guest aircraft: two rows of one site share one marker (Arcade/GTArcadeGuest.h)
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
		const float Fade = Clamp01(Pin.Facing * 6.0f);   // fades out toward the limb
		const FString Name = U(Pin.Label).ToUpper();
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
				P.Text(GTArcade::IsUnlockAircraft(Pin.AircraftName) ? U(GTArcade::kLockedLineShort) : FString(TEXT("LOCKED")), EGTUIFont::Mono, kMinTextPx, FVector2f(Lx, Ly + 6.0f), WithAlpha(White, (bCur ? 0.6f : 0.38f) * Fade), Al, 0.06f);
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
			P.Text(Name, EGTUIFont::Mono, kMinTextPx, FVector2f(Lx + (bLabelLeft ? -10.0f : 10.0f), Ly - 12.0f), WithAlpha(Ink, Fade), Al, 0.04f);   // the place only
		}
		if (bSettled)
		{
			const float Hw = Pl.bShown ? NameW + 60.0f : 0.0f;
			const float Hx = bLabelLeft ? At.X - Hw - 8.0f : At.X - 30.0f;
			P.RegisterTarget(Target, FVector2f(Hx, At.Y - 34.0f), FVector2f(Hw + 38.0f, 72.0f));
		}
	}

	// The selected aircraft (bottom right): a portrait above, then its stats; for a locked row a short note instead.
	Enter(2);
	const float Cx = CardX, Cw = CardW, Cy = CardY;
	const float Ix = Cx + 24.0f;
	if (bClassifiedPanel) { ClassifiedImage(FVector2f(ImgX, ImgY), FVector2f(ImgW, ImgH), ClassifiedCard.Name); }
	else if (!bCursorLocked)
	{
		P.Glass(FVector2f(ImgX, ImgY), FVector2f(ImgW, ImgH));
		const FGTUILogo* Portrait = C.Logos.FindAircraftImage(U(Sel.Name).ToUpper());
		const FVector2f Mid(ImgX + 0.5f * ImgW, ImgY + 0.5f * ImgH);
		for (int32 K = 0; K < 6; ++K) { P.Dot(Mid, 250.0f - 36.0f * static_cast<float>(K), WithAlpha(Amber, 0.03f)); }   // a soft amber glow behind it
		if (Portrait) { P.ImageFitRect(Portrait->Brush.Get(), Portrait->Aspect, FVector2f(ImgX + 18.0f, ImgY + 18.0f), FVector2f(ImgW - 36.0f, ImgH - 36.0f), White); }
		else { GTUIDrawAircraftGlyph(P, AircraftGlyphOf(Sel.Name), Mid, 260.0f, WithAlpha(Amber, 0.9f)); }   // no portrait file: the icon, large
		P.Brackets(FVector2f(ImgX + 10.0f, ImgY + 10.0f), FVector2f(ImgW - 20.0f, ImgH - 20.0f), WithAlpha(Amber, 0.7f), 26.0f, 2.0f);
	}
	P.Glass(FVector2f(Cx, Cy), FVector2f(Cw, Ch));
	if (bClassifiedPanel) { ClassifiedPanel(FVector2f(Cx, Cy), Cw, ClassifiedCard, CursorPin->Label); }
	else if (bCursorLocked)
	{
		P.Text(U(CursorPin->Label).ToUpper(), EGTUIFont::Display, 44.0f, FVector2f(Ix, Cy + 14.0f), WithAlpha(White, 0.9f));
		P.Text(TEXT("LOCKED"), EGTUIFont::Mono, kMinTextPx, FVector2f(Ix, Cy + 66.0f), Label, EGTUIAlign::Left, 0.06f);
		if (GTArcade::IsUnlockAircraft(CursorPin->AircraftName))
		{
			// ARCADE: the session unlock's row says how it is earned (Arcade/GTArcadeUnlocks.h), where the other locked rows carry their note.
			P.Text(U(GTArcade::kLockedCardLine), EGTUIFont::Sans, 24.0f, FVector2f(Ix, Cy + 100.0f), Text);
			P.Text(U(GTArcade::kAceRuleLine), EGTUIFont::Mono, kMinTextPx, FVector2f(Ix, Cy + 140.0f), Label, EGTUIAlign::Left, 0.06f);
		}
		else { P.Text(TEXT("Not flyable yet. Pick another site."), EGTUIFont::Sans, 24.0f, FVector2f(Ix, Cy + 100.0f), Text); }
	}
	else
	{
		P.Text(U(Sel.Name).ToUpper(), EGTUIFont::Display, 50.0f, FVector2f(Ix, Cy + 14.0f), Amber);
		GTUIDrawAircraftGlyph(P, AircraftGlyphOf(Sel.Name), FVector2f(Cx + Cw - 50.0f, Cy + 44.0f), 52.0f, WithAlpha(Amber, 0.9f));
		if (S.Session.bVersus) { DrawVersusChips(FVector2f(Cx + Cw - 216.0f, Cy + 27.0f)); }   // ARCADE Versus Battle: both players fly this aircraft
		P.Text(U(Sel.ClassText).ToUpper(), EGTUIFont::Mono, kMinTextPx, FVector2f(Ix, Cy + 70.0f), Label, EGTUIAlign::Left, 0.06f);
		for (int32 L = 0; L < HandlingLines.Num(); ++L) { P.Text(HandlingLines[L], EGTUIFont::Sans, 24.0f, FVector2f(Ix, Cy + 102.0f + 28.0f * static_cast<float>(L)), Text); }
		for (int32 L = 0; L < BioLines.Num(); ++L) { P.Text(BioLines[L], EGTUIFont::Sans, kMinTextPx, FVector2f(Ix, Cy + 102.0f + 28.0f * static_cast<float>(HandlingLines.Num()) + 4.0f + 26.0f * static_cast<float>(L)), Label); }
		P.Label(TEXT("Agility"), FVector2f(Ix, Cy + 140.0f + Extra), Label, EGTUIAlign::Left, kMinTextPx);
		DrawBar(FVector2f(Ix + 124.0f, Cy + 144.0f + Extra), Sel.ControlBar, Amber, WithAlpha(White, 0.14f));
		P.Label(TEXT("Speed"), FVector2f(Ix, Cy + 168.0f + Extra), Label, EGTUIAlign::Left, kMinTextPx);
		DrawBar(FVector2f(Ix + 124.0f, Cy + 172.0f + Extra), Sel.SpeedBar, Amber, WithAlpha(White, 0.14f));
		if (S.ChooseStartSecondsRemaining >= 0.0)
		{
			// The timed start is always visible (Jake, 2026-11-28): text plus a bar that drains, and refills each time the visitor moves the list.
			const int32 Left = FMath::CeilToInt(static_cast<float>(S.ChooseStartSecondsRemaining));
			P.Text(GTUIJoin(TEXT("Starting "), U(Sel.Name)) + FString::Printf(TEXT(" in %d s"), Left), EGTUIFont::Mono, kMinTextPx, FVector2f(Ix, Cy + 204.0f + Extra), Amber, EGTUIAlign::Left, 0.04f);
			const float Frac = Clamp01(static_cast<float>(S.ChooseStartSecondsRemaining / FMath::Max(S.ChooseStartTotalSeconds, 0.001)));
			P.Rect(FVector2f(Ix, Cy + 236.0f + Extra), FVector2f(Cw - 48.0f, 10.0f), WithAlpha(White, 0.14f));
			P.Rect(FVector2f(Ix, Cy + 236.0f + Extra), FVector2f((Cw - 48.0f) * Frac, 10.0f), Amber);
		}
	}
	// [Gemini GEM-UI] 16 px gap below countdown bar (236..246) with room for 2-line dev pill inside 352 px card.
	const float PromptY = bCursorLocked ? (Cy + Ch - 20.0f - 64.0f) : (Cy + 262.0f + Extra);
	Enter(3);
	if (!bCursorLocked)
	{
		PromptPill(ActionPrompt("confirm"), TEXT("Fly ") + U(Sel.Name), FVector2f(Ix, PromptY), GTUIMakeTarget(EGTUITargetKind::PromptA), false, true);
	}
	FPrompt Choose = ActionPrompt("choose");
	Choose.KeyHint = "Up / down or click";
	const float ListFooterY = kContentBottom - 84.0f;
	const FVector2f ChooseSize = PromptPill(Choose, TEXT("Choose"), FVector2f(kMargin, ListFooterY), FGTUITarget(), false, false);
	PromptPill(ActionPrompt("back"), TEXT("Back"), FVector2f(kMargin + ChooseSize.X + 18.0f, ListFooterY), GTUIMakeTarget(EGTUITargetKind::PromptB), false, false);
	EndEnter();
}

// ---- ARCADE: the CLASSIFIED treatment of the locked ANTIPODE (Arcade/GTArcadeUnlocks.h ClassifiedView) --------------------------

/** Black bars where the words would be: one per word, as wide as that word would print. The real letters are never drawn. */
void FGTUIScreenKit::RedactBars(FVector2f Pos, const FString& Text, EGTUIFont Font, float Px, float Tracking, bool bBold, float BarHeight)
{
	using namespace GTUI;
	const std::string Plain(TCHAR_TO_UTF8(*Text));
	for (const GTArcade::FRedactRun& Run : GTArcade::RedactionRuns(Plain))
	{
		const FString Before = U(Plain.substr(0, static_cast<size_t>(Run.Start)));
		const FString Word = U(Plain.substr(static_cast<size_t>(Run.Start), static_cast<size_t>(Run.Length)));
		const float X0 = Run.Start == 0 ? 0.0f : P.MeasureText(Before + TEXT("."), Font, Px, Tracking).X - P.MeasureText(TEXT("."), Font, Px, Tracking).X;
		const float W = P.MeasureText(Word, Font, Px, Tracking).X;
		P.Rect(FVector2f(Pos.X + X0, Pos.Y), FVector2f(W, BarHeight), WithAlpha(Hex(0x000000), 0.96f));
	}
}

void FGTUIScreenKit::ClassifiedImage(FVector2f Pos, FVector2f Size, const std::string& AircraftName)
{
	using namespace GTUI;
	P.Glass(Pos, Size);
	const FVector2f Mid(Pos.X + 0.5f * Size.X, Pos.Y + 0.5f * Size.Y);
	for (int32 K = 0; K < 6; ++K) { P.Dot(Mid, 250.0f - 36.0f * static_cast<float>(K), WithAlpha(Red, 0.035f)); }   // a dull red glow instead of the amber one
	// The shape is a solid black blot with a soft halo: layered, widening, fainter copies stand in for a blur. It is the family icon, not the aircraft.
	for (int32 K = 4; K >= 1; --K) { GTUIDrawAircraftGlyph(P, AircraftGlyphOf(AircraftName), Mid, 260.0f + 22.0f * static_cast<float>(K), WithAlpha(Hex(0x000000), 0.12f)); }
	GTUIDrawAircraftGlyph(P, AircraftGlyphOf(AircraftName), Mid, 260.0f, Hex(0x000000));
	P.Brackets(FVector2f(Pos.X + 10.0f, Pos.Y + 10.0f), FVector2f(Size.X - 20.0f, Size.Y - 20.0f), WithAlpha(Red, 0.7f), 26.0f, 2.0f);
	// A slanted red band across the middle with the stamp on it.
	const float Rise = 46.0f, Half = 34.0f;
	const FVector2f TL(Pos.X + 8.0f, Mid.Y + Rise - Half), TR(Pos.X + Size.X - 8.0f, Mid.Y - Rise - Half), BR(Pos.X + Size.X - 8.0f, Mid.Y - Rise + Half), BL(Pos.X + 8.0f, Mid.Y + Rise + Half);
	P.FillTriangle(TL, TR, BR, WithAlpha(Red, 0.82f));
	P.FillTriangle(TL, BR, BL, WithAlpha(Red, 0.82f));
	TArray<FVector2f> Edge;
	Edge.Add(TL); Edge.Add(TR); Edge.Add(BR); Edge.Add(BL);
	P.Poly(Edge, White, 3.0f, true);
	P.Text(U(GTArcade::kClassifiedStamp), EGTUIFont::Display, 64.0f, FVector2f(Mid.X, Mid.Y - 38.0f), White, EGTUIAlign::Center, 0.12f, true);
}

void FGTUIScreenKit::ClassifiedPanel(FVector2f Pos, float Width, const FGTAircraftChoice& Card, const std::string& MissionLabel)
{
	using namespace GTUI;
	const float Ix = Pos.X + 24.0f, Cy = Pos.Y;
	// The name and the bio are bars; the real words are only measured for the bars' width, never drawn.
	RedactBars(FVector2f(Ix, Cy + 20.0f), U(Card.Name).ToUpper(), EGTUIFont::Display, 50.0f, 0.0f, false, 40.0f);
	RedactBars(FVector2f(Ix, Cy + 76.0f), U(Card.ClassText).ToUpper(), EGTUIFont::Mono, kMinTextPx, 0.06f, false, 18.0f);
	const TArray<FString> Bio = P.Wrap(U(std::string(GTArcade::BioFor(Card.Name))), EGTUIFont::Sans, kMinTextPx, Width - 48.0f);
	for (int32 L = 0; L < FMath::Min(Bio.Num(), 4); ++L) { RedactBars(FVector2f(Ix, Cy + 106.0f + 26.0f * static_cast<float>(L)), Bio[L], EGTUIFont::Sans, kMinTextPx, 0.0f, false, 18.0f); }
	// The stats stay readable.
	P.Label(TEXT("Agility"), FVector2f(Ix, Cy + 224.0f), Label, EGTUIAlign::Left, kMinTextPx);
	DrawBar(FVector2f(Ix + 124.0f, Cy + 228.0f), Card.ControlBar, Amber, WithAlpha(White, 0.14f));
	P.Label(TEXT("Speed"), FVector2f(Ix, Cy + 252.0f), Label, EGTUIAlign::Left, kMinTextPx);
	DrawBar(FVector2f(Ix + 124.0f, Cy + 256.0f), Card.SpeedBar, Amber, WithAlpha(White, 0.14f));
	// How to open it.
	const TArray<FString> Rule = P.Wrap(U(GTArcade::kLockedLineFull), EGTUIFont::Mono, kMinTextPx, Width - 48.0f);
	for (int32 L = 0; L < Rule.Num(); ++L) { P.Text(Rule[L], EGTUIFont::Mono, kMinTextPx, FVector2f(Ix, Cy + 290.0f + 26.0f * static_cast<float>(L)), L == 0 ? Amber : Label, EGTUIAlign::Left, 0.04f); }
	(void)MissionLabel;
}

// ---- 03 The drop -----------------------------------------------------------------------------------------------------------

void FGTUIScreenKit::Drop()
{
	using namespace GTUI;
	// [Gemini GEM-UI] Full-bleed scrims cover ultrawide/16:10 margins.
	P.FullBleedGradient(FVector2f(0.0f, 0.0f), FVector2f(1920.0f, 260.0f), WithAlpha(Night, 0.65f), WithAlpha(Night, 0.0f), true);
	P.FullBleedGradient(FVector2f(0.0f, 700.0f), FVector2f(1920.0f, 380.0f), WithAlpha(Night, 0.0f), WithAlpha(Night, 0.78f), true);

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
		// [Gemini GEM-UI] Raised slightly so Drop subtitle at y=882 sits cleanly above kContentBottom (910).
		P.Label(TEXT("Camera altitude"), FVector2f(58.0f, 700.0f));
		P.Text(U(FormatAltitude(AltM)).ToUpper(), EGTUIFont::Display, 150.0f, FVector2f(58.0f, 730.0f), Amber, EGTUIAlign::Left, 0.0f, true);
	}

	// Subtitle under the altitude, only the counters that have real numbers.
	const bool bTiles = S.TilesLoadedPeak > 0;
	const bool bVector = X.DropVectorFeatures > 0;
	if (bTiles || bVector)
	{
		Enter(2);
		FString Sub;
		// [Gemini GEM-UI] Accurate copy ("tiles in view") and y=882 above kContentBottom=910.
		if (bTiles) { Sub = U(FormatCount(S.TilesLoadedPeak)) + TEXT(" tiles in view"); }
		if (bVector) { Sub += (bTiles ? TEXT("  ") + U(kMiddleDot) + TEXT("  ") : FString()) + U(FormatCount(X.DropVectorFeatures)) + TEXT(" vector features"); }
		P.Text(Sub.ToUpper(), EGTUIFont::Mono, 28.0f, FVector2f(62.0f, 882.0f), Label, EGTUIAlign::Left, 0.06f);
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
	// [Gemini GEM-R2] Left-anchored 4-card illustrated Pre-Mission Briefing (X = 54..942) so the right half showcases the live Cesium globe cleanly.
	P.FullBleedGradient(FVector2f(0.0f, 0.0f), FVector2f(1180.0f, 1080.0f), WithAlpha(Night, 0.84f), WithAlpha(Night, 0.0f), false);
	P.FullBleedGradient(FVector2f(0.0f, 780.0f), FVector2f(1920.0f, 300.0f), WithAlpha(Night, 0.0f), WithAlpha(Night, 0.72f), true);

	constexpr float LeftX = kMargin;
	constexpr float PanelW = 888.0f;   // 54..942

	// Header at top-left (Y = 54..136): compact mission meta + title.
	Enter(0);
	{
		FString MetaLine = M.bValid ? U(M.AircraftName) : FString(TEXT("MISSION BRIEFING"));
		if (M.bValid && M.RouteLengthM > 1.0)
		{
			MetaLine += TEXT(" ") + U(kMiddleDot) + TEXT(" ") + U(FormatDistance(M.RouteLengthM));
		}
		if (M.bValid && M.ParSeconds > 0.0)
		{
			MetaLine += TEXT(" ") + U(kMiddleDot) + TEXT(" PAR ") + U(FormatPar(M.ParSeconds));
		}
		P.Label(MetaLine, FVector2f(LeftX, 54.0f), Amber);
		const FString TitleText = M.bValid ? U(VisitorMissionName(S)).ToUpper() : FString(TEXT("PRE-MISSION BRIEFING"));
		P.Text(TitleText, EGTUIFont::Display, 58.0f, FVector2f(LeftX, 80.0f), White, EGTUIAlign::Left, 0.0f, true);
	}

	// 4 Illustrated Cards in a clean 2x2 grid (Y = 154..650, each card 436 x 240, 16 px gap).
	Enter(1);
	{
		struct FBriefCardDef
		{
			const TCHAR* ImageKey;
			const TCHAR* Title;
			FString Sub;
		};
		const FString GatesSub = M.Gates.empty()
			? FString(TEXT("Chain rings for up to 3x streak"))
			: FString::Printf(TEXT("Thread all %d rings to build streak"), static_cast<int32>(M.Gates.size()));
		const FString ClockSub = M.ParSeconds > 0.0
			? TEXT("Target par ") + U(FormatPar(M.ParSeconds)) + TEXT(" for speed bonus")
			: FString(TEXT("Beat par time for speed bonus"));
		const FBriefCardDef Cards[4] = {
			{ TEXT("brief_gates"),   TEXT("FLY THROUGH THE GATES"),     GatesSub },
			{ TEXT("brief_terrain"), TEXT("AVOID THE TERRAIN"),         FString(TEXT("Stay clear of ridges & buildings")) },
			{ TEXT("brief_clock"),   TEXT("BEAT THE CLOCK"),            ClockSub },
			{ TEXT("brief_scan"),    TEXT("FINISH AT THE RELAY"),       FString(TEXT("Enter the 4-button code to scan")) }
		};

		constexpr float GridGap = 16.0f;
		constexpr float CardW = 436.0f;
		constexpr float CardH = 240.0f;
		constexpr float ImgH = 166.0f;
		constexpr float GridY = 154.0f;

		for (int32 Idx = 0; Idx < 4; ++Idx)
		{
			const int32 Col = Idx % 2;
			const int32 Row = Idx / 2;
			const float Cx = LeftX + static_cast<float>(Col) * (CardW + GridGap);
			const float Cy = GridY + static_cast<float>(Row) * (CardH + GridGap);

			P.RoundRect(FVector2f(Cx, Cy), FVector2f(CardW, CardH), kPanelRadius, WithAlpha(Night, 0.86f), GlassEdge, 1.5f);

			// Top 16:9 illustration (clipped cover-crop inside card top).
			const FVector2f ImgPos(Cx + 1.0f, Cy + 1.0f);
			const FVector2f ImgBox(CardW - 2.0f, ImgH);
			P.ClipBegin(ImgPos, ImgBox);
			if (const FGTUILogo* CardArt = C.Logos.FindBriefCard(FString(Cards[Idx].ImageKey)))
			{
				const float DrawW = ImgBox.X;
				const float DrawH = DrawW / FMath::Max(CardArt->Aspect, 0.1f);
				const float DrawY = ImgPos.Y + 0.5f * (ImgBox.Y - DrawH);
				P.Image(CardArt->Brush.Get(), FVector2f(ImgPos.X, DrawY), FVector2f(DrawW, DrawH), White);
			}
			else
			{
				P.Gradient(ImgPos, ImgBox, Hex(0x132233), Hex(0x0A121C), true);
			}
			// Subtle dark fade at bottom of illustration into caption strip.
			P.Gradient(FVector2f(ImgPos.X, ImgPos.Y + ImgBox.Y - 36.0f), FVector2f(ImgBox.X, 36.0f), WithAlpha(Night, 0.0f), WithAlpha(Night, 0.85f), true);
			P.ClipEnd();

			// Dark caption strip below illustration.
			const float StripY = Cy + ImgH;
			const FVector2f BadgeCenter(Cx + 28.0f, StripY + 37.0f);
			P.Dot(BadgeCenter, 15.0f, Amber);
			P.Text(FString::FromInt(Idx + 1), EGTUIFont::Mono, kMinTextPx, BadgeCenter + FVector2f(0.0f, -13.0f), Night, EGTUIAlign::Center);
			P.Text(Cards[Idx].Title, EGTUIFont::Mono, kMinTextPx, FVector2f(Cx + 52.0f, StripY + 12.0f), White, EGTUIAlign::Left, 0.03f);
			P.Text(Cards[Idx].Sub, EGTUIFont::Sans, kMinTextPx, FVector2f(Cx + 52.0f, StripY + 40.0f), Label, EGTUIAlign::Left);

			P.RoundRect(FVector2f(Cx, Cy), FVector2f(CardW, CardH), kPanelRadius, WithAlpha(Night, 0.0f), GlassEdge, 1.5f);
		}
	}

	Enter(2);
	if (M.bValid)
	{
		const TCHAR* Finish = M.CheckpointsTotal > 0
			? TEXT("Clear each checkpoint in order, then enter the relay ring before time runs out.")
			: TEXT("Fly into the relay ring before time runs out to finish.");
		P.Text(Finish, EGTUIFont::Sans, kMinTextPx, FVector2f(LeftX, 664.0f), White);
		P.Text(TEXT("Keep gate points even if you don't finish. Reach the relay for finish bonuses."), EGTUIFont::Sans, kMinTextPx, FVector2f(LeftX, 692.0f), Label);
	}

	Enter(3);
	{
		constexpr float PillY = 733.0f;
		const FVector2f StartSz = PromptPill(ActionPrompt("confirm"), TEXT("Start flight"), FVector2f(LeftX, PillY), GTUIMakeTarget(EGTUITargetKind::PromptA), true, true);

		FPrompt BackPr = ActionPrompt("back");
		BackPr.KeyGlyph = "BKSP";
		BackPr.KeyHint = "Backspace or Esc";
		const FVector2f BackSz = PromptPill(BackPr, TEXT("Back to missions"), FVector2f(LeftX + StartSz.X + 18.0f, PillY), GTUIMakeTarget(EGTUITargetKind::PromptB), false, false);

		if (GTUI::CabinetPrompts() && !IsMultirotor(ResolveAircraft(S)))
		{
			const TCHAR* Direction = GTArcade::PullBackClimbs(0) ? TEXT("PULL BACK (DOWN) TO CLIMB") : TEXT("PUSH FORWARD (UP) TO CLIMB");
			const FVector2f PitchSz = PromptPill(ActionPrompt("lens"), TEXT("Flip pitch"), FVector2f(LeftX, PillY + 84.0f), GTUIMakeTarget(EGTUITargetKind::PromptX), false, false);
			P.Label(Direction, FVector2f(LeftX + PitchSz.X + 18.0f, PillY + 106.0f), Amber);
		}
		if (M.AutoLaunchSecondsRemaining > 0.0)
		{
			const int32 SecLeft = FMath::Max(1, FMath::CeilToInt(static_cast<float>(M.AutoLaunchSecondsRemaining)));
			P.Text(FString::Printf(TEXT("AUTO-START IN %d S"), SecLeft), EGTUIFont::Mono, kMinTextPx, FVector2f(LeftX + StartSz.X + 18.0f + BackSz.X + 28.0f, PillY + 22.0f), Label, EGTUIAlign::Left, 0.05f);
		}
		if (M.bShowDifficulty)
		{
			// ARCADE difficulty (Arcade/GTArcadeDifficulty.h): three round lamps, 1 / 2 / 3 lit for Easy / Normal / Hard, the stick left and right moves them. The word stays small under the lamps.
			const int32 Lit = FMath::Clamp(M.DifficultyLevel, 0, 2) + 1;
			const float Right = LeftX + PanelW;
			constexpr float Step = 46.0f;
			const float CY = 90.0f;
			P.Text(TEXT("<"), EGTUIFont::Display, 40.0f, FVector2f(Right - 22.0f - 2.0f * Step - 36.0f, CY - 22.0f), Amber, EGTUIAlign::Center, 0.0f, true);
			P.Text(TEXT(">"), EGTUIFont::Display, 40.0f, FVector2f(Right - 22.0f + 36.0f, CY - 22.0f), Amber, EGTUIAlign::Center, 0.0f, true);
			for (int32 I = 0; I < 3; ++I)
			{
				const FVector2f C0(Right - (2 - I) * Step - 22.0f, CY);
				if (I < Lit) { P.Dot(C0, 15.0f, Amber); } else { P.Circle(C0, 15.0f, Mute, 3.0f); }
			}
			const char* Word = GTArcade::Label(GTArcade::DifficultyFromIndex(M.DifficultyLevel));
			P.Label(U(Word), FVector2f(Right - 22.0f - Step, CY + 30.0f), Label, EGTUIAlign::Center);
		}
	}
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
	// [Gemini GEM-UI] Let gt.UI.GlassBlurInFly disable expensive Slate blur passes during flight while keeping frosted glass on menus.
	const EGTFlowState CurState = Context.Snapshot.State;
	Painter.SetInFly(CurState == EGTFlowState::Fly || CurState == EGTFlowState::Launch || CurState == EGTFlowState::Acquire);
	Kit.Backdrop();
	// While the world loads and the loading screen is fully up, the state's own screen is not drawn at all (no prompt, no hit target: nothing
	// to press until the picture is ready). During the fade-out it is drawn underneath, so the loading screen dissolves into it.
	// [Gemini GEM-UI] Also keep the underlying screen painted during the 0.30 s fade-in so Choose does not snap off for 1 frame.
	const FGTLoadingState& Loading = Context.Snapshot.Loading;
	const float LoadFadeIn = Loading.bLaunch ? 1.0f : GTUI::SmoothStep(GTUI::Clamp01(static_cast<float>(Loading.ElapsedSeconds) / 0.30f));
	const bool bCovered = Loading.bActive && Loading.RevealSeconds < 0.0 && LoadFadeIn >= 0.99f;
	if (!bCovered)
	{
		switch (Context.Snapshot.State)
		{
		case EGTFlowState::Wall: Kit.Wall(); break;
		case EGTFlowState::Choose: Kit.Choose(); break;
		case EGTFlowState::Drop: Kit.Drop(); break;
		case EGTFlowState::Brief: Kit.Brief(); break;
		case EGTFlowState::Launch: Kit.Launch(); Kit.DrawVersusLaunchCaption(); break;   // the tags after the countdown ring, so "P2 21 M" is not covered by it
		case EGTFlowState::Fly: Kit.Fly(); break;
		case EGTFlowState::Acquire: Kit.Acquire(); break;
		case EGTFlowState::Scan: Kit.Scan(); break;
		case EGTFlowState::Debrief: Kit.Debrief(); break;
		case EGTFlowState::Recap: Kit.Recap(); break;
		}
		if (Context.Snapshot.State == EGTFlowState::Debrief || Context.Snapshot.State == EGTFlowState::Recap) { Kit.PostMissionCountdown(); }
		if (Context.Snapshot.bAttractDemo)
		{
			using namespace GTUI;
			Painter.ClearGroup();
			Painter.RegisterTarget(GTUIMakeTarget(EGTUITargetKind::WallStart), FVector2f(0.0f, 0.0f), FVector2f(kDesignWidth, kDesignHeight));
			// A clear, solid button (no countdown or timer anywhere): the whole screen is the click target and any pad, key or stick input also ends the demo.
			// The unattended demo can start a session or return to the title without starting one.
			const FString Prompt = GTUI::CabinetPrompts() ? FString(TEXT("BUTTON 1: START     BUTTON 2: BACK")) : FString(TEXT("PRESS CONFIRM TO START"));
			GTArcade::DrawPressStart(Painter, Prompt, EGTUIFont::Mono, Context.Anim.TimeSeconds, FVector2f(0.5f * kDesignWidth, kContentBottom - 106.0f), true, 40.0f);
		}
	}
	Kit.Loading();
	// ARCADE ghost intro: nothing but the SCORE TO BEAT line is on screen (no credit line, no settings chip).
	if (!(Context.Snapshot.State == EGTFlowState::Launch && Context.Snapshot.Launch.bIntro))
	{
		Kit.Footer();
		Kit.DevHints();
		Kit.VersionTag();
	}
	Kit.GalleryTag();
	Kit.SettingsMenu();
	if (Context.Snapshot.bQuitConfirmOpen)
	{
		// [Gemini GEM-30] Centered Esc quit confirmation modal over a full-bleed backdrop scrim.
		using namespace GTUI;
		Painter.ClearGroup();
		Painter.FullBleed(WithAlpha(Night, 0.72f));
		Painter.RegisterTarget(GTUIMakeTarget(EGTUITargetKind::QuitCancel), FVector2f(0.0f, 0.0f), FVector2f(kDesignWidth, kDesignHeight));
		constexpr float BoxW = 580.0f, BoxH = 260.0f;
		const float BoxX = 0.5f * (kDesignWidth - BoxW);
		const float BoxY = 0.5f * (kDesignHeight - BoxH);
		Painter.RoundRect(FVector2f(BoxX, BoxY), FVector2f(BoxW, BoxH), kPanelRadius, WithAlpha(Night, 0.94f), WithAlpha(Amber, 0.85f), 2.0f);
		Painter.Text(TEXT("QUIT TERRAIN RUN?"), EGTUIFont::Display, 46.0f, FVector2f(BoxX + 0.5f * BoxW, BoxY + 34.0f), White, EGTUIAlign::Center, 0.04f);
		Painter.Text(TEXT("Press Enter / A to quit, or Esc / B to stay."), EGTUIFont::Sans, 24.0f, FVector2f(BoxX + 0.5f * BoxW, BoxY + 104.0f), Label, EGTUIAlign::Center);
		constexpr float BtnW = 220.0f, BtnH = 60.0f, BtnGap = 24.0f;
		const float BtnY = BoxY + BoxH - BtnH - 34.0f;
		const float QuitX = BoxX + 0.5f * BoxW - BtnW - 0.5f * BtnGap;
		const float CancelX = BoxX + 0.5f * BoxW + 0.5f * BtnGap;
		const FGTUITarget QuitT = GTUIMakeTarget(EGTUITargetKind::QuitConfirm);
		const FGTUITarget CancelT = GTUIMakeTarget(EGTUITargetKind::QuitCancel);
		const bool bQuitHov = Context.Hovered.Same(QuitT);
		const bool bCancelHov = Context.Hovered.Same(CancelT);
		Painter.RegisterTarget(QuitT, FVector2f(QuitX, BtnY), FVector2f(BtnW, BtnH));
		Painter.RoundRect(FVector2f(QuitX, BtnY), FVector2f(BtnW, BtnH), 10.0f, bQuitHov ? Amber : WithAlpha(Amber, 0.85f), White, bQuitHov ? 2.5f : 1.0f);
		Painter.Text(TEXT("QUIT"), EGTUIFont::Mono, 24.0f, FVector2f(QuitX + 0.5f * BtnW, BtnY + 17.0f), Night, EGTUIAlign::Center, 0.08f);
		Painter.RegisterTarget(CancelT, FVector2f(CancelX, BtnY), FVector2f(BtnW, BtnH));
		Painter.RoundRect(FVector2f(CancelX, BtnY), FVector2f(BtnW, BtnH), 10.0f, WithAlpha(Night, 0.88f), bCancelHov ? Amber : GlassEdge, bCancelHov ? 2.5f : 1.5f);
		Painter.Text(TEXT("CANCEL"), EGTUIFont::Mono, 24.0f, FVector2f(CancelX + 0.5f * BtnW, BtnY + 17.0f), White, EGTUIAlign::Center, 0.08f);
	}
	Kit.Cursor();
}
