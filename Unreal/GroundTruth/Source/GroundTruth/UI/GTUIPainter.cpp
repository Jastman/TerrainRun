#include "UI/GTUIPainter.h"

#include "Brushes/SlateColorBrush.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "HAL/IConsoleManager.h"
#include "Layout/Clipping.h"
#include "Layout/PaintGeometry.h"
#include "Layout/SlateRect.h"
#include "Styling/SlateBrush.h"

namespace
{
	// gt.UI.TextScale multiplies every text size (a wall farther than 3 m, or a smaller panel, may want it above 1).
	TAutoConsoleVariable<float> CVarGTUITextScale(TEXT("gt.UI.TextScale"), 1.0f, TEXT("Multiplier on every UI text size (design pixels). Default 1."), ECVF_Default);
	// gt.UI.GlassBlur 0 turns the 6 px glass blur off (a weak machine, or to compare screenshots).
	TAutoConsoleVariable<int32> CVarGTUIGlassBlur(TEXT("gt.UI.GlassBlur"), 1, TEXT("1 blurs the background behind glass panels (6 px), 0 draws flat glass."), ECVF_Default);
	// [Gemini GEM-UI] Disable expensive Slate post-process blur passes during Launch/Fly/Acquire for GPU headroom while preserving frosted glass on menus.
	TAutoConsoleVariable<int32> CVarGTUIGlassBlurInFly(TEXT("gt.UI.GlassBlurInFly"), 0, TEXT("1 enables 6 px glass blur during Launch/Fly/Acquire, 0 uses crisp flat tinted backing in flight (menus keep blur)."), ECVF_Default);
	// gt.UI.LinearTokens 1 passes the token hex values to Slate unconverted (use only if screenshots show the colours washed out).
	TAutoConsoleVariable<int32> CVarGTUILinearTokens(TEXT("gt.UI.LinearTokens"), 0, TEXT("0 converts token sRGB values to linear for Slate (default). 1 passes them unconverted."), ECVF_Default);

	const FSlateBrush* GTUISolidBrush()
	{
		static const FSlateColorBrush Brush(FLinearColor::White);
		return &Brush;
	}

	GTUI::FRgba GTUIDark(float Alpha) { return GTUI::FRgba{ 0.0f, 0.0f, 0.0f, Alpha }; }
}

FLinearColor GTUIToLinear(const GTUI::FRgba& C)
{
	if (CVarGTUILinearTokens.GetValueOnAnyThread() != 0)
	{
		return FLinearColor(C.R, C.G, C.B, C.A);
	}
	const FColor Srgb(
		static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(C.R * 255.0f), 0, 255)),
		static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(C.G * 255.0f), 0, 255)),
		static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(C.B * 255.0f), 0, 255)),
		255);
	FLinearColor Out = FLinearColor::FromSRGBColor(Srgb);
	Out.A = FMath::Clamp(C.A, 0.0f, 1.0f);   // alpha is never gamma encoded
	return Out;
}

FGTUIPainter::FGTUIPainter(const FGeometry& InGeometry, FSlateWindowElementList& InElements, int32 InLayer)
	: Geometry(InGeometry)
	, Elements(InElements)
	, Layer(InLayer)
{
	WidgetSize = Geometry.GetLocalSize();
	Scale = FMath::Max(0.001f, FMath::Min(WidgetSize.X / GTUI::kDesignWidth, WidgetSize.Y / GTUI::kDesignHeight));
	Origin = FVector2f(0.5f * (WidgetSize.X - GTUI::kDesignWidth * Scale), 0.5f * (WidgetSize.Y - GTUI::kDesignHeight * Scale));
	TextScale = FMath::Clamp(CVarGTUITextScale.GetValueOnAnyThread(), 0.5f, 3.0f);
	bBlurEnabled = CVarGTUIGlassBlur.GetValueOnAnyThread() != 0;
	bBlurInFlyEnabled = CVarGTUIGlassBlurInFly.GetValueOnAnyThread() != 0;
}

void FGTUIPainter::SetView(FVector2f OriginLocal, FVector2f SizeLocal, FVector2f DesignSize)
{
	Scale = FMath::Max(0.001f, FMath::Min(SizeLocal.X / DesignSize.X, SizeLocal.Y / DesignSize.Y));
	Origin = OriginLocal + FVector2f(0.5f * (SizeLocal.X - DesignSize.X * Scale), 0.5f * (SizeLocal.Y - DesignSize.Y * Scale));
}

