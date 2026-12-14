#pragma once

// Ground Truth UI (WS6, gt-ui): an immediate-mode painter over a Slate window element list. One SLeafWidget (SGTUIRoot) hands it
// its geometry each frame; the screens draw in DESIGN pixels on a 1920 x 1080 canvas that is scaled to the widget and centred
// (letterboxed, never stretched), so a layout means the same thing at 1080p, 1440p and 4K. Colours come from GTUITokens.h and are
// converted from sRGB to the linear values Slate expects (gt.UI.LinearTokens 1 skips the conversion if the screenshots show the
// colours too light).
//
// Everything is hit-test invisible: the UI is gamepad only.

#include "CoreMinimal.h"
#include "Layout/Geometry.h"
#include "Rendering/DrawElements.h"
#include "UI/GTUIFonts.h"
#include "UI/GTUIInput.h"
#include "UI/GTUITokens.h"

struct FSlateBrush;

enum class EGTUIAlign : uint8 { Left, Center, Right };

/** sRGB token to the FLinearColor Slate wants. */
FLinearColor GTUIToLinear(const GTUI::FRgba& Color);

/** Options of a prompt pill. */
struct FGTUIPromptOpts
{
	const GTUI::FRgba* Edge = nullptr;
	bool bPulse = false;
	float Phase = 0.0f;
	/** A small secondary line under the label (the other device's equivalent). Empty for a one-line pill. */
	FString SecondLine;
	/** What a click on the pill does; None draws a pill that is not clickable. */
	FGTUITarget Target;
};

class FGTUIPainter
{
public:
	FGTUIPainter(const FGeometry& InGeometry, FSlateWindowElementList& InElements, int32 InLayer);

	/** The widget size in Slate units, and the design-to-Slate scale and offset of the letterboxed canvas. */
	FVector2f GetLocalSize() const { return WidgetSize; }
	float GetScale() const { return Scale; }
	/** ARCADE Versus split screen: draw the next elements in a sub-rectangle of the widget (Slate units), the 16:9 design canvas letterboxed inside it; ResetView() returns to the whole widget. */
	void SetView(FVector2f OriginLocal, FVector2f SizeLocal, FVector2f DesignSize = FVector2f(GTUI::kDesignWidth, GTUI::kDesignHeight));
	void ResetView();
	/** Highest layer used so far; return it from OnPaint. */
	int32 GetLayer() const { return Layer; }

	/** The clickable rectangles of this frame (cleared by the owner before painting) and the target the pointer is over. */
	void SetHitList(FGTUIHitList* InHits) { Hits = InHits; }
	void SetHovered(const FGTUITarget& InHovered) { Hovered = InHovered; }
	/** Registers a clickable rectangle in design pixels. */
	void RegisterTarget(const FGTUITarget& Target, FVector2f Pos, FVector2f Size);
	bool IsHovered(const FGTUITarget& Target) const { return !Target.IsNone() && Hovered.Same(Target); }
	/** Footer text may be smaller than the 22 px floor (the data credit). Everything else stays at 22 or more. */
	void SetSmallTextAllowed(bool bAllow) { bSmallText = bAllow; }
	// [Gemini GEM-UI] Mark active flight states (Launch/Fly/Acquire) so gt.UI.GlassBlurInFly=0 skips expensive blur passes during flight while keeping frosted menus.
	void SetInFly(bool bInFlyFlag) { bInFly = bInFlyFlag; }
	/** A software arrow cursor (gallery pictures; the game uses the system cursor). */
	void DrawCursor(FVector2f Pos);

	/** Entrance: everything drawn until the next call is faded by Alpha and moved down by RisePx design pixels. */
	void SetGroup(float Alpha, float RisePx);
	void ClearGroup() { SetGroup(1.0f, 0.0f); }
	float GetGroupAlpha() const { return GroupAlpha; }

