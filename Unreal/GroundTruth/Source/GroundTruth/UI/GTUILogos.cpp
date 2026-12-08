#include "UI/GTUILogos.h"

#include "Framework/Application/SlateApplication.h"
#include "GroundTruth.h"
#include "HAL/FileManager.h"
#include "ImageCore.h"
#include "IImageWrapperModule.h"
#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Rendering/SlateRenderer.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UI/GTUIImage.h"

int32 FGTUILogos::Load()
{
	if (bLoaded)
	{
		return 0;
	}
	if (!FSlateApplication::IsInitialized() || FSlateApplication::Get().GetRenderer() == nullptr)
	{
		UE_LOG(LogGroundTruth, Warning, TEXT("GTUI logos: no Slate renderer; logos not loaded."));
		return 0;
	}
	int32 Count = 0;
	// 800 px is above the largest size a logo is drawn at 4K (about 640 px wide) and far below the 2000 px source.
	Count += LoadOne(TEXT("cesium-reversed.png"), TEXT("GTUI_Logo_CesiumReversed"), 800, CesiumReversed) ? 1 : 0;
	Count += LoadOne(TEXT("bentley-white.png"), TEXT("GTUI_Logo_BentleyWhite"), 800, BentleyWhite) ? 1 : 0;
	Count += LoadOne(TEXT("cesium-white.png"), TEXT("GTUI_Logo_CesiumWhite"), 800, CesiumWhite) ? 1 : 0;
	// 2560 px wide: a full 1920x1080 design frame, with margin for 1440p. Missing file is not an error (warning only).
	Count += LoadOne(TEXT("wall-hero.jpg"), TEXT("GTUI_WallHero"), 2560, WallHero, TEXT("Hero")) ? 1 : 0;
	Count += LoadOne(TEXT("terrain_run_key_art_4k.jpg"), TEXT("GTUI_KeyArt"), 2560, KeyArt, TEXT("Splash")) ? 1 : 0;
	LoadBasemaps();
	LoadLoadingStills();
	LoadAircraftImages();
	LoadXboxIcons();
	LoadBriefCards();
	LoadModeCards();
	LoadHangarArt();
	bLoaded = true;
	return Count;
}

void FGTUILogos::Release()
{
	CesiumReversed = FGTUILogo();
	BentleyWhite = FGTUILogo();
	CesiumWhite = FGTUILogo();
	WallHero = FGTUILogo();
	KeyArt = FGTUILogo();
	LoadingStills.Reset();
	AircraftImages.Reset();
	XboxIcons.Reset();
	BriefCards.Reset();
	ModeCards.Reset();
	HangarArt.Reset();
	Basemaps.Reset();
	bLoaded = false;
}

bool FGTUILogos::LoadOne(const TCHAR* FileName, const TCHAR* ResourceName, int32 MaxWidth, FGTUILogo& Out, const TCHAR* SubDir) const
{
	const FString Path = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("GroundTruthData/UI"), SubDir, FileName);
	TArray<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *Path))
	{
		UE_LOG(LogGroundTruth, Warning, TEXT("GTUI logos: cannot read %s; that logo will not be drawn."), *Path);
		return false;
	}
	IImageWrapperModule& Module = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
	FImage Image;
	if (!Module.DecompressImage(Bytes.GetData(), Bytes.Num(), Image) || Image.SizeX <= 0 || Image.SizeY <= 0)
	{
		UE_LOG(LogGroundTruth, Warning, TEXT("GTUI logos: %s is not a PNG the engine can decode."), *Path);
		return false;
	}
	Image.ChangeFormat(ERawImageFormat::BGRA8, EGammaSpace::sRGB);

	int32 W = 0;
	int32 H = 0;
	GTUI::FitWidth(Image.SizeX, Image.SizeY, MaxWidth, W, H);
	TArray<uint8> Pixels;
	if (W < Image.SizeX)
	{
		std::vector<uint8_t> Reduced;
		if (!GTUI::DownscaleBox4(Image.RawData.GetData(), Image.SizeX, Image.SizeY, W, H, Reduced))
		{
			UE_LOG(LogGroundTruth, Warning, TEXT("GTUI logos: cannot reduce %s."), *Path);
			return false;
		}
		Pixels.Append(Reduced.data(), static_cast<int32>(Reduced.size()));
	}
	else
	{
		Pixels.Append(Image.RawData.GetData(), static_cast<int32>(Image.RawData.Num()));
	}

	Out.Brush = FSlateDynamicImageBrush::CreateWithImageData(FName(ResourceName), FVector2f(static_cast<float>(W), static_cast<float>(H)), Pixels);
	Out.Aspect = static_cast<float>(Image.SizeX) / static_cast<float>(Image.SizeY);
	if (!Out.Brush.IsValid())
	{
		UE_LOG(LogGroundTruth, Warning, TEXT("GTUI logos: the renderer refused %s."), *Path);
		return false;
	}
	UE_LOG(LogGroundTruth, Display, TEXT("GTUI logos: %s %dx%d (shown from %dx%d)"), FileName, Image.SizeX, Image.SizeY, W, H);
	return true;
}