void FGTUIPainter::ResetView()
{
	SetView(FVector2f::ZeroVector, WidgetSize);
}

void FGTUIPainter::SetGroup(float Alpha, float RisePx)
{
	GroupAlpha = FMath::Clamp(Alpha, 0.0f, 1.0f);
	GroupRise = RisePx;
}

FPaintGeometry FGTUIPainter::MakePaint(FVector2f LocalPos, FVector2f BoxSize) const
{
	return Geometry.ToPaintGeometry(BoxSize, FSlateLayoutTransform(LocalPos));
}

FLinearColor FGTUIPainter::Tint(const GTUI::FRgba& Color) const
{
	GTUI::FRgba C = Color;
	C.A *= GroupAlpha;
	return GTUIToLinear(C);
}

// ---- shapes ----------------------------------------------------------------------------------------------------------------

void FGTUIPainter::FullBleed(const GTUI::FRgba& Color)
{
	++Layer;
	FSlateDrawElement::MakeBox(Elements, Layer, Geometry.ToPaintGeometry(), GTUISolidBrush(), ESlateDrawEffect::None, Tint(Color));
}

void FGTUIPainter::FullBleedGradient(const GTUI::FRgba& Top, const GTUI::FRgba& Bottom)
{
	++Layer;
	TArray<FSlateGradientStop> Stops;
	Stops.Add(FSlateGradientStop(FVector2f(0.0f, 0.0f), Tint(Top)));
	Stops.Add(FSlateGradientStop(FVector2f(0.0f, WidgetSize.Y), Tint(Bottom)));
	FSlateDrawElement::MakeGradient(Elements, Layer, Geometry.ToPaintGeometry(), Stops, Orient_Horizontal, ESlateDrawEffect::None);
}

void FGTUIPainter::FullBleedGradient(FVector2f Pos, FVector2f Size, const GTUI::FRgba& A, const GTUI::FRgba& B, bool bVertical)
{
	if (!(Size.X > 0.0f && Size.Y > 0.0f)) { return; }
	const FVector2f Orig0 = ToLocal(Pos);
	const FVector2f Orig1 = ToLocal(Pos + Size);
	// [Gemini GEM-UI] Any edge touching the 16:9 design frame bleeds all the way to the actual widget edge so 16:10 / 21:9 screens have zero scrim seams.
	const float X0 = Pos.X <= 0.5f ? 0.0f : Orig0.X;
	const float Y0 = Pos.Y <= 0.5f ? 0.0f : Orig0.Y;
	const float X1 = Pos.X + Size.X >= GTUI::kDesignWidth - 0.5f ? WidgetSize.X : Orig1.X;
	const float Y1 = Pos.Y + Size.Y >= GTUI::kDesignHeight - 0.5f ? WidgetSize.Y : Orig1.Y;
	const FVector2f Box(X1 - X0, Y1 - Y0);
	if (!(Box.X > 0.0f && Box.Y > 0.0f)) { return; }
	++Layer;
	TArray<FSlateGradientStop> Stops;
	const FLinearColor ColA = Tint(A);
	const FLinearColor ColB = Tint(B);
	if (bVertical)
	{
		Stops.Add(FSlateGradientStop(FVector2f(0.0f, 0.0f), ColA));
		if (Orig0.Y > Y0 + 0.5f) { Stops.Add(FSlateGradientStop(FVector2f(0.0f, Orig0.Y - Y0), ColA)); }
		Stops.Add(FSlateGradientStop(FVector2f(0.0f, FMath::Max(0.0f, Orig1.Y - Y0)), ColB));
		if (Y1 > Orig1.Y + 0.5f) { Stops.Add(FSlateGradientStop(FVector2f(0.0f, Box.Y), ColB)); }
		FSlateDrawElement::MakeGradient(Elements, Layer, MakePaint(FVector2f(X0, Y0), Box), Stops, Orient_Horizontal, ESlateDrawEffect::None);
	}
	else
	{
		Stops.Add(FSlateGradientStop(FVector2f(0.0f, 0.0f), ColA));
		if (Orig0.X > X0 + 0.5f) { Stops.Add(FSlateGradientStop(FVector2f(Orig0.X - X0, 0.0f), ColA)); }
		Stops.Add(FSlateGradientStop(FVector2f(FMath::Max(0.0f, Orig1.X - X0), 0.0f), ColB));
		if (X1 > Orig1.X + 0.5f) { Stops.Add(FSlateGradientStop(FVector2f(Box.X, 0.0f), ColB)); }
		FSlateDrawElement::MakeGradient(Elements, Layer, MakePaint(FVector2f(X0, Y0), Box), Stops, Orient_Vertical, ESlateDrawEffect::None);
	}
}

