#include "UI/GTUIScreenKit.h"
#include "Arcade/GTArcadeTitle.h"
#include "Arcade/GTArcadeLoadingLines.h"
#include "Arcade/GTArcadeLocations.h"
#include "Arcade/GTArcadeVersion.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

// The world loading screen, the LAUNCH beat (pre-flight, then 3-2-1) and the MISSION START banner. Same rules as the other screens:
// design pixels on 1920 x 1080, content between y = 54 and y = 940, text 22 px or larger, no disclaimer copy.
// Everything here is driven by the snapshot (Loading, Launch, StateSeconds), so it animates the same in the game and the gallery.

namespace
{
	constexpr float GTUILoadFadeInSeconds = 0.30f;     // a mission load fades in over the globe; the app start is opaque at once
	constexpr float GTUILoadEnterSeconds = 0.60f;      // content rise and fade
	constexpr float GTUILoadBarX = 58.0f;
	constexpr float GTUILoadBarY = 742.0f;
	constexpr float GTUILoadBarW = 820.0f;
	constexpr float GTUILoadBarH = 8.0f;

	float GTUIUnit(double V) { return GTUI::Clamp01(static_cast<float>(V)); }

	/** Faint terrain contour lines drifting across the lower half: a quiet "this is a map" texture that moves so the screen never reads as frozen. */
	void GTUIDrawContours(FGTUIPainter& P, float TimeSeconds, float Alpha)
	{
		using namespace GTUI;
		constexpr int32 Lines = 12;
		constexpr float Step = 48.0f;
		TArray<FVector2f> Points;
		for (int32 I = 0; I < Lines; ++I)
		{
			const float Depth = static_cast<float>(I) / static_cast<float>(Lines - 1);
			const float Y0 = 540.0f + 38.0f * static_cast<float>(I) + 40.0f * Depth;
			const float Amp = 16.0f + 26.0f * Depth;
			Points.Reset();
			for (float Xp = -24.0f; Xp <= kDesignWidth + 24.0f; Xp += Step)
			{
				const float Wave = FMath::Sin(Xp * 0.0043f + static_cast<float>(I) * 0.55f + TimeSeconds * 0.30f)
					+ 0.5f * FMath::Sin(Xp * 0.0121f - TimeSeconds * 0.22f + static_cast<float>(I) * 1.3f);
				Points.Add(FVector2f(Xp, Y0 + Amp * Wave));
			}
			P.Poly(Points, WithAlpha(Cyan, Alpha * (0.035f + 0.085f * Depth)), 2.0f, false);
		}
	}

	/** A soft light sweeping through the filled part of the bar (clipped to the fill). */
	void GTUIDrawShimmer(FGTUIPainter& P, FVector2f Pos, FVector2f Size, float TimeSeconds)
	{
		using namespace GTUI;
		if (Size.X < 24.0f) { return; }
		const float Band = 150.0f;
		const float Cycle = FMath::Frac(TimeSeconds * 0.55f);
		const float X0 = Pos.X - Band + Cycle * (Size.X + 2.0f * Band);
		P.ClipBegin(Pos, Size);
		P.Gradient(FVector2f(X0, Pos.Y), FVector2f(Band * 0.5f, Size.Y), WithAlpha(White, 0.0f), WithAlpha(White, 0.55f), false);
		P.Gradient(FVector2f(X0 + Band * 0.5f, Pos.Y), FVector2f(Band * 0.5f, Size.Y), WithAlpha(White, 0.55f), WithAlpha(White, 0.0f), false);
		P.ClipEnd();
	}

	/** The three steps follow the SHOWN bar in thirds (never the raw load stage), so the words, the markers and the bar always move together and only forward. */
	// [Gemini GEM-UI] Show "Preparing atmosphere" on non-Manhattan missions; keep "Loading buildings" for real_lantern_manhattan.
	const TCHAR* GTUIStepText(int32 Step, bool bLaunch, bool bHasBuildings, float Shown)
	{
		if (Shown >= 0.999f) { return TEXT("Ready"); }
		if (Step == 0 && Shown < 0.04f) { return bLaunch ? TEXT("Starting up") : TEXT("Preparing the route"); }
		switch (Step)
		{
		case 0: return TEXT("Streaming terrain");
		case 1: return bHasBuildings ? TEXT("Loading buildings") : TEXT("Preparing atmosphere");
		default: return TEXT("Sharpening the detail");
		}
	}
}

