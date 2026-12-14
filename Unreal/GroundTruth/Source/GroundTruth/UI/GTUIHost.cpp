#include "UI/GTUIHost.h"
#include "UI/GTUIBingBasemap.h"
#include "Arcade/GTArcadeLoadingClip.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/App.h"
#include "GroundTruth.h"
#include "UI/GTUIFonts.h"

FGTUIHost::~FGTUIHost()
{
	Detach();
}

bool FGTUIHost::Attach(UWorld* World)
{
	if (Root.IsValid())
	{
		return true;
	}
	UGameViewportClient* GameViewport = World ? World->GetGameViewport() : nullptr;
	if (!GameViewport || !FSlateApplication::IsInitialized())
	{
		UE_LOG(LogGroundTruth, Warning, TEXT("GTUI: no game viewport or no Slate; the UI was not attached."));
		return false;
	}
	FGTUIFonts::Get();   // builds the font slots (and logs which files they use)
	Logos.Load();
	RefreshView();
	Root = SNew(SGTUIRoot);
	Root->SetView(&View);
	Viewport = GameViewport;
	WorldPtr = World;
	GameViewport->AddViewportWidgetContent(Root.ToSharedRef(), 100);
	UE_LOG(LogGroundTruth, Display, TEXT("GTUI: attached to the game viewport."));
	return true;
}

void FGTUIHost::Detach()
{
	if (Root.IsValid())
	{
		if (UGameViewportClient* GameViewport = Viewport.Get())
		{
			GameViewport->RemoveViewportWidgetContent(Root.ToSharedRef());
		}
		Root->SetView(nullptr);
		Root.Reset();
	}
	if (CursorState == 1)
	{
		// Leave the player controller as we found it.
		if (UWorld* World = WorldPtr.Get())
		{
			if (APlayerController* PC = World->GetFirstPlayerController())
			{
				PC->SetShowMouseCursor(false);
				PC->SetInputMode(FInputModeGameOnly());
			}
		}
	}
	CursorState = -1;
	bCursorInteractiveLast = false;
	LastCursorMouseX = -1.0f;
	LastCursorMouseY = -1.0f;
	CursorIdleSeconds = 10.0;
	bHadFocus = false;
	LastStateSerial = 0;
	LastBasemapMissionId.clear();
	BasemapRetryTimer = 0.0f;
	WorldPtr.Reset();
	Viewport.Reset();
	WallMovie.Close();
	LoadingClip.Close();
	Logos.WallMovieBrush = nullptr;
	Logos.LoadingClipBrush = nullptr;
	Logos.LoadingClipAlpha = 0.0f;
	Logos.Release();
}

const FGTFlowSnapshot& FGTUIHost::GetCurrentSnapshot() const
{
	return Live ? Live->GetSnapshot() : StaticSnapshot;
}

void FGTUIHost::RefreshView()
{
	View.Snapshot = &GetCurrentSnapshot();
	View.Extras = &ExtrasStore;
	View.Anim = &Anim;
	View.Logos = &Logos;
}

void FGTUIHost::SetLiveSource(const IGTFlowSnapshotSource* Source, const FGTUIExtras& Extras)
{
	Live = Source;
	ExtrasStore = Extras;
	View.bGalleryBackdrop = false;
	Anim = FGTUIAnimState();
	RefreshView();
	Anim.Snap(GetCurrentSnapshot());
}

void FGTUIHost::SetStaticFrame(const FGTFlowSnapshot& Snapshot, const FGTUIExtras& Extras, bool bGalleryBackdrop, float SettleSeconds)
{
	Live = nullptr;
	StaticSnapshot = Snapshot;
	ExtrasStore = Extras;
	View.bGalleryBackdrop = bGalleryBackdrop;
	View.Hovered = Extras.GalleryHover;
	Anim = FGTUIAnimState();
	RefreshView();
	Anim.Snap(StaticSnapshot);
	Anim.Advance(StaticSnapshot, SettleSeconds);
}

