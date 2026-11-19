// Ground Truth - WS4 (gt-world). See GTHeightProbeActor.h.

#include "World/GTHeightProbeActor.h"

#include "Cesium3DTileset.h"
#include "Cesium3DTilesetLoadFailureDetails.h"
#include "CesiumGeoreference.h"
#include "CesiumSampleHeightResult.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

DEFINE_LOG_CATEGORY_STATIC(LogGTHeightProbe, Log, All);

namespace
{
	constexpr int32 MaxPoints = 2000;
	constexpr int64 TerrainIonAssetId = 1; // Cesium World Terrain

	TSharedRef<FJsonObject> PointToJson(const FGTHeightProbePoint& P)
	{
		TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
		O->SetStringField(TEXT("id"), P.Id);
		O->SetNumberField(TEXT("lon"), P.LonDeg);
		O->SetNumberField(TEXT("lat"), P.LatDeg);
		O->SetBoolField(TEXT("sampled"), P.bSampled);
		if (P.bSampled)
		{
			O->SetNumberField(TEXT("sampled_height_m"), P.SampledHeightM);
		}
		if (P.bHasRaster)
		{
			O->SetNumberField(TEXT("raster_m"), P.RasterHeightM);
			if (P.bSampled)
			{
				O->SetNumberField(TEXT("diff_m"), P.SampledHeightM - P.RasterHeightM);
			}
		}
		return O;
	}
}

AGTHeightProbeActor::AGTHeightProbeActor()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;
}

bool AGTHeightProbeActor::ParsePoints(const FString& JsonText, TArray<FGTHeightProbePoint>& OutPoints, FString& OutError)
{
	OutPoints.Reset();
	TSharedPtr<FJsonValue> Root;
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonText);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		OutError = TEXT("the points file is not valid JSON");
		return false;
	}
	const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
	if (Root->Type == EJson::Array)
	{
		Items = &Root->AsArray();
	}
	else if (Root->Type == EJson::Object)
	{
		const TSharedPtr<FJsonObject> Object = Root->AsObject();
		if (!Object.IsValid() || !Object->TryGetArrayField(TEXT("points"), Items))
		{
			OutError = TEXT("expected a JSON array or an object with a \"points\" array");
			return false;
		}
	}
	else
	{
		OutError = TEXT("expected a JSON array or an object with a \"points\" array");
		return false;
	}
	if (!Items || Items->Num() == 0 || Items->Num() > MaxPoints)
	{
		OutError = FString::Printf(TEXT("the points file must hold 1 to %d points"), MaxPoints);
		return false;
	}
	for (int32 Index = 0; Index < Items->Num(); ++Index)
	{
		const TSharedPtr<FJsonObject>* ItemObject = nullptr;
		if (!(*Items)[Index].IsValid() || !(*Items)[Index]->TryGetObject(ItemObject) || !ItemObject || !ItemObject->IsValid())
		{
			OutError = FString::Printf(TEXT("point %d is not an object"), Index);
			return false;
		}
		FGTHeightProbePoint P;
		if (!(*ItemObject)->TryGetStringField(TEXT("id"), P.Id) || P.Id.IsEmpty())
		{
			P.Id = FString::Printf(TEXT("p%d"), Index);
		}
		if (!(*ItemObject)->TryGetNumberField(TEXT("lon"), P.LonDeg) || !(*ItemObject)->TryGetNumberField(TEXT("lat"), P.LatDeg))
		{
			OutError = FString::Printf(TEXT("point %d (%s) needs numeric lon and lat"), Index, *P.Id);
			return false;
		}
		if (!FMath::IsFinite(P.LonDeg) || !FMath::IsFinite(P.LatDeg) || P.LonDeg < -180.0 || P.LonDeg > 180.0 || P.LatDeg < -90.0 || P.LatDeg > 90.0)
		{
			OutError = FString::Printf(TEXT("point %d (%s) is outside the longitude/latitude range"), Index, *P.Id);
			return false;
		}
		OutPoints.Add(P);
	}
	return true;
}

int32 AGTHeightProbeActor::AttachRaster(const FGTGeoGrid& Grid, TArray<FGTHeightProbePoint>& InPoints)
{
	int32 Covered = 0;
	for (FGTHeightProbePoint& P : InPoints)
	{
		double H = 0.0;
		P.bHasRaster = Grid.Sample(P.LonDeg, P.LatDeg, H);
		P.RasterHeightM = P.bHasRaster ? H : 0.0;
		Covered += P.bHasRaster ? 1 : 0;
	}
	return Covered;
}

