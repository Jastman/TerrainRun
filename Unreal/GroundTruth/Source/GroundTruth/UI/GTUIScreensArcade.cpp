#include "UI/GTUIScreens.h"

#include "UI/GTUIScreenKit.h"
#include "Arcade/GTArcadeBios.h"
#include "Arcade/GTArcadeFreeFly.h"
#include "Arcade/GTArcadeVersus.h"
#include "Arcade/GTArcadeCeiling.h"
#include "Arcade/GTArcadeMach.h"
#include "Arcade/GTArcadeLocations.h"
#include "Arcade/GTArcadeUnlocks.h"
#include "Flight/GTAircraft.h"

// TERRAIN RUN ARCADE, the Free Fly screens (Jake, 2026-12-07: "Free Fly > whole Cesium globe, user spins trackball to choose from a list of pre-set locations > then aircraft selection
// screen (which looks like a character selection menu from an arcade fighting game. each aircraft is sitting in a hangar or on the tarmac, its stats showing on the right hand side)").
//
//   FreeFlyGlobe()    SELECT LOCATION: the real Cesium globe is the picture (the director turns it, Flow/GTFlowDirectorFreeFly.cpp); this draws the list of places, their pins, the
//                     aim brackets in the middle of the view and the highlighted place's name.
//   AircraftSelect()  SELECT AIRCRAFT: the highlighted aircraft's hangar picture fills the screen, its stats panel is on the right, the roster is a row of tiles along the bottom.
//   FreeFlyHud()      the flight: altitude and speed, how to leave, and the countdown when the cabinet is about to return to the Wall by itself. No clock, score, gates or relay.
//   DrawVersusChips() the 1P and 2P tags on the mission list's aircraft card in Versus Battle (both players fly the mission's aircraft).
//
// Rules these screens keep (Jake, 2026-12-07): the layout is FIXED, nothing changes size or moves when the highlight moves (the highlight is colour, border, glow and dimming only);
// as little text as the screen can carry; every word is large enough for a cabinet monitor at arm's length; the title sits in the middle of the frame (4:3 safe).
// Both menus are STAGES of the Choose state, so the kit's entrance animation (which restarts on a state change) is not used here: they fade in from the stage's own clock.
//
// THE HANGAR PICTURES (Content/GroundTruthData/UI/Hangar/<art key>.jpg and <art key>_locked.jpg, 16:9; Tools/hangar_art renders them): the aircraft stands in the LEFT TWO THIRDS of the
// frame, inside x 0.03..0.78 and y 0.26..0.70 of the picture, centred near (0.42, 0.50). The stats panel covers the right edge, the tiles the bottom quarter, the title the top
// eighth. A roster tile shows the same picture cropped around that centre (GTFFUICrop* below). A row with no picture draws the aircraft's line icon instead.
//
// TWO PLAYERS LATER: the cursor frame, its tag and the stats panel take a player number (GTFFUIPlayerColour). A second pick is a second cursor on the same tile row and a second
// panel (mirrored to the left edge, x = kMargin); nothing else in the layout has to move.

namespace
{
	// The part of a hangar picture a roster tile shows: its centre in the picture (0..1) and its width as a fraction of the picture's width.
	constexpr float GTFFUICropCentreX = 0.42f;
	constexpr float GTFFUICropCentreY = 0.50f;
	constexpr float GTFFUICropWidth = 0.74f;

	/** Player colours: the cursor frame, the tag and the edge of the stats panel. Player 1 is amber (the game's colour for "you"), player 2 the coral of the Versus card. */
	GTUI::FRgba GTFFUIPlayerColour(int32 Player) { return Player == 0 ? GTUI::Amber : GTUI::Hex(0xFF7A59); }

	GTUI::FRgba GTFFUIMix(const GTUI::FRgba& From, const GTUI::FRgba& To, float T)
	{
		const float K = GTUI::Clamp01(T);
		return GTUI::FRgba{From.R + (To.R - From.R) * K, From.G + (To.G - From.G) * K, From.B + (To.B - From.B) * K, From.A + (To.A - From.A) * K};
	}

	/** The title of an arcade menu, in the manner of SELECT MODE (GTUIScreens.cpp, ModeSelect): white capitals with a soft cyan glow, top centre. */
	void GTFFUIDrawTitle(FGTUIPainter& P, const FString& Title)
	{
		using namespace GTUI;
		const FVector2f TitlePos(0.5f * kDesignWidth, 44.0f);
		const float Glow = 3.0f;
		for (const FVector2f& Off : {FVector2f(-Glow, 0.0f), FVector2f(Glow, 0.0f), FVector2f(0.0f, -Glow), FVector2f(0.0f, Glow)})
		{
			P.Text(Title, EGTUIFont::Display, 96.0f, TitlePos + Off, WithAlpha(Cyan, 0.28f), EGTUIAlign::Center, 0.02f);
		}
		P.Text(Title, EGTUIFont::Display, 96.0f, TitlePos, White, EGTUIAlign::Center, 0.02f, true);
	}

	/** A padlock, Size design pixels tall, centred on Centre. */
	void GTFFUIDrawPadlock(FGTUIPainter& P, FVector2f Centre, float Size, const GTUI::FRgba& Ink)
	{
		const float BodyW = 0.74f * Size, BodyH = 0.52f * Size;
		const FVector2f BodyPos(Centre.X - 0.5f * BodyW, Centre.Y - 0.02f * Size);
		P.RoundRect(BodyPos, FVector2f(BodyW, BodyH), 0.12f * Size, Ink, Ink, 0.0f);
		const float Radius = 0.23f * Size;
		const FVector2f ArcMid(Centre.X, BodyPos.Y - 0.10f * Size);
		TArray<FVector2f> Shackle;
		Shackle.Add(FVector2f(ArcMid.X - Radius, BodyPos.Y + 2.0f));
		for (int32 I = 0; I <= 12; ++I)
		{
			const float Angle = UE_PI + UE_PI * static_cast<float>(I) / 12.0f;   // from the left leg over the top to the right leg
			Shackle.Add(ArcMid + FVector2f(FMath::Cos(Angle), FMath::Sin(Angle)) * Radius);
		}
		Shackle.Add(FVector2f(ArcMid.X + Radius, BodyPos.Y + 2.0f));
		P.Poly(Shackle, Ink, FMath::Max(2.0f, 0.12f * Size), false);
	}

	/** The trackball, seen from above, for the glyph disc of a prompt pill (40 design pixels across): the ball in its ring, with a highlight. */
	void GTFFUIDrawBallIcon(FGTUIPainter& P, FVector2f Centre, const GTUI::FRgba& Ink, const GTUI::FRgba& Shine)
	{
		P.Circle(Centre, 14.5f, Ink, 2.5f, 28);
		P.Dot(Centre, 9.5f, Ink);
		P.Dot(Centre + FVector2f(-3.2f, -3.6f), 2.6f, Shine);
	}

	/** The hangar picture of a roster row: <art key>, or <art key>_locked for a locked row. bOutDarken: the row is locked but has no locked picture, so the caller draws the normal one
	 *  nearly black. Null: no picture at all (the caller draws the aircraft's line icon). */
	const FGTUILogo* GTFFUIHangarArt(const FGTUILogos& Logos, const GTArcade::FRosterEntry& Entry, bool bLocked, bool& bOutDarken)
	{
		bOutDarken = false;
		const FString Key = FString(UTF8_TO_TCHAR(Entry.ArtKey)).ToLower();
		if (bLocked)
		{
			if (const FGTUILogo* Locked = Logos.FindHangarArt(Key + TEXT("_locked"))) { return Locked; }
			bOutDarken = true;
		}
		return Logos.FindHangarArt(Key);
	}

	/** The largest size from StartPx down to MinPx at which Value is no wider than MaxWidth (text that must stay on one line of a fixed panel). */
	float GTFFUIFitPx(const FGTUIPainter& P, const FString& Value, EGTUIFont Slot, float StartPx, float MinPx, float MaxWidth, float Tracking)
	{
		float Px = StartPx;
		while (Px > MinPx && P.MeasureText(Value, Slot, Px, Tracking).X > MaxWidth) { Px -= 1.0f; }
		return Px;
	}
}

// ---- Free Fly, stage 1: SELECT LOCATION -----------------------------------------------------------------------------------------