void FGTUIPainter::Rect(FVector2f Pos, FVector2f Size, const GTUI::FRgba& Fill)
{
	if (!(Size.X > 0.0f && Size.Y > 0.0f)) { return; }
	++Layer;
	FSlateDrawElement::MakeBox(Elements, Layer, MakePaint(ToLocal(Pos), Size * Scale), GTUISolidBrush(), ESlateDrawEffect::None, Tint(Fill));
}

void FGTUIPainter::RectOutline(FVector2f Pos, FVector2f Size, const GTUI::FRgba& Edge, float Width)
{
	Rect(Pos, FVector2f(Size.X, Width), Edge);
	Rect(FVector2f(Pos.X, Pos.Y + Size.Y - Width), FVector2f(Size.X, Width), Edge);
	Rect(FVector2f(Pos.X, Pos.Y + Width), FVector2f(Width, Size.Y - 2.0f * Width), Edge);
	Rect(FVector2f(Pos.X + Size.X - Width, Pos.Y + Width), FVector2f(Width, Size.Y - 2.0f * Width), Edge);
}

void FGTUIPainter::RoundedBox(FVector2f LocalPos, FVector2f LocalBoxSize, float LocalRadius, const FLinearColor& Fill, const FLinearColor& Edge, float LocalEdgeWidth)
{
	if (!(LocalBoxSize.X > 0.0f && LocalBoxSize.Y > 0.0f)) { return; }
	FSlateRoundedBoxBrush Brush(FLinearColor::White);
	const float R = FMath::Min(LocalRadius, 0.5f * FMath::Min(LocalBoxSize.X, LocalBoxSize.Y));
	Brush.OutlineSettings.CornerRadii = FVector4(R, R, R, R);
	Brush.OutlineSettings.RoundingType = ESlateBrushRoundingType::FixedRadius;
	Brush.OutlineSettings.Color = FSlateColor(Edge);
	Brush.OutlineSettings.Width = LocalEdgeWidth;
	++Layer;
	FSlateDrawElement::MakeBox(Elements, Layer, MakePaint(LocalPos, LocalBoxSize), &Brush, ESlateDrawEffect::None, Fill);
}

void FGTUIPainter::RoundRect(FVector2f Pos, FVector2f Size, float Radius, const GTUI::FRgba& Fill, const GTUI::FRgba& Edge, float EdgeWidth)
{
	RoundedBox(ToLocal(Pos), Size * Scale, Radius * Scale, Tint(Fill), Tint(Edge), EdgeWidth * Scale);
}

