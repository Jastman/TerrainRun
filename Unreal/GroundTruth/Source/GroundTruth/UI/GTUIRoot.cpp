#include "UI/GTUIRoot.h"

#include "InputCoreTypes.h"
#include "Input/Events.h"
#include "Layout/Geometry.h"
#include "UI/GTUIPainter.h"
#include "UI/GTUIScreens.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

namespace
{
	/** -GTHideUI paints no booth UI at all, for art captures of the bare 3D view (the mode card pictures, 2026-12-07). Development only; the keys still work. */
	bool GTUIPaintHidden()
	{
		static const bool bHidden = FParse::Param(FCommandLine::Get(), TEXT("GTHideUI"));
		return bHidden;
	}
}

void SGTUIRoot::Construct(const FArguments& InArgs)
{
	// The screens animate, so repaint every frame instead of waiting for an invalidation.
	ForceVolatile(true);
}

FVector2D SGTUIRoot::ComputeDesiredSize(float LayoutScaleMultiplier) const
{
	return FVector2D(GTUI::kDesignWidth, GTUI::kDesignHeight);
}

int32 SGTUIRoot::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
	int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	if (!View || !View->bVisible || !View->Snapshot || !View->Extras || !View->Anim || !View->Logos || GTUIPaintHidden())
	{
		return LayerId;
	}
	View->Hits.Reset();   // rebuilt by this paint
	FGTUIPainter Painter(AllottedGeometry, OutDrawElements, LayerId);
	const FGTUIPaintContext Context{ *View->Snapshot, *View->Extras, *View->Anim, *View->Logos, View->bGalleryBackdrop, &View->Hits, View->Hovered };
	GTUIPaintScreen(Painter, Context);
	return Painter.GetLayer() + 1;
}

FGTUITarget SGTUIRoot::TargetAt(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) const
{
	if (!View || !View->bVisible) { return FGTUITarget(); }
	// Pointer to widget-local Slate units, then back through the letterbox to design pixels (the inverse of FGTUIPainter::ToLocal).
	const FVector2f Local = MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition());
	const FVector2f Size = MyGeometry.GetLocalSize();
	const float Scale = FMath::Max(0.001f, FMath::Min(Size.X / GTUI::kDesignWidth, Size.Y / GTUI::kDesignHeight));
	const FVector2f Origin(0.5f * (Size.X - GTUI::kDesignWidth * Scale), 0.5f * (Size.Y - GTUI::kDesignHeight * Scale));
	const FVector2f Design = (Local - Origin) / Scale;
	return View->Hits.Resolve(Design.X, Design.Y);
}

void SGTUIRoot::SetHovered(const FGTUITarget& Target)
{
	if (!View) { return; }
	const bool bChanged = !View->Hovered.Same(Target) || (Target.Kind == EGTUITargetKind::ReplayScrub);
	View->Hovered = Target;
	if (bChanged && View->Sink) { View->Sink->OnUIPointerHover(Target); }
}

FReply SGTUIRoot::OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	// WINDOWS-REVIEW 2026-11-29 (Jake: on mission select "the highlighted option seems to jump around"): Slate sends a SYNTHETIC cursor move (same position, zero
	// delta) every time the UI changes under a resting pointer. The Choose globe turns and slides pins under a pointer that is not moving, so hover picked the pin
	// now under it, the globe turned toward that pin, the next pin slid under the pointer, and so on. Only a pointer that really moved may change the hover.
	if (MouseEvent.GetCursorDelta().IsNearlyZero()) { return FReply::Unhandled(); }
	SetHovered(TargetAt(MyGeometry, MouseEvent));
	return FReply::Unhandled();
}

FReply SGTUIRoot::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton) { return FReply::Unhandled(); }
	PressedTarget = TargetAt(MyGeometry, MouseEvent);
	return PressedTarget.IsNone() ? FReply::Unhandled() : FReply::Handled();
}

FReply SGTUIRoot::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton) { return FReply::Unhandled(); }
	const FGTUITarget Target = TargetAt(MyGeometry, MouseEvent);
	const FGTUITarget Pressed = PressedTarget;
	PressedTarget = FGTUITarget();
	// A click is a press and a release on the same target (a scrubber counts as the same target wherever on the bar).
	if (!Target.IsNone() && Pressed.Same(Target) && View && View->Sink)
	{
		View->Sink->OnUIPointerClick(Target);
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

void SGTUIRoot::OnMouseLeave(const FPointerEvent& MouseEvent)
{
	PressedTarget = FGTUITarget();
	SetHovered(FGTUITarget());
}