void FGTUIScreenKit::FreeFlyGlobe()
{
	using namespace GTUI;
	const FGTFreeFlyState& F = S.FreeFly;
	const int32 Count = FMath::Clamp(F.LocationCount, 0, FMath::Min<int32>(GTArcade::kLocationCount, kGTMaxFreeFlyPins));
	if (Count <= 0) { return; }
	const int32 Sel = FMath::Clamp(F.LocationIndex, 0, Count - 1);
	const float In = SmoothStep(Clamp01(static_cast<float>(F.StageSeconds) / 0.25f));
	const FVector2f Centre(0.5f * kDesignWidth, 0.5f * kDesignHeight);
	constexpr float kListX = kMargin, kListY = 176.0f, kListW = 372.0f, kRowPitch = 44.0f, kRowH = 40.0f;
	constexpr float kNameY = 730.0f;

	// The globe is the picture: light scrims only, under the list (left), the title (top) and the name and prompts (bottom).
	P.ClearGroup();
	P.FullBleedGradient(FVector2f(0.0f, 0.0f), FVector2f(760.0f, 1080.0f), WithAlpha(Night, 0.66f * In), WithAlpha(Night, 0.0f), false);
	P.FullBleedGradient(FVector2f(0.0f, 0.0f), FVector2f(1920.0f, 250.0f), WithAlpha(Night, 0.62f * In), WithAlpha(Night, 0.0f), true);
	P.FullBleedGradient(FVector2f(0.0f, 640.0f), FVector2f(1920.0f, 440.0f), WithAlpha(Night, 0.0f), WithAlpha(Night, 0.82f * In), true);

	// The pins, where the camera that renders the globe puts each place this frame (the director fills them). No labels on the globe: the list and the name below say which is which.
	// A pin whose marker would sit under the list, the title or the name is left out; the highlighted one is always drawn, last.
	P.SetGroup(In, 0.0f);
	FVector2f SelAt = Centre;
	bool bSelShown = false;
	for (int32 I = 0; I < Count; ++I)
	{
		if (!F.bPinVisible[I]) { continue; }
		const FVector2f At(F.PinX[I] * kDesignWidth, F.PinY[I] * kDesignHeight);
		if (I == Sel) { SelAt = At; bSelShown = true; continue; }
		if (At.X < kListX + kListW + 40.0f || At.Y < 170.0f || At.Y > kNameY - 20.0f) { continue; }
		const float Fade = Clamp01(F.PinFacing[I] * 6.0f);   // fades out toward the limb
		P.Dot(At, 6.0f, WithAlpha(White, 0.9f * Fade));
		P.Circle(At, 12.0f, WithAlpha(White, 0.55f * Fade), 2.0f, 32);
	}
	// The aim brackets: the middle of the view, where the ball is pointing. The place nearest to them is the highlighted one; they turn amber when the globe has settled on it.
	const bool bSettled = bSelShown && !F.bBallSpinning && (SelAt - Centre).Size() < 48.0f;
	P.Brackets(Centre - FVector2f(78.0f, 78.0f), FVector2f(156.0f, 156.0f), bSettled ? WithAlpha(Amber, 0.85f) : WithAlpha(White, 0.42f), 30.0f, 3.0f);
	if (bSelShown)
	{
		const float Fade = FMath::Max(0.35f, Clamp01(F.PinFacing[Sel] * 6.0f));
		P.Dot(SelAt, 9.0f, WithAlpha(Amber, Fade));
		P.Circle(SelAt, 17.0f, WithAlpha(Amber, 0.9f * Fade), 3.0f);
		P.Circle(SelAt, 26.0f, WithAlpha(Amber, 0.45f * Fade), 2.0f);
		for (int32 K = 0; K < 2; ++K)   // two rings growing outward and fading, half a cycle apart (as the mission list's highlighted pin)
		{
			const float T = FMath::Fmod(A.TimeSeconds / 1.8f + 0.5f * static_cast<float>(K), 1.0f);
			P.Circle(SelAt, 16.0f + 46.0f * T, WithAlpha(Amber, 0.75f * (1.0f - T) * Fade), 3.0f);
		}
	}

	// The list (left): every place, one fixed row each. The highlight is the row's colour and edge; nothing moves. Not pointer targets: this stage has no pointer (the mouse is the ball).
	P.SetGroup(In, (1.0f - In) * 14.0f);
	P.RoundRect(FVector2f(kListX - 14.0f, kListY - 14.0f), FVector2f(kListW + 28.0f, static_cast<float>(Count) * kRowPitch - (kRowPitch - kRowH) + 28.0f), 10.0f, WithAlpha(Night, 0.66f), WithAlpha(White, 0.08f), 1.0f);
	for (int32 R = 0; R < Count; ++R)
	{
		const bool bCur = R == Sel;
		const FVector2f Pos(kListX, kListY + static_cast<float>(R) * kRowPitch);
		const FRgba Ink = bCur ? Amber : White;
		P.RoundRect(Pos, FVector2f(kListW, kRowH), 6.0f, WithAlpha(bCur ? Amber : Night, bCur ? 0.18f : 0.5f), bCur ? WithAlpha(Amber, 0.95f) : WithAlpha(White, 0.14f), bCur ? 2.0f : 1.0f);
		P.Dot(FVector2f(Pos.X + 22.0f, Pos.Y + 0.5f * kRowH), 6.0f, Ink);
		P.Text(U(GTArcade::Location(R).Name).ToUpper(), EGTUIFont::Mono, 28.0f, FVector2f(Pos.X + 44.0f, Pos.Y + 0.5f * kRowH - 17.0f), Ink, EGTUIAlign::Left, 0.04f);
	}

	GTFFUIDrawTitle(P, TEXT("SELECT LOCATION"));

	// The highlighted place, large, under the globe's middle: one size and one position for every name.
	P.Text(U(GTArcade::Location(Sel).Name).ToUpper(), EGTUIFont::Display, 88.0f, FVector2f(Centre.X, kNameY), Amber, EGTUIAlign::Center, 0.02f, true);

	// Spin (the ball; the stick and the arrow keys step through the list as well), select (any button), back. No pointer targets here.
	{
		const FPrompt GoPr = ActionPrompt("confirm");
		FPrompt BackPr = ActionPrompt("back");
		BackPr.KeyGlyph = "BKSP";
		BackPr.KeyHint = "Backspace or Esc";
		auto Faces = [&](const FPrompt& Pr, FString& OutGlyph, FString& OutSecond)
		{
			std::string G, Sc;
			PromptFaces(Pr, X.bKeyboardActive, G, Sc);
			OutGlyph = U(G);
			OutSecond = U(KioskSecondLine(Sc, X.bKeyboardActive, X.bHideSecondaryHints));
		};
		const FString SpinLab = TEXT("Spin"), GoLab = TEXT("Select"), BackLab = TEXT("Back");
		const FString SpinSecond = U(KioskSecondLine(CabinetPrompts() ? "Stick" : (X.bKeyboardActive ? "Mouse or arrows" : "Trackball or stick"), X.bKeyboardActive, X.bHideSecondaryHints));
		FString GoGlyph, GoSecond, BackGlyph, BackSecond;
		Faces(GoPr, GoGlyph, GoSecond);
		Faces(BackPr, BackGlyph, BackSecond);
		const FVector2f SpinSize = P.MeasurePrompt(FString(), SpinLab, SpinSecond);
		const float GoW = P.MeasurePrompt(GoGlyph, GoLab, GoSecond).X;
		const float BackW = P.MeasurePrompt(BackGlyph, BackLab, BackSecond).X;
		const float Gap = 28.0f;
		const float X0 = 0.5f * (kDesignWidth - (SpinSize.X + Gap + GoW + Gap + BackW));
		const float PillY = kContentBottom - 74.0f;
		FGTUIPromptOpts SpinOpts;
		SpinOpts.SecondLine = SpinSecond;
		P.Prompt(FString(), SpinLab, FVector2f(X0, PillY), SpinOpts);   // an empty glyph disc; the ball is drawn on it
		GTFFUIDrawBallIcon(P, FVector2f(X0 + 9.0f + 20.0f, PillY + 0.5f * SpinSize.Y), Hex(0x10161C), Amber);
		PromptPill(GoPr, GoLab, FVector2f(X0 + SpinSize.X + Gap, PillY), FGTUITarget(), false, true);
		PromptPill(BackPr, BackLab, FVector2f(X0 + SpinSize.X + Gap + GoW + Gap, PillY), FGTUITarget(), false, false);
	}
	P.ClearGroup();
}

// ---- Free Fly, stage 2: SELECT AIRCRAFT -----------------------------------------------------------------------------------------