int32 FGTUILogos::LoadLoadingStills()
{
	const FString Dir = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("GroundTruthData/UI/Loading"));
	TArray<FString> Files;
	IFileManager::Get().FindFiles(Files, *FPaths::Combine(Dir, TEXT("*.png")), true, false);
	TArray<FString> Jpgs;
	IFileManager::Get().FindFiles(Jpgs, *FPaths::Combine(Dir, TEXT("*.jpg")), true, false);
	Files.Append(Jpgs);
	for (const FString& Name : Files)
	{
		const FString MissionId = FPaths::GetBaseFilename(Name);
		if (LoadingStills.Contains(MissionId)) { continue; }
		FGTUILogo Still;
		// 2560 px wide, like the hero: a full 1920x1080 frame with margin for 1440p.
		if (LoadOne(*Name, *(TEXT("GTUI_Loading_") + MissionId), 2560, Still, TEXT("Loading")))
		{
			LoadingStills.Add(MissionId, MoveTemp(Still));
		}
	}
	UE_LOG(LogGroundTruth, Display, TEXT("GTUI loading stills: %d loaded from %s"), LoadingStills.Num(), *FPaths::ConvertRelativePathToFull(Dir));
	return LoadingStills.Num();
}

int32 FGTUILogos::LoadAircraftImages()
{
	const FString Dir = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("GroundTruthData/UI/Aircraft"));
	TArray<FString> Files;
	IFileManager::Get().FindFiles(Files, *FPaths::Combine(Dir, TEXT("*.png")), true, false);
	for (const FString& Name : Files)
	{
		const FString Key = FPaths::GetBaseFilename(Name).ToUpper();
		if (AircraftImages.Contains(Key)) { continue; }
		FGTUILogo Image;
		if (LoadOne(*Name, *(TEXT("GTUI_Aircraft_") + Key), 1280, Image, TEXT("Aircraft")))
		{
			AircraftImages.Add(Key, MoveTemp(Image));
		}
	}
	UE_LOG(LogGroundTruth, Display, TEXT("GTUI aircraft images: %d loaded from %s"), AircraftImages.Num(), *FPaths::ConvertRelativePathToFull(Dir));
	return AircraftImages.Num();
}

int32 FGTUILogos::LoadXboxIcons()
{
	// [Gemini GEM-R2] Load proper Xbox Series button icons for Target Acquisition.
	const FString Dir = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("GroundTruthData/UI/Icons/Xbox"));
	TArray<FString> Files;
	IFileManager::Get().FindFiles(Files, *FPaths::Combine(Dir, TEXT("*.png")), true, false);
	for (const FString& Name : Files)
	{
		const FString Key = FPaths::GetBaseFilename(Name).ToUpper();
		if (XboxIcons.Contains(Key)) { continue; }
		FGTUILogo Icon;
		if (LoadOne(*Name, *(TEXT("GTUI_Xbox_") + Key), 256, Icon, TEXT("Icons/Xbox")))
		{
			XboxIcons.Add(Key, MoveTemp(Icon));
		}
	}
	UE_LOG(LogGroundTruth, Display, TEXT("GTUI Xbox icons: %d loaded from %s"), XboxIcons.Num(), *FPaths::ConvertRelativePathToFull(Dir));
	return XboxIcons.Num();
}

