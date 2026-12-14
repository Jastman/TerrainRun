#pragma once

// Ground Truth UI (WS6, gt-ui): owns the UI widget, the logos and the animation state, and puts the widget on the game viewport.
// Plain C++ (not a UObject). Two ways to drive it:
//   SetLiveSource(source, extras)  the booth: the host reads the flow director's snapshot every frame.
//   SetStaticFrame(snapshot, ...)  the gallery: a fixed sample frame, settled before it is photographed.

#include "CoreMinimal.h"
#include "UI/GTUIRoot.h"
#include "UI/GTWallMovie.h"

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
	/** Single authoritative cursor owner: show on interactive screens (with kiosk 5 s idle-hide), always hide during Loading/Drop/Launch/Fly/Acquire/Scan. */
	void UpdateCursor(float DeltaSeconds);

	TSharedPtr<SGTUIRoot> Root;
	TWeakObjectPtr<UGameViewportClient> Viewport;
	FGTUIView View;
	FGTUILogos Logos;
	FGTWallMovie WallMovie;   // live booth only (never the gallery)
	FGTWallMovie LoadingClip; // ARCADE loading cutscene: a one-shot clip per place / aircraft (UI/GTWallMovie.h), live booth only
	void TickLoadingClip(float DeltaSeconds, const FGTFlowSnapshot& Snap);
	FString ClipId;           // the clip asked for in the current load ("matterhorn"); empty = not yet asked
	bool bClipFilePresent = false;
	bool bClipHoldSent = false;
	bool bClipLatched = false;   // the clip was over once in this load: it never comes back (the player is closed afterwards)
	float ClipAlpha = 0.0f;
	bool bClipWasActive = false;
	// Frame cost of the loading screen (GTCLIPCOST in the log), with and without a clip.
	double CostSumMs = 0.0;
	double CostMaxMs = 0.0;
	int32 CostFrames = 0;
	int32 CostOver16 = 0;
	int32 CostOver33 = 0;
	FGTUIAnimState Anim;
	FGTFlowSnapshot StaticSnapshot;
	FGTUIExtras ExtrasStore;
	const IGTFlowSnapshotSource* Live = nullptr;
	TWeakObjectPtr<UWorld> WorldPtr;
	int32 CursorState = -1;   // -1 unknown, 0 hidden, 1 shown
	// [Gemini GEM-UI] Cursor idle-hide tracking, state-transition hover clear, and throttled Bing basemap requests.
	bool bCursorInteractiveLast = false;
	float LastCursorMouseX = -1.0f;
	float LastCursorMouseY = -1.0f;
	double CursorIdleSeconds = 10.0;   // starts "idle": in kiosk the pointer is hidden from the first frame, and again whenever the window gains focus
	bool bHadFocus = false;
	uint32 LastStateSerial = 0;
	std::string LastBasemapMissionId;
	float BasemapRetryTimer = 0.0f;
};
