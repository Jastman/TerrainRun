#include <cstdio>
#include <cstdlib>

#include "UI/GTUIGallerySamples.h"
#include "UI/GTUIPainter.h"
#include "UI/GTUIScreens.h"
#include "widths.h"

static float AdvanceEm(EGTUIFont Slot, int Cp)
{
	const FMockWidth* T = Slot == EGTUIFont::Display ? MockWidths_Display : (Slot == EGTUIFont::Mono ? MockWidths_Mono : MockWidths_Sans);
	const size_t N = 98;
	for (size_t I = 0; I < N; ++I) { if (T[I].Cp == Cp) { return T[I].Em; } }
	return 0.55f;
}

FVector2f FGTUIPainter::MeasureText(const FString& Value, EGTUIFont Slot, float Px, float Tracking) const
{
	const float P = bSmallText ? Px : FMath::Max(Px, GTUI::kMinTextPx);
	float W = 0.0f;
	const std::string& S = Value.S;
	for (size_t I = 0; I < S.size();)
	{
		unsigned char C = static_cast<unsigned char>(S[I]);
		int Cp = C; size_t L = 1;
		if (C >= 0xE0) { Cp = ((C & 0x0F) << 12) | ((static_cast<unsigned char>(S[I + 1]) & 0x3F) << 6) | (static_cast<unsigned char>(S[I + 2]) & 0x3F); L = 3; }
		else if (C >= 0xC0) { Cp = ((C & 0x1F) << 6) | (static_cast<unsigned char>(S[I + 1]) & 0x3F); L = 2; }
		W += (AdvanceEm(Slot, Cp) + Tracking) * P;
		I += L;
	}
	return FVector2f(W, 1.17f * P);
}

FVector2f FGTUIPainter::Text(const FString& Value, EGTUIFont Slot, float Px, FVector2f Pos, const GTUI::FRgba& Color, EGTUIAlign Align, float Tracking, bool bShadow)
{
	if (Value.IsEmpty()) { return FVector2f(); }
	const float P = bSmallText ? Px : FMath::Max(Px, GTUI::kMinTextPx);
	const FVector2f M = MeasureText(Value, Slot, Px, Tracking);
	float X = Pos.X;
	if (Align == EGTUIAlign::Center) { X -= 0.5f * M.X; } else if (Align == EGTUIAlign::Right) { X -= M.X; }
	std::string Esc;
	for (char C : Value.S) { if (C == '"' || C == '\\') { Esc += '\\'; } Esc += C; }
	Emit("{\"op\":\"text\",\"small\":%d,\"s\":\"%s\",\"slot\":%d,\"px\":%.1f,\"x\":%.1f,\"y\":%.1f,\"w\":%.1f,\"h\":%.1f,\"c\":%s,\"t\":%.3f,\"shadow\":%d}", bSmallText ? 1 : 0, Esc.c_str(), static_cast<int>(Slot), P, X, Pos.Y + GroupRise, M.X, M.Y, Col(Color).c_str(), Tracking, bShadow ? 1 : 0);
	return M;
}

int main(int argc, char** argv)
{
	const char* OutDir = argc > 1 ? argv[1] : ".";
	const std::vector<GTUI::FGalleryFrame> Frames = GTUI::BuildGalleryFrames();
	// Logos: the aspect ratios of the real files (2000x428 and 518x125).
	FGTUILogos Logos;
	static FSlateDynamicImageBrush Cesium; Cesium.Name = "cesium-reversed";
	static FSlateDynamicImageBrush Bentley; Bentley.Name = "bentley-white";
	Logos.CesiumReversed.Brush.P = std::shared_ptr<FSlateDynamicImageBrush>(&Cesium, [](FSlateDynamicImageBrush*) {});
	Logos.CesiumReversed.Aspect = 2000.0f / 428.0f;
	Logos.BentleyWhite.Brush.P = std::shared_ptr<FSlateDynamicImageBrush>(&Bentley, [](FSlateDynamicImageBrush*) {});
	Logos.BentleyWhite.Aspect = 518.0f / 125.0f;
	for (const GTUI::FGalleryFrame& F : Frames)
	{
		char Path[512];
		std::snprintf(Path, sizeof(Path), "%s/%s.ops", OutDir, F.Name.c_str());
		FILE* Out = std::fopen(Path, "w");
		FGTUIAnimState Anim;
		Anim.Snap(F.Snapshot);
		Anim.Advance(F.Snapshot, F.SettleSeconds);
		FGTUIPainter Painter(Out);
		FGTUIHitList Hits;
		const FGTUIPaintContext Ctx{ F.Snapshot, F.Extras, Anim, Logos, true, &Hits, F.Extras.GalleryHover };
		GTUIPaintScreen(Painter, Ctx);
		for (const FGTUIHitList::FEntry& E : Hits.GetEntries()) { std::fprintf(Out, "{\"op\":\"hit\",\"kind\":%d,\"i\":%d,\"d\":%d,\"x\":%.1f,\"y\":%.1f,\"w\":%.1f,\"h\":%.1f}\n", static_cast<int>(E.Target.Kind), E.Target.Index, E.Target.Direction, E.X, E.Y, E.W, E.H); }
		std::fclose(Out);
	}
	std::printf("%zu frames\n", Frames.size());
	return 0;
}