void FGTUIScreenKit::AircraftSelect()
{
	using namespace GTUI;
	const FGTFreeFlyState& F = S.FreeFly;
	const int32 Count = FMath::Clamp(F.RosterCount, 0, FMath::Min<int32>(GTArcade::RosterCount(), kGTMaxRosterTiles));
	if (Count <= 0) { return; }
	const int32 Sel = FMath::Clamp(F.RosterIndex, 0, Count - 1);
	const float In = SmoothStep(Clamp01(static_cast<float>(F.StageSeconds) / 0.25f));
	const float Shake = (F.bRosterLocked[Sel] && F.LockedShakeAgeSeconds >= 0.0)
		? FMath::Sin(static_cast<float>(F.LockedShakeAgeSeconds) * 70.0f) * 9.0f * (1.0f - static_cast<float>(F.LockedShakeAgeSeconds) / 0.5f) : 0.0f;

	// The stage: the highlighted aircraft's hangar picture over the whole canvas. Moving the cursor cross-fades to the next one (each row's eased focus is its weight).
	P.ClearGroup();
	P.FullBleed(WithAlpha(Night, In));
	auto DrawStage = [&](int32 Index, float Alpha)
	{
		const GTArcade::FRosterEntry& Entry = GTArcade::RosterEntry(Index);
		const bool bLocked = F.bRosterLocked[Index];
		const bool bClassified = GTArcade::ClassifiedView(GTGetAircraftSpec(Entry.Id).Name, !bLocked).bClassified;   // the stage too: no picture of the locked ANTIPODE
		bool bDarken = false;
		if (const FGTUILogo* Art = bClassified ? nullptr : GTFFUIHangarArt(C.Logos, Entry, bLocked, bDarken))
		{
			// Drawn on the design canvas (not the window), so the picture and the panels over it stay in register on a screen that is not 16:9.
			const float DrawW = FMath::Max(kDesignWidth, kDesignHeight * Art->Aspect);
			const FVector2f DrawSize(DrawW, DrawW / Art->Aspect);
			P.ClipBegin(FVector2f(0.0f, 0.0f), FVector2f(kDesignWidth, kDesignHeight));
			P.Image(Art->Brush.Get(), 0.5f * (FVector2f(kDesignWidth, kDesignHeight) - DrawSize), DrawSize, WithAlpha(bDarken ? Hex(0x1A2026) : White, Alpha));
			P.ClipEnd();
			return;
		}
		// No picture file: a plain dark bay, a floor line and the aircraft's line icon, large, where the picture would have it.
		P.Gradient(FVector2f(0.0f, 0.0f), FVector2f(kDesignWidth, 700.0f), WithAlpha(Hex(0x0B1624), Alpha), WithAlpha(Hex(0x101C2A), Alpha), true);
		P.Gradient(FVector2f(0.0f, 700.0f), FVector2f(kDesignWidth, 380.0f), WithAlpha(Hex(0x0C141D), Alpha), WithAlpha(Night, Alpha), true);
		P.Rect(FVector2f(0.0f, 699.0f), FVector2f(kDesignWidth, 2.0f), WithAlpha(White, 0.10f * Alpha));
		DrawSilhouette(Entry.Id, FVector2f(360.0f, 280.0f), FVector2f(820.0f, 440.0f), bClassified ? WithAlpha(Hex(0x000000), Alpha) : WithAlpha(bLocked ? White : Amber, (bLocked ? 0.30f : 0.9f) * Alpha));
	};
	{
		int32 Order[kGTMaxRosterTiles];
		for (int32 I = 0; I < Count; ++I) { Order[I] = I; }
		for (int32 I = 1; I < Count; ++I)   // by focus, largest first (a handful of rows: insertion sort)
		{
			for (int32 J = I; J > 0 && F.RosterFocus[Order[J]] > F.RosterFocus[Order[J - 1]]; --J) { Swap(Order[J], Order[J - 1]); }
		}
		float Sum = 0.0f;
		for (int32 K = 0; K < Count; ++K)
		{
			const float Weight = Clamp01(F.RosterFocus[Order[K]]);
			if (K > 0 && Weight < 0.004f) { break; }
			Sum += FMath::Max(Weight, 0.004f);
			DrawStage(Order[K], (K == 0 ? 1.0f : Weight / Sum) * In);   // the first is opaque; each next one lies over it at its share of the weight so far
		}
	}
	// Scrims for the title (top), the tiles (bottom) and the panel and prompts (right).
	P.FullBleedGradient(FVector2f(0.0f, 0.0f), FVector2f(1920.0f, 230.0f), WithAlpha(Night, 0.72f * In), WithAlpha(Night, 0.0f), true);
	P.FullBleedGradient(FVector2f(0.0f, 690.0f), FVector2f(1920.0f, 390.0f), WithAlpha(Night, 0.0f), WithAlpha(Night, 0.88f * In), true);
	P.FullBleedGradient(FVector2f(1180.0f, 0.0f), FVector2f(740.0f, 1080.0f), WithAlpha(Night, 0.0f), WithAlpha(Night, 0.46f * In), false);

	P.SetGroup(In, (1.0f - In) * 14.0f);
	GTFFUIDrawTitle(P, TEXT("SELECT AIRCRAFT"));

	// The stats panel of one player's cursor: name, class, the Agility and Speed bars of the mission list's card, one handling line. Nothing else. A locked aircraft shows its name
	// dimmed, LOCKED, empty bars and how it is earned. Every line has one place and one size whichever aircraft is highlighted.
	constexpr float kPanelW = 560.0f, kPanelH = 530.0f, kPanelY = 176.0f;
	auto DrawStats = [&](int32 Player, FVector2f Pos, int32 Index)
	{
		const GTArcade::FRosterEntry& Entry = GTArcade::RosterEntry(Index);
		const FGTAircraftSpec& Spec = GTGetAircraftSpec(Entry.Id);
		const bool bLocked = F.bRosterLocked[Index];
		const FRgba Colour = GTFFUIPlayerColour(Player);
		P.Glass(Pos, FVector2f(kPanelW, kPanelH));
		P.Rect(Pos, FVector2f(6.0f, kPanelH), Colour);   // the player's colour down the panel's left edge
		const float Ix = Pos.X + 34.0f;
		const float InnerW = kPanelW - 34.0f - 28.0f;
		// The player's tag, top right.
		{
			const FVector2f TagPos(Pos.X + kPanelW - 28.0f - 66.0f, Pos.Y + 24.0f);
			P.RoundRect(TagPos, FVector2f(66.0f, 38.0f), 8.0f, Colour, Colour, 0.0f);
			P.Text(FString::Printf(TEXT("%dP"), Player + 1), EGTUIFont::Mono, 26.0f, FVector2f(TagPos.X + 33.0f, TagPos.Y + 3.0f), Hex(0x10161C), EGTUIAlign::Center, 0.04f);
		}
		const FString Name = U(Spec.Name).ToUpper();
		const float NamePx = GTFFUIFitPx(P, Name, EGTUIFont::Display, 84.0f, 48.0f, InnerW - 84.0f, 0.0f);
	if (bLocked && GTArcade::ClassifiedView(Spec.Name, false).bRedactName)
		{
			P.Rect(FVector2f(Ix, Pos.Y + 20.0f), FVector2f(P.MeasureText(Name, EGTUIFont::Display, NamePx, 0.0f).X, 0.8f * NamePx), Hex(0x000000));   // a black bar where the name would be; the letters are never drawn
			P.Text(U(GTArcade::kClassifiedStamp), EGTUIFont::Mono, 22.0f, FVector2f(Ix + 6.0f, Pos.Y + 24.0f + 0.8f * NamePx - 4.0f), Red, EGTUIAlign::Left, 0.14f, true);
		}
		else
			P.Text(Name, EGTUIFont::Display, NamePx, FVector2f(Ix, Pos.Y + 14.0f + 0.5f * (84.0f - NamePx)), bLocked ? WithAlpha(White, 0.62f) : Colour, EGTUIAlign::Left, 0.0f, true);
		if (bLocked)
		{
			GTFFUIDrawPadlock(P, FVector2f(Ix + 13.0f, Pos.Y + 129.0f), 30.0f, WithAlpha(White, 0.9f));
			P.Text(GTArcade::IsUnlockAircraft(Spec.Name) ? U(GTArcade::kLockedLineShort) : FString(TEXT("LOCKED")), EGTUIFont::Mono, 26.0f, FVector2f(Ix + 40.0f, Pos.Y + 114.0f), WithAlpha(White, 0.9f), EGTUIAlign::Left, 0.08f);
		}
		else
		{
			const FString Class = U(Spec.ClassText).ToUpper();
			const float ClassPx = GTFFUIFitPx(P, Class, EGTUIFont::Mono, 24.0f, kMinTextPx, InnerW, 0.04f);
			P.Text(Class, EGTUIFont::Mono, ClassPx, FVector2f(Ix, Pos.Y + 116.0f), Label, EGTUIAlign::Left, 0.04f);
		}
		P.Rect(FVector2f(Ix, Pos.Y + 162.0f), FVector2f(InnerW, 2.0f), WithAlpha(White, 0.14f));
		auto Bar = [&](float Y, const TCHAR* Word, float Fraction)
		{
			P.Label(Word, FVector2f(Ix, Y + 1.0f), Label, EGTUIAlign::Left, 24.0f);
			const int32 Filled = FMath::Clamp(FMath::RoundToInt(Clamp01(Fraction) * 10.0f), 0, 10);
			for (int32 I = 0; I < 10; ++I)   // ten segments, as the mission list's card, larger
			{
				P.Rect(FVector2f(Ix + 150.0f + static_cast<float>(I) * 35.0f, Y), FVector2f(30.0f, 28.0f), I < Filled ? Colour : WithAlpha(White, 0.14f));
			}
		};
		Bar(Pos.Y + 186.0f, TEXT("Agility"), Entry.Agility);
		Bar(Pos.Y + 240.0f, TEXT("Speed"), GTArcade::RosterSpeedBar(Spec.MaxSpeedMps));
		P.Rect(FVector2f(Ix, Pos.Y + 294.0f), FVector2f(InnerW, 2.0f), WithAlpha(White, 0.14f));
		const std::string_view BioText = GTArcade::BioFor(Spec.Name);
		if (bLocked)
		{
			// How to open it (the whole rule, wrapped) and, under it, the bio as black bars: the real words are only measured, never drawn. Stats above stay readable.
			const TArray<FString> Rule = P.Wrap(U(GTArcade::kLockedLineFull), EGTUIFont::Sans, 26.0f, InnerW);
			float Y = Pos.Y + 312.0f;
			for (int32 L = 0; L < Rule.Num(); ++L, Y += 30.0f) { P.Text(Rule[L], EGTUIFont::Sans, 26.0f, FVector2f(Ix, Y), L == 0 ? Amber : Label); }
			P.Text(U(GTArcade::kLockedRuleNote), EGTUIFont::Mono, kMinTextPx, FVector2f(Ix, Y + 2.0f), Label, EGTUIAlign::Left, 0.04f);
			Y += 40.0f;
			if (GTArcade::ClassifiedView(Spec.Name, false).bRedactBio)
			{
				const TArray<FString> Bio = P.Wrap(U(std::string(BioText)), EGTUIFont::Sans, kMinTextPx, InnerW);
				for (int32 L = 0; L < FMath::Min(Bio.Num(), 4); ++L) { RedactBars(FVector2f(Ix, Y + 28.0f * static_cast<float>(L)), Bio[L], EGTUIFont::Sans, kMinTextPx, 0.0f, false, 18.0f); }
			}
		}
		else
		{
			const FString Note = U(Entry.Handling);
			const float NotePx = GTFFUIFitPx(P, Note, EGTUIFont::Sans, 30.0f, kMinTextPx, InnerW, 0.0f);
			P.Text(Note, EGTUIFont::Sans, NotePx, FVector2f(Ix, Pos.Y + 312.0f), Text);
			const TArray<FString> Bio = P.Wrap(U(std::string(BioText)), EGTUIFont::Sans, kMinTextPx, InnerW);
			for (int32 L = 0; L < Bio.Num(); ++L) { P.Text(Bio[L], EGTUIFont::Sans, kMinTextPx, FVector2f(Ix, Pos.Y + 364.0f + 28.0f * static_cast<float>(L)), Label); }
		}
	};
	DrawStats(0, FVector2f(kDesignWidth - kMargin - kPanelW + Shake, kPanelY), Sel);

	// The roster: one tile per aircraft in a fixed row along the bottom, each a crop of that aircraft's hangar picture. The cursor is the amber frame, its glow, the corner
	// brackets and the player's tag; the tiles it is not on are dimmed. The tiles never change size or place. Each tile is a pointer target (hover moves the cursor, a click flies).
	constexpr float kBandX0 = kMargin, kBandX1 = 1286.0f, kTileY = 762.0f, kTileH = 140.0f, kTileGap = 18.0f;
	const float TileW = FMath::Min(236.0f, ((kBandX1 - kBandX0) - static_cast<float>(Count - 1) * kTileGap) / static_cast<float>(Count));
	const float RowW = static_cast<float>(Count) * TileW + static_cast<float>(Count - 1) * kTileGap;
	float TileX = kBandX0 + 0.5f * ((kBandX1 - kBandX0) - RowW);
	for (int32 I = 0; I < Count; ++I)
	{
		const GTArcade::FRosterEntry& Entry = GTArcade::RosterEntry(I);
		const bool bLocked = F.bRosterLocked[I];
		const bool bClassified = GTArcade::ClassifiedView(GTGetAircraftSpec(Entry.Id).Name, !bLocked).bClassified;   // the locked ANTIPODE: black silhouette, name bar, stamp (Arcade/GTArcadeUnlocks.h)
		const bool bCur = I == Sel;
		const float Fo = Clamp01(F.RosterFocus[I]);
		const FRgba Colour = GTFFUIPlayerColour(0);
		const FVector2f Pos(TileX + (bCur ? Shake : 0.0f), kTileY);
		const FVector2f Size(TileW, kTileH);
		for (int32 G = 3; G >= 1; --G)
		{
			const float Gf = static_cast<float>(G);
			P.RoundRect(Pos - FVector2f(3.0f * Gf, 3.0f * Gf), Size + FVector2f(6.0f * Gf, 6.0f * Gf), 10.0f + 3.0f * Gf, WithAlpha(Night, 0.0f), WithAlpha(Colour, 0.16f * Fo / Gf), 3.0f);
		}
		P.RoundRect(Pos, Size, 10.0f, WithAlpha(Night, 0.88f), WithAlpha(White, 0.22f), 2.0f);
		const FVector2f ArtPos = Pos + FVector2f(4.0f, 4.0f);
		const FVector2f ArtSize = Size - FVector2f(8.0f, 8.0f);
		P.ClipBegin(ArtPos, ArtSize);
		bool bDarken = false;
		if (const FGTUILogo* Art = bClassified ? nullptr : GTFFUIHangarArt(C.Logos, Entry, bLocked, bDarken))
		{
			const float DrawW = ArtSize.X / GTFFUICropWidth;
			const float DrawH = DrawW / FMath::Max(Art->Aspect, 0.1f);
			const FVector2f ImgPos(ArtPos.X + 0.5f * ArtSize.X - GTFFUICropCentreX * DrawW, ArtPos.Y + 0.5f * ArtSize.Y - GTFFUICropCentreY * DrawH);
			P.Image(Art->Brush.Get(), ImgPos, FVector2f(DrawW, DrawH), bDarken ? Hex(0x1A2026) : White);
		}
		else
		{
			P.Gradient(ArtPos, ArtSize, Hex(0x0B1624), Hex(0x101C2A), true);
			DrawSilhouette(Entry.Id, ArtPos + FVector2f(24.0f, 6.0f), ArtSize - FVector2f(48.0f, 50.0f), bClassified ? Hex(0x000000) : WithAlpha(bLocked ? White : Amber, bLocked ? 0.30f : 0.9f));
		}
		P.Gradient(FVector2f(ArtPos.X, ArtPos.Y + ArtSize.Y - 62.0f), FVector2f(ArtSize.X, 62.0f), WithAlpha(Night, 0.0f), WithAlpha(Night, 0.92f), true);   // under the name
		P.Rect(ArtPos, ArtSize, WithAlpha(Night, 0.40f * (1.0f - Fo)));   // the tiles the cursor is not on recede
		P.ClipEnd();
		if (bLocked) { GTFFUIDrawPadlock(P, FVector2f(Pos.X + 0.5f * Size.X, Pos.Y + 0.5f * Size.Y - 22.0f), 42.0f, WithAlpha(White, 0.55f + 0.35f * Fo)); }
		const FString Name = U(GTGetAircraftSpec(Entry.Id).Name).ToUpper();
		const float NamePx = GTFFUIFitPx(P, Name, EGTUIFont::Display, 36.0f, kMinTextPx, Size.X - 28.0f, 0.02f);
		const FRgba NameInk = bLocked ? WithAlpha(White, 0.45f + 0.25f * Fo) : GTFFUIMix(WithAlpha(White, 0.82f), Colour, Fo);
	if (bClassified)
		{
			const float BarW = P.MeasureText(Name, EGTUIFont::Display, NamePx, 0.02f).X;
			P.Rect(FVector2f(Pos.X + 14.0f, Pos.Y + Size.Y - 12.0f - 1.0f * NamePx), FVector2f(BarW, 0.8f * NamePx), Hex(0x000000));   // the name is a black bar
			const FVector2f Mid(Pos.X + 0.5f * Size.X, Pos.Y + 0.5f * Size.Y + 40.0f);
			P.FillTriangle(FVector2f(Pos.X + 4.0f, Mid.Y + 8.0f), FVector2f(Pos.X + Size.X - 4.0f, Mid.Y - 22.0f), FVector2f(Pos.X + Size.X - 4.0f, Mid.Y + 6.0f), WithAlpha(Red, 0.85f));
			P.FillTriangle(FVector2f(Pos.X + 4.0f, Mid.Y + 8.0f), FVector2f(Pos.X + Size.X - 4.0f, Mid.Y + 6.0f), FVector2f(Pos.X + 4.0f, Mid.Y + 36.0f), WithAlpha(Red, 0.85f));
			P.Text(U(GTArcade::kClassifiedStamp), EGTUIFont::Mono, 22.0f, FVector2f(Mid.X, Mid.Y - 12.0f), White, EGTUIAlign::Center, 0.14f, true);
		}
		else
		P.Text(Name, EGTUIFont::Display, NamePx, FVector2f(Pos.X + 14.0f, Pos.Y + Size.Y - 12.0f - 1.16f * NamePx), NameInk, EGTUIAlign::Left, 0.02f, true);
		// The cursor: frame, brackets and the player's tag on the tile's top left corner.
		P.RoundRect(Pos, Size, 10.0f, WithAlpha(Night, 0.0f), WithAlpha(Colour, Fo), 4.0f);
		P.Brackets(Pos - FVector2f(10.0f, 10.0f), Size + FVector2f(20.0f, 20.0f), WithAlpha(Colour, Fo), 28.0f, 3.0f);
		if (bCur)
		{
			const FVector2f TagPos(Pos.X + 10.0f, Pos.Y - 18.0f);
			P.RoundRect(TagPos, FVector2f(58.0f, 34.0f), 8.0f, WithAlpha(Colour, Fo), WithAlpha(Colour, Fo), 0.0f);
			P.Text(TEXT("1P"), EGTUIFont::Mono, 24.0f, FVector2f(TagPos.X + 29.0f, TagPos.Y + 2.0f), WithAlpha(Hex(0x10161C), Fo), EGTUIAlign::Center, 0.04f);
		}
		P.RegisterTarget(GTUIMakeTarget(EGTUITargetKind::ChooseCard, I), FVector2f(TileX, kTileY), Size);
		TileX += TileW + kTileGap;
	}

	// The prompts, in the right column beside the tiles: move, fly, back. Fixed words (the pills never change width with the highlight).
	{
		FPrompt MovePr = ActionPrompt("choose");
		MovePr.KeyHint = "Left / right or click";
		const FPrompt GoPr = ActionPrompt("confirm");
		FPrompt BackPr = ActionPrompt("back");
		BackPr.KeyGlyph = "BKSP";
		BackPr.KeyHint = "Backspace or Esc";
		std::string GoGlyph, GoSecond;
		PromptFaces(GoPr, X.bKeyboardActive, GoGlyph, GoSecond);
		GoSecond = KioskSecondLine(GoSecond, X.bKeyboardActive, X.bHideSecondaryHints);
		const float PillH = P.MeasurePrompt(U(GoGlyph), TEXT("Fly"), U(GoSecond)).Y;
		const float ColX = kDesignWidth - kMargin - kPanelW;
		const float RowB = kTileY + kTileH - PillH;
		const float RowA = RowB - 14.0f - PillH;
		PromptPill(MovePr, TEXT("Choose"), FVector2f(ColX, RowA), FGTUITarget(), false, false);
		// A locked aircraft cannot be flown: the Fly pill recedes (same place, same size) and is no pointer target; a press still shakes the tile.
		const bool bSelLocked = F.bRosterLocked[Sel];
		if (bSelLocked) { P.SetGroup(0.40f * In, (1.0f - In) * 14.0f); }
		const FVector2f GoSize = PromptPill(GoPr, TEXT("Fly"), FVector2f(ColX, RowB), bSelLocked ? FGTUITarget() : GTUIMakeTarget(EGTUITargetKind::PromptA), false, !bSelLocked);
		if (bSelLocked) { P.SetGroup(In, (1.0f - In) * 14.0f); }
		PromptPill(BackPr, TEXT("Back"), FVector2f(ColX + GoSize.X + 18.0f, RowB), GTUIMakeTarget(EGTUITargetKind::PromptB), false, false);
	}
	P.ClearGroup();
}

