#include "UI/GTUIHost.h"
#include "UI/GTUIBingBasemap.h"

#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Framework/Application/SlateApplication.h"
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
	WorldPtr.Reset();
	Viewport.Reset();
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
	Anim.Update(GetCurrentSnapshot(), DeltaSeconds);
	UpdateCursor();
	// Real Bing imagery for the minimap and Recap map (through Cesium ion; the baked map stays when it cannot be fetched).
	if (Live && Logos.bLoaded) { FGTBingBasemapService::Get().Request(Live->GetSnapshot().Mission); }
	FGTBingBasemapService::Get().Poll(Logos);
}

void FGTUIHost::UpdateCursor()
{
	if (!Live) { return; }   // the gallery draws its own cursor and leaves the player controller alone
	const EGTFlowState State = Live->GetSnapshot().State;
	const bool bLoading = Live->GetSnapshot().Loading.bActive;   // nothing to click while the world loads
	const bool bWantCursor = !bLoading && (State == EGTFlowState::Wall || State == EGTFlowState::Choose || State == EGTFlowState::Brief
		|| State == EGTFlowState::Debrief || State == EGTFlowState::Recap);
	const int32 Want = bWantCursor ? 1 : 0;
	if (Want == CursorState) { return; }
	UWorld* World = WorldPtr.Get();
	APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
	if (!PC) { return; }   // try again next frame
	CursorState = Want;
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
		PC->SetInputMode(FInputModeGameOnly());
		View.Hovered = FGTUITarget();   // nothing is hovered while the cursor is hidden
	}
}

void FGTUIHost::Advance(float Seconds)
{
	Anim.Advance(GetCurrentSnapshot(), Seconds);
}