int32 FGTUILogos::LoadBriefCards()
{
	// [Gemini GEM-R2] Load 4 illustrated pre-mission briefing cards (brief_gates, brief_terrain, brief_clock, brief_scan).
	const FString Dir = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("GroundTruthData/UI/Brief"));
	TArray<FString> Files;
	IFileManager::Get().FindFiles(Files, *FPaths::Combine(Dir, TEXT("*.jpg")), true, false);
	TArray<FString> Pngs;
	IFileManager::Get().FindFiles(Pngs, *FPaths::Combine(Dir, TEXT("*.png")), true, false);
	Files.Append(Pngs);
	for (const FString& Name : Files)
	{
		const FString Key = FPaths::GetBaseFilename(Name).ToLower();
		if (BriefCards.Contains(Key)) { continue; }
		FGTUILogo Card;
		if (LoadOne(*Name, *(TEXT("GTUI_Brief_") + Key), 800, Card, TEXT("Brief")))
		{
			BriefCards.Add(Key, MoveTemp(Card));
		}
	}
	UE_LOG(LogGroundTruth, Display, TEXT("GTUI brief cards: %d loaded from %s"), BriefCards.Num(), *FPaths::ConvertRelativePathToFull(Dir));
	return BriefCards.Num();
}

int32 FGTUILogos::LoadModeCards()
{
	// ARCADE mode screen pictures: mode_single, mode_versus, mode_freefly (UI/Modes). 1000 px wide is above the 492 design px they are drawn at on a 1440p screen.
	const FString Dir = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("GroundTruthData/UI/Modes"));
	TArray<FString> Files;
	IFileManager::Get().FindFiles(Files, *FPaths::Combine(Dir, TEXT("*.jpg")), true, false);
	TArray<FString> Pngs;
	IFileManager::Get().FindFiles(Pngs, *FPaths::Combine(Dir, TEXT("*.png")), true, false);
	Files.Append(Pngs);
	for (const FString& Name : Files)
	{
		const FString Key = FPaths::GetBaseFilename(Name).ToLower();
		if (ModeCards.Contains(Key)) { continue; }
		FGTUILogo Card;
		if (LoadOne(*Name, *(TEXT("GTUI_Mode_") + Key), 1000, Card, TEXT("Modes"))) { ModeCards.Add(Key, MoveTemp(Card)); }
	}
	UE_LOG(LogGroundTruth, Display, TEXT("GTUI mode cards: %d loaded from %s"), ModeCards.Num(), *FPaths::ConvertRelativePathToFull(Dir));
	return ModeCards.Num();
}

int32 FGTUILogos::LoadHangarArt()
{
	// ARCADE aircraft select: one full-screen hangar picture per roster row (<art key>.jpg) and its locked twin (<art key>_locked.jpg, the aircraft as a dark shape). The picture
	// fills the screen behind the stats panel, so it is kept at 1920 px; the locked one is a silhouette with no detail to lose and is kept at 1280.
	const FString Dir = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("GroundTruthData/UI/Hangar"));
	TArray<FString> Files;
	IFileManager::Get().FindFiles(Files, *FPaths::Combine(Dir, TEXT("*.jpg")), true, false);
	TArray<FString> Pngs;
	IFileManager::Get().FindFiles(Pngs, *FPaths::Combine(Dir, TEXT("*.png")), true, false);
	Files.Append(Pngs);
	for (const FString& Name : Files)
	{
		const FString Key = FPaths::GetBaseFilename(Name).ToLower();
		if (HangarArt.Contains(Key)) { continue; }
		FGTUILogo Picture;
		if (LoadOne(*Name, *(TEXT("GTUI_Hangar_") + Key), Key.EndsWith(TEXT("_locked")) ? 1280 : 1920, Picture, TEXT("Hangar"))) { HangarArt.Add(Key, MoveTemp(Picture)); }
	}
	UE_LOG(LogGroundTruth, Display, TEXT("GTUI hangar pictures: %d loaded from %s"), HangarArt.Num(), *FPaths::ConvertRelativePathToFull(Dir));
	return HangarArt.Num();
}