void FGTUIPainter::Glass(FVector2f Pos, FVector2f Size, bool bDanger, const GTUI::FRgba* EdgeOverride, float EdgeWidth)
{
	const FVector2f LocalPos = ToLocal(Pos);
	const FVector2f LocalBox = Size * Scale;
	if (!(LocalBox.X > 0.0f && LocalBox.Y > 0.0f)) { return; }

	const bool bDoBlur = bBlurEnabled && (!bInFly || bBlurInFlyEnabled);
	if (bDoBlur && GroupAlpha > 0.05f)
	{
		// The same parameters SBackgroundBlur computes for a 6 px strength: kernel 3 times the strength, downsampled when large.
		const float Strength = GTUI::kGlassBlurStrength * Scale;
		int32 Kernel = FMath::RoundToInt(Strength * 3.0f);
		int32 Downsample = 0;
		if (Kernel > 9)
		{
			Downsample = Kernel >= 64 ? (Kernel >= 96 ? 4 : 3) : 2;
			Kernel /= Downsample;
		}
		if (Kernel % 2 == 0) { ++Kernel; }
		Kernel = FMath::Clamp(Kernel, 3, 255);
		float ComputedStrength = FMath::Max(0.5f, Strength);

		const FGeometry Child = Geometry.MakeChild(LocalBox, FSlateLayoutTransform(LocalPos));
		const FSlateRect RenderRect = Child.GetRenderBoundingRect();
		const FPaintGeometry BlurGeometry(RenderRect.GetTopLeft(), RenderRect.GetSize(), Child.GetAccumulatedLayoutTransform().GetScale());
		int32 TargetW = FMath::RoundToInt(RenderRect.GetSize().X);
		int32 TargetH = FMath::RoundToInt(RenderRect.GetSize().Y);
		if (Downsample > 0)
		{
			TargetW = FMath::DivideAndRoundUp(TargetW, Downsample);
			TargetH = FMath::DivideAndRoundUp(TargetH, Downsample);
			ComputedStrength /= static_cast<float>(Downsample);
		}
		if (TargetW > 0 && TargetH > 0)
		{
			++Layer;
			Elements.PushClip(FSlateClippingZone(Child));
			FSlateDrawElement::MakePostProcessBlur(Elements, Layer, BlurGeometry,
				FVector4f(static_cast<float>(Kernel), ComputedStrength, static_cast<float>(TargetW), static_cast<float>(TargetH)),
				Downsample, FVector4f(GTUI::kPanelRadius * Scale * Child.GetAccumulatedLayoutTransform().GetScale()));
			Elements.PopClip();
		}
	}

	// [Gemini GEM-UI] When blur is skipped in flight, deepen fill alpha slightly for crisp HUD legibility over bright terrain.
	const GTUI::FRgba Fill = bDanger ? GTUI::GlassFillDanger : (bDoBlur ? GTUI::GlassFill : GTUI::Hex(GTUI::kNightHex, 0.76f));
	const GTUI::FRgba Edge = EdgeOverride ? *EdgeOverride : (bDanger ? GTUI::Red : GTUI::GlassEdge);
	RoundedBox(LocalPos, LocalBox, GTUI::kPanelRadius * Scale, Tint(Fill), Tint(Edge), EdgeWidth * Scale);
}

void FGTUIPainter::Gradient(FVector2f Pos, FVector2f Size, const GTUI::FRgba& A, const GTUI::FRgba& B, bool bVertical)
{
	if (!(Size.X > 0.0f && Size.Y > 0.0f)) { return; }
	++Layer;
	const FVector2f Box = Size * Scale;
	TArray<FSlateGradientStop> Stops;
	// Slate names the gradient by the line the colour bands make: Orient_Vertical puts its stops left to right (checked in
	// ElementBatcher.cpp), Orient_Horizontal top to bottom.
	if (bVertical)
	{
		Stops.Add(FSlateGradientStop(FVector2f(0.0f, 0.0f), Tint(A)));
		Stops.Add(FSlateGradientStop(FVector2f(0.0f, Box.Y), Tint(B)));
		FSlateDrawElement::MakeGradient(Elements, Layer, MakePaint(ToLocal(Pos), Box), Stops, Orient_Horizontal, ESlateDrawEffect::None);
	}
	else
	{
		Stops.Add(FSlateGradientStop(FVector2f(0.0f, 0.0f), Tint(A)));
		Stops.Add(FSlateGradientStop(FVector2f(Box.X, 0.0f), Tint(B)));
		FSlateDrawElement::MakeGradient(Elements, Layer, MakePaint(ToLocal(Pos), Box), Stops, Orient_Vertical, ESlateDrawEffect::None);
	}
}

void FGTUIPainter::Poly(const TArray<FVector2f>& Points, const GTUI::FRgba& Color, float Width, bool bClosed)
{
	if (Points.Num() < 2) { return; }
	TArray<FVector2f> Local;
	Local.Reserve(Points.Num() + 1);
	for (const FVector2f& P : Points)
	{
		if (!FMath::IsFinite(P.X) || !FMath::IsFinite(P.Y)) { return; }   // a NaN point would trip the line batcher
		Local.Add(ToLocal(P));
	}
	if (bClosed)
	{
		// Copy first: TArray::Add asserts when its argument lives inside the same array (the reference could dangle on growth).
		const FVector2f First = Local[0];
		Local.Add(First);
	}
	++Layer;
	FSlateDrawElement::MakeLines(Elements, Layer, Geometry.ToPaintGeometry(), Local, ESlateDrawEffect::None, Tint(Color), true, FMath::Max(1.0f, Width * Scale));
}