FString AGTHeightProbeActor::BuildResultsJson(const TArray<FGTHeightProbePoint>& InPoints, const FString& InPointsFile, const FString& InRasterFile,
	const FGTGeoGrid* Grid, bool bOk, const FString& FailReason, int32 InTilesetFailures, int32 InSampleWarnings, double Seconds)
{
	TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("schema"), TEXT("groundtruth.height_probe/1"));
	Root->SetStringField(TEXT("label"), TEXT("Measured terrain heights from Cesium World Terrain (ion asset 1) as rendered by Cesium for Unreal; ellipsoidal metres"));
	Root->SetStringField(TEXT("generated_utc"), FDateTime::UtcNow().ToIso8601());
	Root->SetBoolField(TEXT("ok"), bOk);
	Root->SetStringField(TEXT("fail_reason"), FailReason);
	Root->SetNumberField(TEXT("terrain_ion_asset_id"), static_cast<double>(TerrainIonAssetId));
	Root->SetStringField(TEXT("points_file"), InPointsFile);
	Root->SetStringField(TEXT("raster_file"), InRasterFile);
	Root->SetNumberField(TEXT("seconds"), Seconds);
	Root->SetNumberField(TEXT("tileset_load_failures"), InTilesetFailures);
	Root->SetNumberField(TEXT("sample_warnings"), InSampleWarnings);
	if (Grid && Grid->IsValid())
	{
		TSharedRef<FJsonObject> R = MakeShared<FJsonObject>();
		R->SetNumberField(TEXT("west"), Grid->WestDeg);
		R->SetNumberField(TEXT("south"), Grid->SouthDeg);
		R->SetNumberField(TEXT("east"), Grid->EastDeg);
		R->SetNumberField(TEXT("north"), Grid->NorthDeg);
		R->SetNumberField(TEXT("columns"), Grid->Columns);
		R->SetNumberField(TEXT("rows"), Grid->Rows);
		Root->SetObjectField(TEXT("raster"), R);
	}

	int32 Sampled = 0, WithRaster = 0, Compared = 0;
	double SumDiff = 0.0, MaxAbs = 0.0;
	TArray<TSharedPtr<FJsonValue>> PointValues;
	for (const FGTHeightProbePoint& P : InPoints)
	{
		PointValues.Add(MakeShared<FJsonValueObject>(PointToJson(P)));
		Sampled += P.bSampled ? 1 : 0;
		WithRaster += P.bHasRaster ? 1 : 0;
		if (P.bSampled && P.bHasRaster)
		{
			const double D = P.SampledHeightM - P.RasterHeightM;
			SumDiff += D;
			MaxAbs = FMath::Max(MaxAbs, FMath::Abs(D));
			++Compared;
		}
	}
	TSharedRef<FJsonObject> Summary = MakeShared<FJsonObject>();
	Summary->SetNumberField(TEXT("points"), InPoints.Num());
	Summary->SetNumberField(TEXT("sampled"), Sampled);
	Summary->SetNumberField(TEXT("with_raster"), WithRaster);
	Summary->SetNumberField(TEXT("compared"), Compared);
	if (Compared > 0)
	{
		Summary->SetNumberField(TEXT("mean_diff_m"), SumDiff / Compared);
		Summary->SetNumberField(TEXT("max_abs_diff_m"), MaxAbs);
	}
	Root->SetObjectField(TEXT("summary"), Summary);
	Root->SetArrayField(TEXT("points"), PointValues);

	FString Out;
	TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Out);
	FJsonSerializer::Serialize(Root, Writer);
	return Out;
}

