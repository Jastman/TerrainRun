// MOCK painter: records the draw calls of the screens as JSON lines. Mirrors the public interface of the real GTUIPainter.h.
#pragma once
#include "CoreMinimal.h"
#include "UI/GTUIFonts.h"
#include "UI/GTUILogos.h"
#include "UI/GTUIInput.h"
#include "UI/GTUITokens.h"

enum class EGTUIAlign : uint8 { Left, Center, Right };

struct FGTUIPromptOpts
{
	const GTUI::FRgba* Edge = nullptr;
	bool bPulse = false;
	float Phase = 0.0f;
	FString SecondLine;
	FGTUITarget Target;
};

class FGTUIPainter
{
public:
	FGTUIPainter(FILE* InOut) : Out(InOut) {}
	void SetHitList(FGTUIHitList* InHits) { Hits = InHits; }
	void SetHovered(const FGTUITarget& InHovered) { Hovered = InHovered; }
	void RegisterTarget(const FGTUITarget& Target, FVector2f Pos, FVector2f Size) { if (Hits && !Target.IsNone()) { Hits->Add(Target, Pos.X, Pos.Y, Size.X, Size.Y); } }
	bool IsHovered(const FGTUITarget& Target) const { return !Target.IsNone() && Hovered.Same(Target); }
	void SetSmallTextAllowed(bool bAllow) { bSmallText = bAllow; }
	void DrawCursor(FVector2f Pos)
	{
		const float K = 1.5f;
		auto At = [&](float X, float Y) { return Pos + FVector2f(X, Y) * K; };
		TArray<FVector2f> O;
		O.Add(At(0, 0)); O.Add(At(0, 17)); O.Add(At(4.5f, 13)); O.Add(At(7.5f, 20)); O.Add(At(10, 19)); O.Add(At(7, 12)); O.Add(At(12.5f, 12));
		FillTriangle(At(0, 0), At(0, 17), At(12.5f, 12), GTUI::Hex(0x10161C));
		Poly(O, GTUI::White, 2.5f, true);
	}
	FVector2f GetLocalSize() const { return FVector2f(1920, 1080); }
	float GetScale() const { return 1.0f; }
	int32 GetLayer() const { return 0; }
	void SetGroup(float Alpha, float RisePx) { GroupAlpha = Alpha; GroupRise = RisePx; }
	void ClearGroup() { SetGroup(1.0f, 0.0f); }
	float GetGroupAlpha() const { return GroupAlpha; }

