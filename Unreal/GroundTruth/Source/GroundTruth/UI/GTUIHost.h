#pragma once

// Ground Truth UI (WS6, gt-ui): owns the UI widget, the logos and the animation state, and puts the widget on the game viewport.
// Plain C++ (not a UObject). Two ways to drive it:
//   SetLiveSource(source, extras)  the booth: the host reads the flow director's snapshot every frame.
//   SetStaticFrame(snapshot, ...)  the gallery: a fixed sample frame, settled before it is photographed.

#include "CoreMinimal.h"
#include "UI/GTUIRoot.h"

class UWorld;
class UGameViewportClient;

class FGTUIHost
{
public:
	FGTUIHost() = default;
	FGTUIHost(const FGTUIHost&) = delete;
	FGTUIHost& operator=(const FGTUIHost&) = delete;
	~FGTUIHost();

	/** Create the widget and add it to the world's game viewport (needs a viewport and Slate; false in a commandlet). */
	bool Attach(UWorld* World);
	void Detach();
	bool IsAttached() const { return Root.IsValid(); }

	/** Draw the live flow. The source must outlive the host or be cleared with SetLiveSource(nullptr, {}). */
	void SetLiveSource(const IGTFlowSnapshotSource* Source, const FGTUIExtras& Extras);
	/** Draw one fixed frame and run SettleSeconds of animation so entrances and the gauge have settled. */
	void SetStaticFrame(const FGTFlowSnapshot& Snapshot, const FGTUIExtras& Extras, bool bGalleryBackdrop, float SettleSeconds);
	void SetVisible(bool bVisible) { View.bVisible = bVisible; }
	/** Where mouse hover and clicks are reported (the flow). May be null; must outlive the host or be cleared. */
	void SetInputSink(IGTUIInputSink* Sink) { View.Sink = Sink; }
	/** Replace the extras while running (for example the keyboard-active flag or the quit hint) without restarting the animation. */
	void UpdateExtras(const FGTUIExtras& Extras) { ExtrasStore = Extras; }

	/** Once per frame: updates the animation state. */
	void Tick(float DeltaSeconds);
	/** Run animation without drawing (gallery settling). */
	void Advance(float Seconds);

	const FGTFlowSnapshot& GetCurrentSnapshot() const;
	const FGTUILogos& GetLogos() const { return Logos; }

private:
	void RefreshView();
	/** Show the system cursor on the screens where a visitor may click (not while flying or in the cinematics), hide it otherwise. */
	void UpdateCursor();

	TSharedPtr<SGTUIRoot> Root;
	TWeakObjectPtr<UGameViewportClient> Viewport;
	FGTUIView View;
	FGTUILogos Logos;
	FGTUIAnimState Anim;
	FGTFlowSnapshot StaticSnapshot;
	FGTUIExtras ExtrasStore;
	const IGTFlowSnapshotSource* Live = nullptr;
	TWeakObjectPtr<UWorld> WorldPtr;
	int32 CursorState = -1;   // -1 unknown, 0 hidden, 1 shown
};