void FGTUIPainter::Line(FVector2f A, FVector2f B, const GTUI::FRgba& Color, float Width)
{
	TArray<FVector2f> Points;
	Points.Add(A);
	Points.Add(B);
	Poly(Points, Color, Width, false);
}

void FGTUIPainter::Circle(FVector2f Center, float Radius, const GTUI::FRgba& Color, float Width, int32 Segments)
{
	if (!(Radius > 0.0f)) { return; }
	Segments = FMath::Clamp(Segments, 8, 160);
	TArray<FVector2f> Points;
	Points.Reserve(Segments + 1);
	for (int32 I = 0; I <= Segments; ++I)
	{
		const float A = 2.0f * UE_PI * static_cast<float>(I) / static_cast<float>(Segments);
		Points.Add(FVector2f(Center.X + Radius * FMath::Cos(A), Center.Y + Radius * FMath::Sin(A)));
	}
	Poly(Points, Color, Width, false);
}

void FGTUIPainter::Dot(FVector2f Center, float Radius, const GTUI::FRgba& Color)
{
	if (!(Radius > 0.0f)) { return; }
	RoundedBox(ToLocal(Center - FVector2f(Radius, Radius)), FVector2f(2.0f * Radius, 2.0f * Radius) * Scale, Radius * Scale, Tint(Color), FLinearColor::Transparent, 0.0f);
}

void FGTUIPainter::FillTriangle(FVector2f A, FVector2f B, FVector2f C, const GTUI::FRgba& Color)
{
	// Sort by y, then fill with horizontal strips about 1.5 px tall: small markers only (arrows, needles).
	FVector2f V[3] = { A, B, C };
	if (V[0].Y > V[1].Y) { Swap(V[0], V[1]); }
	if (V[1].Y > V[2].Y) { Swap(V[1], V[2]); }
	if (V[0].Y > V[1].Y) { Swap(V[0], V[1]); }
	const float Top = V[0].Y;
	const float Bottom = V[2].Y;
	const float Height = Bottom - Top;
	if (Height <= 0.0f) { return; }
	const int32 Steps = FMath::Clamp(FMath::CeilToInt(Height / 1.5f), 1, 80);
	const float Step = Height / static_cast<float>(Steps);
	for (int32 I = 0; I < Steps; ++I)
	{
		const float Y = Top + (static_cast<float>(I) + 0.5f) * Step;
		float XMin = TNumericLimits<float>::Max();
		float XMax = TNumericLimits<float>::Lowest();
		for (int32 E = 0; E < 3; ++E)
		{
			const FVector2f& P = V[E];
			const FVector2f& Q = V[(E + 1) % 3];
			if ((P.Y <= Y && Q.Y > Y) || (Q.Y <= Y && P.Y > Y))
			{
				const float T = (Y - P.Y) / (Q.Y - P.Y);
				const float X = P.X + T * (Q.X - P.X);
				XMin = FMath::Min(XMin, X);
				XMax = FMath::Max(XMax, X);
			}
		}
		if (XMax > XMin) { Rect(FVector2f(XMin, Y - 0.5f * Step), FVector2f(XMax - XMin, Step + 0.6f), Color); }
	}
}

void FGTUIPainter::Brackets(FVector2f Pos, FVector2f Size, const GTUI::FRgba& Color, float Length, float Width)
{
	const float L = FMath::Min(Length, 0.5f * FMath::Min(Size.X, Size.Y));
	const FVector2f P0 = Pos;
	const FVector2f P1 = Pos + Size;
	Rect(P0, FVector2f(L, Width), Color);                                  Rect(P0, FVector2f(Width, L), Color);
	Rect(FVector2f(P1.X - L, P0.Y), FVector2f(L, Width), Color);           Rect(FVector2f(P1.X - Width, P0.Y), FVector2f(Width, L), Color);
	Rect(FVector2f(P0.X, P1.Y - Width), FVector2f(L, Width), Color);       Rect(FVector2f(P0.X, P1.Y - L), FVector2f(Width, L), Color);
	Rect(FVector2f(P1.X - L, P1.Y - Width), FVector2f(L, Width), Color);   Rect(FVector2f(P1.X - Width, P1.Y - L), FVector2f(Width, L), Color);
}