	void FullBleed(const GTUI::FRgba& C) { Emit("{\"op\":\"full\",\"c\":%s}", Col(C).c_str()); }
	void FullBleedGradient(const GTUI::FRgba& T, const GTUI::FRgba& B) { Emit("{\"op\":\"fullgrad\",\"a\":%s,\"b\":%s}", Col(T).c_str(), Col(B).c_str()); }
	void Rect(FVector2f Pos, FVector2f Size, const GTUI::FRgba& Fill) { Pos = Pos + FVector2f(0, GroupRise); Emit("{\"op\":\"rect\",\"x\":%.1f,\"y\":%.1f,\"w\":%.1f,\"h\":%.1f,\"c\":%s}", Pos.X, Pos.Y, Size.X, Size.Y, Col(Fill).c_str()); }
	void RectOutline(FVector2f Pos, FVector2f Size, const GTUI::FRgba& Edge, float Width)
	{
		Rect(Pos, FVector2f(Size.X, Width), Edge);
		Rect(FVector2f(Pos.X, Pos.Y + Size.Y - Width), FVector2f(Size.X, Width), Edge);
		Rect(FVector2f(Pos.X, Pos.Y + Width), FVector2f(Width, Size.Y - 2.0f * Width), Edge);
		Rect(FVector2f(Pos.X + Size.X - Width, Pos.Y + Width), FVector2f(Width, Size.Y - 2.0f * Width), Edge);
	}
	void RoundRect(FVector2f Pos, FVector2f Size, float Radius, const GTUI::FRgba& Fill, const GTUI::FRgba& Edge, float EdgeWidth)
	{
		Pos = Pos + FVector2f(0, GroupRise);
		Emit("{\"op\":\"rrect\",\"x\":%.1f,\"y\":%.1f,\"w\":%.1f,\"h\":%.1f,\"r\":%.1f,\"c\":%s,\"e\":%s,\"ew\":%.1f}", Pos.X, Pos.Y, Size.X, Size.Y, Radius, Col(Fill).c_str(), Col(Edge).c_str(), EdgeWidth);
	}
	void Glass(FVector2f Pos, FVector2f Size, bool bDanger = false, const GTUI::FRgba* EdgeOverride = nullptr, float EdgeWidth = 1.0f)
	{
		Pos = Pos + FVector2f(0, GroupRise);
		const GTUI::FRgba Fill = bDanger ? GTUI::GlassFillDanger : GTUI::GlassFill;
		const GTUI::FRgba Edge = EdgeOverride ? *EdgeOverride : (bDanger ? GTUI::Red : GTUI::GlassEdge);
		Emit("{\"op\":\"glass\",\"x\":%.1f,\"y\":%.1f,\"w\":%.1f,\"h\":%.1f,\"c\":%s,\"e\":%s,\"ew\":%.1f}", Pos.X, Pos.Y, Size.X, Size.Y, Col(Fill).c_str(), Col(Edge).c_str(), EdgeWidth);
	}
	void Gradient(FVector2f Pos, FVector2f Size, const GTUI::FRgba& A, const GTUI::FRgba& B, bool bVertical)
	{
		Pos = Pos + FVector2f(0, GroupRise);
		Emit("{\"op\":\"grad\",\"x\":%.1f,\"y\":%.1f,\"w\":%.1f,\"h\":%.1f,\"a\":%s,\"b\":%s,\"v\":%d}", Pos.X, Pos.Y, Size.X, Size.Y, Col(A).c_str(), Col(B).c_str(), bVertical ? 1 : 0);
	}
	void Line(FVector2f A, FVector2f B, const GTUI::FRgba& Color, float Width) { TArray<FVector2f> P; P.Add(A); P.Add(B); Poly(P, Color, Width, false); }
	void Poly(const TArray<FVector2f>& Points, const GTUI::FRgba& Color, float Width, bool bClosed = false)
	{
		std::string Pts;
		for (const FVector2f& P : Points) { char B[64]; std::snprintf(B, sizeof(B), "%s[%.1f,%.1f]", Pts.empty() ? "" : ",", P.X, P.Y + GroupRise); Pts += B; }
		Emit("{\"op\":\"poly\",\"p\":[%s],\"c\":%s,\"w\":%.1f,\"closed\":%d}", Pts.c_str(), Col(Color).c_str(), Width, bClosed ? 1 : 0);
	}
	void Circle(FVector2f Center, float Radius, const GTUI::FRgba& Color, float Width, int32 Segments = 48)
	{
		(void)Segments;
		Emit("{\"op\":\"circle\",\"x\":%.1f,\"y\":%.1f,\"r\":%.1f,\"c\":%s,\"w\":%.1f}", Center.X, Center.Y + GroupRise, Radius, Col(Color).c_str(), Width);
	}
	void Dot(FVector2f Center, float Radius, const GTUI::FRgba& Color) { RoundRect(Center - FVector2f(Radius, Radius), FVector2f(2 * Radius, 2 * Radius), Radius, Color, GTUI::FRgba{ 0, 0, 0, 0 }, 0.0f); }
	void FillTriangle(FVector2f A, FVector2f B, FVector2f C, const GTUI::FRgba& Color)
	{
		Emit("{\"op\":\"tri\",\"p\":[[%.1f,%.1f],[%.1f,%.1f],[%.1f,%.1f]],\"c\":%s}", A.X, A.Y + GroupRise, B.X, B.Y + GroupRise, C.X, C.Y + GroupRise, Col(Color).c_str());
	}
	void Brackets(FVector2f Pos, FVector2f Size, const GTUI::FRgba& Color, float Length = 31.0f, float Width = 2.0f)
	{
		const float L = FMath::Min(Length, 0.5f * FMath::Min(Size.X, Size.Y));
		const FVector2f P0 = Pos, P1 = Pos + Size;
		Rect(P0, FVector2f(L, Width), Color); Rect(P0, FVector2f(Width, L), Color);
		Rect(FVector2f(P1.X - L, P0.Y), FVector2f(L, Width), Color); Rect(FVector2f(P1.X - Width, P0.Y), FVector2f(Width, L), Color);
		Rect(FVector2f(P0.X, P1.Y - Width), FVector2f(L, Width), Color); Rect(FVector2f(P0.X, P1.Y - L), FVector2f(Width, L), Color);
		Rect(FVector2f(P1.X - L, P1.Y - Width), FVector2f(L, Width), Color); Rect(FVector2f(P1.X - Width, P1.Y - L), FVector2f(Width, L), Color);
	}
	void Image(const FSlateBrush* Brush, FVector2f Pos, FVector2f Size, const GTUI::FRgba& Tint)
	{
		(void)Tint;
		if (!Brush) { return; }
		Emit("{\"op\":\"image\",\"n\":\"%s\",\"x\":%.1f,\"y\":%.1f,\"w\":%.1f,\"h\":%.1f}", Brush->Name.c_str(), Pos.X, Pos.Y + GroupRise, Size.X, Size.Y);
	}
	void ImageCircleUV(const FSlateBrush* Brush, FVector2f UV0, FVector2f UV1, FVector2f Center, float Radius, const GTUI::FRgba& Tint)
	{
		(void)Tint;
		if (!Brush) { return; }
		Emit("{\"op\":\"imagecircle\",\"n\":\"%s\",\"u0\":%.4f,\"v0\":%.4f,\"u1\":%.4f,\"v1\":%.4f,\"x\":%.1f,\"y\":%.1f,\"r\":%.1f}", Brush->Name.c_str(), UV0.X, UV0.Y, UV1.X, UV1.Y, Center.X, Center.Y + GroupRise, Radius);
	}
	void ClipBegin(FVector2f Pos, FVector2f Size) { Emit("{\"op\":\"clip\",\"x\":%.1f,\"y\":%.1f,\"w\":%.1f,\"h\":%.1f}", Pos.X, Pos.Y + GroupRise, Size.X, Size.Y); }
	void ClipEnd() { Emit("{\"op\":\"unclip\"}"); }

