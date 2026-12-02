#pragma once

// Ground Truth UI (WS6, gt-ui): the one Slate widget of the booth UI. It is a leaf widget with no children: each frame it hands its
// geometry to the immediate-mode painter and the screen code (GTUIScreens) draws the current screen. It is hit-test invisible
// (the UI is gamepad only) and volatile (it repaints every frame, because the screens animate).

#include "CoreMinimal.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Input/Reply.h"
#include "Widgets/SLeafWidget.h"
#include "UI/GTUIAnim.h"
#include "UI/GTUILogic.h"
#include "UI/GTUIInput.h"
#include "UI/GTUILogos.h"

/** What the widget draws, owned by the host. Pointers may be null before the first frame; the widget then draws nothing. */
struct FGTUIView
{
	const FGTFlowSnapshot* Snapshot = nullptr;
	const FGTUIExtras* Extras = nullptr;
	const FGTUIAnimState* Anim = nullptr;
	const FGTUILogos* Logos = nullptr;
	bool bGalleryBackdrop = false;
	/** The clickable rectangles of the last painted frame (written by the paint, read by the mouse handlers). */
	FGTUIHitList Hits;
	/** The target under the pointer. */
	FGTUITarget Hovered;
	/** Where a click or hover is reported; may be null. */
	IGTUIInputSink* Sink = nullptr;
	/** False hides everything (a mission map is shown without UI). */
	bool bVisible = true;
};

class SGTUIRoot : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SGTUIRoot)
	{
		_Visibility = EVisibility::Visible;   // the mouse needs hit testing; the gamepad and keyboard never go through Slate widgets
	}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** The view must outlive the widget (the host owns both and removes the widget first). */
	void SetView(FGTUIView* InView) { View = InView; }

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
		int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override;

	// Mouse: hover and left click, hit-tested against the rectangles of the last paint (design pixels).
	virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual void OnMouseLeave(const FPointerEvent& MouseEvent) override;
	virtual bool SupportsKeyboardFocus() const override { return false; }

private:
	/** The target at a pointer position (Kind None when nothing is there). */
	FGTUITarget TargetAt(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) const;
	void SetHovered(const FGTUITarget& Target);

	FGTUITarget PressedTarget;
	FGTUIView* View = nullptr;
};