	// ---- shapes (design pixels) ---------------------------------------------------------------------------------------------
	/** Fills the whole widget (outside the letterbox too). */
	void FullBleed(const GTUI::FRgba& Color);
	void FullBleedGradient(const GTUI::FRgba& Top, const GTUI::FRgba& Bottom);
	// [Gemini GEM-UI] Design-space gradient band that bleeds past the 16:9 letterbox to viewport edges on 16:10 / 21:9 screens (no scrim seams).
	void FullBleedGradient(FVector2f Pos, FVector2f Size, const GTUI::FRgba& A, const GTUI::FRgba& B, bool bVertical);
	void Rect(FVector2f Pos, FVector2f Size, const GTUI::FRgba& Fill);
	void RectOutline(FVector2f Pos, FVector2f Size, const GTUI::FRgba& Edge, float Width);
	void RoundRect(FVector2f Pos, FVector2f Size, float Radius, const GTUI::FRgba& Fill, const GTUI::FRgba& Edge, float EdgeWidth);
	/** Night glass: 64 percent fill, a 6 px blur behind it (gt.UI.GlassBlur), a hairline edge. */
	void Glass(FVector2f Pos, FVector2f Size, bool bDanger = false, const GTUI::FRgba* EdgeOverride = nullptr, float EdgeWidth = 1.0f);
	void Gradient(FVector2f Pos, FVector2f Size, const GTUI::FRgba& A, const GTUI::FRgba& B, bool bVertical);
	void Line(FVector2f A, FVector2f B, const GTUI::FRgba& Color, float Width);
	void Poly(const TArray<FVector2f>& Points, const GTUI::FRgba& Color, float Width, bool bClosed = false);
	void Circle(FVector2f Center, float Radius, const GTUI::FRgba& Color, float Width, int32 Segments = 48);
	/** A filled circle (a rounded box). */
	void Dot(FVector2f Center, float Radius, const GTUI::FRgba& Color);
	/** A filled triangle (horizontal scanlines, for small markers). */
	void FillTriangle(FVector2f A, FVector2f B, FVector2f C, const GTUI::FRgba& Color);
	/** Corner brackets that mark anything selectable. */
	void Brackets(FVector2f Pos, FVector2f Size, const GTUI::FRgba& Color, float Length = 31.0f, float Width = 2.0f);
	/** Draw a brush (a logo) at the given size. Does nothing when the brush is null. */
	void Image(const FSlateBrush* Brush, FVector2f Pos, FVector2f Size, const GTUI::FRgba& Tint);
	/** Fills the WHOLE widget (not just the letterboxed 16:9 design frame) with the image, scaled to cover and centred, so a window or screen of any
	 *  aspect shows no bars. ImageAspect is width over height of the artwork. */
	void ImageCover(const FSlateBrush* Brush, float ImageAspect, const GTUI::FRgba& Tint);
	/** The image scaled to fit INSIDE the rectangle (design pixels), centred, nothing cropped. */
	void ImageFitRect(const FSlateBrush* Brush, float ImageAspect, FVector2f Pos, FVector2f Size, const GTUI::FRgba& Tint);
	/** The window UV0..UV1 (0..1 of the whole image) of an image drawn as a filled circle: a rounded box whose fill samples the texture. Centre and radius in
	 *  design pixels. The circular minimap's imagery (2026-12-02); nothing else is clipped to a circle. */
	void ImageCircleUV(const FSlateBrush* Brush, FVector2f UV0, FVector2f UV1, FVector2f Center, float Radius, const GTUI::FRgba& Tint);
	/** Clip everything until ClipEnd to the rectangle. */
	void ClipBegin(FVector2f Pos, FVector2f Size);
	void ClipEnd();

	// ---- text ----------------------------------------------------------------------------------------------------------------
	/**
	 * Draws one line and returns its size in design pixels. Pos is the top of the line box and the left, centre or right of the
	 * text by Align. Px is the em height in design pixels (never below GTUI::kMinTextPx; gt.UI.TextScale multiplies it).
	 * Tracking is in em (the storyboard's wide label spacing is GTUI::kLabelTracking). bShadow adds the dark drop shadow the
	 * storyboard uses on text over imagery.
	 */
	FVector2f Text(const FString& Value, EGTUIFont Slot, float Px, FVector2f Pos, const GTUI::FRgba& Color, EGTUIAlign Align = EGTUIAlign::Left,
		float Tracking = 0.0f, bool bShadow = false);
	FVector2f MeasureText(const FString& Value, EGTUIFont Slot, float Px, float Tracking = 0.0f) const;
	/** Splits Value on spaces so no line is wider than MaxWidth design pixels. */
	TArray<FString> Wrap(const FString& Value, EGTUIFont Slot, float Px, float MaxWidth, float Tracking = 0.0f) const;

	// ---- shared pieces -------------------------------------------------------------------------------------------------------
	/** A small mono label in capitals with wide spacing (the storyboard .lab). Returns its size. */
	FVector2f Label(const FString& Value, FVector2f Pos, const GTUI::FRgba& Color = GTUI::Label, EGTUIAlign Align = EGTUIAlign::Left, float Px = GTUI::kLabelPx);
	/** A prompt pill with the real button on it: Glyph is "A", "X", "Y", "LT", "RT", "LS" or "RS". Returns the pill size. */
	FVector2f Prompt(const FString& Glyph, const FString& Value, FVector2f Pos, const FGTUIPromptOpts& Opts = FGTUIPromptOpts());
	FVector2f MeasurePrompt(const FString& Glyph, const FString& Value, const FString& SecondLine = FString()) const;
	/** A check mark or a cross drawn as vector lines (the engine fonts have no such glyphs). */
	void CheckMark(FVector2f Center, float Size, const GTUI::FRgba& Color, float Width = 3.0f);
	void CrossMark(FVector2f Center, float Size, const GTUI::FRgba& Color, float Width = 3.0f);

private:
	FVector2f ToLocal(FVector2f Design) const { return Origin + (Design + FVector2f(0.0f, GroupRise)) * Scale; }
	FPaintGeometry MakePaint(FVector2f LocalPos, FVector2f LocalSize) const;
	FLinearColor Tint(const GTUI::FRgba& Color) const;
	void RoundedBox(FVector2f LocalPos, FVector2f LocalSizeBox, float LocalRadius, const FLinearColor& Fill, const FLinearColor& Edge, float LocalEdgeWidth);

	const FGeometry& Geometry;
	FSlateWindowElementList& Elements;
	int32 Layer;
	FVector2f WidgetSize = FVector2f::ZeroVector;
	float Scale = 1.0f;
	FVector2f Origin = FVector2f::ZeroVector;
	float GroupAlpha = 1.0f;
	float GroupRise = 0.0f;
	float TextScale = 1.0f;
	bool bBlurEnabled = true;
	bool bBlurInFlyEnabled = false;
	bool bInFly = false;
	bool bSmallText = false;
	FGTUIHitList* Hits = nullptr;
	FGTUITarget Hovered;
};