void FGTUIHost::Tick(float DeltaSeconds)
{
	RefreshView();
	const FGTFlowSnapshot& Snap = GetCurrentSnapshot();
	// [Gemini GEM-UI] Clear stale hover highlight whenever the flow changes screens.
	if (Snap.StateSerial != LastStateSerial)
	{
		LastStateSerial = Snap.StateSerial;
		View.Hovered = FGTUITarget();
	}
	Anim.Update(Snap, DeltaSeconds);
	UpdateCursor(DeltaSeconds);
	// The Wall loop movie (WALL_LOOP.md section 4): live booth only; plays while the Wall shows, paused elsewhere.
	if (Live && Root.IsValid())
	{
		WallMovie.Tick(DeltaSeconds, Snap.State == EGTFlowState::Wall);
		Logos.WallMovieBrush = WallMovie.GetBrush();
		Logos.WallMovieAspect = WallMovie.GetAspect();
		Logos.WallMovieSeconds = WallMovie.GetPlaySeconds();
		Logos.WallMovieLoopSeconds = WallMovie.GetLoopSeconds();
		TickLoadingClip(DeltaSeconds, Snap);
	}
	else
	{
		Logos.WallMovieBrush = nullptr;
		Logos.LoadingClipBrush = nullptr;
		Logos.LoadingClipAlpha = 0.0f;
	}
	// [Gemini GEM-UI] Real Bing imagery for the minimap and Recap map: request only when mission ID changes or on a 15 s retry timer (never every tick).
	if (Live && Logos.bLoaded)
	{
		const FGTMissionBrief& Mission = Snap.Mission;
		if (Mission.bValid && Mission.bHasGeoFrame && !Mission.MissionId.empty())
		{
			const bool bMissionChanged = Mission.MissionId != LastBasemapMissionId;
			BasemapRetryTimer += FMath::Clamp(DeltaSeconds, 0.0f, 1.0f);
			if (bMissionChanged || BasemapRetryTimer >= 15.0f)
			{
				LastBasemapMissionId = Mission.MissionId;
				BasemapRetryTimer = 0.0f;
				FGTBingBasemapService::Get().Request(Mission);
			}
		}
	}
	FGTBingBasemapService::Get().Poll(Logos);
}

namespace
{
	TAutoConsoleVariable<int32> GTCVarLoadingClips(TEXT("gt.Arcade.LoadingClips"), 1, TEXT("ARCADE: 1 = a place (or aircraft) with a clip in Content/GroundTruthData/UI/Clips/<id>.mp4 plays it on the loading screen; 0 = the picture, bar and lines only. -GTNoLoadingClips does the same."), ECVF_Default);
}

