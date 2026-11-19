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
	LoadBasemaps();
	bLoaded = true;
	return Count;
}

void FGTUILogos::Release()
{
	CesiumReversed = FGTUILogo();
	BentleyWhite = FGTUILogo();
	CesiumWhite = FGTUILogo();
	Basemaps.Reset();
	bLoaded = false;
}

bool FGTUILogos::LoadOne(const TCHAR* FileName, const TCHAR* ResourceName, int32 MaxWidth, FGTUILogo& Out) const
{
	const FString Path = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("GroundTruthData/UI/Brand"), FileName);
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