void AGTHeightProbeActor::BeginPlay()
{
	Super::BeginPlay();
	StartSeconds = FPlatformTime::Seconds();
	LastProgressLog = StartSeconds;

	FParse::Value(FCommandLine::Get(), TEXT("GTHeightProbe="), PointsFile);
	FParse::Value(FCommandLine::Get(), TEXT("GTHeightProbeRaster="), RasterFile);
	FParse::Value(FCommandLine::Get(), TEXT("GTHeightProbeOut="), OutFile);
	FParse::Value(FCommandLine::Get(), TEXT("GTHeightProbeTimeout="), TimeoutSeconds);
	bKeepOpen = FParse::Param(FCommandLine::Get(), TEXT("GTHeightProbeKeepOpen"));
	if (TimeoutSeconds < 5.0)
	{
		TimeoutSeconds = 5.0;
	}
	if (OutFile.IsEmpty())
	{
		OutFile = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("GroundTruth"),
			FString::Printf(TEXT("height_probe_%s.json"), *FDateTime::UtcNow().ToString(TEXT("%Y%m%d-%H%M%S"))));
	}
	OutFile = FPaths::ConvertRelativePathToFull(OutFile);
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(OutFile), true);

	UE_LOG(LogGTHeightProbe, Display, TEXT("GTHEIGHTPROBE starting: points=%s raster=%s out=%s timeout=%.0f s (terrain asset %lld; credential not read here)"),
		*PointsFile, RasterFile.IsEmpty() ? TEXT("(none)") : *RasterFile, *OutFile, TimeoutSeconds, TerrainIonAssetId);

	FString Text, Error;
	if (!FFileHelper::LoadFileToString(Text, *PointsFile))
	{
		Fail(FString::Printf(TEXT("cannot read the points file %s"), *PointsFile));
		return;
	}
	if (!AGTHeightProbeActor::ParsePoints(Text, Points, Error))
	{
		Fail(Error);
		return;
	}
	if (!RasterFile.IsEmpty())
	{
		TArray<uint8> Bytes;
		std::string RasterError;
		if (!FFileHelper::LoadFileToArray(Bytes, *RasterFile))
		{
			Fail(FString::Printf(TEXT("cannot read the raster %s"), *RasterFile));
			return;
		}
		if (!GTParseFobHgt1(Bytes.GetData(), static_cast<size_t>(Bytes.Num()), Raster, RasterError))
		{
			Fail(FString::Printf(TEXT("the raster is not a valid FOBHGT1 file: %s"), UTF8_TO_TCHAR(RasterError.c_str())));
			return;
		}
		bHasRaster = true;
		const int32 Covered = AttachRaster(Raster, Points);
		UE_LOG(LogGTHeightProbe, Display, TEXT("GTHEIGHTPROBE raster %dx%d west=%.5f east=%.5f south=%.5f north=%.5f covers %d of %d points"), Raster.Columns,
			Raster.Rows, Raster.WestDeg, Raster.EastDeg, Raster.SouthDeg, Raster.NorthDeg, Covered, Points.Num());
	}

	// Georeference near the points (keeps Unreal coordinates small), then Cesium World Terrain.
	double MeanLon = 0.0, MeanLat = 0.0;
	for (const FGTHeightProbePoint& P : Points)
	{
		MeanLon += P.LonDeg;
		MeanLat += P.LatDeg;
	}
	MeanLon /= Points.Num();
	MeanLat /= Points.Num();
	Georeference = ACesiumGeoreference::GetDefaultGeoreference(this);
	if (Georeference)
	{
		Georeference->SetOriginLongitudeLatitudeHeight(FVector(MeanLon, MeanLat, 0.0));
	}

	LoadFailureHandle = OnCesium3DTilesetLoadFailure.AddUObject(this, &AGTHeightProbeActor::OnLoadFailure);
	Terrain = GetWorld()->SpawnActorDeferred<ACesium3DTileset>(ACesium3DTileset::StaticClass(), FTransform::Identity, this, nullptr,
		ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!Terrain)
	{
		Fail(TEXT("could not spawn the Cesium World Terrain tileset actor"));
		return;
	}
	Terrain->SetIonAssetID(TerrainIonAssetId);
	Terrain->SetCreatePhysicsMeshes(false);
	Terrain->FinishSpawning(FTransform::Identity);

	TArray<FVector> Lonlat;
	Lonlat.Reserve(Points.Num());
	for (const FGTHeightProbePoint& P : Points)
	{
		Lonlat.Add(FVector(P.LonDeg, P.LatDeg, 0.0));
	}
	Terrain->SampleHeightMostDetailed(Lonlat, FCesiumSampleHeightMostDetailedCallback::CreateUObject(this, &AGTHeightProbeActor::OnSampled));
	bRequested = true;
	UE_LOG(LogGTHeightProbe, Display, TEXT("GTHEIGHTPROBE sampling %d points; waiting for tiles"), Points.Num());
}