	FVector2f MeasureText(const FString& Value, EGTUIFont Slot, float Px, float Tracking = 0.0f) const;
	FVector2f Text(const FString& Value, EGTUIFont Slot, float Px, FVector2f Pos, const GTUI::FRgba& Color, EGTUIAlign Align = EGTUIAlign::Left, float Tracking = 0.0f, bool bShadow = false);
	TArray<FString> Wrap(const FString& Value, EGTUIFont Slot, float Px, float MaxWidth, float Tracking = 0.0f) const
	{
		TArray<FString> Lines, Words;
		Value.ParseIntoArray(Words, " ", true);
		FString Current;
		for (const FString& Word : Words)
		{
			const FString Trial = Current.IsEmpty() ? Word : Current + FString(" ") + Word;
			if (!Current.IsEmpty() && MeasureText(Trial, Slot, Px, Tracking).X > MaxWidth) { Lines.Add(Current); Current = Word; }
			else { Current = Trial; }
		}
		if (!Current.IsEmpty()) { Lines.Add(Current); }
		return Lines;
	}
	FVector2f Label(const FString& Value, FVector2f Pos, const GTUI::FRgba& Color = GTUI::Label, EGTUIAlign Align = EGTUIAlign::Left, float Px = GTUI::kLabelPx)
	{
		return Text(Value.ToUpper(), EGTUIFont::Mono, Px, Pos, Color, Align, GTUI::kLabelTracking);
	}
	FVector2f MeasurePrompt(const FString& Glyph, const FString& Value, const FString& SecondLine = FString()) const
	{
		const float GlyphW = FMath::Max(40.0f, MeasureText(Glyph.ToUpper(), EGTUIFont::Mono, 24.0f).X + 24.0f);
		const float TextW = MeasureText(Value.ToUpper(), EGTUIFont::Mono, 26.0f, 0.06f).X;
		const float SecondW = SecondLine.IsEmpty() ? 0.0f : MeasureText(SecondLine.ToUpper(), EGTUIFont::Mono, GTUI::kMinTextPx, 0.02f).X;
		return FVector2f(9.0f + GlyphW + 16.0f + FMath::Max(TextW, SecondW) + 26.0f, SecondLine.IsEmpty() ? 56.0f : 80.0f);
	}
	FVector2f Prompt(const FString& Glyph, const FString& Value, FVector2f Pos, const FGTUIPromptOpts& Opts = FGTUIPromptOpts())
	{
		const FVector2f Size = MeasurePrompt(Glyph, Value, Opts.SecondLine);
		const bool bHover = IsHovered(Opts.Target);
		const float Mod = Opts.bPulse ? 0.62f + 0.38f * Opts.Phase : 1.0f;
		const float Saved = GroupAlpha;
		GroupAlpha = Saved * Mod;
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
		GroupAlpha = Saved;
		RegisterTarget(Opts.Target, Pos, Size);
		return Size;
	}
	void CheckMark(FVector2f Center, float Size, const GTUI::FRgba& Color, float Width = 3.0f)
	{
		TArray<FVector2f> P;
		P.Add(Center + FVector2f(-0.50f, 0.05f) * Size); P.Add(Center + FVector2f(-0.15f, 0.42f) * Size); P.Add(Center + FVector2f(0.52f, -0.42f) * Size);
		Poly(P, Color, Width);
	}
	void CrossMark(FVector2f Center, float Size, const GTUI::FRgba& Color, float Width = 3.0f)
	{
		Line(Center + FVector2f(-0.4f, -0.4f) * Size, Center + FVector2f(0.4f, 0.4f) * Size, Color, Width);
		Line(Center + FVector2f(-0.4f, 0.4f) * Size, Center + FVector2f(0.4f, -0.4f) * Size, Color, Width);
	}

private:
	std::string Col(const GTUI::FRgba& C) const { char B[96]; std::snprintf(B, sizeof(B), "[%.4f,%.4f,%.4f,%.4f]", C.R, C.G, C.B, C.A * GroupAlpha); return B; }
	void Emit(const char* Fmt, ...) const { va_list A; va_start(A, Fmt); std::vfprintf(Out, Fmt, A); va_end(A); std::fputc('\n', Out); }
	FILE* Out;
	bool bSmallText = false;
	FGTUIHitList* Hits = nullptr;
	FGTUITarget Hovered;
	float GroupAlpha = 1.0f;
	float GroupRise = 0.0f;
};