// ---- Free Fly, the flight -------------------------------------------------------------------------------------------------------

void FGTUIScreenKit::FreeFlyHud()
{
	using namespace GTUI;
	// A free flight has no route, relay, radar, clock, par, gates or score, so none of the mission HUD's panels are drawn (Fly() hands over to this while the session is Free Fly).
	// What is left: the flight effects, the altitude and speed, how to leave, the controls for the first seconds, and the countdown before the cabinet returns to the Wall by itself.
	const FGTLiveFlight& L = S.Live;
	const EGTAircraftId Aircraft = ResolveAircraft(S);
	DrawFlightFx();

	Enter(1);
	{
		FPrompt BackPr = ActionPrompt("back");
		BackPr.KeyGlyph = "BKSP";
		BackPr.KeyHint = "Backspace or Esc";
		PromptPill(BackPr, TEXT("Exit"), FVector2f(kMargin, 54.0f), FGTUITarget(), false, false);
	}

	// Bottom right: altitude (above the ellipsoid, close to sea level: a free flight has no ground height of its own) and speed, in the units of the mission HUD's line.
	Enter(4);
	{
		const bool bMulti = (Aircraft == EGTAircraftId::Lantern || Aircraft == EGTAircraftId::Moth || Aircraft == EGTAircraftId::Wren);
		const FString Alt = Aircraft == EGTAircraftId::Nightjar ? FString(TEXT("ALT ")) + UTF8_TO_TCHAR(GTArcade::FeetText(L.AltitudeM).c_str())   // ANTIPODE flies to 275,000 ft: feet
			: FString::Printf(TEXT("ALT %d M"), FMath::RoundToInt(static_cast<float>(L.AltitudeM)));
		const FString Speed = bMulti ? FString::Printf(TEXT("%d M/S"), FMath::Max(0, FMath::RoundToInt(static_cast<float>(L.SpeedMps))))
			: FString::Printf(TEXT("%d KTS"), FMath::Max(0, FMath::RoundToInt(static_cast<float>(L.SpeedMps * 1.94384449))));
		// Jets (HALCYON, ANTIPODE) also show the Mach number, amber, from M0.45 (ISA speed of sound at the aircraft's altitude, Arcade/GTArcadeMach.h).
		const double Mach = GTArcade::MachNumber(L.SpeedMps, L.AltitudeM);
		const FString MachText = ((Aircraft == EGTAircraftId::Halcyon || Aircraft == EGTAircraftId::Nightjar) && Mach >= 0.45) ? FString::Printf(TEXT("M%.2f"), Mach) : FString();
		constexpr float Px = 28.0f, Tracking = 0.06f, PadX = 20.0f, SepW = 38.0f, PillH = 46.0f;
		const float AltW = P.MeasureText(Alt, EGTUIFont::Mono, Px, Tracking).X;
		const float SpdW = P.MeasureText(Speed, EGTUIFont::Mono, Px, Tracking).X;
		const float MachW = MachText.IsEmpty() ? 0.0f : SepW + P.MeasureText(MachText, EGTUIFont::Mono, Px, Tracking).X;
		const float PillW = PadX + AltW + SepW + SpdW + MachW + PadX;
		const FVector2f PillPos(kDesignWidth - kMargin - PillW, kContentBottom - PillH);
		P.Glass(PillPos, FVector2f(PillW, PillH));
		const float Ty = PillPos.Y + 0.5f * (PillH - Px * 1.16f);
		P.Text(Alt, EGTUIFont::Mono, Px, FVector2f(PillPos.X + PadX, Ty), White, EGTUIAlign::Left, Tracking);
		P.Text(U(kMiddleDot), EGTUIFont::Mono, Px, FVector2f(PillPos.X + PadX + AltW + 0.5f * SepW, Ty), Mute, EGTUIAlign::Center);
		P.Text(Speed, EGTUIFont::Mono, Px, FVector2f(PillPos.X + PadX + AltW + SepW, Ty), White, EGTUIAlign::Left, Tracking);
		if (!MachText.IsEmpty())
		{
			P.Text(U(kMiddleDot), EGTUIFont::Mono, Px, FVector2f(PillPos.X + PadX + AltW + SepW + SpdW + 0.5f * SepW, Ty), Mute, EGTUIAlign::Center);
			P.Text(MachText, EGTUIFont::Mono, Px, FVector2f(PillPos.X + PadX + AltW + SepW + SpdW + SepW, Ty), Amber, EGTUIAlign::Left, Tracking);
		}
	}

	// The controls card, bottom left, for the first seconds (as on a mission).
	const float PromptFade = L.bClockRunning ? (1.0f - SmoothStep(Clamp01(static_cast<float>((L.ClockSeconds - 12.0) / 2.0)))) : 1.0f;
	Enter(5);
	DrawControlsCard(Aircraft, PromptFade);
	EndEnter();

	// The aircraft met the real terrain or a building (Arcade/GTArcadeFreeFlyCollision.h): the choice. RESTART flies again from the place's safe start; EXIT is the mode cards. Nothing is scored.
	if (S.FreeFly.bCrashMenu)
	{
		constexpr float PanelW = 760.0f, PanelH = 300.0f;
		const float Px0 = 0.5f * (kDesignWidth - PanelW), Py0 = 470.0f;
		P.RoundRect(FVector2f(Px0, Py0), FVector2f(PanelW, PanelH), 18.0f, WithAlpha(Night, 0.82f), WithAlpha(Amber, 0.90f), 2.0f);
		P.Text(TEXT("CRASHED"), EGTUIFont::Display, 84.0f, FVector2f(0.5f * kDesignWidth, Py0 + 22.0f), Amber, EGTUIAlign::Center, 0.02f, true);
		P.Text(TEXT("NOTHING IS SCORED IN FREE FLY"), EGTUIFont::Mono, 24.0f, FVector2f(0.5f * kDesignWidth, Py0 + 128.0f), Mute, EGTUIAlign::Center, 0.06f);
		FPrompt RestartPr = ActionPrompt("confirm");
		FPrompt ExitPr = ActionPrompt("back");
		const FVector2f RestartSize = PromptPill(RestartPr, TEXT("Restart"), FVector2f(Px0 + 60.0f, Py0 + PanelH - 100.0f), GTUIMakeTarget(EGTUITargetKind::PromptA), false, true);
		PromptPill(ExitPr, TEXT("Exit"), FVector2f(Px0 + 60.0f + RestartSize.X + 40.0f, Py0 + PanelH - 100.0f), GTUIMakeTarget(EGTUITargetKind::PromptB), false, false);
	}

	// Nobody at the controls (or the flight's time limit): the last seconds before the cabinet returns to the Wall, as the post-mission screens show it.
	if (S.FreeFly.ReturnSecondsRemaining >= 0.0)
	{
		const int32 SecsLeft = FMath::Max(1, FMath::CeilToInt(static_cast<float>(S.FreeFly.ReturnSecondsRemaining)));
		const float Frac = Clamp01(static_cast<float>(S.FreeFly.ReturnSecondsRemaining / GTArcade::kFreeFlyWarnSeconds));
		constexpr float BarW = 480.0f, BarH = 8.0f;
		const float Cx = 0.5f * kDesignWidth;
		const float BarY = 208.0f;
		P.Text(FString::Printf(TEXT("RETURNING TO START IN %d S"), SecsLeft), EGTUIFont::Mono, 30.0f, FVector2f(Cx, BarY - 50.0f), White, EGTUIAlign::Center, 0.06f, true);
		P.Rect(FVector2f(Cx - 0.5f * BarW, BarY), FVector2f(BarW, BarH), WithAlpha(White, 0.18f));
		P.Rect(FVector2f(Cx - 0.5f * BarW, BarY), FVector2f(BarW * Frac, BarH), Amber);
	}
}