void AGTHeightProbeActor::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bFinished || !bRequested)
	{
		return;
	}
	const double Now = FPlatformTime::Seconds();
	if (Now - LastProgressLog >= 5.0)
	{
		LastProgressLog = Now;
		UE_LOG(LogGTHeightProbe, Display, TEXT("GTHEIGHTPROBE waiting %.0f s, tile load progress %.0f%%"), Now - StartSeconds,
			IsValid(Terrain) ? Terrain->GetLoadProgress() : -1.0f);
	}
	if (Now - StartSeconds > TimeoutSeconds)
	{
		Finish(false, FString::Printf(TEXT("timed out after %.0f s without the height samples (tile load progress %.0f%%)"), TimeoutSeconds,
			IsValid(Terrain) ? Terrain->GetLoadProgress() : -1.0f));
	}
}

void AGTHeightProbeActor::OnSampled(ACesium3DTileset* /*Tileset*/, const TArray<FCesiumSampleHeightResult>& Results, const TArray<FString>& Warnings)
{
	if (bFinished)
	{
		return;
	}
	SampleWarnings = Warnings.Num(); // the texts can carry request URLs: count only
	int32 Failed = 0;
	for (int32 Index = 0; Index < Points.Num(); ++Index)
	{
		if (Results.IsValidIndex(Index) && Results[Index].SampleSuccess)
		{
			Points[Index].bSampled = true;
			Points[Index].SampledHeightM = Results[Index].LongitudeLatitudeHeight.Z;
		}
		else
		{
			++Failed;
		}
	}
	UE_LOG(LogGTHeightProbe, Display, TEXT("GTHEIGHTPROBE samples received: %d of %d succeeded, %d warning(s), after %.1f s"), Points.Num() - Failed, Points.Num(),
		Warnings.Num(), FPlatformTime::Seconds() - StartSeconds);
	Finish(Failed == 0 && TilesetFailures == 0, Failed > 0 ? FString::Printf(TEXT("%d point(s) could not be sampled"), Failed)
		: (TilesetFailures > 0 ? FString::Printf(TEXT("%d tileset load failure(s) were reported"), TilesetFailures) : FString()));
}

void AGTHeightProbeActor::OnLoadFailure(const FCesium3DTilesetLoadFailureDetails& Details)
{
	if (Details.Tileset.Get() != Terrain)
	{
		return;
	}
	++TilesetFailures;
	UE_LOG(LogGTHeightProbe, Error, TEXT("GTHEIGHTPROBE terrain load failure: type=%d http=%d"), static_cast<int32>(Details.Type), Details.HttpStatusCode);
}

void AGTHeightProbeActor::Fail(const FString& Reason)
{
	Finish(false, Reason);
}

void AGTHeightProbeActor::Finish(bool bOk, const FString& FailReason)
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	const double Seconds = FPlatformTime::Seconds() - StartSeconds;
	const FString Json = BuildResultsJson(Points, PointsFile, RasterFile, bHasRaster ? &Raster : nullptr, bOk, FailReason, TilesetFailures, SampleWarnings, Seconds);
	const bool bWritten = FFileHelper::SaveStringToFile(Json, *OutFile);
	int32 Sampled = 0;
	for (const FGTHeightProbePoint& P : Points)
	{
		Sampled += P.bSampled ? 1 : 0;
	}
	UE_LOG(LogGTHeightProbe, Display, TEXT("GTHEIGHTPROBE RESULT ok=%s sampled=%d/%d fail=\"%s\" results=%s written=%s"), bOk ? TEXT("true") : TEXT("false"), Sampled,
		Points.Num(), *FailReason, *OutFile, bWritten ? TEXT("true") : TEXT("false"));
	if (!bKeepOpen)
	{
		FPlatformMisc::RequestExitWithStatus(false, (bOk && bWritten) ? 0 : 3, TEXT("GTHeightProbe"));
	}
}

void AGTHeightProbeActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (LoadFailureHandle.IsValid())
	{
		OnCesium3DTilesetLoadFailure.Remove(LoadFailureHandle);
		LoadFailureHandle.Reset();
	}
	Super::EndPlay(EndPlayReason);
}