void FGTUIPainter::Image(const FSlateBrush* Brush, FVector2f Pos, FVector2f Size, const GTUI::FRgba& TintColor)
{
	if (!Brush || !(Size.X > 0.0f && Size.Y > 0.0f)) { return; }
	++Layer;
	FSlateDrawElement::MakeBox(Elements, Layer, MakePaint(ToLocal(Pos), Size * Scale), Brush, ESlateDrawEffect::None, Tint(TintColor));
}

void FGTUIPainter::ImageCover(const FSlateBrush* Brush, float ImageAspect, const GTUI::FRgba& TintColor)
{
	if (!Brush || !(ImageAspect > 0.0f) || !(WidgetSize.X > 0.0f && WidgetSize.Y > 0.0f)) { return; }
	const float CoverW = FMath::Max(WidgetSize.X, WidgetSize.Y * ImageAspect);
	const FVector2f CoverSize(CoverW, CoverW / ImageAspect);
	const FVector2f CoverPos(0.5f * (WidgetSize.X - CoverSize.X), 0.5f * (WidgetSize.Y - CoverSize.Y));
	++Layer;
	Elements.PushClip(FSlateClippingZone(Geometry.ToPaintGeometry()));   // the overflow of the cropped axis stays inside the widget
	FSlateDrawElement::MakeBox(Elements, Layer, MakePaint(CoverPos, CoverSize), Brush, ESlateDrawEffect::None, Tint(TintColor));
	Elements.PopClip();
}

void FGTUIPainter::ImageFitRect(const FSlateBrush* Brush, float ImageAspect, FVector2f Pos, FVector2f Size, const GTUI::FRgba& TintColor)
{
	if (!Brush || !(ImageAspect > 0.0f) || !(Size.X > 0.0f && Size.Y > 0.0f)) { return; }
	const float W = FMath::Min(Size.X, Size.Y * ImageAspect);
	const FVector2f Fit(W, W / ImageAspect);
	Image(Brush, Pos + 0.5f * (Size - Fit), Fit, TintColor);
}

void FGTUIPainter::ImageCircleUV(const FSlateBrush* Brush, FVector2f UV0, FVector2f UV1, FVector2f Center, float Radius, const GTUI::FRgba& TintColor)
{
	if (!Brush || !(Radius > 0.0f)) { return; }
	// A copy of the brush (same texture resource), drawn as a rounded box with a radius of half its size, showing only the UV window.
	FSlateBrush Circle = *Brush;
	Circle.DrawAs = ESlateBrushDrawType::RoundedBox;
	const float LocalRadius = Radius * Scale;
	Circle.OutlineSettings.CornerRadii = FVector4(LocalRadius, LocalRadius, LocalRadius, LocalRadius);
	Circle.OutlineSettings.RoundingType = ESlateBrushRoundingType::FixedRadius;
	Circle.OutlineSettings.Color = FSlateColor(FLinearColor::Transparent);
	Circle.OutlineSettings.Width = 0.0f;
	Circle.SetUVRegion(FBox2f(UV0, UV1));
	++Layer;
	FSlateDrawElement::MakeBox(Elements, Layer, MakePaint(ToLocal(Center - FVector2f(Radius, Radius)), FVector2f(2.0f * Radius, 2.0f * Radius) * Scale), &Circle, ESlateDrawEffect::None, Tint(TintColor));
}

void FGTUIPainter::ClipBegin(FVector2f Pos, FVector2f Size)
{
	Elements.PushClip(FSlateClippingZone(MakePaint(ToLocal(Pos), Size * Scale)));
}

void FGTUIPainter::ClipEnd()
{
	Elements.PopClip();
}

// ---- text ------------------------------------------------------------------------------------------------------------------

FVector2f FGTUIPainter::MeasureText(const FString& Value, EGTUIFont Slot, float Px, float Tracking) const
{
	const float Em = (bSmallText ? Px : FMath::Max(Px, GTUI::kMinTextPx)) * TextScale * Scale;
	const FVector2f M = FGTUIFonts::Get().Measure(Value, Slot, Em, FMath::RoundToInt(Tracking * 1000.0f));
	return M / Scale;
}