// ---- Versus Battle: who flies the mission list's aircraft -------------------------------------------------------------------------

void FGTUIScreenKit::DrawVersusChips(FVector2f Pos)
{
	using namespace GTUI;
	// Two tags side by side, 1P in amber and 2P in coral: both players get the highlighted mission's aircraft (Jake, 2026-12-07: "each player gets same aircraft").
	for (int32 Player = 0; Player < 2; ++Player)
	{
		const FRgba Colour = GTFFUIPlayerColour(Player);
		const FVector2f TagPos(Pos.X + static_cast<float>(Player) * 66.0f, Pos.Y);
		P.RoundRect(TagPos, FVector2f(58.0f, 34.0f), 8.0f, Colour, Colour, 0.0f);
		P.Text(FString::Printf(TEXT("%dP"), Player + 1), EGTUIFont::Mono, 24.0f, FVector2f(TagPos.X + 29.0f, TagPos.Y + 2.0f), Hex(0x10161C), EGTUIAlign::Center, 0.04f);
	}
}

// ---- Versus Battle: the in-flight bar (Docs/GroundTruth/ARCADE_VERSUS.md) ---------------------------------------------------------

/** The split layout's whole-window canvas: 1080 design pixels high, as wide as the window's aspect makes it (no letterbox bars). */
static float SplitCanvasW(const FGTUIPainter& P)
{
	const FVector2f W = P.GetLocalSize();
	return GTUI::kDesignHeight * W.X / FMath::Max(1.0f, W.Y);
}

void FGTUIScreenKit::DrawVersusHud()
{
	using namespace GTUI;
	namespace V = GTArcade::Versus;
	const V::FStatus& St = V::StatusRef();
	if (!St.bActive) { return; }
	const float W = 760.0f, H = 74.0f;
	// Two views: the bar sits in the free band above them. One view: low centre, high enough that the DOWN / FINISHED label under it stays on screen.
	const FVector2f Pos(0.5f * (kDesignWidth - W), kDesignHeight - H - 64.0f);
	if (St.bSplit) { DrawVersusSplitBar(); }
	else
	{
	P.Glass(Pos, FVector2f(W, H));
	for (int32 Who = 0; Who < 2; ++Who)
	{
		const FRgba Colour = GTFFUIPlayerColour(Who);
		const float Sx = Who == 0 ? Pos.X + 18.0f : Pos.X + W - 18.0f;
		const EGTUIAlign Align = Who == 0 ? EGTUIAlign::Left : EGTUIAlign::Right;
		// A jammed pilot sees scrambled numbers (the HUD jam); the gate chevrons and the aircraft are untouched.
		const bool bJam = St.bJammed[Who];
		const int32 Seed = static_cast<int32>(A.TimeSeconds * 12.0);
		const FString Score = bJam ? FString::Printf(TEXT("%05d"), (Seed * 7919 + Who * 104729) % 99999) : FString::Printf(TEXT("%d"), St.Score[Who]);
		const FString Gates = bJam ? TEXT("?? / ??") : FString::Printf(TEXT("%d / %d"), St.Gates[Who], St.GateTotal);
		P.Text(FString::Printf(TEXT("P%d"), Who + 1), EGTUIFont::Mono, 22.0f, FVector2f(Sx, Pos.Y + 6.0f), Colour, Align, 0.06f, true);
		P.Text(Score, EGTUIFont::Mono, 34.0f, FVector2f(Sx, Pos.Y + 26.0f), Colour, Align, 0.04f, true);
		P.Text(Gates, EGTUIFont::Mono, 20.0f, FVector2f(Who == 0 ? Sx + 190.0f : Sx - 190.0f, Pos.Y + 38.0f), Hex(0xC8D3DC), Align, 0.04f);
		// The score is floored at 0, so a crash can read as nothing: show what the crashes have cost.
		if (St.Crashes[Who] > 0) { P.Text(FString::Printf(TEXT("CRASH -%d"), St.Crashes[Who] * V::kCrashPenalty), EGTUIFont::Mono, 18.0f, FVector2f(Who == 0 ? Sx + 190.0f : Sx - 190.0f, Pos.Y + 12.0f), Hex(0xFF6B6B), Align, 0.04f, true); }
		// Lives: three small aircraft; a lost life is grey AND crossed out.
		for (int32 L = 0; L < V::kLives; ++L)
		{
			const bool bLost = L >= St.Lives[Who];
			const float Ix = Who == 0 ? Sx + 4.0f + 34.0f * static_cast<float>(L) : Sx - 28.0f - 34.0f * static_cast<float>(L);
			const float Iy = Pos.Y - 34.0f;
			const FRgba Ic = bLost ? Hex(0x6B747C) : Colour;
			P.FillTriangle(FVector2f(Ix + 12.0f, Iy), FVector2f(Ix + 24.0f, Iy + 24.0f), FVector2f(Ix, Iy + 24.0f), Ic);
			P.Rect(FVector2f(Ix + 10.0f, Iy + 16.0f), FVector2f(4.0f, 10.0f), Ic);
			if (bLost) { P.Line(FVector2f(Ix - 3.0f, Iy + 27.0f), FVector2f(Ix + 27.0f, Iy - 3.0f), Hex(0xFF4D4D), 3.0f); P.Line(FVector2f(Ix - 3.0f, Iy - 3.0f), FVector2f(Ix + 27.0f, Iy + 27.0f), Hex(0xFF4D4D), 3.0f); }
		}
		FString Fx;
		if (St.bSqueezed[Who]) { Fx += TEXT("SQUEEZED "); }
		if (St.bJammed[Who]) { Fx += TEXT("JAMMED "); }
		if (St.bCloaked[Who]) { Fx += TEXT("BLIND "); }
		if (St.bDown[Who]) { Fx = TEXT("DOWN"); }
		if (St.bFinished[Who]) { Fx = TEXT("FINISHED"); }
		if (!Fx.IsEmpty()) { P.Text(Fx, EGTUIFont::Mono, 18.0f, FVector2f(Sx, Pos.Y + H + 4.0f), Hex(0xFF59E6), Align, 0.04f, true); }
	}
	// Centre: the round and the pips (a filled dot per round won), then the gap to the other pilot unless pilot 1 is blind to it.
	const float Cx = Pos.X + 0.5f * W;
	P.Text(FString::Printf(TEXT("ROUND %d"), FMath::Max(1, St.RoundNumber)), EGTUIFont::Mono, 20.0f, FVector2f(Cx, Pos.Y + 6.0f), Hex(0xC8D3DC), EGTUIAlign::Center, 0.06f, true);
	if (St.bRivalVisible && !St.bCloaked[0] && St.RivalDistanceM > 1.0)
	{
		P.Text(FString::Printf(TEXT("P2 %s %.0f M"), St.bRivalAhead ? TEXT("AHEAD") : TEXT("BEHIND"), St.RivalDistanceM), EGTUIFont::Mono, 20.0f, FVector2f(Cx, Pos.Y + 36.0f), GTFFUIPlayerColour(1), EGTUIAlign::Center, 0.04f);
	}
	if (St.LastTakenAgeS < 3.0 && St.LastTakenKind != -1 && St.LastTakenBy >= 0)
	{
		FString Toast;
		if (St.LastTakenKind == -2) { Toast = FString::Printf(TEXT("P%d CRASHED  -%d"), St.LastTakenBy + 1, V::kCrashPenalty); }
		else if (St.LastTakenKind == -3) { Toast = FString::Printf(TEXT("P%d OUT OF LIVES"), St.LastTakenBy + 1); }
		else { Toast = FString::Printf(TEXT("P%d: %s!"), St.LastTakenBy + 1, UTF8_TO_TCHAR(V::SabotageName(static_cast<V::ESabotage>(St.LastTakenKind)))); }
		P.Text(Toast, EGTUIFont::Mono, 30.0f, FVector2f(Cx, Pos.Y - 80.0f), GTFFUIPlayerColour(St.LastTakenBy), EGTUIAlign::Center, 0.06f, true);
	}
	}   // single view
	const float PauseDx = St.bSplit ? 0.5f * (SplitCanvasW(P) - kDesignWidth) : 0.0f;
	if (St.bPaused)
	{
		// The pause: everything is frozen, each pilot has their own column and cursor (stick up/down, B1 to choose; START resumes). The music is ducked to half.
		P.FullBleed(WithAlpha(Hex(0x05080C), 0.62f));
		P.Text(TEXT("PAUSED"), EGTUIFont::Display, 92.0f, FVector2f(0.5f * kDesignWidth + PauseDx, 150.0f), White, EGTUIAlign::Center, 0.04f, true);
		static const TCHAR* Items[4] = { TEXT("RESUME"), TEXT("INVERT PITCH"), TEXT("RESTART BATTLE"), TEXT("EXIT TO MENU") };
		for (int32 Who = 0; Who < 2; ++Who)
		{
			const FRgba Colour = GTFFUIPlayerColour(Who);
			const float Px = (Who == 0 ? 330.0f : 1030.0f) + PauseDx;
			P.Text(FString::Printf(TEXT("PLAYER %d"), Who + 1), EGTUIFont::Mono, 34.0f, FVector2f(Px + 130.0f, 290.0f), Colour, EGTUIAlign::Center, 0.08f, true);
			for (int32 I = 0; I < 4; ++I)
			{
				const bool bSel = St.PauseCursor[Who] == I;
				const FVector2f Ip(Px, 350.0f + 86.0f * static_cast<float>(I));
				P.RoundRect(Ip, FVector2f(260.0f, 68.0f), 12.0f, WithAlpha(Hex(0x10161C), 0.92f), bSel ? Colour : WithAlpha(White, 0.25f), bSel ? 4.0f : 1.5f);
				FString ItemLabel = Items[I];
				if (I == 1) { ItemLabel += St.bInvert[Who] ? TEXT("  ON") : TEXT("  OFF"); }
				P.Text(ItemLabel, EGTUIFont::Mono, 22.0f, FVector2f(Ip.X + 130.0f, Ip.Y + 20.0f), bSel ? Colour : White, EGTUIAlign::Center, 0.05f, bSel);
			}
		}
		P.Text(TEXT("STICK: MOVE    BUTTON A: CHOOSE    START: RESUME"), EGTUIFont::Mono, 22.0f, FVector2f(0.5f * kDesignWidth + PauseDx, 880.0f), WithAlpha(White, 0.8f), EGTUIAlign::Center, 0.06f);
	}
}