int32 FGTUILogos::LoadBasemaps()
{
	const FString Dir = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("GroundTruthData/UI/Maps"));
	TArray<FString> Sidecars;
	IFileManager::Get().FindFiles(Sidecars, *FPaths::Combine(Dir, TEXT("*.json")), true, false);
	IImageWrapperModule& Module = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
	for (const FString& Name : Sidecars)
	{
		FString Text;
		TSharedPtr<FJsonObject> Json;
		if (!FFileHelper::LoadFileToString(Text, *FPaths::Combine(Dir, Name)) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Json) || !Json.IsValid())
		{
			UE_LOG(LogGroundTruth, Warning, TEXT("GTUI basemap: cannot parse %s; that map stays vector-only."), *Name);
			continue;
		}
		FGTUIBasemap Map;
		Map.MissionId = Json->GetStringField(TEXT("mission_id"));
		Map.MinEastM = Json->GetNumberField(TEXT("min_e"));
		Map.MaxEastM = Json->GetNumberField(TEXT("max_e"));
		Map.MinNorthM = Json->GetNumberField(TEXT("min_n"));
		Map.MaxNorthM = Json->GetNumberField(TEXT("max_n"));
		Map.Credit = Json->GetStringField(TEXT("map_credit"));
		Map.CreditFull = Json->GetStringField(TEXT("attribution"));
		TArray<uint8> Bytes;
		FImage Image;
		const FString Png = FPaths::Combine(Dir, FPaths::GetBaseFilename(Name) + TEXT(".png"));
		if (!FFileHelper::LoadFileToArray(Bytes, *Png) || !Module.DecompressImage(Bytes.GetData(), Bytes.Num(), Image) || Image.SizeX <= 0 || Image.SizeY <= 0)
		{
			UE_LOG(LogGroundTruth, Warning, TEXT("GTUI basemap: cannot read or decode %s; that map stays vector-only."), *Png);
			continue;
		}
		Image.ChangeFormat(ERawImageFormat::BGRA8, EGammaSpace::sRGB);
		TArray<uint8> Pixels;
		Pixels.Append(Image.RawData.GetData(), static_cast<int32>(Image.RawData.Num()));
		Map.Brush = FSlateDynamicImageBrush::CreateWithImageData(FName(*(TEXT("GTUI_Basemap_") + Map.MissionId)), FVector2f(static_cast<float>(Image.SizeX), static_cast<float>(Image.SizeY)), Pixels);
		if (!Map.IsValid())
		{
			UE_LOG(LogGroundTruth, Warning, TEXT("GTUI basemap: %s has no usable brush or bounds."), *Name);
			continue;
		}
		UE_LOG(LogGroundTruth, Display, TEXT("GTUI basemap: %s %dx%d, E %.0f..%.0f N %.0f..%.0f"), *Map.MissionId, Image.SizeX, Image.SizeY, Map.MinEastM, Map.MaxEastM, Map.MinNorthM, Map.MaxNorthM);
		Basemaps.Add(MoveTemp(Map));
	}
	UE_LOG(LogGroundTruth, Display, TEXT("GTUI basemap: %d of %d sidecar(s) loaded from %s"), Basemaps.Num(), Sidecars.Num(), *FPaths::ConvertRelativePathToFull(Dir));
	return Basemaps.Num();
}
