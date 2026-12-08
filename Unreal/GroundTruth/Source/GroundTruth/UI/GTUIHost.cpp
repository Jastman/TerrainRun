#include "UI/GTUIHost.h"
#include "UI/GTUIBingBasemap.h"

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
	Logos.WallMovieBrush = nullptr;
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
	}
	else
	{
		Logos.WallMovieBrush = nullptr;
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