void FGTUIScreenKit::DrawVersusResult(float Rx0, float Rw)
{
	using namespace GTUI;
	namespace V = GTArcade::Versus;
	const V::FStatus& St = V::StatusRef();
	const int32 Win = St.RoundWinner;
	const FRgba WinColour = Win >= 0 ? GTFFUIPlayerColour(Win) : Amber;
	constexpr float Y = 560.0f;
	P.RoundRect(FVector2f(Rx0, Y), FVector2f(Rw, 360.0f), 18.0f, WithAlpha(Night, 0.86f), WinColour, 3.0f);
	const FString Head = Win >= 0 ? FString::Printf(TEXT("PLAYER %d WINS!"), Win + 1) : FString(TEXT("DEAD HEAT"));
	P.Text(Head, EGTUIFont::Display, 70.0f, FVector2f(Rx0 + 0.5f * Rw, Y + 14.0f), WinColour, EGTUIAlign::Center, 0.02f, true);
	if (St.bElimination) { P.Text(Win >= 0 ? FString::Printf(TEXT("PLAYER %d OUT OF LIVES"), 2 - Win) : FString(), EGTUIFont::Mono, 24.0f, FVector2f(Rx0 + 0.5f * Rw, Y + 98.0f), WithAlpha(White, 0.8f), EGTUIAlign::Center, 0.05f); }
	for (int32 Who = 0; Who < 2; ++Who)
	{
		const float Rx = Who == 0 ? Rx0 + 24.0f : Rx0 + Rw - 24.0f;
		const EGTUIAlign Al = Who == 0 ? EGTUIAlign::Left : EGTUIAlign::Right;
		P.Text(FString::Printf(TEXT("P%d"), Who + 1), EGTUIFont::Mono, 26.0f, FVector2f(Rx, Y + 140.0f), GTFFUIPlayerColour(Who), Al, 0.06f, true);
		P.Text(FString::Printf(TEXT("%d"), St.Score[Who]), EGTUIFont::Display, 54.0f, FVector2f(Rx, Y + 172.0f), GTFFUIPlayerColour(Who), Al, 0.02f, true);
		P.Text(FString::Printf(TEXT("%d/%d GATES  %d LIVES"), St.Gates[Who], St.GateTotal, St.Lives[Who]), EGTUIFont::Mono, 20.0f, FVector2f(Rx, Y + 236.0f), WithAlpha(White, 0.85f), Al, 0.04f);
	}
	FPrompt Rematch = ActionPrompt("confirm");
	PromptPill(Rematch, TEXT("REMATCH"), FVector2f(Rx0 + 24.0f, Y + 288.0f), GTUIMakeTarget(EGTUITargetKind::PromptA), false, true);
	FPrompt Exit = ActionPrompt("back");
	PromptPill(Exit, TEXT("EXIT"), FVector2f(Rx0 + 0.5f * Rw + 20.0f, Y + 288.0f), GTUIMakeTarget(EGTUITargetKind::PromptB), false, false);
}

// ---- Versus Battle: split screen ---------------------------------------------------------------------------------------------------
// Two viewports, each exactly half the window, full height, edge to edge (UGTArcadeVersusSubsystem makes the second local player and sets the layout). Each view's HUD is laid out for a
// 960 x 1080 canvas; pilot 2's numbers are the snapshot's RivalLive. Over both: a thin translucent score bar at the top, a divider line and the shared minimap at the bottom centre.

void FGTUIScreenKit::FlySplit()
{
	using namespace GTUI;
	namespace V = GTArcade::Versus;
	const FVector2f W = P.GetLocalSize();
	const float FullW = SplitCanvasW(P);
	const V::FStatus& WipeSt = V::StatusRef();
	const bool bSettled = WipeSt.WipeT >= 1.0;   // GO: the divider slides in from the right edge to the middle; the HUDs appear when it has arrived
	const float WipeEase = static_cast<float>(WipeSt.WipeT * WipeSt.WipeT * (3.0 - 2.0 * WipeSt.WipeT));
	const float DivX = FullW * (1.0f - 0.5f * WipeEase);
	for (int32 Who = 0; Who < 2; ++Who)
	{
		if (!bSettled) { break; }
		P.SetView(FVector2f(Who == 0 ? 0.0f : 0.5f * W.X, 0.0f), FVector2f(0.5f * W.X, W.Y), FVector2f(0.5f * FullW, kDesignHeight));
		P.ClipBegin(FVector2f(0.0f, 0.0f), FVector2f(0.5f * FullW, kDesignHeight));
		DrawSplitView(Who, Who == 0 ? S.Live : S.RivalLive);
		P.ClipEnd();
	}
	P.SetView(FVector2f::ZeroVector, W, FVector2f(FullW, kDesignHeight));   // the whole window, no letterbox
	P.Rect(FVector2f(DivX - 2.0f, 0.0f), FVector2f(4.0f, kDesignHeight), WithAlpha(Night, 0.85f));   // the divider
	P.Rect(FVector2f(DivX - 0.75f, 0.0f), FVector2f(1.5f, kDesignHeight), WithAlpha(White, 0.55f));
	if (bSettled)
	{
		DrawVersusMiniMap();
		DrawVersusHud();   // the bar, and the pause over everything
	}
	P.ResetView();
}

void FGTUIScreenKit::DrawVersusSplitBar()
{
	using namespace GTUI;
	namespace V = GTArcade::Versus;
	const V::FStatus& St = V::StatusRef();
	constexpr float BarW = 1180.0f, BarH = 58.0f;
	const FVector2f Pos(0.5f * (SplitCanvasW(P) - BarW), 10.0f);
	P.RoundRect(Pos, FVector2f(BarW, BarH), 12.0f, WithAlpha(Night, 0.52f), WithAlpha(White, 0.18f), 1.0f);
	for (int32 Who = 0; Who < 2; ++Who)
	{
		const FRgba Colour = GTFFUIPlayerColour(Who);
		const float Sx = Who == 0 ? Pos.X + 18.0f : Pos.X + BarW - 18.0f;
		const EGTUIAlign Align = Who == 0 ? EGTUIAlign::Left : EGTUIAlign::Right;
		const bool bJam = St.bJammed[Who];
		const int32 Seed = static_cast<int32>(A.TimeSeconds * 12.0);
		const FString Score = bJam ? FString::Printf(TEXT("%05d"), (Seed * 7919 + Who * 104729) % 99999) : FString::Printf(TEXT("%d"), St.Score[Who]);
		P.Text(FString::Printf(TEXT("P%d"), Who + 1), EGTUIFont::Mono, 24.0f, FVector2f(Sx, Pos.Y + 14.0f), Colour, Align, 0.06f, true);
		const float Off = Who == 0 ? 56.0f : -56.0f;
		P.Text(Score, EGTUIFont::Mono, 34.0f, FVector2f(Sx + Off, Pos.Y + 9.0f), Colour, Align, 0.04f, true);
		if (St.Crashes[Who] > 0) { P.Text(FString::Printf(TEXT("CRASH -%d"), St.Crashes[Who] * V::kCrashPenalty), EGTUIFont::Mono, 22.0f, FVector2f(Sx + Off * 4.6f, Pos.Y + 17.0f), Hex(0xFF6B6B), Align, 0.04f, true); }
	}
	const float Cx = Pos.X + 0.5f * BarW;
	const int32 Sec = FMath::Max(0, FMath::FloorToInt(static_cast<float>(St.ElapsedS)));
	P.Text(FString::Printf(TEXT("ROUND %d   %d:%02d"), FMath::Max(1, St.RoundNumber), Sec / 60, Sec % 60), EGTUIFont::Mono, 24.0f, FVector2f(Cx, Pos.Y + 15.0f), Hex(0xC8D3DC), EGTUIAlign::Center, 0.06f, true);
}