FVector2f FGTUIPainter::Text(const FString& Value, EGTUIFont Slot, float Px, FVector2f Pos, const GTUI::FRgba& Color, EGTUIAlign Align, float Tracking, bool bShadow)
{
	if (Value.IsEmpty()) { return FVector2f::ZeroVector; }
	const float Em = (bSmallText ? Px : FMath::Max(Px, GTUI::kMinTextPx)) * TextScale * Scale;
	const int32 Spacing = FMath::RoundToInt(Tracking * 1000.0f);
	const FGTUIFonts& Fonts = FGTUIFonts::Get();
	const FSlateFontInfo Info = Fonts.Make(Slot, Em, Spacing);
	const FVector2f Measured = Fonts.Measure(Value, Slot, Em, Spacing);

	FVector2f LocalPos = ToLocal(Pos);
	if (Align == EGTUIAlign::Center) { LocalPos.X -= 0.5f * Measured.X; }
	else if (Align == EGTUIAlign::Right) { LocalPos.X -= Measured.X; }

	if (bShadow)
	{
		++Layer;
		FSlateDrawElement::MakeText(Elements, Layer, MakePaint(LocalPos + FVector2f(0.0f, 0.07f * Em + 1.0f), Measured), Value, Info, ESlateDrawEffect::None, Tint(GTUIDark(0.62f)));
	}
	++Layer;
	FSlateDrawElement::MakeText(Elements, Layer, MakePaint(LocalPos, Measured), Value, Info, ESlateDrawEffect::None, Tint(Color));
	return Measured / Scale;
}

TArray<FString> FGTUIPainter::Wrap(const FString& Value, EGTUIFont Slot, float Px, float MaxWidth, float Tracking) const
{
	TArray<FString> Lines;
	TArray<FString> Words;
	Value.ParseIntoArray(Words, TEXT(" "), true);
	FString Current;
	for (const FString& Word : Words)
	{
		const FString Trial = Current.IsEmpty() ? Word : Current + TEXT(" ") + Word;
		if (!Current.IsEmpty() && MeasureText(Trial, Slot, Px, Tracking).X > MaxWidth)
		{
			Lines.Add(Current);
			Current = Word;
		}
		else
		{
			Current = Trial;
		}
	}
	if (!Current.IsEmpty()) { Lines.Add(Current); }
	return Lines;
}

// ---- shared pieces ---------------------------------------------------------------------------------------------------------

FVector2f FGTUIPainter::Label(const FString& Value, FVector2f Pos, const GTUI::FRgba& Color, EGTUIAlign Align, float Px)
{
	return Text(Value.ToUpper(), EGTUIFont::Mono, Px, Pos, Color, Align, GTUI::kLabelTracking);
}

FVector2f FGTUIPainter::MeasurePrompt(const FString& Glyph, const FString& Value, const FString& SecondLine) const
{
	const float GlyphW = FMath::Max(40.0f, MeasureText(Glyph.ToUpper(), EGTUIFont::Mono, 24.0f).X + 24.0f);
	const float TextW = MeasureText(Value.ToUpper(), EGTUIFont::Mono, 26.0f, 0.06f).X;
	const float SecondW = SecondLine.IsEmpty() ? 0.0f : MeasureText(SecondLine.ToUpper(), EGTUIFont::Mono, GTUI::kMinTextPx, 0.02f).X;
	return FVector2f(9.0f + GlyphW + 16.0f + FMath::Max(TextW, SecondW) + 26.0f, SecondLine.IsEmpty() ? 56.0f : 80.0f);
}

