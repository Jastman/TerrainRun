#include "UI/GTUIScreens.h"

#include "UI/GTUIScreenKit.h"
#include "Arcade/GTArcadeSettings.h"

// TERRAIN RUN ARCADE, the staff Settings screen (Jake, 2026-12-08): opened only by the hold combo (Arcade/GTArcadeSettings.h), never from a button a player can reach.
// The layout is FIXED (nothing moves or changes size with the highlight or the text; a value only changes its words): UPDATES with the app version, LAST UPDATED, LAST CHECKED
// and the newest release; one status line; three buttons (CHECK FOR UPDATES, INSTALL UPDATE, MORE SETTINGS); the release notes, eight lines, scrolled with the stick.
// The data is S.ArcadeSettings (the director fills it from the files the updater writes); this file only paints it.

void FGTUIScreenKit::ArcadeSettingsMenu()
{
	using namespace GTUI;
	const GTArcade::FSettingsView& V = S.ArcadeSettings;
	P.ClearGroup();
	P.FullBleed(WithAlpha(Night, 0.88f));
	P.RegisterTarget(GTUIMakeTarget(EGTUITargetKind::SettingsClose), FVector2f(0.0f, 0.0f), FVector2f(kDesignWidth, kDesignHeight));   // a click outside the panel closes it
	constexpr float BoxW = 1500.0f, BoxH = 1032.0f;
	const float BoxX = 0.5f * (kDesignWidth - BoxW);
	const float BoxY = 24.0f;
	P.RoundRect(FVector2f(BoxX, BoxY), FVector2f(BoxW, BoxH), kPanelRadius, WithAlpha(Night, 0.97f), WithAlpha(Amber, 0.85f), 2.0f);
	P.RegisterTarget(GTUIMakeTarget(EGTUITargetKind::SettingsRow, -1, 0), FVector2f(BoxX, BoxY), FVector2f(BoxW, BoxH));   // the panel itself: a click on it does nothing
	const float Left = BoxX + 48.0f;
	P.Text(TEXT("SETTINGS"), EGTUIFont::Display, 46.0f, FVector2f(Left, BoxY + 26.0f), White, EGTUIAlign::Left, 0.04f);
	P.Text(U("CLOSES IN " + std::to_string(V.IdleSecondsLeft) + " S"), EGTUIFont::Mono, 26.0f, FVector2f(BoxX + BoxW - 48.0f, BoxY + 40.0f), Label, EGTUIAlign::Right, 0.06f);

	P.Text(TEXT("UPDATES"), EGTUIFont::Mono, 30.0f, FVector2f(Left, BoxY + 104.0f), Amber, EGTUIAlign::Left, 0.10f);
	P.Rect(FVector2f(Left, BoxY + 146.0f), FVector2f(BoxW - 96.0f, 2.0f), WithAlpha(Amber, 0.5f));
	struct FInfo { const TCHAR* Label; const std::string* Value; };
	const std::string Newest = V.Latest.empty() ? std::string("UNKNOWN") : V.Latest;
	const FInfo Info[4] = {{TEXT("APP VERSION"), &V.Version}, {TEXT("LAST UPDATED"), &V.LastUpdated}, {TEXT("LAST CHECKED"), &V.LastChecked}, {TEXT("NEWEST RELEASE"), &Newest}};
	for (int32 I = 0; I < 4; ++I)
	{
		const float Y = BoxY + 160.0f + 48.0f * static_cast<float>(I);
		P.Text(Info[I].Label, EGTUIFont::Mono, 30.0f, FVector2f(Left, Y), Label, EGTUIAlign::Left, 0.06f);
		P.Text(U(*Info[I].Value), EGTUIFont::Mono, 30.0f, FVector2f(Left + 440.0f, Y), White, EGTUIAlign::Left, 0.04f);
	}
	P.Text(U(V.Status), EGTUIFont::Mono, 28.0f, FVector2f(Left, BoxY + 366.0f), V.bInstallEnabled ? Cyan : Amber, EGTUIAlign::Left, 0.04f);

	// Three buttons in a fixed row. The highlight is colour only; a button that cannot be used now is dimmed.
	constexpr float BtnW = 440.0f, BtnH = 66.0f, BtnGap = 30.0f;
	const TCHAR* Names[3] = {TEXT("CHECK FOR UPDATES"), V.bStaff ? TEXT("INSTALL UPDATE") : TEXT("INSTALL: STAFF ONLY"), TEXT("MORE SETTINGS")};   // a player's Settings (START+COIN or the SETTINGS item) cannot install
	const bool bEnabled[3] = {V.bCheckEnabled, V.bInstallEnabled, true};
	for (int32 I = 0; I < 3; ++I)
	{
		const FVector2f Pos(Left + (BtnW + BtnGap) * static_cast<float>(I), BoxY + 420.0f);
		const bool bSel = V.Cursor == I;
		const FGTUITarget T = GTUIMakeTarget(EGTUITargetKind::SettingsRow, I, 0);
		const bool bHov = C.Hovered.Same(T);
		const float Dim = bEnabled[I] ? 1.0f : 0.40f;
		P.RegisterTarget(T, Pos, FVector2f(BtnW, BtnH));
		P.RoundRect(Pos, FVector2f(BtnW, BtnH), 12.0f, bSel || bHov ? WithAlpha(Amber, 0.22f * Dim) : WithAlpha(White, 0.05f * Dim), bSel ? WithAlpha(Amber, Dim) : WithAlpha(GlassEdge, Dim), bSel ? 3.0f : 1.5f);
		P.Text(Names[I], EGTUIFont::Mono, 28.0f, FVector2f(Pos.X + 0.5f * BtnW, Pos.Y + 16.0f), bSel ? WithAlpha(White, Dim) : WithAlpha(Label, Dim), EGTUIAlign::Center, 0.06f);
	}

	P.Text(U(V.StatsLine), EGTUIFont::Mono, 26.0f, FVector2f(Left, BoxY + 490.0f), Label, EGTUIAlign::Left, 0.04f);   // one fixed line between the buttons and the notes

	// The release notes: a fixed panel of eight lines, scrolled with the stick (left and right).
	const float NotesY = BoxY + 530.0f;
	P.Text(TEXT("WHAT'S NEW"), EGTUIFont::Mono, 30.0f, FVector2f(Left, NotesY), Amber, EGTUIAlign::Left, 0.10f);
	const int32 Shown = static_cast<int32>(V.NotesLines.size());
	if (V.NotesTotal > Shown)
	{
		const FString Range = FString::Printf(TEXT("LINES %d-%d OF %d   < >"), V.NotesFirst + 1, FMath::Min(V.NotesFirst + Shown, V.NotesTotal), V.NotesTotal);
		P.Text(Range, EGTUIFont::Mono, 26.0f, FVector2f(BoxX + BoxW - 48.0f, NotesY + 2.0f), Label, EGTUIAlign::Right, 0.04f);
	}
	const FVector2f NotesPos(Left, NotesY + 46.0f);
	const FVector2f NotesSize(BoxW - 96.0f, 8.0f * 38.0f + 24.0f);
	P.RoundRect(NotesPos, NotesSize, 12.0f, WithAlpha(White, 0.04f), GlassEdge, 1.0f);
	for (int32 I = 0; I < Shown; ++I)
	{
		P.Text(U(V.NotesLines[static_cast<size_t>(I)]), EGTUIFont::Mono, 28.0f, FVector2f(NotesPos.X + 24.0f, NotesPos.Y + 12.0f + 38.0f * static_cast<float>(I)), White, EGTUIAlign::Left, 0.02f);
	}

	P.Text(TEXT("STICK UP DOWN  SELECT     STICK LEFT RIGHT  SCROLL     BUTTON 1  SELECT     BUTTON 2  BACK     START+COIN  CLOSE"), EGTUIFont::Mono, 22.0f, FVector2f(Left, BoxY + 928.0f), Label, EGTUIAlign::Left, 0.02f);
	// Credit footer (fixed): the creator line, and under it the URL. The URL is a pointer target (opens the browser) except in kiosk, where it is plain text.
	P.Text(TEXT("Creator: Jake Steinerman (jastman)"), EGTUIFont::Sans, 24.0f, FVector2f(Left, BoxY + 962.0f), Label, EGTUIAlign::Left, 0.02f);
	const FVector2f UrlPos(Left, BoxY + 994.0f);
	if (!S.bKioskMode)
	{
		const FGTUITarget UrlT = GTUIMakeTarget(EGTUITargetKind::SettingsRow, 90, 0);
		P.RegisterTarget(UrlT, FVector2f(UrlPos.X - 6.0f, UrlPos.Y - 4.0f), FVector2f(340.0f, 32.0f));
		P.Text(TEXT("github.com/jastman"), EGTUIFont::Sans, 24.0f, UrlPos, C.Hovered.Same(UrlT) ? White : Cyan, EGTUIAlign::Left, 0.02f);
	}
	else
	{
		P.Text(TEXT("github.com/jastman"), EGTUIFont::Sans, 24.0f, UrlPos, Label, EGTUIAlign::Left, 0.02f);
	}
}