void FGTUIScreenKit::DrawSplitView(int32 Who, const FGTLiveFlight& L)
{
	using namespace GTUI;
	namespace V = GTArcade::Versus;
	const V::FStatus& St = V::StatusRef();
	const float CW = 0.5f * SplitCanvasW(P);
	const float CH = kDesignHeight;
	const FRgba Colour = GTFFUIPlayerColour(Who);
	const EGTAircraftId Aircraft = ResolveAircraft(S);
	// A red edge while the terrain warning is up.
	if (L.bImpactWarning)
	{
		const float I = Clamp01(static_cast<float>(L.ImpactIntensity));
		P.RectOutline(FVector2f(3.0f, 3.0f), FVector2f(CW - 6.0f, CH - 6.0f), WithAlpha(Hex(0xFF3B30), 0.25f + 0.6f * I), 8.0f);
		P.Text(L.bImpactWall ? TEXT("WALL") : TEXT("PULL UP"), EGTUIFont::Display, 64.0f, FVector2f(0.5f * CW, 230.0f), Hex(0xFF3B30), EGTUIAlign::Center, 0.04f, true);
	}
	// Lives: three aircraft; a lost life is grey and crossed out. Gates beside them.
	for (int32 K = 0; K < V::kLives; ++K)
	{
		const bool bLost = K >= St.Lives[Who];
		const float Ix = 24.0f + 40.0f * static_cast<float>(K), Iy = 84.0f;
		const FRgba Ic = bLost ? Hex(0x6B747C) : Colour;
		P.FillTriangle(FVector2f(Ix + 14.0f, Iy), FVector2f(Ix + 28.0f, Iy + 28.0f), FVector2f(Ix, Iy + 28.0f), Ic);
		P.Rect(FVector2f(Ix + 12.0f, Iy + 18.0f), FVector2f(4.0f, 12.0f), Ic);
		if (bLost) { P.Line(FVector2f(Ix - 4.0f, Iy + 32.0f), FVector2f(Ix + 32.0f, Iy - 4.0f), Hex(0xFF4D4D), 3.0f); P.Line(FVector2f(Ix - 4.0f, Iy - 4.0f), FVector2f(Ix + 32.0f, Iy + 32.0f), Hex(0xFF4D4D), 3.0f); }
	}
	if (L.bGates) { P.Text(FString::Printf(TEXT("GATES %d / %d"), L.GatesPassed, L.GatesTotal), EGTUIFont::Mono, 26.0f, FVector2f(CW - 24.0f, 86.0f), White, EGTUIAlign::Right, 0.05f, true); }
	// What is happening to this pilot.
	FString Status;
	if (St.bDown[Who]) { Status = TEXT("CRASHED"); }
	else if (St.bFinished[Who]) { Status = TEXT("FINISHED"); }
	else if (St.bBlinkOff[Who]) { Status = TEXT("BACK IN"); }
	if (St.bJammed[Who]) { Status += TEXT("  JAMMED"); }
	if (St.bSqueezed[Who]) { Status += TEXT("  SQUEEZED"); }
	if (St.bCloaked[Who]) { Status += TEXT("  BLIND"); }
	if (!Status.IsEmpty()) { P.Text(Status, EGTUIFont::Display, 54.0f, FVector2f(0.5f * CW, 380.0f), St.bDown[Who] ? Hex(0xFF6B6B) : Colour, EGTUIAlign::Center, 0.04f, true); }
	if (St.LastTakenAgeS < 3.0 && St.LastTakenKind != -1 && St.LastTakenBy == Who)
	{
		FString Toast;
		if (St.LastTakenKind == -2) { Toast = FString::Printf(TEXT("CRASHED  -%d"), V::kCrashPenalty); }
		else if (St.LastTakenKind == -3) { Toast = TEXT("OUT OF LIVES"); }
		else { Toast = FString::Printf(TEXT("%s!"), UTF8_TO_TCHAR(V::SabotageName(static_cast<V::ESabotage>(St.LastTakenKind)))); }
		P.Text(Toast, EGTUIFont::Mono, 34.0f, FVector2f(0.5f * CW, 320.0f), Colour, EGTUIAlign::Center, 0.06f, true);
	}
	// Gate points.
	if (L.LastGateEvent != 0 && L.LastGateEventAgeSeconds < 1.4)
	{
		const float Fade = 1.0f - Clamp01(static_cast<float>(L.LastGateEventAgeSeconds / 1.4));
		if (L.LastGateEvent > 0) { P.Text(FString::Printf(TEXT("+%d%s"), L.LastGatePoints, L.bLastGateBullseye ? TEXT("  BULLSEYE") : TEXT("")), EGTUIFont::Mono, 40.0f, FVector2f(0.5f * CW, 520.0f - 30.0f * (1.0f - Fade)), WithAlpha(Amber, Fade), EGTUIAlign::Center, 0.05f, true); }
		else { P.Text(TEXT("GATE MISSED"), EGTUIFont::Mono, 34.0f, FVector2f(0.5f * CW, 520.0f), WithAlpha(Hex(0xFF6B6B), Fade), EGTUIAlign::Center, 0.05f, true); }
	}
	// The next gate: corner brackets when it is in view, an edge arrow when it is not. The NDC is over this view's own width and height.
	if (L.bGates && L.NextGateIndex >= 0)
	{
		const FVector2f Target(0.5f * CW + static_cast<float>(L.NextGateNdcX) * 0.5f * CW, 0.5f * CH - static_cast<float>(L.NextGateNdcY) * 0.5f * CH);
		const FString NextLabel = FString::Printf(TEXT("NEXT %d M"), FMath::RoundToInt(static_cast<float>(L.NextGateDistanceM)));
		const float MinX = 90.0f, MaxX = CW - 90.0f, MinY = 190.0f, MaxY = CH - 230.0f;
		const bool bInView = !L.bNextGateMarker && Target.X >= MinX && Target.X <= MaxX && Target.Y >= MinY && Target.Y <= MaxY;
		if (bInView)
		{
			const float D = static_cast<float>(FMath::Max(0.0, L.NextGateDistanceM));
			const float Wd = FMath::Clamp(220.0f - D * 0.5f, 100.0f, 210.0f), Ht = 0.8f * Wd, Arm = 30.0f;
			for (int32 Sx = -1; Sx <= 1; Sx += 2)
			{
				for (int32 Sy = -1; Sy <= 1; Sy += 2)
				{
					const FVector2f Corner = Target + FVector2f(static_cast<float>(Sx) * 0.5f * Wd, static_cast<float>(Sy) * 0.5f * Ht);
					const FVector2f AX = Corner - FVector2f(static_cast<float>(Sx) * Arm, 0.0f), AY = Corner - FVector2f(0.0f, static_cast<float>(Sy) * Arm);
					P.Line(Corner, AX, WithAlpha(Night, 0.55f), 7.0f); P.Line(Corner, AY, WithAlpha(Night, 0.55f), 7.0f);
					P.Line(Corner, AX, Amber, 4.0f); P.Line(Corner, AY, Amber, 4.0f);
				}
			}
			P.Text(NextLabel, EGTUIFont::Mono, 26.0f, FVector2f(Target.X, Target.Y + 0.5f * Ht + 10.0f), Amber, EGTUIAlign::Center, 0.04f, true);
		}
		else
		{
			FVector2f Dir(static_cast<float>(L.NextGateNdcX) * 0.5f * CW, static_cast<float>(-L.NextGateNdcY) * 0.5f * CH);
			Dir /= FMath::Max(1.0f, Dir.Size());
			const FVector2f Pos(FMath::Clamp(Target.X, MinX, MaxX), FMath::Clamp(Target.Y, MinY, MaxY));
			const FVector2f Perp(-Dir.Y, Dir.X);
			P.FillTriangle(Pos + Dir * 28.0f, Pos - Dir * 14.0f + Perp * 22.0f, Pos - Dir * 14.0f - Perp * 22.0f, WithAlpha(Amber, 0.95f));
			const bool bRight = Pos.X < 0.5f * CW;
			P.Text(NextLabel, EGTUIFont::Mono, 26.0f, FVector2f(Pos.X + (bRight ? 42.0f : -42.0f), Pos.Y - 14.0f), Amber, bRight ? EGTUIAlign::Left : EGTUIAlign::Right, 0.04f, true);
		}
	}
	// Bottom: the boost bar and altitude and speed.
	if (L.bBoostEnabled)
	{
		constexpr float BW = 300.0f;
		const FVector2f Bp(0.5f * (CW - BW), CH - 118.0f);
		P.Rect(Bp, FVector2f(BW, 8.0f), WithAlpha(White, 0.2f));
		P.Rect(Bp, FVector2f(BW * Clamp01(static_cast<float>(L.BoostEnergy)), 8.0f), L.bBoostLocked ? Hex(0xFF6B6B) : (L.bBoostActive ? Amber : Hex(0x59FF8C)));
	}
	{
		const bool bMulti = (Aircraft == EGTAircraftId::Lantern || Aircraft == EGTAircraftId::Moth || Aircraft == EGTAircraftId::Wren);
		const FString Alt = Aircraft == EGTAircraftId::Nightjar ? FString(TEXT("ALT ")) + UTF8_TO_TCHAR(GTArcade::FeetText(L.AltitudeM).c_str()) : FString::Printf(TEXT("ALT %d M"), FMath::RoundToInt(static_cast<float>(L.AltitudeM)));
		const FString Speed = bMulti ? FString::Printf(TEXT("%d M/S"), FMath::Max(0, FMath::RoundToInt(static_cast<float>(L.SpeedMps)))) : FString::Printf(TEXT("%d KTS"), FMath::Max(0, FMath::RoundToInt(static_cast<float>(L.SpeedMps * 1.94384449))));
		constexpr float PW = 400.0f, PH = 52.0f;
		const FVector2f Pp(0.5f * (CW - PW), CH - 96.0f);
		P.RoundRect(Pp, FVector2f(PW, PH), 12.0f, WithAlpha(Night, 0.55f), WithAlpha(White, 0.2f), 1.0f);
		P.Text(Alt + TEXT("   ") + Speed, EGTUIFont::Mono, 28.0f, FVector2f(Pp.X + 0.5f * PW, Pp.Y + 10.0f), White, EGTUIAlign::Center, 0.05f, true);
	}
	DrawSplitTag(Who);
}

void FGTUIScreenKit::DrawSplitTag(int32 Who)
{
	using namespace GTUI;
	namespace V = GTArcade::Versus;
	const V::FStatus& St = V::StatusRef();
	const float CW = 0.5f * SplitCanvasW(P);
	const float CH = kDesignHeight;
	// The tag over the other pilot's aircraft: P1 / P2 in their colour with the distance, readable from far, fading out at close range; an arrow at the edge while they are off screen.
	if (St.bTag[Who])
	{
		const int32 Other = 1 - Who;
		const FRgba TC = GTFFUIPlayerColour(Other);
		const float Dm = St.TagDistM[Who];
		const float Fade = Clamp01((Dm - 25.0f) / 45.0f);   // gone inside 25 m, full beyond 70 m
		const FVector2f Pt(0.5f * CW + St.TagX[Who] * 0.5f * CW, 0.5f * CH - St.TagY[Who] * 0.5f * CH);
		const FString Dist = Dm >= 1000.0f ? FString::Printf(TEXT("%.1f KM"), Dm / 1000.0f) : FString::Printf(TEXT("%d M"), FMath::RoundToInt(Dm));
		const bool bOn = FMath::Abs(St.TagX[Who]) <= 1.0f && FMath::Abs(St.TagY[Who]) <= 1.0f;
		if (bOn)
		{
			if (Fade > 0.02f)
			{
				P.FillTriangle(FVector2f(Pt.X, Pt.Y - 24.0f), FVector2f(Pt.X - 14.0f, Pt.Y - 50.0f), FVector2f(Pt.X + 14.0f, Pt.Y - 50.0f), WithAlpha(Night, 0.6f * Fade));
				P.FillTriangle(FVector2f(Pt.X, Pt.Y - 28.0f), FVector2f(Pt.X - 11.0f, Pt.Y - 48.0f), FVector2f(Pt.X + 11.0f, Pt.Y - 48.0f), WithAlpha(TC, Fade));
				P.Text(FString::Printf(TEXT("P%d"), Other + 1), EGTUIFont::Display, 42.0f, FVector2f(Pt.X, Pt.Y - 100.0f), WithAlpha(TC, Fade), EGTUIAlign::Center, 0.03f, true);
				P.Text(Dist, EGTUIFont::Mono, 22.0f, FVector2f(Pt.X, Pt.Y - 128.0f), WithAlpha(White, 0.9f * Fade), EGTUIAlign::Center, 0.04f, true);
			}
		}
		else
		{
			FVector2f Dir(St.TagX[Who] * 0.5f * CW, -St.TagY[Who] * 0.5f * CH);
			Dir /= FMath::Max(1.0f, Dir.Size());
			const FVector2f Edge(FMath::Clamp(Pt.X, 60.0f, CW - 60.0f), FMath::Clamp(Pt.Y, 160.0f, CH - 170.0f));
			const FVector2f Perp(-Dir.Y, Dir.X);
			P.FillTriangle(Edge + Dir * 26.0f, Edge - Dir * 12.0f + Perp * 20.0f, Edge - Dir * 12.0f - Perp * 20.0f, WithAlpha(TC, 0.95f));
			P.Text(FString::Printf(TEXT("P%d  %s"), Other + 1, *Dist), EGTUIFont::Mono, 24.0f, FVector2f(Edge.X, Edge.Y + 26.0f), TC, EGTUIAlign::Center, 0.04f, true);
		}
	}
}