// ARCADE loading cutscene (Docs/GroundTruth/ARCADE_CUTSCENES.md): one clip per load, owned here like the Wall's movie. The decision (play / wait / done) is Arcade/GTArcadeLoadingClip.h; the
// flow director holds the reveal while the clip plays (IGTUIInputSink::OnUILoadingClipHold) and reports "any button" in Loading.bClipSkip.
void FGTUIHost::TickLoadingClip(float DeltaSeconds, const FGTFlowSnapshot& Snap)
{
	const FGTLoadingState& L = Snap.Loading;
	const bool bWanted = L.bActive && !L.bLaunch && !L.MissionId.empty();
	auto SendHold = [this](bool bHold) { if (bHold != bClipHoldSent) { bClipHoldSent = bHold; if (View.Sink) { View.Sink->OnUILoadingClipHold(bHold); } } };

	// Frame cost of the loading screen, with and without a clip: a line in the log when the load's cover has gone (GTCLIPCOST).
	if (bWanted)
	{
		const double Ms = static_cast<double>(DeltaSeconds) * 1000.0;
		CostSumMs += Ms; CostMaxMs = FMath::Max(CostMaxMs, Ms); ++CostFrames;
		if (Ms > 16.7) { ++CostOver16; }
		if (Ms > 33.4) { ++CostOver33; }
	}
	if (!bWanted)
	{
		if (CostFrames > 0)
		{
			UE_LOG(LogGroundTruth, Display, TEXT("GTCLIPCOST loading screen %s: %d frames, avg %.2f ms (%.0f fps), max %.1f ms, over 16.7 ms %d, over 33 ms %d"), ClipId.IsEmpty() ? TEXT("without a clip") : (bClipFilePresent ? TEXT("with the clip") : TEXT("clip file missing")), CostFrames, CostSumMs / CostFrames, 1000.0 * CostFrames / FMath::Max(1.0, CostSumMs), CostMaxMs, CostOver16, CostOver33);
			CostSumMs = 0.0; CostMaxMs = 0.0; CostFrames = 0; CostOver16 = 0; CostOver33 = 0;
		}
		if (LoadingClip.IsOpen() || LoadingClip.HasFailed()) { LoadingClip.Close(); }
		ClipId.Reset();
		bClipFilePresent = false;
		bClipLatched = false;
		ClipAlpha = 0.0f;
		SendHold(false);
		Logos.LoadingClipBrush = nullptr;
		Logos.LoadingClipAlpha = 0.0f;
		Logos.bLoadingClipSkipHint = false;
		return;
	}

	// Which clip, once per load: a Free Fly place ("freefly_matterhorn" -> matterhorn), or a mission's aircraft ("HALCYON" -> halcyon_rollout; inert until that file is copied in).
	if (ClipId.IsEmpty())
	{
		FString Key;
		const FString Mission = UTF8_TO_TCHAR(L.MissionId.c_str());
		if (GTArcade::LoadingClip::IsFreeFlyMissionId(L.MissionId.c_str())) { Key = Mission.RightChop(8).ToLower(); }
		else if (!Snap.Mission.AircraftName.empty()) { Key = FString(UTF8_TO_TCHAR(Snap.Mission.AircraftName.c_str())).ToLower() + TEXT("_rollout"); }
		ClipId = Key.IsEmpty() ? FString(TEXT("-")) : Key;
		const bool bSwitchedOn = GTCVarLoadingClips.GetValueOnGameThread() != 0 && !FParse::Param(FCommandLine::Get(), TEXT("GTNoLoadingClips"));
		const FString Path = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("GroundTruthData"), TEXT("UI"), TEXT("Clips"), Key + TEXT(".mp4"));
		bClipFilePresent = bSwitchedOn && !Key.IsEmpty() && FPaths::FileExists(Path);
		if (bClipFilePresent) { LoadingClip.Open(Path, true); }   // looping: the clips are perfect loops and repeat until the load is ready
		UE_LOG(LogGroundTruth, Display, TEXT("GTCLIP loading clip for %s: %s (%s)"), *Mission, bClipFilePresent ? *Path : TEXT("none"), !bSwitchedOn ? TEXT("switched off") : (bClipFilePresent ? TEXT("file found") : TEXT("no file")));
	}
	if (LoadingClip.IsOpen() || LoadingClip.HasFailed()) { LoadingClip.Tick(DeltaSeconds, true); }

	GTArcade::LoadingClip::FInput In;
	In.bSwitchedOn = true;
	In.bFilePresent = bClipFilePresent;
	In.bPlayerFailed = LoadingClip.HasFailed();
	In.bFramesArrived = LoadingClip.HasFrames();
	In.bClipEnded = LoadingClip.HasEnded() || bClipLatched;
	In.bSkipPressed = L.bClipSkip;
	In.bLoadReady = L.RevealSeconds >= 0.0;
	In.SecondsSinceOpen = LoadingClip.GetOpenSeconds();
	const GTArcade::LoadingClip::FDecision D = GTArcade::LoadingClip::Decide(In);
	if (D.bClipOver) { bClipLatched = true; }
	SendHold(D.bHoldReveal);

	const float Target = D.bShowClip ? 1.0f : 0.0f;
	(void)Target;
	ClipAlpha = static_cast<float>(GTArcade::LoadingClip::StepAlpha(ClipAlpha, D.bShowClip, DeltaSeconds));
	Logos.LoadingClipBrush = (ClipAlpha > 0.001f) ? LoadingClip.GetBrush() : nullptr;
	Logos.LoadingClipAspect = LoadingClip.GetAspect();
	Logos.LoadingClipAlpha = Logos.LoadingClipBrush ? ClipAlpha : 0.0f;
	Logos.bLoadingClipSkipHint = D.bShowSkipHint;
	if (D.bClipOver && ClipAlpha <= 0.001f && LoadingClip.IsOpen()) { LoadingClip.Close(); }   // release the decoder once it has faded out
}