// ---- Loading --------------------------------------------------------------------------------------------------------------------

void FGTUIScreenKit::Loading()
{
	using namespace GTUI;
	const FGTLoadingState& L = S.Loading;
	if (!L.bActive) { return; }

	const float T = static_cast<float>(L.ElapsedSeconds);
	const float Reveal = L.RevealSeconds >= 0.0 ? Clamp01(static_cast<float>(L.RevealSeconds / GTLoadRevealSeconds)) : 0.0f;
	const float Cover = 1.0f - EaseInOutCubic(Reveal);                                   // 1 while loading, eases to 0 over the reveal
	if (Cover <= 0.002f) { return; }
	// The words, logos and bar clear in the first 40 % of the reveal; only the backdrop then dissolves into the world, so the next screen's title never lands on top of them.
	const float Content = 1.0f - SmoothStep(Clamp01(Reveal / 0.4f));
	const float FadeIn = L.bLaunch ? 1.0f : SmoothStep(Clamp01(T / GTUILoadFadeInSeconds));
	const float Backdrop = Cover * FadeIn;

	// Opaque night with a faint horizon glow, then the contour texture.
	P.ClearGroup();
	P.SetGroup(Backdrop, 0.0f);
	P.FullBleedGradient(Hex(0x0B1624), Night);
	// A mission load shows a still of that mission's Cesium terrain (UI/Loading/<mission_id>.png); the app start, or a mission without a still, shows the hero render.
	// ARCADE Free Fly: the mission id is "freefly_<place id>" and the picture is UI/Loading/<place id>.jpg; the layout is only the place's name, the bar and the status words.
	const bool bPlaceLoad = !L.bLaunch && S.Session.bFreeFly && !L.MissionName.empty();
	FString StillKey = U(L.MissionId);
	if (bPlaceLoad && StillKey.StartsWith(TEXT("freefly_"))) { StillKey = StillKey.RightChop(8); }
	// ARCADE 2-player Versus (a mission load): a split screen, player 1 teal on the left against player 2 coral on the right, so it reads from across the room.
	const bool bVersusLoad = !L.bLaunch && S.Session.bVersus && !bPlaceLoad && !L.MissionName.empty();
	const FGTUILogo* Still = (!L.bLaunch && !L.MissionId.empty()) ? C.Logos.FindLoadingStill(StillKey) : nullptr;
	const FGTUILogo& Hero = Still ? *Still : (C.Logos.KeyArt.IsValid() ? C.Logos.KeyArt : C.Logos.WallHero);   // key art (ArtSource/KeyArt) unless the mission has its own still
	if (bVersusLoad)
	{
		// Two halves with a slanted seam: thin horizontal strips, each cut a little further left as it goes down.
		constexpr float Strip = 12.0f;
		for (float Yv = 0.0f; Yv < kDesignHeight; Yv += Strip)
		{
			const float Seam = 960.0f + (540.0f - (Yv + 0.5f * Strip)) * 0.18f;
			const float Lit = 1.0f - 0.55f * (Yv / kDesignHeight);
			P.Rect(FVector2f(-480.0f, Yv), FVector2f(Seam + 480.0f, Strip + 0.5f), FRgba{0.04f * Lit + 0.02f, 0.42f * Lit + 0.06f, 0.48f * Lit + 0.07f, 1.0f});
			P.Rect(FVector2f(Seam, Yv), FVector2f(kDesignWidth - Seam + 480.0f, Strip + 0.5f), FRgba{0.62f * Lit + 0.08f, 0.17f * Lit + 0.04f, 0.10f * Lit + 0.03f, 1.0f});
		}
		P.Line(FVector2f(1057.0f, 0.0f), FVector2f(863.0f, kDesignHeight), WithAlpha(White, 0.85f), 7.0f);
		P.FullBleedGradient(FVector2f(0.0f, 600.0f), FVector2f(1920.0f, 480.0f), WithAlpha(Night, 0.0f), WithAlpha(Night, 0.55f), true);
	}
	else if (Hero.IsValid())
	{
		// WINDOWS-FIX: the backdrop covers the whole window (no bars), under the same scrims as the Wall.
		// [Gemini GEM-UI] Full-bleed scrims cover ultrawide/16:10 margins seamlessly.
		P.ImageCover(Hero.Brush.Get(), Hero.Aspect, White);
		P.FullBleedGradient(FVector2f(0.0f, 0.0f), FVector2f(1000.0f, 1080.0f), WithAlpha(Night, 0.62f), WithAlpha(Night, 0.0f), false);
		P.FullBleedGradient(FVector2f(0.0f, 640.0f), FVector2f(1920.0f, 440.0f), WithAlpha(Night, 0.0f), WithAlpha(Night, 0.78f), true);
	}
	else
	{
		P.FullBleedGradient(FVector2f(0.0f, 380.0f), FVector2f(kDesignWidth, 420.0f), WithAlpha(Cyan, 0.0f), WithAlpha(Cyan, 0.035f), true);
		GTUIDrawContours(P, T, 1.0f);
		P.FullBleedGradient(FVector2f(0.0f, 0.0f), FVector2f(1180.0f, 1080.0f), WithAlpha(Night, 0.55f), WithAlpha(Night, 0.0f), false);   // keeps the left column legible over the lines
	}

	// ARCADE loading cutscene (Arcade/GTArcadeLoadingClip.h, UI/GTUIHost.cpp): while a clip plays it covers the picture; only the place's name stays (no bar, no percentage, no lines:
	// nothing here is faked while the clip hides the load). When it ends the bar and lines fade back in over the picture.
	const float ClipA = C.Logos.LoadingClipBrush ? Clamp01(C.Logos.LoadingClipAlpha) : 0.0f;
	if (ClipA > 0.002f)
	{
		P.ImageCover(C.Logos.LoadingClipBrush, C.Logos.LoadingClipAspect, WithAlpha(White, ClipA));
		P.FullBleedGradient(FVector2f(0.0f, 0.0f), FVector2f(900.0f, 1080.0f), WithAlpha(Night, 0.42f * ClipA), WithAlpha(Night, 0.0f), false);
		P.FullBleedGradient(FVector2f(0.0f, 560.0f), FVector2f(1920.0f, 520.0f), WithAlpha(Night, 0.0f), WithAlpha(Night, 0.85f * ClipA), true);   // the bar sits over the clip's lower part
	}
	const float Plain = 1.0f - ClipA;

	// Content rises in once, staggered; during the reveal it only fades with the cover.
	auto Rise = [&](float Delay, bool bClipSafe = false)
	{
		const float E = EaseOutCubic(Clamp01((T - Delay) / GTUILoadEnterSeconds));
		P.SetGroup(E * Content * (bClipSafe ? 1.0f : Plain), (1.0f - E) * kEnterRisePx);
	};

	Rise(0.0f);
	if (!bPlaceLoad && !bVersusLoad) { DrawLogoPair(FVector2f(58.0f, 50.0f), 67.0f, 54.0f, EGTUIAlign::Left); }

	// Bar geometry: bottom left over the picture (and over a Free Fly clip), or centred under the two aircraft of a Versus load.
	const float BarX = bVersusLoad ? 460.0f : GTUILoadBarX;
	const float BarY = bVersusLoad ? 868.0f : (bPlaceLoad ? 868.0f : GTUILoadBarY);
	const float BarW = bVersusLoad ? 1000.0f : GTUILoadBarW;
	const float BarH = GTUILoadBarH;

	Rise(0.12f, true);
	if (bVersusLoad)
	{
		const FString Name = U(L.MissionName).ToUpper();
		P.Text(TEXT("VERSUS"), EGTUIFont::Display, 200.0f, FVector2f(0.5f * kDesignWidth, 70.0f), White, EGTUIAlign::Center, 0.04f, true);
		P.Text(TEXT("PLAYER 1"), EGTUIFont::Display, 64.0f, FVector2f(470.0f, 318.0f), Hex(0x6FF0F5), EGTUIAlign::Center, 0.04f, true);
		P.Text(TEXT("VS"), EGTUIFont::Display, 64.0f, FVector2f(0.5f * kDesignWidth, 318.0f), Amber, EGTUIAlign::Center, 0.04f, true);
		P.Text(TEXT("PLAYER 2"), EGTUIFont::Display, 64.0f, FVector2f(1450.0f, 318.0f), Hex(0xFF9A78), EGTUIAlign::Center, 0.04f, true);
		const EGTAircraftId A1 = S.Session.Players[0].Aircraft, A2 = S.Session.Players[1].Aircraft;
		DrawSilhouette(A1, FVector2f(320.0f, 406.0f), FVector2f(300.0f, 188.0f), Hex(0x6FF0F5), 90.0f);    // nose to the right
		DrawSilhouette(A2, FVector2f(1300.0f, 406.0f), FVector2f(300.0f, 188.0f), Hex(0xFF9A78), -90.0f);   // nose to the left
		P.Label(TEXT("Mission"), FVector2f(0.5f * kDesignWidth - 60.0f, 654.0f));
		const TArray<FString> NameLines = P.Wrap(Name, EGTUIFont::Display, 76.0f, 1700.0f);
		if (NameLines.Num() > 0) { P.Text(NameLines[0], EGTUIFont::Display, 76.0f, FVector2f(0.5f * kDesignWidth, 684.0f), White, EGTUIAlign::Center, 0.0f, true); }
	}
	else if (L.bLaunch || L.MissionName.empty())
	{
		P.Text(TEXT("TERRAIN"), EGTUIFont::Display, 170.0f, FVector2f(58.0f, 290.0f), White, EGTUIAlign::Left, 0.0f, true);
		P.Text(TEXT("RUN"), EGTUIFont::Display, 170.0f, FVector2f(58.0f, 290.0f + 150.0f), Amber, EGTUIAlign::Left, 0.0f, true);
		GTArcade::DrawWordmarkBesideText(P, FString(TEXT("RUN")), EGTUIFont::Display, 170.0f, FVector2f(58.0f, 290.0f + 150.0f));   // ARCADE in pixel italics
	}
	else
	{
		if (bPlaceLoad) { P.Text(TEXT("FREE FLY"), EGTUIFont::Mono, 28.0f, FVector2f(62.0f, 324.0f), Amber, EGTUIAlign::Left, 0.32f); }   // ARCADE Free Fly: a letterspaced HUD label above the place's name
		else { P.Label(TEXT("Loading mission"), FVector2f(58.0f, 330.0f)); }
		const FString Name = U(L.MissionName).ToUpper();
		const TArray<FString> Lines = P.Wrap(Name, EGTUIFont::Display, 120.0f, 1280.0f);
		float Yn = 372.0f;
		for (int32 I = 0; I < FMath::Min(Lines.Num(), 2); ++I)
		{
			P.Text(Lines[I], EGTUIFont::Display, 120.0f, FVector2f(58.0f, Yn), I == 0 ? White : Amber, EGTUIAlign::Left, 0.0f, true);
			Yn += 112.0f;
		}
		if (bPlaceLoad)
		{
			// Country or state directly beneath the place name, in HUD amber.
			const FString Region = FString(UTF8_TO_TCHAR(GTArcade::RegionForId(TCHAR_TO_UTF8(*StillKey.ToLower())))).ToUpper();
			if (!Region.IsEmpty()) { P.Text(Region, EGTUIFont::Display, 56.0f, FVector2f(62.0f, Yn + 4.0f), Amber, EGTUIAlign::Left, 0.0f, true); }
		}
	}

	// Stage line, percentage, bar.
	Rise(0.26f, true);   // ARCADE: the bar, percentage and words stay on top of a playing loading clip (a dark backing keeps them readable)
	if (ClipA > 0.002f) { P.RoundRect(FVector2f(BarX - 24.0f, BarY - 84.0f), FVector2f(BarW + 48.0f, 168.0f), 16.0f, WithAlpha(Night, 0.55f * ClipA), WithAlpha(Night, 0.0f), 0.0f); }
	const float RevealFill = EaseOutCubic(Clamp01(Reveal / 0.4f));
	const float Shown = Clamp01(FMath::Lerp(GTUIUnit(L.Progress), 1.0f, RevealFill));
	const bool bAllDone = Shown >= 0.999f;
	const bool bHasBuildings = (L.MissionId == "real_lantern_manhattan");
	const int32 Cur = FMath::Clamp(FMath::FloorToInt(Shown * 3.0f), 0, 2);
	{
		// The stage words ease in and out as the bar crosses each third (no hard swap); the last one stays and gives way to "Ready".
		const float Frac = Clamp01(Shown * 3.0f - static_cast<float>(Cur));
		const float In = SmoothStep(Clamp01(Frac / 0.16f));
		const float Out = (Cur == 2 || bAllDone) ? 1.0f : SmoothStep(Clamp01((1.0f - Frac) / 0.16f));
		const float WordA = bAllDone ? 1.0f : FMath::Min(In, Out);
		P.Label(FString(GTUIStepText(Cur, L.bLaunch || S.Session.bFreeFly, bHasBuildings, Shown)).ToUpper(), FVector2f(BarX, BarY - 52.0f + 7.0f * (1.0f - WordA)), WithAlpha(Label, WordA));   // ARCADE Free Fly: no route to prepare, so the first words are the app start's
	}
	P.Text(FString::Printf(TEXT("%d%%"), FMath::Clamp(FMath::FloorToInt(Shown * 100.0f + 0.001f), 0, 100)), EGTUIFont::Mono, 28.0f,
		FVector2f(BarX + BarW, BarY - 56.0f), White, EGTUIAlign::Right, 0.04f);   // missions and Free Fly places alike

	const FVector2f BarPos(BarX, BarY);
	P.RoundRect(BarPos, FVector2f(BarW, BarH), 0.5f * BarH, WithAlpha(White, bPlaceLoad ? 0.22f : 0.10f), WithAlpha(White, 0.0f), 0.0f);
	const float FillW = FMath::Max(BarH, BarW * Shown);
	P.RoundRect(BarPos, FVector2f(FillW, BarH), 0.5f * BarH, Amber, WithAlpha(Amber, 0.0f), 0.0f);
	GTUIDrawShimmer(P, BarPos, FVector2f(FillW, BarH), T);
	P.Dot(FVector2f(BarPos.X + FillW, BarPos.Y + 0.5f * BarH), 5.0f + 2.0f * FMath::Sin(T * 5.0f), WithAlpha(Amber, 0.35f));   // a soft glow at the leading edge

	// Three steps under the bar: done, current (breathing ring) and still to come.
	Rise(0.40f, bPlaceLoad);
	if (bPlaceLoad)
	{
		// ARCADE Free Fly: a playful line rotates under the bar (decoration only; the words above and the percentage are the real status).
		const FString PlaceId = StillKey.ToLower();
		const double Elapsed = static_cast<double>(L.ElapsedSeconds);
		const float Ph = static_cast<float>(GTArcade::LoadingLinePhase(Elapsed));
		const float LineA = Elapsed < 0.0 ? 0.0f : SmoothStep(Clamp01(Ph / 0.12f)) * (1.0f - SmoothStep(Clamp01((Ph - 0.88f) / 0.12f)));
		const FString Line = FString(UTF8_TO_TCHAR(GTArcade::LoadingLineFor(TCHAR_TO_UTF8(*PlaceId), GTArcade::LoadingLineSlot(Elapsed))));
		P.Text(Line, EGTUIFont::Sans, 28.0f, FVector2f(BarX, BarY + 34.0f + 6.0f * (1.0f - LineA)), WithAlpha(Text, 0.85f * LineA), EGTUIAlign::Left);
	}
	if (!bPlaceLoad && !bVersusLoad)
	{
		// [Gemini GEM-UI] Show "Atmosphere" on non-Manhattan missions; keep "Buildings" on Manhattan.
		const TCHAR* Steps[3] = { TEXT("Terrain"), bHasBuildings ? TEXT("Buildings") : TEXT("Atmosphere"), TEXT("Detail") };
		float Xs = GTUILoadBarX;
		const float Ys = GTUILoadBarY + 44.0f;
		for (int32 I = 0; I < 3; ++I)
		{
			// Every marker is a continuous function of the shown bar: its own third fills 0..1, so nothing pops or swaps.
			const float Fi = Clamp01(Shown * 3.0f - static_cast<float>(I));
			const float Active = SmoothStep(Clamp01(Fi / 0.15f));                  // pending -> started
			const float Done = EaseOutCubic(Clamp01((Fi - 0.8f) / 0.2f));          // last fifth: fills and ticks
			const bool bNow = !bAllDone && I == Cur;
			const FVector2f Mid(Xs + 11.0f, Ys + 15.0f);
			P.Circle(Mid, 10.0f, WithAlpha(White, 0.35f * (1.0f - Active)), 2.0f, 32);
			if (Active > 0.0f && Done < 1.0f)
			{
				const float Breath = bNow ? 0.5f + 0.5f * FMath::Sin(T * 4.2f) : 0.0f;
				P.Dot(Mid, 7.0f * Active * (1.0f - Done), Amber);
				P.Circle(Mid, 10.0f + 4.0f * Breath, WithAlpha(Amber, Active * (0.85f - 0.45f * Breath)), 2.0f, 32);
			}
			if (Done > 0.0f)
			{
				P.Dot(Mid, 11.0f * Done, Amber);
				P.CheckMark(Mid, 9.0f * Done, WithAlpha(Night, Done), 2.5f);
			}
			const FRgba StepColor = WithAlpha(Text, 0.45f + 0.55f * Active);
			const FVector2f Size = P.Text(FString(Steps[I]).ToUpper(), EGTUIFont::Mono, 24.0f, FVector2f(Xs + 34.0f, Ys), StepColor, EGTUIAlign::Left, 0.06f);
			Xs += 34.0f + Size.X + 56.0f;
		}
	}

	if (ClipA > 0.01f)
	{
		P.ClearGroup();
		P.SetGroup(ClipA * Content, 0.0f);
		if (C.Logos.bLoadingClipSkipHint) { P.Text(CabinetPrompts() ? TEXT("PRESS BUTTON 1 TO SKIP") : TEXT("PRESS CONFIRM TO SKIP"), EGTUIFont::Mono, 24.0f, FVector2f(kDesignWidth - 58.0f, 964.0f), WithAlpha(White, 0.80f), EGTUIAlign::Right, 0.06f); }
		if (bPlaceLoad) { P.Text(TEXT("Imagery: Google Photorealistic 3D Tiles via Cesium"), EGTUIFont::Sans, 22.0f, FVector2f(58.0f, 964.0f), WithAlpha(White, 0.60f), EGTUIAlign::Left); }
	}
	if (L.bTimedOut)
	{
		Rise(0.0f);
		P.Text(TEXT("Taking longer than usual. Starting with what has streamed."), EGTUIFont::Sans, 26.0f, FVector2f(GTUILoadBarX, GTUILoadBarY + 104.0f), Amber);
	}
	P.ClearGroup();
}