FVector2f FGTUIPainter::Prompt(const FString& Glyph, const FString& Value, FVector2f Pos, const FGTUIPromptOpts& Opts)
{
	const FVector2f Size = MeasurePrompt(Glyph, Value, Opts.SecondLine);
	const bool bHover = IsHovered(Opts.Target);
	const float Modulation = Opts.bPulse ? 0.62f + 0.38f * Opts.Phase : 1.0f;
	const float SavedAlpha = GroupAlpha;
	GroupAlpha = SavedAlpha * Modulation;

	const GTUI::FRgba Edge = bHover ? GTUI::Amber : (Opts.Edge ? *Opts.Edge : GTUI::PillEdge);
	const GTUI::FRgba Fill = bHover ? GTUI::FRgba{ 0.22f, 0.15f, 0.04f, 0.88f } : GTUI::PillFill;
	RoundRect(Pos, Size, 0.5f * FMath::Min(Size.Y, 56.0f), Fill, Edge, bHover ? 3.0f : 2.0f);
	const float GlyphW = FMath::Max(40.0f, MeasureText(Glyph.ToUpper(), EGTUIFont::Mono, 24.0f).X + 24.0f);
	const float GlyphH = 40.0f;
	const FVector2f GlyphPos(Pos.X + 9.0f, Pos.Y + 0.5f * (Size.Y - GlyphH));
	RoundRect(GlyphPos, FVector2f(GlyphW, GlyphH), 0.5f * GlyphH, GTUI::Amber, GTUI::Amber, 0.0f);
	const FVector2f GlyphText = MeasureText(Glyph.ToUpper(), EGTUIFont::Mono, 24.0f);
	Text(Glyph.ToUpper(), EGTUIFont::Mono, 24.0f, FVector2f(GlyphPos.X + 0.5f * (GlyphW - GlyphText.X), GlyphPos.Y + 0.5f * (GlyphH - GlyphText.Y)), GTUI::Hex(0x10161C));
	const float Tx = GlyphPos.X + GlyphW + 16.0f;
	const FVector2f ValueSize = MeasureText(Value.ToUpper(), EGTUIFont::Mono, 26.0f, 0.06f);
	if (Opts.SecondLine.IsEmpty())
	{
		Text(Value.ToUpper(), EGTUIFont::Mono, 26.0f, FVector2f(Tx, Pos.Y + 0.5f * (Size.Y - ValueSize.Y)), GTUI::White, EGTUIAlign::Left, 0.06f);
	}
	else
	{
		Text(Value.ToUpper(), EGTUIFont::Mono, 26.0f, FVector2f(Tx, Pos.Y + 8.0f), GTUI::White, EGTUIAlign::Left, 0.06f);
		Text(Opts.SecondLine.ToUpper(), EGTUIFont::Mono, GTUI::kMinTextPx, FVector2f(Tx, Pos.Y + 44.0f), GTUI::Mute, EGTUIAlign::Left, 0.02f);
	}
	GroupAlpha = SavedAlpha;
	RegisterTarget(Opts.Target, Pos, Size);
	return Size;
}

void FGTUIPainter::RegisterTarget(const FGTUITarget& Target, FVector2f Pos, FVector2f Size)
{
	if (Hits && !Target.IsNone())
	{
		Hits->Add(Target, Pos.X, Pos.Y, Size.X, Size.Y);
	}
}

void FGTUIPainter::DrawCursor(FVector2f Pos)
{
	const float K = 1.5f;
	auto At = [&](float X, float Y) { return Pos + FVector2f(X, Y) * K; };
	TArray<FVector2f> Outline;
	Outline.Add(At(0, 0)); Outline.Add(At(0, 17)); Outline.Add(At(4.5f, 13)); Outline.Add(At(7.5f, 20)); Outline.Add(At(10, 19)); Outline.Add(At(7, 12)); Outline.Add(At(12.5f, 12));
	FillTriangle(At(0, 0), At(0, 17), At(12.5f, 12), GTUI::Hex(0x10161C));
	Poly(Outline, GTUI::White, 2.5f, true);
}

void FGTUIPainter::CheckMark(FVector2f Center, float Size, const GTUI::FRgba& Color, float Width)
{
	TArray<FVector2f> Points;
	Points.Add(Center + FVector2f(-0.50f, 0.05f) * Size);
	Points.Add(Center + FVector2f(-0.15f, 0.42f) * Size);
	Points.Add(Center + FVector2f(0.52f, -0.42f) * Size);
	Poly(Points, Color, Width);
}

void FGTUIPainter::CrossMark(FVector2f Center, float Size, const GTUI::FRgba& Color, float Width)
{
	Line(Center + FVector2f(-0.4f, -0.4f) * Size, Center + FVector2f(0.4f, 0.4f) * Size, Color, Width);
	Line(Center + FVector2f(-0.4f, 0.4f) * Size, Center + FVector2f(0.4f, -0.4f) * Size, Color, Width);
}