void FGTUIHost::UpdateCursor(float DeltaSeconds)
{
	if (!Live) { return; }   // the gallery draws its own cursor and leaves the player controller alone
	const FGTFlowSnapshot& Snap = Live->GetSnapshot();
	const EGTFlowState State = Snap.State;
	const bool bLoading = Snap.Loading.bActive;   // nothing to click while the world loads
	// [Gemini GEM-UI] Single authoritative cursor policy: show only on interactive pointer screens (with kiosk 5 s idle-hide) or when the Esc quit confirmation modal is open; always hide on Loading/Drop/Launch/Fly/Acquire/Scan and attract demo.
	// ARCADE Free Fly globe (Snap.FreeFly.bGlobeActive): not a pointer screen. The trackball is the mouse, and it must turn the globe for ever rather than push a pointer to the screen's edge, so the stage hides the pointer and gives the game the mouse (its raw travel is read in Flow/GTFlowDirectorFreeFly.cpp).
	const bool bInteractiveScreen = Snap.bQuitConfirmOpen || Snap.bSettingsOpen || (!bLoading && !Snap.bAttractDemo && !Snap.FreeFly.bGlobeActive && (State == EGTFlowState::Wall || State == EGTFlowState::Choose
		|| State == EGTFlowState::Brief || State == EGTFlowState::Debrief || State == EGTFlowState::Recap));
	UWorld* World = WorldPtr.Get();
	APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
	if (!PC) { return; }   // try again next frame
	// Focus gain (and the first frame): hide the pointer at once in kiosk, and force the policy to re-apply, so the OS arrow never shows after a click-in or alt-tab.
	const bool bHasFocus = FApp::HasFocus();
	if (bHasFocus && !bHadFocus)
	{
		CursorIdleSeconds = 10.0;
		LastCursorMouseX = -1.0f;
		CursorState = -1;
		if (Snap.bKioskMode) { PC->SetShowMouseCursor(false); }
	}
	bHadFocus = bHasFocus;
	bool bWantCursor = bInteractiveScreen;
	if (bInteractiveScreen && Snap.bKioskMode)
	{
		float Mx = 0.0f, My = 0.0f;
		if (PC->GetMousePosition(Mx, My))
		{
			if (LastCursorMouseX < 0.0f)
			{
				LastCursorMouseX = Mx;
				LastCursorMouseY = My;
				CursorIdleSeconds = 10.0;
			}
			else if (FMath::Abs(Mx - LastCursorMouseX) > 1.0f || FMath::Abs(My - LastCursorMouseY) > 1.0f)
			{
				LastCursorMouseX = Mx;
				LastCursorMouseY = My;
				CursorIdleSeconds = 0.0;
			}
			else
			{
				CursorIdleSeconds += FMath::Clamp(DeltaSeconds, 0.0f, 0.25f);
			}
		}
		else
		{
			CursorIdleSeconds += FMath::Clamp(DeltaSeconds, 0.0f, 0.25f);
		}
		bWantCursor = CursorIdleSeconds < 5.0;
	}
	const int32 Want = bWantCursor ? 1 : 0;
	if (Want == CursorState && bInteractiveScreen == bCursorInteractiveLast) { return; }
	CursorState = Want;
	bCursorInteractiveLast = bInteractiveScreen;
	if (bWantCursor)
	{
		FInputModeGameAndUI Mode;
		Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		Mode.SetHideCursorDuringCapture(false);
		PC->SetInputMode(Mode);
		PC->SetShowMouseCursor(true);
	}
	else
	{
		PC->SetShowMouseCursor(false);
		if (!bInteractiveScreen)
		{
			PC->SetInputMode(FInputModeGameOnly());
		}
		View.Hovered = FGTUITarget();   // nothing is hovered while the cursor is hidden
	}
}

void FGTUIHost::Advance(float Seconds)
{
	Anim.Advance(GetCurrentSnapshot(), Seconds);
}