// ---- Version label --------------------------------------------------------------------------------------------------------------

void FGTUIScreenKit::VersionTag()
{
	using namespace GTUI;
	const FGTLoadingState& L = S.Loading;
	const bool bBoot = L.bActive && L.bLaunch;
	const bool bWall = S.State == EGTFlowState::Wall && !L.bActive && !S.bAttractDemo;
	if (!bBoot && !bWall) { return; }
	float Alpha = 1.0f;
	if (bBoot)
	{
		const float Reveal = L.RevealSeconds >= 0.0 ? Clamp01(static_cast<float>(L.RevealSeconds / GTLoadRevealSeconds)) : 0.0f;
		Alpha = 1.0f - SmoothStep(Clamp01(Reveal / 0.4f));
	}
	if (Alpha <= 0.01f) { return; }
	// The install's version.json (one folder above the packaged project folder), read once; a development run has none.
	static FString VersionStr;
	static bool bRead = false;
	if (!bRead)
	{
		bRead = true;
		FString Json;
		FFileHelper::LoadFileToString(Json, *FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), TEXT(".."), TEXT("version.json"))));
		VersionStr = U(GTArcade::VersionTextFromJson(std::string(TCHAR_TO_UTF8(*Json))));
	}
	P.ClearGroup();
	P.SetGroup(Alpha, 0.0f);
	P.Text(VersionStr, EGTUIFont::Mono, 22.0f, FVector2f(kDesignWidth - 16.0f, kDesignHeight - 38.0f), WithAlpha(Label, 0.85f), EGTUIAlign::Right, 0.04f);
	P.ClearGroup();
}