// Versus Launch: the split view is up BEFORE the 3-2-1 (Jake, 2026-12-15): the divider slides in, each half shows its own pilot with the tag over the other one, and the countdown runs over both.
void FGTUIScreenKit::DrawVersusLaunchCaption()
{
	using namespace GTUI;
	namespace V = GTArcade::Versus;
	const V::FStatus& St = V::StatusRef();
	if (!St.bSplit || !S.Session.bVersus) { return; }
	const FVector2f W = P.GetLocalSize();
	const float FullW = SplitCanvasW(P);
	const float WipeEase = static_cast<float>(St.WipeT * St.WipeT * (3.0 - 2.0 * St.WipeT));
	const float DivX = FullW * (1.0f - 0.5f * WipeEase);
	if (St.WipeT >= 1.0)
	{
		for (int32 Who = 0; Who < 2; ++Who)
		{
			P.SetView(FVector2f(Who == 0 ? 0.0f : 0.5f * W.X, 0.0f), FVector2f(0.5f * W.X, W.Y), FVector2f(0.5f * FullW, kDesignHeight));
			P.ClipBegin(FVector2f(0.0f, 0.0f), FVector2f(0.5f * FullW, kDesignHeight));
			DrawSplitTag(Who);
			P.ClipEnd();
		}
	}
	P.SetView(FVector2f::ZeroVector, W, FVector2f(FullW, kDesignHeight));
	P.Rect(FVector2f(DivX - 2.0f, 0.0f), FVector2f(4.0f, kDesignHeight), WithAlpha(Night, 0.85f));
	P.Rect(FVector2f(DivX - 0.75f, 0.0f), FVector2f(1.5f, kDesignHeight), WithAlpha(White, 0.55f));
	P.ResetView();
}

void FGTUIScreenKit::DrawVersusMiniMap()
{
	using namespace GTUI;
	namespace V = GTArcade::Versus;
	const V::FStatus& St = V::StatusRef();
	const float Radius = 92.0f;
	const FVector2f Ctr(0.5f * SplitCanvasW(P), kDesignHeight - Radius - 18.0f);
	P.Dot(Ctr, Radius + 4.0f, WithAlpha(Night, 0.92f));
	P.Dot(Ctr, Radius, WithAlpha(Hex(0x142029), 0.88f));
	P.Circle(Ctr, Radius, WithAlpha(White, 0.7f), 2.0f);
	float SumX = 0.0f, SumY = 0.0f; int32 N = 0;
	const auto Add = [&](float X0, float Y0) { SumX += X0; SumY += Y0; ++N; };
	for (size_t I = 0; I + 1 < St.RouteXY.size(); I += 2) { Add(St.RouteXY[I], St.RouteXY[I + 1]); }
	for (int32 Who = 0; Who < 2; ++Who) { Add(St.PilotXY[Who][0], St.PilotXY[Who][1]); }
	if (N == 0) { return; }
	const FVector2f Mid(SumX / N, SumY / N);
	float MaxD = 50.0f;
	for (size_t I = 0; I + 1 < St.RouteXY.size(); I += 2) { MaxD = FMath::Max(MaxD, FVector2f(St.RouteXY[I] - Mid.X, St.RouteXY[I + 1] - Mid.Y).Size()); }
	for (int32 Who = 0; Who < 2; ++Who) { MaxD = FMath::Max(MaxD, FVector2f(St.PilotXY[Who][0] - Mid.X, St.PilotXY[Who][1] - Mid.Y).Size()); }
	const float Fit = (Radius - 16.0f) / MaxD;
	const auto ToPanel = [&](float X0, float Y0) { return FVector2f(Ctr.X + (X0 - Mid.X) * Fit, Ctr.Y - (Y0 - Mid.Y) * Fit); };
	// The imagery behind the route (the same Bing basemap the single-player minimap uses), cropped to the circle.
	if (const FGTUIBasemap* Basemap = C.Logos.FindBasemap(FString(UTF8_TO_TCHAR(S.Mission.MissionId.c_str()))); Basemap && Basemap->Brush.IsValid())
	{
		const FVector2f ImgTL = ToPanel(static_cast<float>(Basemap->MinEastM), static_cast<float>(Basemap->MaxNorthM));
		const FVector2f ImgBR = ToPanel(static_cast<float>(Basemap->MaxEastM), static_cast<float>(Basemap->MinNorthM));
		const float Inner = Radius - 2.0f;
		if (ImgBR.X - ImgTL.X > 1.0f && ImgBR.Y - ImgTL.Y > 1.0f)
		{
			const FVector2f Org = Ctr - FVector2f(Inner, Inner);
			const FVector2f Box(2.0f * Inner, 2.0f * Inner);
			const FVector2f UV0((Org.X - ImgTL.X) / (ImgBR.X - ImgTL.X), (Org.Y - ImgTL.Y) / (ImgBR.Y - ImgTL.Y));
			const FVector2f UV1((Org.X + Box.X - ImgTL.X) / (ImgBR.X - ImgTL.X), (Org.Y + Box.Y - ImgTL.Y) / (ImgBR.Y - ImgTL.Y));
			P.ImageCircleUV(Basemap->Brush.Get(), UV0, UV1, Ctr, Inner, Hex(0xA0A0A0, 1.0f));
		}
	}
	TArray<FVector2f> Line;
	for (size_t I = 0; I + 1 < St.RouteXY.size(); I += 2) { Line.Add(ToPanel(St.RouteXY[I], St.RouteXY[I + 1])); }
	if (Line.Num() > 1) { P.Poly(Line, WithAlpha(White, 0.4f), 2.0f); }
	for (const FVector2f& G : Line) { P.Dot(G, 2.5f, WithAlpha(White, 0.75f)); }
	for (int32 Who = 0; Who < 2; ++Who)
	{
		const FRgba Col = St.bDown[Who] ? Hex(0x6B747C) : GTFFUIPlayerColour(Who);
		const FVector2f C0 = ToPanel(St.PilotXY[Who][0], St.PilotXY[Who][1]);
		const float H = St.PilotHeadingDeg[Who] * 0.0174532925f;
		const FVector2f Dir(FMath::Sin(H), -FMath::Cos(H));
		const FVector2f Side(-Dir.Y, Dir.X);
		P.FillTriangle(C0 + Dir * 11.0f, C0 - Dir * 7.0f + Side * 7.0f, C0 - Dir * 7.0f - Side * 7.0f, Col);
	}
}

// ---- Versus Battle: the win screen ---------------------------------------------------------------------------------------------------
// Full screen over the orbit camera on the winner (Arcade/GTArcadeVersus.h WinCamPose): no scrim, only a shade at the top and bottom for the text.

void FGTUIScreenKit::DrawVersusWinScreen()
{
	using namespace GTUI;
	namespace V = GTArcade::Versus;
	const V::FStatus& St = V::StatusRef();
	const int32 Win = St.RoundWinner;
	const FRgba WinColour = Win >= 0 ? GTFFUIPlayerColour(Win) : Amber;
	const float Cx = 0.5f * kDesignWidth;
	P.Gradient(FVector2f(-400.0f, -200.0f), FVector2f(kDesignWidth + 800.0f, 560.0f), WithAlpha(Night, 0.78f), WithAlpha(Night, 0.0f), true);
	P.Gradient(FVector2f(-400.0f, 700.0f), FVector2f(kDesignWidth + 800.0f, 700.0f), WithAlpha(Night, 0.0f), WithAlpha(Night, 0.88f), true);
	const FString Head = Win >= 0 ? FString::Printf(TEXT("PLAYER %d WINS!"), Win + 1) : FString(TEXT("DEAD HEAT"));
	P.Text(Head, EGTUIFont::Display, 150.0f, FVector2f(Cx, 60.0f), WinColour, EGTUIAlign::Center, 0.03f, true);
	if (St.bElimination && Win >= 0) { P.Text(FString::Printf(TEXT("PLAYER %d OUT OF LIVES"), 2 - Win), EGTUIFont::Mono, 32.0f, FVector2f(Cx, 232.0f), WithAlpha(White, 0.9f), EGTUIAlign::Center, 0.06f, true); }
	for (int32 Who = 0; Who < 2; ++Who)
	{
		const float Px = Who == 0 ? Cx - 420.0f : Cx + 420.0f;
		const FRgba Col = GTFFUIPlayerColour(Who);
		P.Text(FString::Printf(TEXT("PLAYER %d"), Who + 1), EGTUIFont::Mono, 30.0f, FVector2f(Px, 760.0f), Col, EGTUIAlign::Center, 0.08f, true);
		P.Text(FString::Printf(TEXT("%d"), St.Score[Who]), EGTUIFont::Display, 96.0f, FVector2f(Px, 800.0f), Col, EGTUIAlign::Center, 0.02f, true);
		P.Text(FString::Printf(TEXT("%d / %d GATES    %d LIVES    %d CRASHES"), St.Gates[Who], St.GateTotal, St.Lives[Who], St.Crashes[Who]), EGTUIFont::Mono, 24.0f, FVector2f(Px, 912.0f), WithAlpha(White, 0.9f), EGTUIAlign::Center, 0.04f, true);
	}
	FPrompt Rematch = ActionPrompt("confirm");
	PromptPill(Rematch, TEXT("REMATCH"), FVector2f(Cx - 330.0f, 970.0f), GTUIMakeTarget(EGTUITargetKind::PromptA), false, true);
	FPrompt Exit = ActionPrompt("back");
	PromptPill(Exit, TEXT("EXIT"), FVector2f(Cx + 100.0f, 970.0f), GTUIMakeTarget(EGTUITargetKind::PromptB), false, false);
}