// ---- Launch (pre-flight, then 3-2-1) --------------------------------------------------------------------------------------------

void FGTUIScreenKit::Launch()
{
	using namespace GTUI;
	const FGTLaunchState& Q = S.Launch;
	const bool bCounting = Q.Phase >= 1;

	// ARCADE ghost intro (Arcade/GTArcadeCamera.h): the camera is up close on the ghost aircraft; the only thing on screen is one line, SCORE TO BEAT and the best stored score
	// (no scrims, no hint, nothing else: the Launch chrome below is not drawn).
	if (Q.bIntro)
	{
		P.ClearGroup();
		const float Fade = Clamp01(static_cast<float>(Q.IntroAlpha));
		P.SetGroup(Fade, 0.0f);
		const FString Score = Q.IntroScore >= 0 ? U(FormatCount(Q.IntroScore)) : FString(TEXT("-----"));
		P.Text(TEXT("SCORE TO BEAT: ") + Score, EGTUIFont::Display, 96.0f, FVector2f(0.5f * kDesignWidth, 936.0f), White, EGTUIAlign::Center, 0.02f, true);
		P.ClearGroup();
		return;
	}

	// Light scrims only: the live view (the aircraft on the line, the camera settling behind it) is the picture.
	{
		// The Brief's 0.45 wash fades out over the first 0.8 s of Launch (2D Brief, 2026-11-19).
		// [Gemini GEM-UI] Full-bleed wash and scrims cover ultrawide/16:10 margins seamlessly.
		const float T = 1.0f - FMath::Clamp(static_cast<float>(S.StateSeconds) / 0.8f, 0.0f, 1.0f);
		if (T > 0.0f) { P.FullBleed(WithAlpha(Night, 0.45f * T * T * (3.0f - 2.0f * T))); }
	}
	P.FullBleedGradient(FVector2f(0.0f, 0.0f), FVector2f(1920.0f, 280.0f), WithAlpha(Night, 0.60f), WithAlpha(Night, 0.0f), true);
	P.FullBleedGradient(FVector2f(0.0f, 720.0f), FVector2f(1920.0f, 360.0f), WithAlpha(Night, 0.0f), WithAlpha(Night, 0.72f), true);

	Enter(0);
	const FString Aircraft = S.Mission.bValid ? U(S.Mission.AircraftName) : FString();
	P.Label(bCounting ? (S.Session.bFreeFly ? TEXT("Flight starts in") : TEXT("Mission starts in")) : TEXT("Pre-flight"), FVector2f(58.0f, 54.0f));   // ARCADE Free Fly has no mission
	if (S.Mission.bValid)
	{
		P.Text((Aircraft + TEXT(" ") + U(kMiddleDot) + TEXT(" ") + U(VisitorMissionName(S))).ToUpper(), EGTUIFont::Display, 72.0f, FVector2f(58.0f, 82.0f), White, EGTUIAlign::Left, 0.0f, true);
	}

	if (!bCounting)
	{
		// The takeoff beat: four checks tick off in turn, driven by the readiness the controller reports.
		Enter(1);
		const TCHAR* Checks[4] = { TEXT("Terrain loaded"), TEXT("Route loaded"), TEXT("Flight systems"), TEXT("Mission ready") };   // 2026-11-19 freeze: was "Radar link"
		if (S.Session.bFreeFly) { Checks[1] = TEXT("Aircraft loaded"); Checks[3] = TEXT("Ready to fly"); }   // ARCADE Free Fly: there is no route and no mission
		float Y = 690.0f;
		for (int32 I = 0; I < 4; ++I)
		{
			const float Done = Clamp01(static_cast<float>(Q.Readiness) * 4.0f - static_cast<float>(I));
			const float Pop = EaseOutCubic(Done);
			const FVector2f Mid(58.0f + 17.0f, Y + 17.0f);
			if (Done >= 1.0f)
			{
				P.Dot(Mid, 15.0f, Green);
				P.CheckMark(Mid, 11.0f, Night, 3.0f);
			}
			else
			{
				const float Spin = A.TimeSeconds * 6.0f + static_cast<float>(I);
				P.Circle(Mid, 15.0f, WithAlpha(White, 0.30f), 2.0f, 32);
				P.Dot(Mid + FVector2f(FMath::Cos(Spin), FMath::Sin(Spin)) * 15.0f, 3.5f, WithAlpha(Amber, 0.5f + 0.5f * Pop));
			}
			P.Text(FString(Checks[I]).ToUpper(), EGTUIFont::Mono, 28.0f, FVector2f(58.0f + 50.0f, Y + 2.0f),
				Done >= 1.0f ? White : WithAlpha(Label, 0.75f), EGTUIAlign::Left, 0.06f, true);
			Y += 52.0f;
		}
		Enter(2);
		P.Text(TEXT("TAKING OFF"), EGTUIFont::Display, 96.0f, FVector2f(kDesignWidth - kMargin, 800.0f), Amber, EGTUIAlign::Right, 0.0f, true);
		EndEnter();
		return;
	}

	// The 3-2-1: a big number in the middle with a ring that drains over each second.
	P.ClearGroup();
	const float Phase = Clamp01(static_cast<float>(Q.CountPhase));
	const float In = EaseOutCubic(Clamp01(Phase / 0.18f));
	const float Out = 1.0f - 0.55f * SmoothStep(Clamp01((Phase - 0.82f) / 0.18f));
	const float Pulse = 1.0f + 0.16f * (1.0f - In);                   // lands from slightly large
	const FVector2f Centre(0.5f * kDesignWidth, 0.5f * kDesignHeight + 10.0f);
	const float Radius = 232.0f;
	P.SetGroup(In * Out, 0.0f);
	P.Dot(Centre, Radius, WithAlpha(Night, 0.42f));
	P.Circle(Centre, Radius, WithAlpha(White, 0.16f), 3.0f, 96);
	// The draining arc: starts full at the top and runs counter-clockwise to nothing by the end of the digit.
	{
		TArray<FVector2f> Arc;
		const float Left = 1.0f - Phase;
		const int32 Segs = FMath::Max(2, FMath::CeilToInt(96.0f * Left));
		for (int32 I = 0; I <= Segs; ++I)
		{
			const float Ang = -0.5f * PI + 2.0f * PI * Left * (static_cast<float>(I) / static_cast<float>(Segs));
			Arc.Add(Centre + FVector2f(FMath::Cos(Ang), FMath::Sin(Ang)) * Radius);
		}
		P.Poly(Arc, Amber, 7.0f, false);
	}
	// [Gemini GEM-UI] Quantize 3-2-1 pulse font size to 8 px steps so Slate doesn't rasterize ~100 giant glyphs right before Fly.
	const float DigitPx = FMath::RoundToFloat((330.0f * Pulse) / 8.0f) * 8.0f;
	P.Text(FString::FromInt(FMath::Clamp(Q.Count, 1, 9)), EGTUIFont::Display, DigitPx, FVector2f(Centre.X, Centre.Y - 0.62f * DigitPx), White, EGTUIAlign::Center, 0.0f, true);
	P.ClearGroup();

	// Three ticks under the ring: the digits already counted fill in.
	P.SetGroup(In, 0.0f);
	for (int32 I = 0; I < 3; ++I)
	{
		const bool bPassed = (3 - Q.Count) > I || (3 - Q.Count) == I;
		const bool bLive = (3 - Q.Count) == I;
		const FVector2f Mid(Centre.X + (static_cast<float>(I) - 1.0f) * 44.0f, Centre.Y + Radius + 54.0f);
		P.Dot(Mid, bLive ? 9.0f : 7.0f, bPassed ? Amber : WithAlpha(White, 0.25f));
	}
	P.ClearGroup();
}

// ---- Mission start banner (the first moments of Fly) ---------------------------------------------------------------------------

void FGTUIScreenKit::MissionStartBanner()
{
	using namespace GTUI;
	const float T = static_cast<float>(S.StateSeconds);
	const float Len = static_cast<float>(GTMissionStartBannerSeconds);
	if (T < 0.0f || T >= Len) { return; }
	const float In = EaseOutCubic(Clamp01(T / 0.35f));
	const float Out = 1.0f - EaseInOutCubic(Clamp01((T - (Len - 0.45f)) / 0.45f));
	const float Alpha = In * Out;
	const float Rise = (1.0f - In) * 30.0f;
	const FVector2f Centre(0.5f * kDesignWidth, 330.0f);

	P.ClearGroup();
	P.SetGroup(Alpha, Rise);
	P.Gradient(FVector2f(0.0f, Centre.Y - 120.0f), FVector2f(kDesignWidth, 130.0f), WithAlpha(Night, 0.0f), WithAlpha(Night, 0.40f), true);
	P.Gradient(FVector2f(0.0f, Centre.Y + 10.0f), FVector2f(kDesignWidth, 130.0f), WithAlpha(Night, 0.40f), WithAlpha(Night, 0.0f), true);
	P.Text(TEXT("MISSION START"), EGTUIFont::Display, 128.0f, FVector2f(Centre.X, Centre.Y - 80.0f), White, EGTUIAlign::Center, 0.02f, true);
	// An amber rule grows out from the middle while the words hold.
	const float Grow = EaseOutCubic(Clamp01(T / 0.55f));
	const float Half = 360.0f * Grow;
	P.Rect(FVector2f(Centre.X - Half, Centre.Y + 62.0f), FVector2f(2.0f * Half, 4.0f), Amber);
	P.ClearGroup();
}
