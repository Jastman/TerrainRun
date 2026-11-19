// Ground Truth - WS14 (gt-splat). See GTSplatSpikeDirector.h. TEST STAND-IN, NOT FOR BOOTH.

#include "Showcase/Splat/GTSplatSpikeDirector.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Cesium3DTileset.h"
#include "Cesium3DTilesetLoadFailureDetails.h"
#include "CesiumCartographicPolygon.h"
#include "CesiumGeoreference.h"
#include "CesiumIonRasterOverlay.h"
#include "CesiumPolygonRasterOverlay.h"
#include "CesiumSampleHeightResult.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DrawDebugHelpers.h"
#include "DynamicRHI.h"
#include "Dom/JsonObject.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Engine.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/GameViewportClient.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "RHIGlobals.h"
#include "RenderTimer.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Showcase/Splat/GTSplatLibrary.h"
#include "Showcase/Splat/GTSplatPostScopeComponent.h"
#include "UnrealClient.h"

namespace
{
	const TCHAR* const StandInLabel = TEXT("TEST STAND-IN, NOT FOR BOOTH");

	// ion assets known to be test-only stand-ins: always labelled as such, whatever the data file says.
	// 6136402: video-derived, rights unconfirmed, real named site (never named on screen). 5011045: Jake's July capture.
	const int64 KnownStandInAssets[] = {6136402, 5011045};

	bool IsKnownStandIn(int64 AssetId)
	{
		for (const int64 Id : KnownStandInAssets)
		{
			if (Id == AssetId)
			{
				return true;
			}
		}
		return false;
	}

	FVector ParseAxis(const FString& Text, const FVector& Fallback)
	{
		const FString T = Text.TrimStartAndEnd().ToUpper();
		if (T == TEXT("+X") || T == TEXT("X")) return FVector(1, 0, 0);
		if (T == TEXT("-X")) return FVector(-1, 0, 0);
		if (T == TEXT("+Y") || T == TEXT("Y")) return FVector(0, 1, 0);
		if (T == TEXT("-Y")) return FVector(0, -1, 0);
		if (T == TEXT("+Z") || T == TEXT("Z")) return FVector(0, 0, 1);
		if (T == TEXT("-Z")) return FVector(0, 0, -1);
		TArray<FString> Parts;
		T.ParseIntoArray(Parts, TEXT(","), true);
		if (Parts.Num() == 3)
		{
			const FVector V(FCString::Atod(*Parts[0]), FCString::Atod(*Parts[1]), FCString::Atod(*Parts[2]));
			if (!V.IsNearlyZero())
			{
				return V.GetSafeNormal();
			}
		}
		return Fallback;
	}

	EGTSplatSourceAnchorMode ParseAnchorMode(const FString& Text)
	{
		if (Text == TEXT("bbox_center")) return EGTSplatSourceAnchorMode::BoundingBoxCenter;
		if (Text == TEXT("explicit_llh")) return EGTSplatSourceAnchorMode::ExplicitLongitudeLatitudeHeight;
		if (Text == TEXT("tileset_point")) return EGTSplatSourceAnchorMode::TilesetPoint;
		return EGTSplatSourceAnchorMode::BoundingBoxBottom;
	}

	TArray<double> ParseDoubleList(const FString& Text)
	{
		TArray<FString> Parts;
		Text.ParseIntoArray(Parts, TEXT(","), true);
		TArray<double> Out;
		for (const FString& Part : Parts)
		{
			Out.Add(FCString::Atod(*Part));
		}
		return Out;
	}

	TArray<double> JsonDoubleArray(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Field, const TArray<double>& Fallback)
	{
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (!Obj.IsValid() || !Obj->TryGetArrayField(Field, Values) || !Values)
		{
			return Fallback;
		}
		TArray<double> Out;
		for (const TSharedPtr<FJsonValue>& V : *Values)
		{
			Out.Add(V->AsNumber());
		}
		return Out.Num() > 0 ? Out : Fallback;
	}

	double JsonNumber(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Field, double Fallback)
	{
		double Value = Fallback;
		if (Obj.IsValid())
		{
			Obj->TryGetNumberField(Field, Value);
		}
		return Value;
	}

	bool JsonBool(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Field, bool Fallback)
	{
		bool Value = Fallback;
		if (Obj.IsValid())
		{
			Obj->TryGetBoolField(Field, Value);
		}
		return Value;
	}

	FString JsonString(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Field, const FString& Fallback)
	{
		FString Value = Fallback;
		if (Obj.IsValid())
		{
			Obj->TryGetStringField(Field, Value);
		}
		return Value;
	}

	TSharedPtr<FJsonValue> VecJson(const FVector& V)
	{
		TArray<TSharedPtr<FJsonValue>> A;
		A.Add(MakeShared<FJsonValueNumber>(V.X));
		A.Add(MakeShared<FJsonValueNumber>(V.Y));
		A.Add(MakeShared<FJsonValueNumber>(V.Z));
		return MakeShared<FJsonValueArray>(A);
	}

	double Percentile(TArray<double> Values, double P)
	{
		if (Values.Num() == 0)
		{
			return 0.0;
		}
		Values.Sort();
		const int32 Index = FMath::Clamp(FMath::CeilToInt(P * Values.Num()) - 1, 0, Values.Num() - 1);
		return Values[Index];
	}
}

AGTSplatSpikeDirector::AGTSplatSpikeDirector()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;
	PrimaryActorTick.TickGroup = TG_PostUpdateWork; // after the tilesets selected tiles this frame
	PrimaryActorTick.bTickEvenWhenPaused = false;

	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	PostScope = CreateDefaultSubobject<UGTSplatPostScopeComponent>(TEXT("SplatPostScope"));
}

void AGTSplatSpikeDirector::ParseCommandLine()
{
	const TCHAR* Cmd = FCommandLine::Get();
	FParse::Value(Cmd, TEXT("GTSplatTileset="), TilesetEntryId);
	FParse::Value(Cmd, TEXT("GTSplatSite="), SiteId);
	FString DataOverride;
	if (FParse::Value(Cmd, TEXT("GTSplatData="), DataOverride))
	{
		DataFile = DataOverride;
	}
	if (FParse::Param(Cmd, TEXT("GTSplatQuit")))
	{
		bQuitWhenDone = true;
	}
	if (FParse::Param(Cmd, TEXT("GTSplatNoShots")))
	{
		bTakeScreenshots = false;
	}
}

bool AGTSplatSpikeDirector::LoadData(FString& OutError)
{
	const TCHAR* Cmd = FCommandLine::Get();
	FString Path = DataFile;
	if (FPaths::IsRelative(Path))
	{
		Path = FPaths::Combine(FPaths::ProjectContentDir(), Path);
	}
	FString Text;
	TSharedPtr<FJsonObject> Root;
	if (FFileHelper::LoadFileToString(Text, *Path))
	{
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
		if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
		{
			OutError = FString::Printf(TEXT("data file is not valid JSON: %s"), *Path);
			return false;
		}
		UE_LOG(LogGTSplat, Display, TEXT("GTSPLAT data file: %s"), *FPaths::ConvertRelativePathToFull(Path));
	}
	else
	{
		// Packaged builds do not stage Content/**/*.json unless configured; the command line can carry everything.
		UE_LOG(LogGTSplat, Warning, TEXT("GTSPLAT data file not found (%s); using command-line values only."), *Path);
	}

	// Tileset entry.
	bool bFoundEntry = false;
	const TArray<TSharedPtr<FJsonValue>>* Tilesets = nullptr;
	if (Root.IsValid() && Root->TryGetArrayField(TEXT("tilesets"), Tilesets) && Tilesets)
	{
		for (const TSharedPtr<FJsonValue>& Value : *Tilesets)
		{
			const TSharedPtr<FJsonObject> T = Value->AsObject();
			if (!T.IsValid())
			{
				continue;
			}
			const FString Id = JsonString(T, TEXT("id"), FString());
			const bool bMatch = TilesetEntryId.IsEmpty() ? JsonBool(T, TEXT("primary"), false) : Id == TilesetEntryId;
			if (!bMatch)
			{
				continue;
			}
			Entry.Id = Id;
			Entry.IonAssetId = static_cast<int64>(JsonNumber(T, TEXT("ion_asset_id"), 0.0));
			Entry.bTestStandIn = JsonBool(T, TEXT("test_stand_in"), true);
			Entry.bLodHierarchyExpected = JsonBool(T, TEXT("lod_hierarchy"), false);
			Entry.Notes = JsonString(T, TEXT("notes"), FString());
			const TSharedPtr<FJsonObject>* AnchorObj = nullptr;
			if (T->TryGetObjectField(TEXT("source_anchor"), AnchorObj) && AnchorObj)
			{
				const TSharedPtr<FJsonObject>& A = *AnchorObj;
				Entry.Anchor.Mode = ParseAnchorMode(JsonString(A, TEXT("mode"), TEXT("bbox_bottom")));
				Entry.Anchor.LocalUpAxis = ParseAxis(JsonString(A, TEXT("local_up_axis"), TEXT("+Z")), FVector(0, 0, 1));
				Entry.Anchor.HeadingDeg = JsonNumber(A, TEXT("heading_deg"), 0.0);
				Entry.Anchor.VerticalOffsetM = JsonNumber(A, TEXT("vertical_offset_source_units"), 0.0);
				Entry.Anchor.UniformScale = JsonNumber(A, TEXT("uniform_scale"), 1.0);
				const TArray<double> TP = JsonDoubleArray(A, TEXT("tileset_point"), {0.0, 0.0, 0.0});
				if (TP.Num() == 3)
				{
					Entry.Anchor.TilesetPoint = FVector(TP[0], TP[1], TP[2]);
				}
				Entry.Anchor.LongitudeLatitudeHeight = FVector(
					JsonNumber(A, TEXT("lon"), 0.0), JsonNumber(A, TEXT("lat"), 0.0), JsonNumber(A, TEXT("height_m"), 0.0));
			}
			bFoundEntry = true;
			break;
		}
	}

	// Site.
	bool bFoundSite = false;
	const TArray<TSharedPtr<FJsonValue>>* Sites = nullptr;
	if (Root.IsValid() && Root->TryGetArrayField(TEXT("sites"), Sites) && Sites)
	{
		for (const TSharedPtr<FJsonValue>& Value : *Sites)
		{
			const TSharedPtr<FJsonObject> S = Value->AsObject();
			if (!S.IsValid())
			{
				continue;
			}
			const FString Id = JsonString(S, TEXT("id"), FString());
			if (!SiteId.IsEmpty() && Id != SiteId)
			{
				continue;
			}
			Site.Id = Id;
			Site.LongitudeDeg = JsonNumber(S, TEXT("lon"), 0.0);
			Site.LatitudeDeg = JsonNumber(S, TEXT("lat"), 0.0);
			Site.HeightM = JsonNumber(S, TEXT("height_m"), 0.0);
			Site.bSampleHeightFromTerrain = JsonBool(S, TEXT("sample_height_from_terrain"), false);
			Site.HeadingDeg = JsonNumber(S, TEXT("heading_deg"), 0.0);
			Site.PadCheckRadiusM = JsonNumber(S, TEXT("pad_check_radius_m"), 15.0);
			Site.PrewarmDistanceM = JsonNumber(S, TEXT("prewarm_distance_m"), 1000.0);
			Site.TerrainHoleRadiusM = JsonNumber(S, TEXT("terrain_hole_radius_m"), 0.0);
			Site.bSynthetic = JsonBool(S, TEXT("synthetic"), true);
			bFoundSite = true;
			break;
		}
	}

	// Run parameters.
	const TSharedPtr<FJsonObject>* RunObj = nullptr;
	if (Root.IsValid() && Root->TryGetObjectField(TEXT("run"), RunObj) && RunObj)
	{
		const TSharedPtr<FJsonObject>& R = *RunObj;
		Run.SseSweep = JsonDoubleArray(R, TEXT("sse_sweep"), Run.SseSweep);
		Run.SweepRadiusM = JsonNumber(R, TEXT("sweep_radius_m"), Run.SweepRadiusM);
		Run.SettleSeconds = JsonNumber(R, TEXT("settle_s"), Run.SettleSeconds);
		Run.MeasureSeconds = JsonNumber(R, TEXT("measure_s"), Run.MeasureSeconds);
		Run.DescentSse = JsonDoubleArray(R, TEXT("descent_sse"), Run.DescentSse);
		Run.DescentStartM = JsonNumber(R, TEXT("descent_start_m"), Run.DescentStartM);
		Run.DescentEndM = JsonNumber(R, TEXT("descent_end_m"), Run.DescentEndM);
		Run.DescentSeconds = JsonNumber(R, TEXT("descent_s"), Run.DescentSeconds);
		Run.HoldSeconds = JsonNumber(R, TEXT("hold_s"), Run.HoldSeconds);
		Run.OrbitDegPerSecond = JsonNumber(R, TEXT("orbit_deg_per_s"), Run.OrbitDegPerSecond);
		Run.ElevationDeg = JsonNumber(R, TEXT("elevation_deg"), Run.ElevationDeg);
		Run.PrewarmTimeoutSeconds = JsonNumber(R, TEXT("prewarm_timeout_s"), Run.PrewarmTimeoutSeconds);
		Run.RootTimeoutSeconds = JsonNumber(R, TEXT("root_timeout_s"), Run.RootTimeoutSeconds);
		Run.TerrainIonAssetId = static_cast<int64>(JsonNumber(R, TEXT("terrain_ion_asset_id"), static_cast<double>(Run.TerrainIonAssetId)));
		Run.ImageryIonAssetId = static_cast<int64>(JsonNumber(R, TEXT("imagery_ion_asset_id"), static_cast<double>(Run.ImageryIonAssetId)));
		Run.bOcclusionTest = JsonBool(R, TEXT("occlusion_test"), Run.bOcclusionTest);
		Run.OcclusionCameraDistanceM = JsonNumber(R, TEXT("occlusion_camera_distance_m"), Run.OcclusionCameraDistanceM);
		Run.PlayablePercentile95Ms = JsonNumber(R, TEXT("playable_p95_ms"), Run.PlayablePercentile95Ms);
		Run.BoothPercentile95Ms = JsonNumber(R, TEXT("booth_p95_ms"), Run.BoothPercentile95Ms);
		Run.FocusUpM = JsonNumber(R, TEXT("focus_up_m"), Run.FocusUpM);
		Run.DumpPoints = static_cast<int32>(JsonNumber(R, TEXT("dump_points"), Run.DumpPoints));
		Run.bBaseline = JsonBool(R, TEXT("baseline"), Run.bBaseline);
	}

	// Proxies for the chosen tileset (source ENU, source units).
	const TSharedPtr<FJsonObject>* ProxiesObj = nullptr;
	if (Root.IsValid() && Root->TryGetObjectField(TEXT("proxies"), ProxiesObj) && ProxiesObj)
	{
		const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
		if ((*ProxiesObj)->TryGetArrayField(Entry.Id, List) && List)
		{
			for (const TSharedPtr<FJsonValue>& Value : *List)
			{
				const TSharedPtr<FJsonObject> P = Value->AsObject();
				if (!P.IsValid())
				{
					continue;
				}
				if (JsonBool(P, TEXT("auto_bbox"), false))
				{
					bAutoBboxProxy = true;
					continue;
				}
				FGTSplatProxy Proxy;
				Proxy.Id = JsonString(P, TEXT("id"), TEXT("proxy"));
				Proxy.Category = JsonString(P, TEXT("category"), TEXT("structure"));
				const TArray<double> C = JsonDoubleArray(P, TEXT("center_source_enu"), {0.0, 0.0, 0.0});
				const TArray<double> Sz = JsonDoubleArray(P, TEXT("size_source"), {1.0, 1.0, 1.0});
				if (C.Num() == 3 && Sz.Num() == 3)
				{
					Proxy.CenterSourceEnuM = FVector(C[0], C[1], C[2]);
					Proxy.SizeM = FVector(Sz[0], Sz[1], Sz[2]);
				}
				Proxy.YawDeg = JsonNumber(P, TEXT("yaw_deg"), 0.0);
				Proxies.Add(Proxy);
			}
		}
	}

	// Command-line overrides (packaged runs, quick experiments).
	int64 AssetOverride = 0;
	if (FParse::Value(Cmd, TEXT("GTSplatAsset="), AssetOverride) && AssetOverride > 0)
	{
		if (!bFoundEntry)
		{
			Entry.Id = FString::Printf(TEXT("cmdline_%lld"), AssetOverride);
			Entry.bTestStandIn = true;
		}
		Entry.IonAssetId = AssetOverride;
		bFoundEntry = true;
	}
	double Number = 0.0;
	FString Str;
	if (FParse::Value(Cmd, TEXT("GTSplatScale="), Number) && Number > 0.0) Entry.Anchor.UniformScale = Number;
	if (FParse::Value(Cmd, TEXT("GTSplatHeading="), Number)) Entry.Anchor.HeadingDeg = Number;
	if (FParse::Value(Cmd, TEXT("GTSplatUp="), Str)) Entry.Anchor.LocalUpAxis = ParseAxis(Str, Entry.Anchor.LocalUpAxis);
	if (FParse::Value(Cmd, TEXT("GTSplatSSE="), Str)) Run.SseSweep = ParseDoubleList(Str);
	if (FParse::Value(Cmd, TEXT("GTSplatDescentSSE="), Str)) Run.DescentSse = ParseDoubleList(Str);
	if (FParse::Param(Cmd, TEXT("GTSplatNoOcclusion"))) Run.bOcclusionTest = false;
	if (FParse::Param(Cmd, TEXT("GTSplatAnalyzeOnly"))) Run.bAnalyzeOnly = true;
	if (FParse::Param(Cmd, TEXT("GTSplatNoBaseline"))) Run.bBaseline = false;
	if (FParse::Value(Cmd, TEXT("GTSplatFocusUp="), Number)) Run.FocusUpM = Number;
	int32 DumpOverride = 0;
	if (FParse::Value(Cmd, TEXT("GTSplatDumpPoints="), DumpOverride)) Run.DumpPoints = DumpOverride;
	if (FParse::Value(Cmd, TEXT("GTSplatAnchorPoint="), Str))
	{
		const TArray<double> P = ParseDoubleList(Str);
		if (P.Num() == 3)
		{
			Entry.Anchor.Mode = EGTSplatSourceAnchorMode::TilesetPoint;
			Entry.Anchor.TilesetPoint = FVector(P[0], P[1], P[2]);
		}
	}
	double Lon = 0.0, Lat = 0.0;
	if (FParse::Value(Cmd, TEXT("GTSplatLon="), Lon) && FParse::Value(Cmd, TEXT("GTSplatLat="), Lat))
	{
		Site.Id = TEXT("cmdline");
		Site.LongitudeDeg = Lon;
		Site.LatitudeDeg = Lat;
		Site.bSynthetic = true;
		Site.bSampleHeightFromTerrain = true;
		bFoundSite = true;
	}
	if (FParse::Value(Cmd, TEXT("GTSplatHeight="), Number))
	{
		Site.HeightM = Number;
		Site.bSampleHeightFromTerrain = false;
	}

	if (!bFoundEntry || Entry.IonAssetId <= 0)
	{
		OutError = TEXT("no splat tileset entry (data file 'tilesets' with primary=true, -GTSplatTileset=<id> or -GTSplatAsset=<ion id>)");
		return false;
	}
	if (!bFoundSite)
	{
		OutError = TEXT("no site (data file 'sites', -GTSplatSite=<id> or -GTSplatLon= -GTSplatLat=)");
		return false;
	}
	if (IsKnownStandIn(Entry.IonAssetId))
	{
		Entry.bTestStandIn = true;
	}
	if (Run.SseSweep.Num() == 0)
	{
		Run.SseSweep = {24.0};
	}
	return true;
}

void AGTSplatSpikeDirector::BeginPlay()
{
	Super::BeginPlay();
	RunStamp = FDateTime::UtcNow().ToString(TEXT("%Y%m%d-%H%M%S"));
	ParseCommandLine();

	UE_LOG(LogGTSplat, Display, TEXT("GTSPLAT %s: spike S director starting, run %s, output %s"), StandInLabel, *RunStamp,
		*FPaths::ConvertRelativePathToFull(OutputPath(FString())));

	FString Error;
	if (!LoadData(Error))
	{
		Fail(Error);
		return;
	}
	UE_LOG(LogGTSplat, Display,
		TEXT("GTSPLAT tileset entry=%s ion=%lld test_stand_in=%s lod_hierarchy_expected=%s scale=%.6f up=(%.0f,%.0f,%.0f) heading=%.1f; site=%s synthetic=%s lon=%.6f lat=%.6f h=%.2f sample=%s"),
		*Entry.Id, Entry.IonAssetId, Entry.bTestStandIn ? TEXT("true") : TEXT("false"), Entry.bLodHierarchyExpected ? TEXT("true") : TEXT("false"),
		Entry.Anchor.UniformScale, Entry.Anchor.LocalUpAxis.X, Entry.Anchor.LocalUpAxis.Y, Entry.Anchor.LocalUpAxis.Z, Entry.Anchor.HeadingDeg,
		*Site.Id, Site.bSynthetic ? TEXT("true") : TEXT("false"), Site.LongitudeDeg, Site.LatitudeDeg, Site.HeightM,
		Site.bSampleHeightFromTerrain ? TEXT("true") : TEXT("false"));

	LoadFailureHandle = OnCesium3DTilesetLoadFailure.AddUObject(this, &AGTSplatSpikeDirector::OnLoadFailure);
	BootWorld();

	if (Site.bSampleHeightFromTerrain && IsValid(Terrain))
	{
		RequestSiteHeight();
		Phase = EGTSplatSpikePhase::WaitHeight;
	}
	else
	{
		bHeightReady = true;
		Phase = EGTSplatSpikePhase::Baseline;
	}
	PhaseTime = 0.0;
}

void AGTSplatSpikeDirector::BootWorld()
{
	UWorld* World = GetWorld();

	for (TActorIterator<ACesium3DTileset> It(World); It; ++It)
	{
		bMissionMapMode = true;
		if (!Terrain && It->GetTilesetSource() == ETilesetSource::FromCesiumIon && It->GetIonAssetID() == Run.TerrainIonAssetId)
		{
			Terrain = *It;
		}
	}

	Georeference = ACesiumGeoreference::GetDefaultGeoreference(this);
	if (!bMissionMapMode && Georeference)
	{
		// Keep the splat near the Unreal origin: the splat compute shader works in float world space.
		Georeference->SetOriginLongitudeLatitudeHeight(FVector(Site.LongitudeDeg, Site.LatitudeDeg, Site.HeightM));
	}

	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	if (!bMissionMapMode)
	{
		Terrain = World->SpawnActorDeferred<ACesium3DTileset>(ACesium3DTileset::StaticClass(), FTransform::Identity, this, nullptr,
			ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (Terrain)
		{
			Terrain->SetIonAssetID(Run.TerrainIonAssetId);
			Terrain->FinishSpawning(FTransform::Identity);
#if WITH_EDITOR
			Terrain->SetActorLabel(TEXT("GTSplatSpike_Terrain"));
#endif
			if (Run.ImageryIonAssetId > 0)
			{
				UCesiumIonRasterOverlay* Imagery = NewObject<UCesiumIonRasterOverlay>(Terrain, TEXT("GTSplatSpike_Imagery"));
				Imagery->IonAssetID = Run.ImageryIonAssetId;
				Terrain->AddInstanceComponent(Imagery);
				Imagery->RegisterComponent();
			}
		}

		bool bHasDirectional = false;
		for (TActorIterator<AActor> It(World); It && !bHasDirectional; ++It)
		{
			bHasDirectional = It->FindComponentByClass<UDirectionalLightComponent>() != nullptr;
		}
		if (!bHasDirectional)
		{
			if (ADirectionalLight* Sun = World->SpawnActor<ADirectionalLight>(ADirectionalLight::StaticClass(), FVector::ZeroVector, FRotator(-40.0, 35.0, 0.0), Params))
			{
				if (UDirectionalLightComponent* SunLight = Sun->FindComponentByClass<UDirectionalLightComponent>())
				{
					SunLight->SetMobility(EComponentMobility::Movable);
					SunLight->SetAtmosphereSunLight(true);
					SunLight->SetIntensity(8.0f);
				}
			}
			World->SpawnActor<ASkyAtmosphere>(ASkyAtmosphere::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, Params);
			if (ASkyLight* Sky = World->SpawnActor<ASkyLight>(ASkyLight::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, Params))
			{
				if (USkyLightComponent* SkyLight = Sky->FindComponentByClass<USkyLightComponent>())
				{
					SkyLight->SetMobility(EComponentMobility::Movable);
					SkyLight->SetRealTimeCapture(true);
					SkyLight->RecaptureSky();
				}
			}
		}
	}

	Camera = World->SpawnActor<ACameraActor>(ACameraActor::StaticClass(), FVector(0, 0, 10000.0), FRotator(-30.0, 0.0, 0.0), Params);
	if (Camera && Camera->GetCameraComponent())
	{
		Camera->GetCameraComponent()->SetFieldOfView(70.0f);
		Camera->GetCameraComponent()->bConstrainAspectRatio = false;
	}

	UE_LOG(LogGTSplat, Display, TEXT("GTSPLAT boot: mission_map_mode=%s terrain=%s georeference=%s"),
		bMissionMapMode ? TEXT("true") : TEXT("false"), Terrain ? *Terrain->GetName() : TEXT("none"),
		Georeference ? *Georeference->GetName() : TEXT("none"));
}

void AGTSplatSpikeDirector::RequestSiteHeight()
{
	TArray<FVector> Points;
	Points.Add(FVector(Site.LongitudeDeg, Site.LatitudeDeg, 0.0));
	const double MetersPerDegLat = 111320.0;
	const double MetersPerDegLon = 111320.0 * FMath::Max(0.01, FMath::Cos(FMath::DegreesToRadians(Site.LatitudeDeg)));
	for (int32 i = 0; i < 8; ++i)
	{
		const double A = FMath::DegreesToRadians(45.0 * i);
		Points.Add(FVector(
			Site.LongitudeDeg + Site.PadCheckRadiusM * FMath::Sin(A) / MetersPerDegLon,
			Site.LatitudeDeg + Site.PadCheckRadiusM * FMath::Cos(A) / MetersPerDegLat,
			0.0));
	}
	Terrain->SampleHeightMostDetailed(
		Points, FCesiumSampleHeightMostDetailedCallback::CreateUObject(this, &AGTSplatSpikeDirector::OnSiteHeightsSampled));
	UE_LOG(LogGTSplat, Display, TEXT("GTSPLAT sampling terrain height at the site and 8 points at %.1f m"), Site.PadCheckRadiusM);
}

void AGTSplatSpikeDirector::OnSiteHeightsSampled(
	ACesium3DTileset* /*Tileset*/, const TArray<FCesiumSampleHeightResult>& Results, const TArray<FString>& Warnings)
{
	if (bHeightReady)
	{
		return;
	}
	PadHeights.Reset();
	for (const FCesiumSampleHeightResult& R : Results)
	{
		PadHeights.Add(R.SampleSuccess ? R.LongitudeLatitudeHeight.Z : TNumericLimits<double>::Lowest());
	}
	if (Results.Num() > 0 && Results[0].SampleSuccess)
	{
		Site.HeightM = Results[0].LongitudeLatitudeHeight.Z;
		PadSlopeMaxDeltaM = 0.0;
		for (int32 i = 1; i < Results.Num(); ++i)
		{
			if (Results[i].SampleSuccess)
			{
				PadSlopeMaxDeltaM = FMath::Max(PadSlopeMaxDeltaM, FMath::Abs(Results[i].LongitudeLatitudeHeight.Z - Site.HeightM));
			}
		}
		if (!bMissionMapMode && Georeference)
		{
			Georeference->SetOriginLongitudeLatitudeHeight(FVector(Site.LongitudeDeg, Site.LatitudeDeg, Site.HeightM));
		}
	}
	// Warning text can contain request URLs; log the count only.
	UE_LOG(LogGTSplat, Display, TEXT("GTSPLAT site height %.2f m (sampled=%s), pad max delta %.2f m over %.1f m radius, %d warning(s)"),
		Site.HeightM, (Results.Num() > 0 && Results[0].SampleSuccess) ? TEXT("true") : TEXT("false"), PadSlopeMaxDeltaM,
		Site.PadCheckRadiusM, Warnings.Num());
	bHeightReady = true;
}

void AGTSplatSpikeDirector::SpawnSplatTileset()
{
	UWorld* World = GetWorld();
	SplatTileset = World->SpawnActorDeferred<ACesium3DTileset>(ACesium3DTileset::StaticClass(), FTransform::Identity, this, nullptr,
		ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!SplatTileset)
	{
		Fail(TEXT("could not spawn the splat tileset actor"));
		return;
	}
	// Movable root so the actor transform can re-anchor it after the root tile is known.
	SplatTileset->GetRootComponent()->SetMobility(EComponentMobility::Movable);
	SplatTileset->SetTilesetSource(ETilesetSource::FromCesiumIon);
	SplatTileset->SetIonAssetID(Entry.IonAssetId);
	SplatTileset->SetMaximumScreenSpaceError(Run.SseSweep[0]);
	SplatTileset->SetCreatePhysicsMeshes(false); // no collision against splats; proxies carry picking and collision
	SplatTileset->FinishSpawning(FTransform::Identity);
#if WITH_EDITOR
	SplatTileset->SetActorLabel(TEXT("GTSplatSpike_TEST_STAND_IN_not_for_booth"));
#endif
	PrewarmStartTime = RunTime;
	UE_LOG(LogGTSplat, Display, TEXT("GTSPLAT splat tileset spawned (ion %lld, %s)"), Entry.IonAssetId,
		Entry.bTestStandIn ? StandInLabel : TEXT("provenance check required"));
}

void AGTSplatSpikeDirector::CreateTerrainHole()
{
	if (Site.TerrainHoleRadiusM == 0.0 || !IsValid(Terrain) || !Georeference)
	{
		return;
	}
	if (Site.TerrainHoleRadiusM < 0.0)
	{
		// Auto: a fraction (the absolute value) of the scan's smaller horizontal half extent, so the scan's own ground
		// overlaps the terrain beyond the hole edge and its soft splat edge does the feathering.
		const double HalfMin = FMath::Min(SourceHalfExtents.X, SourceHalfExtents.Y) * Entry.Anchor.UniformScale;
		Site.TerrainHoleRadiusM = FMath::Max(1.0, HalfMin * FMath::Min(1.0, -Site.TerrainHoleRadiusM));
	}
	// Octagon around the site. Cesium World Terrain only; never applied to Google Photorealistic 3D Tiles.
	TArray<FVector> Points;
	const double MetersPerDegLat = 111320.0;
	const double MetersPerDegLon = 111320.0 * FMath::Max(0.01, FMath::Cos(FMath::DegreesToRadians(Site.LatitudeDeg)));
	for (int32 i = 0; i < 8; ++i)
	{
		const double A = FMath::DegreesToRadians(22.5 + 45.0 * i);
		Points.Add(FVector(
			Site.LongitudeDeg + Site.TerrainHoleRadiusM * FMath::Sin(A) / MetersPerDegLon,
			Site.LatitudeDeg + Site.TerrainHoleRadiusM * FMath::Cos(A) / MetersPerDegLat,
			Site.HeightM));
	}
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	HolePolygon = GetWorld()->SpawnActor<ACesiumCartographicPolygon>(ACesiumCartographicPolygon::StaticClass(),
		SiteUnreal(), FRotator::ZeroRotator, Params);
	if (!HolePolygon)
	{
		return;
	}
	HolePolygon->SetPolygonPoints(ECesiumCoordinateReferenceSystem::LongitudeLatitudeHeight, Points);

	UCesiumPolygonRasterOverlay* Clip = NewObject<UCesiumPolygonRasterOverlay>(Terrain, TEXT("GTSplatSpike_TerrainHole"));
	Clip->Polygons.Add(TSoftObjectPtr<ACesiumCartographicPolygon>(HolePolygon.Get()));
	Clip->InvertSelection = false;
	Clip->ExcludeSelectedTiles = true;
	Terrain->AddInstanceComponent(Clip);
	Clip->RegisterComponent();
	Clip->Refresh();
	UE_LOG(LogGTSplat, Display, TEXT("GTSPLAT terrain hole: octagon radius %.1f m at the site (Cesium World Terrain only)"), Site.TerrainHoleRadiusM);
}

void AGTSplatSpikeDirector::OnLoadFailure(const FCesium3DTilesetLoadFailureDetails& Details)
{
	ACesium3DTileset* Failed = Details.Tileset.Get();
	if (Failed != SplatTileset && Failed != Terrain)
	{
		return;
	}
	// The message can carry request URLs; record the type and HTTP status only.
	const FString Line = FString::Printf(TEXT("%s type=%d http=%d"), Failed == SplatTileset ? TEXT("splat") : TEXT("terrain"),
		static_cast<int32>(Details.Type), Details.HttpStatusCode);
	LoadFailures.Add(Line);
	UE_LOG(LogGTSplat, Error, TEXT("GTSPLAT load failure: %s"), *Line);
	if (Failed == SplatTileset)
	{
		Fail(FString::Printf(TEXT("splat tileset failed to load (%s)"), *Line));
	}
}

FVector AGTSplatSpikeDirector::SiteUnreal() const
{
	return Georeference ? Georeference->TransformLongitudeLatitudeHeightPositionToUnreal(FVector(Site.LongitudeDeg, Site.LatitudeDeg, Site.HeightM))
						: FVector::ZeroVector;
}

void AGTSplatSpikeDirector::SiteAxes(FVector& OutEast, FVector& OutSouth, FVector& OutUp) const
{
	if (!Georeference)
	{
		OutEast = FVector::ForwardVector;
		OutSouth = FVector::RightVector;
		OutUp = FVector::UpVector;
		return;
	}
	const FMatrix Esu = Georeference->ComputeEastSouthUpToUnrealTransformation(SiteUnreal());
	OutEast = Esu.GetUnitAxis(EAxis::X);
	OutSouth = Esu.GetUnitAxis(EAxis::Y);
	OutUp = Esu.GetUnitAxis(EAxis::Z);
}

double AGTSplatSpikeDirector::FocusUpM() const
{
	if (Run.FocusUpM > 0.0)
	{
		return Run.FocusUpM;
	}
	if (Entry.Anchor.Mode == EGTSplatSourceAnchorMode::TilesetPoint)
	{
		return 15.0; // the box is meaningless when floaters dominate it; focus just above the chosen ground point
	}
	return FMath::Clamp(SourceHalfExtents.Z * Entry.Anchor.UniformScale, 1.0, 200.0);
}

void AGTSplatSpikeDirector::PlaceCamera(double DistanceM, double AzimuthDeg, double ElevationDeg, double FocusUp)
{
	if (!Camera)
	{
		return;
	}
	FVector E, S, U;
	SiteAxes(E, S, U);
	const FVector Focus = SiteUnreal() + U * FocusUp * 100.0;
	const double Az = FMath::DegreesToRadians(AzimuthDeg);
	const double El = FMath::DegreesToRadians(ElevationDeg);
	const FVector Dir = (E * FMath::Cos(Az) + S * FMath::Sin(Az)) * FMath::Cos(El) + U * FMath::Sin(El);
	const FVector Pos = Focus + Dir * DistanceM * 100.0;
	Camera->SetActorLocationAndRotation(Pos, (Focus - Pos).Rotation());

	if (APlayerController* PC = GetWorld()->GetFirstPlayerController())
	{
		if (PC->GetViewTarget() != Camera)
		{
			PC->SetViewTarget(Camera);
		}
	}
}

void AGTSplatSpikeDirector::RecordFrame(float DeltaSeconds, const FString& PhaseName, double RadiusM)
{
	FGTSplatSpikeFrameSample S;
	S.T = RunTime;
	S.Phase = PhaseName;
	S.Sse = SplatTileset ? SplatTileset->GetMaximumScreenSpaceError() : 0.0;
	S.RadiusM = RadiusM;
	S.FrameMs = DeltaSeconds * 1000.0;
	S.GameMs = FPlatformTime::ToMilliseconds(GGameThreadTime);
	S.RenderMs = FPlatformTime::ToMilliseconds(GRenderThreadTime);
	S.GpuMs = FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles(0));
	S.Stats = UGTSplatLibrary::SampleSplatStats(SplatTileset);
	S.Resident = UGTSplatLibrary::GetResidentSplatCount(this);
	S.bScreenshotFrame = ScreenshotCooldownFrames > 0;
	if (ScreenshotCooldownFrames > 0)
	{
		--ScreenshotCooldownFrames;
	}
	PeakSplatsRendered = FMath::Max(PeakSplatsRendered, S.Stats.SplatsRendered);
	PeakResident = FMath::Max(PeakResident, S.Resident);
	DeepestRenderedDepthSeen = FMath::Max(DeepestRenderedDepthSeen, S.Stats.SplatTilesRendered > 0 ? S.Stats.DeepestRenderedDepth : 0);
	Samples.Add(MoveTemp(S));
}

FGTSplatSpikeStepResult AGTSplatSpikeDirector::Summarize(const FString& Name, int32 FirstSample, double Sse, double RadiusM) const
{
	FGTSplatSpikeStepResult R;
	R.Name = Name;
	R.Sse = Sse;
	R.RadiusM = RadiusM;
	TArray<double> Frames;
	double GpuSum = 0.0;
	for (int32 i = FMath::Max(0, FirstSample); i < Samples.Num(); ++i)
	{
		const FGTSplatSpikeFrameSample& S = Samples[i];
		if (S.bScreenshotFrame)
		{
			++R.ExcludedScreenshotFrames;
			continue;
		}
		Frames.Add(S.FrameMs);
		GpuSum += S.GpuMs;
		R.MaxMs = FMath::Max(R.MaxMs, S.FrameMs);
		R.PeakSplatsRendered = FMath::Max(R.PeakSplatsRendered, S.Stats.SplatsRendered);
		R.PeakResident = FMath::Max(R.PeakResident, S.Resident);
		R.DeepestRenderedDepth = FMath::Max(R.DeepestRenderedDepth, S.Stats.DeepestRenderedDepth);
		R.MaxDepthVisited = FMath::Max(R.MaxDepthVisited, S.Stats.MaxDepthVisited);
		R.MaxTilesRendered = FMath::Max(R.MaxTilesRendered, S.Stats.TilesRendered);
	}
	R.Frames = Frames.Num();
	if (Frames.Num() > 0)
	{
		double Sum = 0.0;
		for (const double F : Frames)
		{
			Sum += F;
		}
		R.AvgMs = Sum / Frames.Num();
		R.AvgGpuMs = GpuSum / Frames.Num();
		R.P95Ms = Percentile(Frames, 0.95);
	}
	UE_LOG(LogGTSplat, Display,
		TEXT("GTSPLAT step %s: sse=%.0f r=%.0fm frames=%d (screenshot frames excluded=%d) avg=%.2fms p95=%.2fms max=%.2fms gpu=%.2fms splats_rendered_peak=%lld resident_peak=%lld deepest_rendered_depth=%d max_depth_visited=%d tiles_rendered_max=%d"),
		*R.Name, R.Sse, R.RadiusM, R.Frames, R.ExcludedScreenshotFrames, R.AvgMs, R.P95Ms, R.MaxMs, R.AvgGpuMs, R.PeakSplatsRendered, R.PeakResident,
		R.DeepestRenderedDepth, R.MaxDepthVisited, R.MaxTilesRendered);
	return R;
}

FString AGTSplatSpikeDirector::OutputPath(const FString& FileName) const
{
	const FString Dir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("GroundTruth"), TEXT("SplatSpike"), RunStamp);
	IFileManager::Get().MakeDirectory(*Dir, true);
	return FileName.IsEmpty() ? Dir : FPaths::Combine(Dir, FileName);
}

void AGTSplatSpikeDirector::Shot(const FString& Name)
{
	if (!bTakeScreenshots)
	{
		return;
	}
	const FString File = FString::Printf(TEXT("TEST_STAND_IN_not_for_booth_%s_%s.png"), *Entry.Id, *Name);
	const FString Full = FPaths::ConvertRelativePathToFull(OutputPath(File));
	FScreenshotRequest::RequestScreenshot(Full, true, false);
	ScreenshotCooldownFrames = 3; // run 1: each capture cost about 200 to 300 ms of game thread on the next frame
	ShotsTaken.Add(File);
	UE_LOG(LogGTSplat, Display, TEXT("GTSPLAT screenshot requested: %s"), *Full);
}

void AGTSplatSpikeDirector::DrawWatermark() const
{
	if (!GEngine)
	{
		return;
	}
	const FGTSplatFrameStats Stats = UGTSplatLibrary::SampleSplatStats(SplatTileset);
	const FString Status = FString::Printf(TEXT("spike S | phase %d | SSE %.0f | splats rendered %lld | resident %lld | deepest rendered depth %d | tiles %d"),
		static_cast<int32>(Phase), SplatTileset ? SplatTileset->GetMaximumScreenSpaceError() : 0.0, Stats.SplatsRendered,
		UGTSplatLibrary::GetResidentSplatCount(this), Stats.DeepestRenderedDepth, Stats.TilesRendered);
	GEngine->AddOnScreenDebugMessage(0x47540001, 0.5f, FColor::Red,
		Entry.bTestStandIn ? FString(TEXT("TEST STAND-IN - NOT FOR BOOTH - internal rendering test only")) : FString(TEXT("SPIKE - provenance check required")),
		true, FVector2D(2.0, 2.0));
	GEngine->AddOnScreenDebugMessage(0x47540002, 0.5f, FColor::Yellow, Status);
}

void AGTSplatSpikeDirector::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	RunTime += DeltaSeconds;
	PhaseTime += DeltaSeconds;

	if (Phase == EGTSplatSpikePhase::Done || Phase == EGTSplatSpikePhase::Failed)
	{
		return;
	}
	DrawWatermark();

	switch (Phase)
	{
	case EGTSplatSpikePhase::WaitHeight:
	{
		PlaceCamera(Site.PrewarmDistanceM, 0.0, 10.0, 0.0);
		if (bHeightReady || PhaseTime > 60.0)
		{
			if (!bHeightReady)
			{
				UE_LOG(LogGTSplat, Warning, TEXT("GTSPLAT terrain height sampling timed out; using height %.2f m from data."), Site.HeightM);
				bHeightReady = true;
			}
			Phase = EGTSplatSpikePhase::Baseline;
			PhaseTime = 0.0;
		}
		break;
	}

	case EGTSplatSpikePhase::Baseline:
	{
		// Same orbit as the sweep, no splat tileset yet: the frame-time baseline for terrain, imagery and lighting.
		const bool bRun = Run.bBaseline && !Run.bAnalyzeOnly;
		if (bRun)
		{
			OrbitAzimuthDeg += Run.OrbitDegPerSecond * DeltaSeconds;
			PlaceCamera(Run.SweepRadiusM, OrbitAzimuthDeg, Run.ElevationDeg, FocusUpM());
			RecordFrame(DeltaSeconds, TEXT("baseline"), Run.SweepRadiusM);
			if (!bStepMeasuring && PhaseTime >= Run.SettleSeconds)
			{
				bStepMeasuring = true;
				StepFirstSample = Samples.Num();
			}
		}
		if (!bRun || PhaseTime >= Run.SettleSeconds + Run.MeasureSeconds)
		{
			if (bRun)
			{
				BaselineResults.Add(Summarize(TEXT("baseline_no_splats"), StepFirstSample, 0.0, Run.SweepRadiusM));
			}
			bStepMeasuring = false;
			SpawnSplatTileset();
			Phase = EGTSplatSpikePhase::Place;
			PhaseTime = 0.0;
		}
		break;
	}

	case EGTSplatSpikePhase::Place:
	{
		PlaceCamera(Site.PrewarmDistanceM, 0.0, 10.0, 0.0);
		FTransform Applied;
		FGTSplatSite PlaceSite = Site;
		if (UGTSplatLibrary::ApplyRelayAnchor(SplatTileset, Entry.Anchor, PlaceSite, Applied))
		{
			AppliedTransform = Applied;
			UGTSplatLibrary::ComputeSourceAnchor(SplatTileset, Entry.Anchor, SourceAnchorEcef, SourceCenterEcef, SourceHalfExtents, bSourceGeoreferenced);
			RootReadyTime = RunTime - PrewarmStartTime;
			bPlaced = true;
			const FVector Scaled = SourceHalfExtents * 2.0 * Entry.Anchor.UniformScale;
			UE_LOG(LogGTSplat, Display,
				TEXT("GTSPLAT placed after %.2fs: source_georeferenced=%s source box (E,N,U) = %.3f x %.3f x %.3f source units -> %.1f x %.1f x %.1f m at scale %.6f; actor transform %s"),
				RootReadyTime, bSourceGeoreferenced ? TEXT("true") : TEXT("false"), SourceHalfExtents.X * 2.0, SourceHalfExtents.Y * 2.0,
				SourceHalfExtents.Z * 2.0, Scaled.X, Scaled.Y, Scaled.Z, Entry.Anchor.UniformScale, *AppliedTransform.ToHumanReadableString());

			// Registration method check: each proxy placed two ways must agree (same transform for splat and proxies).
			TArray<FGTSplatProxy> Check = Proxies;
			if (bAutoBboxProxy)
			{
				FGTSplatProxy Box;
				Box.Id = TEXT("auto_bbox");
				Box.Category = TEXT("bbox");
				Box.CenterSourceEnuM = FVector(0.0, 0.0, SourceHalfExtents.Z - Entry.Anchor.VerticalOffsetM);
				Box.SizeM = SourceHalfExtents * 2.0;
				Check.Add(Box);
			}
			const FVector TargetEcef = Georeference->GetEllipsoid()->LongitudeLatitudeHeightToEllipsoidCenteredEllipsoidFixed(
				FVector(Site.LongitudeDeg, Site.LatitudeDeg, Site.HeightM));
			for (const FGTSplatProxy& P : Check)
			{
				const FVector ViaSplat = AppliedTransform.TransformPosition(UGTSplatLibrary::EnuMetersToUnreal(
					Georeference, SourceAnchorEcef, bSourceGeoreferenced, Entry.Anchor.LocalUpAxis, P.CenterSourceEnuM, 0.0));
				const FVector ViaSite = UGTSplatLibrary::EnuMetersToUnreal(Georeference, TargetEcef, true, FVector(0, 0, 1),
					P.CenterSourceEnuM * Entry.Anchor.UniformScale, Site.HeadingDeg - Entry.Anchor.HeadingDeg);
				const FVector Llh = Georeference->TransformUnrealPositionToLongitudeLatitudeHeight(ViaSite);
				const FString Line = FString::Printf(
					TEXT("{\"id\":\"%s\",\"category\":\"%s\",\"method_error_cm\":%.4f,\"lon\":%.9f,\"lat\":%.9f,\"height_m\":%.3f,\"size_m\":[%.3f,%.3f,%.3f],\"heading_deg\":%.3f}"),
					*P.Id, *P.Category, FVector::Dist(ViaSplat, ViaSite), Llh.X, Llh.Y, Llh.Z,
					P.SizeM.X * Entry.Anchor.UniformScale, P.SizeM.Y * Entry.Anchor.UniformScale, P.SizeM.Z * Entry.Anchor.UniformScale,
					FMath::Fmod(Site.HeadingDeg - Entry.Anchor.HeadingDeg + P.YawDeg + 360.0, 360.0));
				RegistrationLines.Add(Line);
				UE_LOG(LogGTSplat, Display, TEXT("GTSPLAT proxy %s"), *Line);
			}
			CreateTerrainHole();
			Phase = EGTSplatSpikePhase::Prewarm;
			PhaseTime = 0.0;
		}
		else if (PhaseTime > Run.RootTimeoutSeconds)
		{
			Fail(TEXT("root tile not available before the timeout (check CESIUM_ION_TOKEN, the asset id and the network)"));
		}
		break;
	}

	case EGTSplatSpikePhase::Prewarm:
	{
		PlaceCamera(Site.PrewarmDistanceM, 0.0, 10.0, FocusUpM());
		if (ScopeOpenTime < 0.0)
		{
			PostScope->BeginScope();
			ScopeApplied = PostScope->DescribeApplied();
			ScopeOpenTime = RunTime;
		}
		RecordFrame(DeltaSeconds, TEXT("prewarm"), Site.PrewarmDistanceM);
		const FGTSplatSpikeFrameSample& Last = Samples.Last();
		if (FirstSplatTime < 0.0 && (Last.Stats.SplatTilesRendered > 0 || Last.Resident > 0))
		{
			FirstSplatTime = RunTime - PrewarmStartTime;
			UE_LOG(LogGTSplat, Display, TEXT("GTSPLAT first splat tile selected %.2fs after spawn at %.0f m"), FirstSplatTime, Site.PrewarmDistanceM);
		}
		if (LoadCompleteTime < 0.0 && FirstSplatTime >= 0.0 && Last.Stats.LoadProgress >= 99.999f)
		{
			LoadCompleteTime = RunTime - PrewarmStartTime;
			UE_LOG(LogGTSplat, Display, TEXT("GTSPLAT load complete %.2fs after spawn at %.0f m"), LoadCompleteTime, Site.PrewarmDistanceM);
		}
		if ((LoadCompleteTime >= 0.0 && PhaseTime > 1.0) || PhaseTime > Run.PrewarmTimeoutSeconds)
		{
			Shot(FString::Printf(TEXT("01_prewarm_%dm"), FMath::RoundToInt(Site.PrewarmDistanceM)));
			if (Run.DumpPoints > 0 && PointDumpFile.IsEmpty())
			{
				PointDumpFile = TEXT("TEST_STAND_IN_not_for_booth_points.csv");
				if (UGTSplatLibrary::DumpSplatPoints(SplatTileset, OutputPath(PointDumpFile), Run.DumpPoints, PointDumpSummary))
				{
					UE_LOG(LogGTSplat, Display, TEXT("GTSPLAT points %s -> %s"), *PointDumpSummary, *PointDumpFile);
				}
				else
				{
					UE_LOG(LogGTSplat, Warning, TEXT("GTSPLAT point dump failed: %s"), *PointDumpSummary);
					PointDumpFile.Reset();
				}
			}
			if (Run.bAnalyzeOnly)
			{
				Phase = EGTSplatSpikePhase::Finish;
				break;
			}
			Phase = EGTSplatSpikePhase::Sweep;
			PhaseTime = 0.0;
			StepIndex = 0;
			bStepMeasuring = false;
			SplatTileset->SetMaximumScreenSpaceError(Run.SseSweep[0]);
		}
		break;
	}

	case EGTSplatSpikePhase::Sweep:
	{
		OrbitAzimuthDeg += Run.OrbitDegPerSecond * DeltaSeconds;
		PlaceCamera(Run.SweepRadiusM, OrbitAzimuthDeg, Run.ElevationDeg, FocusUpM());
		RecordFrame(DeltaSeconds, TEXT("sweep"), Run.SweepRadiusM);
		const double Sse = Run.SseSweep[StepIndex];
		if (!bStepMeasuring && PhaseTime >= Run.SettleSeconds)
		{
			bStepMeasuring = true;
			StepFirstSample = Samples.Num();
		}
		if (bStepMeasuring && PhaseTime >= Run.SettleSeconds + Run.MeasureSeconds)
		{
			SweepResults.Add(Summarize(FString::Printf(TEXT("sweep_sse%.0f"), Sse), StepFirstSample, Sse, Run.SweepRadiusM));
			Shot(FString::Printf(TEXT("02_sweep_sse%.0f_%dm"), Sse, FMath::RoundToInt(Run.SweepRadiusM)));
			++StepIndex;
			PhaseTime = 0.0;
			bStepMeasuring = false;
			if (StepIndex < Run.SseSweep.Num())
			{
				SplatTileset->SetMaximumScreenSpaceError(Run.SseSweep[StepIndex]);
			}
			else
			{
				Phase = EGTSplatSpikePhase::Descent;
				SubStep = 0;
				NextTraceTime = 0.0;
				StepFirstSample = Samples.Num();
				if (Run.DescentSse.Num() > 0)
				{
					SplatTileset->SetMaximumScreenSpaceError(Run.DescentSse[0]);
				}
				else
				{
					Phase = Run.bOcclusionTest ? EGTSplatSpikePhase::Occlusion : EGTSplatSpikePhase::Finish;
				}
			}
		}
		break;
	}

	case EGTSplatSpikePhase::Descent:
	{
		const double Sse = Run.DescentSse[SubStep];
		const double Alpha = FMath::Clamp(PhaseTime / FMath::Max(0.1, Run.DescentSeconds), 0.0, 1.0);
		const double Radius = Run.DescentStartM * FMath::Pow(Run.DescentEndM / Run.DescentStartM, Alpha);
		OrbitAzimuthDeg += Run.OrbitDegPerSecond * DeltaSeconds;
		PlaceCamera(Radius, OrbitAzimuthDeg, Run.ElevationDeg, FocusUpM());
		RecordFrame(DeltaSeconds, FString::Printf(TEXT("descent_sse%.0f"), Sse), Radius);
		if (PhaseTime >= NextTraceTime)
		{
			const FGTSplatSpikeFrameSample& S = Samples.Last();
			LodTrace.Add(FString::Printf(TEXT("%.0f,%.2f,%.1f,%d,%d,%d,%d,%lld,%.5f,%lld"), Sse, PhaseTime, Radius,
				S.Stats.DeepestRenderedDepth, S.Stats.MaxDepthVisited, S.Stats.TilesRendered, S.Stats.SplatTilesRendered,
				S.Stats.SplatsRendered, S.Stats.MinRenderedGeometricErrorM, S.Resident));
			NextTraceTime += 0.25;
		}
		if (PhaseTime >= 1.0 && PhaseTime - DeltaSeconds < 1.0)
		{
			DescentResults.Add(Summarize(FString::Printf(TEXT("descent_sse%.0f_start"), Sse), StepFirstSample, Sse, Run.DescentStartM));
			Shot(FString::Printf(TEXT("03_descent_sse%.0f_start_%dm"), Sse, FMath::RoundToInt(Run.DescentStartM)));
		}
		if (PhaseTime >= Run.DescentSeconds && PhaseTime - DeltaSeconds < Run.DescentSeconds)
		{
			StepFirstSample = Samples.Num(); // the hold at the end radius is summarized separately
		}
		if (PhaseTime >= Run.DescentSeconds + Run.HoldSeconds)
		{
			DescentResults.Add(Summarize(FString::Printf(TEXT("descent_sse%.0f_end"), Sse), StepFirstSample, Sse, Run.DescentEndM));
			Shot(FString::Printf(TEXT("04_descent_sse%.0f_end_%dm"), Sse, FMath::RoundToInt(Run.DescentEndM)));
			++SubStep;
			PhaseTime = 0.0;
			NextTraceTime = 0.0;
			StepFirstSample = Samples.Num();
			if (SubStep < Run.DescentSse.Num())
			{
				SplatTileset->SetMaximumScreenSpaceError(Run.DescentSse[SubStep]);
			}
			else
			{
				FBox Bounds;
				if (UGTSplatLibrary::GetResidentSplatBounds(this, Bounds))
				{
					FVector E, S, U;
					SiteAxes(E, S, U);
					const FVector Pad = SiteUnreal();
					const FString Line = FString::Printf(
						TEXT("{\"check\":\"resident_splat_bounds\",\"min_up_minus_pad_m\":%.3f,\"max_up_minus_pad_m\":%.3f,\"center_offset_horizontal_m\":%.3f}"),
						FVector::DotProduct(Bounds.Min - Pad, U) / 100.0, FVector::DotProduct(Bounds.Max - Pad, U) / 100.0,
						FVector::VectorPlaneProject(Bounds.GetCenter() - Pad, U).Size() / 100.0);
					RegistrationLines.Add(Line);
					UE_LOG(LogGTSplat, Display, TEXT("GTSPLAT registration %s"), *Line);
				}
				Phase = Run.bOcclusionTest ? EGTSplatSpikePhase::Occlusion : EGTSplatSpikePhase::Finish;
				SubStep = 0;
			}
		}
		break;
	}

	case EGTSplatSpikePhase::Occlusion:
	{
		RecordFrame(DeltaSeconds, TEXT("occlusion"), Run.OcclusionCameraDistanceM);
		FVector E, S, U;
		SiteAxes(E, S, U);
		const FVector Pad = SiteUnreal();
		const double Focus = FocusUpM();
		const double HalfSpanM = FMath::Max(SourceHalfExtents.X, SourceHalfExtents.Y) * Entry.Anchor.UniformScale;

		if (!AircraftStandIn)
		{
			FActorSpawnParameters Params;
			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			AircraftStandIn = GetWorld()->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), Pad, FRotator::ZeroRotator, Params);
			if (AircraftStandIn)
			{
				AircraftStandIn->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
				if (UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")))
				{
					AircraftStandIn->GetStaticMeshComponent()->SetStaticMesh(Cube);
				}
				AircraftStandIn->SetActorScale3D(FVector(3.0, 3.0, 0.6)); // a 3 m box stands in for the aircraft
			}
		}

		// Outline of the placed scan footprint (Development builds only); judged by a person on the screenshots.
#if ENABLE_DRAW_DEBUG
		DrawDebugBox(GetWorld(), Pad + U * Focus * 100.0, FVector(HalfSpanM * 100.0, HalfSpanM * 100.0, Focus * 100.0),
			FQuat::Identity, FColor::Cyan, false, -1.0f, 0, 8.0f);
#endif

		const double CamDist = Run.OcclusionCameraDistanceM;
		const double Cycle = 3.0;
		const int32 Step = FMath::FloorToInt(PhaseTime / Cycle);
		const double Local = PhaseTime - Step * Cycle;
		const double Sweep = (Local / Cycle - 0.5) * 2.0 * FMath::Max(20.0, HalfSpanM * 2.0); // metres across the view
		auto PlaceAircraft = [&](double AlongViewM)
		{
			if (AircraftStandIn)
			{
				// The camera sits on +East at azimuth 0, so "toward the camera" is +E and "across" is S.
				AircraftStandIn->SetActorHiddenInGame(false);
				AircraftStandIn->SetActorLocation(Pad + U * Focus * 100.0 + E * AlongViewM * 100.0 + S * Sweep * 100.0);
			}
		};
		switch (Step)
		{
		case 0: // aircraft between the camera and the scan
			PlaceCamera(CamDist, 0.0, 8.0, Focus);
			PlaceAircraft(CamDist * 0.5);
			if (Local >= Cycle * 0.5 && Local - DeltaSeconds < Cycle * 0.5) Shot(TEXT("05_occlusion_aircraft_in_front"));
			break;
		case 1: // aircraft behind the scan
			PlaceCamera(CamDist, 0.0, 8.0, Focus);
			PlaceAircraft(-(HalfSpanM + 20.0));
			if (Local >= Cycle * 0.5 && Local - DeltaSeconds < Cycle * 0.5) Shot(TEXT("06_occlusion_aircraft_behind"));
			break;
		case 2: // grazing camera, terrain in front of the scan where the ground rises
			if (AircraftStandIn) AircraftStandIn->SetActorHiddenInGame(true);
			PlaceCamera(FMath::Max(150.0, CamDist * 2.0), 0.0, 0.5, 2.0);
			if (Local >= Cycle * 0.5 && Local - DeltaSeconds < Cycle * 0.5) Shot(TEXT("07_occlusion_grazing_terrain"));
			break;
		case 3: // height fog on
			if (!Fog)
			{
				FActorSpawnParameters Params;
				Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
				Fog = GetWorld()->SpawnActor<AExponentialHeightFog>(AExponentialHeightFog::StaticClass(), Pad, FRotator::ZeroRotator, Params);
			}
			PlaceCamera(CamDist, 0.0, 8.0, Focus);
			if (Local >= Cycle * 0.5 && Local - DeltaSeconds < Cycle * 0.5) Shot(TEXT("08_fog_on"));
			break;
		case 4: // fog plus a strong spike-only grade, to see whether the splat takes the grade like the terrain does
			if (!Grade)
			{
				FActorSpawnParameters Params;
				Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
				Grade = GetWorld()->SpawnActor<APostProcessVolume>(APostProcessVolume::StaticClass(), Pad, FRotator::ZeroRotator, Params);
				if (Grade)
				{
					Grade->bUnbound = true;
					Grade->Priority = 1000.0f;
					Grade->Settings.bOverride_ColorSaturation = true;
					Grade->Settings.ColorSaturation = FVector4(0.5, 0.5, 0.5, 1.0);
					Grade->Settings.bOverride_SceneColorTint = true;
					Grade->Settings.SceneColorTint = FLinearColor(1.0f, 0.85f, 0.7f, 1.0f);
				}
			}
			PlaceCamera(CamDist, 0.0, 8.0, Focus);
			if (Local >= Cycle * 0.5 && Local - DeltaSeconds < Cycle * 0.5) Shot(TEXT("09_fog_and_grade"));
			break;
		default:
			if (Fog)
			{
				Fog->Destroy();
				Fog = nullptr;
			}
			if (Grade)
			{
				Grade->Destroy();
				Grade = nullptr;
			}
			if (AircraftStandIn)
			{
				AircraftStandIn->Destroy();
				AircraftStandIn = nullptr;
			}
			Phase = EGTSplatSpikePhase::Finish;
			break;
		}
		break;
	}

	case EGTSplatSpikePhase::Finish:
		FinishRun();
		break;

	default:
		break;
	}
}

void AGTSplatSpikeDirector::Fail(const FString& Reason)
{
	if (Phase == EGTSplatSpikePhase::Failed || Phase == EGTSplatSpikePhase::Done)
	{
		return;
	}
	FailReason = Reason;
	UE_LOG(LogGTSplat, Error, TEXT("GTSPLAT FAILED: %s"), *Reason);
	FinishRun();
	Phase = EGTSplatSpikePhase::Failed;
}

void AGTSplatSpikeDirector::FinishRun()
{
	if (PostScope && PostScope->IsScopeActive())
	{
		PostScope->EndScope();
		ScopeCloseTime = RunTime;
	}
	if (ScopeOpenTime >= 0.0)
	{
		bScopeRestored = PostScope->VerifyRestored(ScopeReport);
	}

	// LOD verdict: refined only if some descent ended deeper than it started.
	bool bLodRefined = false;
	TArray<TSharedPtr<FJsonValue>> DescentJson;
	auto StepJson = [](const FGTSplatSpikeStepResult& R)
	{
		TSharedPtr<FJsonObject> O = MakeShared<FJsonObject>();
		O->SetStringField(TEXT("name"), R.Name);
		O->SetNumberField(TEXT("sse"), R.Sse);
		O->SetNumberField(TEXT("radius_m"), R.RadiusM);
		O->SetNumberField(TEXT("frames"), R.Frames);
		O->SetNumberField(TEXT("excluded_screenshot_frames"), R.ExcludedScreenshotFrames);
		O->SetNumberField(TEXT("avg_ms"), R.AvgMs);
		O->SetNumberField(TEXT("p95_ms"), R.P95Ms);
		O->SetNumberField(TEXT("max_ms"), R.MaxMs);
		O->SetNumberField(TEXT("avg_gpu_ms"), R.AvgGpuMs);
		O->SetNumberField(TEXT("peak_splats_rendered"), static_cast<double>(R.PeakSplatsRendered));
		O->SetNumberField(TEXT("peak_resident_splats"), static_cast<double>(R.PeakResident));
		O->SetNumberField(TEXT("deepest_rendered_depth"), R.DeepestRenderedDepth);
		O->SetNumberField(TEXT("max_depth_visited"), R.MaxDepthVisited);
		O->SetNumberField(TEXT("max_tiles_rendered"), R.MaxTilesRendered);
		return MakeShared<FJsonValueObject>(O);
	};
	for (int32 i = 0; i + 1 < DescentResults.Num(); i += 2)
	{
		if (DescentResults[i + 1].DeepestRenderedDepth > DescentResults[i].DeepestRenderedDepth)
		{
			bLodRefined = true;
		}
	}
	for (const FGTSplatSpikeStepResult& R : DescentResults)
	{
		DescentJson.Add(StepJson(R));
	}
	TArray<TSharedPtr<FJsonValue>> SweepJson;
	bool bPlayable = SweepResults.Num() > 0;
	bool bBooth = SweepResults.Num() > 0;
	for (const FGTSplatSpikeStepResult& R : SweepResults)
	{
		SweepJson.Add(StepJson(R));
		if (R.Sse >= 24.0 && R.Sse <= 64.0)
		{
			bPlayable &= R.P95Ms <= Run.PlayablePercentile95Ms;
			bBooth &= R.P95Ms <= Run.BoothPercentile95Ms;
		}
	}
	const bool bRendered = PeakSplatsRendered > 0;
	const FString Wording = bLodRefined ? TEXT("LOD refinement") : TEXT("streamed splats");

	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("label"), StandInLabel);
	Out->SetBoolField(TEXT("test_stand_in"), Entry.bTestStandIn);
	Out->SetBoolField(TEXT("booth_eligible"), false);
	Out->SetStringField(TEXT("run_stamp"), RunStamp);
	Out->SetStringField(TEXT("map"), GetWorld() ? GetWorld()->GetMapName() : FString());
	Out->SetBoolField(TEXT("mission_map_mode"), bMissionMapMode);
	Out->SetBoolField(TEXT("is_editor_process"), GIsEditor);
	Out->SetStringField(TEXT("build_configuration"), LexToString(FApp::GetBuildConfiguration()));
	Out->SetStringField(TEXT("rhi"), GDynamicRHI ? FString(GDynamicRHI->GetName()) : FString(TEXT("unknown")));
	Out->SetStringField(TEXT("gpu_adapter"), GRHIAdapterName);
	if (GEngine && GEngine->GameViewport && GEngine->GameViewport->Viewport)
	{
		const FIntPoint Size = GEngine->GameViewport->Viewport->GetSizeXY();
		Out->SetStringField(TEXT("viewport"), FString::Printf(TEXT("%dx%d"), Size.X, Size.Y));
	}
	Out->SetStringField(TEXT("fail_reason"), FailReason);

	TSharedPtr<FJsonObject> T = MakeShared<FJsonObject>();
	T->SetStringField(TEXT("id"), Entry.Id);
	T->SetNumberField(TEXT("ion_asset_id"), static_cast<double>(Entry.IonAssetId));
	T->SetBoolField(TEXT("lod_hierarchy_expected"), Entry.bLodHierarchyExpected);
	T->SetStringField(TEXT("notes"), Entry.Notes);
	Out->SetObjectField(TEXT("tileset"), T);

	TSharedPtr<FJsonObject> S = MakeShared<FJsonObject>();
	S->SetStringField(TEXT("id"), Site.Id);
	S->SetBoolField(TEXT("synthetic"), Site.bSynthetic);
	S->SetNumberField(TEXT("lon"), Site.LongitudeDeg);
	S->SetNumberField(TEXT("lat"), Site.LatitudeDeg);
	S->SetNumberField(TEXT("height_m"), Site.HeightM);
	S->SetNumberField(TEXT("heading_deg"), Site.HeadingDeg);
	S->SetNumberField(TEXT("pad_check_radius_m"), Site.PadCheckRadiusM);
	S->SetNumberField(TEXT("pad_max_delta_m"), PadSlopeMaxDeltaM);
	S->SetNumberField(TEXT("terrain_hole_radius_m"), Site.TerrainHoleRadiusM);
	Out->SetObjectField(TEXT("site"), S);

	TSharedPtr<FJsonObject> P = MakeShared<FJsonObject>();
	P->SetBoolField(TEXT("placed"), bPlaced);
	P->SetBoolField(TEXT("source_georeferenced"), bSourceGeoreferenced);
	P->SetField(TEXT("source_box_size_source_units_enu"), VecJson(SourceHalfExtents * 2.0));
	P->SetNumberField(TEXT("uniform_scale"), Entry.Anchor.UniformScale);
	P->SetField(TEXT("placed_box_size_m_enu"), VecJson(SourceHalfExtents * 2.0 * Entry.Anchor.UniformScale));
	P->SetField(TEXT("local_up_axis"), VecJson(Entry.Anchor.LocalUpAxis));
	P->SetNumberField(TEXT("source_heading_deg"), Entry.Anchor.HeadingDeg);
	P->SetStringField(TEXT("actor_transform"), AppliedTransform.ToHumanReadableString());
	TArray<TSharedPtr<FJsonValue>> Reg;
	for (const FString& Line : RegistrationLines)
	{
		TSharedPtr<FJsonObject> LineObj;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Line);
		if (FJsonSerializer::Deserialize(Reader, LineObj) && LineObj.IsValid())
		{
			Reg.Add(MakeShared<FJsonValueObject>(LineObj));
		}
	}
	P->SetArrayField(TEXT("registration"), Reg);
	Out->SetObjectField(TEXT("placement"), P);

	TSharedPtr<FJsonObject> Timing = MakeShared<FJsonObject>();
	Timing->SetNumberField(TEXT("prewarm_distance_m"), Site.PrewarmDistanceM);
	Timing->SetNumberField(TEXT("root_ready_s"), RootReadyTime);
	Timing->SetNumberField(TEXT("first_splat_s"), FirstSplatTime);
	Timing->SetNumberField(TEXT("load_complete_s"), LoadCompleteTime);
	Timing->SetStringField(TEXT("note"), TEXT("seconds from tileset spawn with the camera at the pre-warm distance; HTTP cache state not controlled"));
	Out->SetObjectField(TEXT("prewarm"), Timing);

	TArray<TSharedPtr<FJsonValue>> BaselineJson;
	for (const FGTSplatSpikeStepResult& R : BaselineResults)
	{
		BaselineJson.Add(StepJson(R));
	}
	Out->SetArrayField(TEXT("baseline"), BaselineJson);
	TSharedPtr<FJsonObject> Points = MakeShared<FJsonObject>();
	Points->SetStringField(TEXT("file"), PointDumpFile);
	Points->SetStringField(TEXT("summary"), PointDumpSummary);
	Points->SetStringField(TEXT("frame"), TEXT("tileset frame, source units (ECEF if georeferenced)"));
	Out->SetObjectField(TEXT("point_dump"), Points);
	P->SetStringField(TEXT("anchor_mode"), Entry.Anchor.Mode == EGTSplatSourceAnchorMode::TilesetPoint ? TEXT("tileset_point")
		: Entry.Anchor.Mode == EGTSplatSourceAnchorMode::BoundingBoxCenter ? TEXT("bbox_center")
		: Entry.Anchor.Mode == EGTSplatSourceAnchorMode::ExplicitLongitudeLatitudeHeight ? TEXT("explicit_llh") : TEXT("bbox_bottom"));
	P->SetField(TEXT("tileset_point"), VecJson(Entry.Anchor.TilesetPoint));
	P->SetNumberField(TEXT("focus_up_m"), FocusUpM());
	Out->SetArrayField(TEXT("sweep"), SweepJson);
	Out->SetArrayField(TEXT("descent"), DescentJson);

	TSharedPtr<FJsonObject> Lod = MakeShared<FJsonObject>();
	Lod->SetNumberField(TEXT("deepest_rendered_depth"), DeepestRenderedDepthSeen);
	Lod->SetBoolField(TEXT("lod_refined"), bLodRefined);
	Lod->SetStringField(TEXT("wording"), Wording);
	Out->SetObjectField(TEXT("lod"), Lod);

	TSharedPtr<FJsonObject> Scope = MakeShared<FJsonObject>();
	Scope->SetStringField(TEXT("applied"), ScopeApplied);
	Scope->SetBoolField(TEXT("restored_exactly"), bScopeRestored);
	Scope->SetStringField(TEXT("report"), ScopeReport);
	Out->SetObjectField(TEXT("post_scope"), Scope);

	TArray<TSharedPtr<FJsonValue>> Failures;
	for (const FString& F : LoadFailures)
	{
		Failures.Add(MakeShared<FJsonValueString>(F));
	}
	Out->SetArrayField(TEXT("load_failures"), Failures);
	TArray<TSharedPtr<FJsonValue>> ShotList;
	for (const FString& F : ShotsTaken)
	{
		ShotList.Add(MakeShared<FJsonValueString>(F));
	}
	Out->SetArrayField(TEXT("screenshots"), ShotList);

	TSharedPtr<FJsonObject> Verdict = MakeShared<FJsonObject>();
	Verdict->SetBoolField(TEXT("splats_selected_for_render"), bRendered);
	Verdict->SetBoolField(TEXT("lod_refined_128_to_30"), bLodRefined);
	Verdict->SetBoolField(TEXT("playable_p95_at_sse_24_to_64"), bPlayable);
	Verdict->SetBoolField(TEXT("booth_p95_at_sse_24_to_64"), bBooth);
	Verdict->SetBoolField(TEXT("post_effects_restored"), bScopeRestored);
	Verdict->SetStringField(TEXT("note"), TEXT("metrics only; 'rendered' must be confirmed on the screenshots by a person"));
	Out->SetObjectField(TEXT("metrics_verdict"), Verdict);

	FString Json;
	const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Json);
	FJsonSerializer::Serialize(Out.ToSharedRef(), Writer);
	const FString ResultsFile = OutputPath(TEXT("TEST_STAND_IN_not_for_booth_results.json"));
	FFileHelper::SaveStringToFile(Json, *ResultsFile);

	// Per-frame CSV.
	FString Csv = TEXT("# TEST STAND-IN, NOT FOR BOOTH\nt_s,phase,sse,radius_m,frame_ms,game_ms,render_ms,gpu_ms,load_progress,tiles_loaded,tiles_rendered,splat_tiles_rendered,splats_rendered,resident_splats,deepest_rendered_depth,max_depth_visited,min_rendered_geometric_error,worker_queue,main_queue,screenshot_frame\n");
	for (const FGTSplatSpikeFrameSample& F : Samples)
	{
		Csv += FString::Printf(TEXT("%.4f,%s,%.1f,%.1f,%.3f,%.3f,%.3f,%.3f,%.2f,%d,%d,%d,%lld,%lld,%d,%d,%.5f,%d,%d,%d\n"), F.T, *F.Phase, F.Sse,
			F.RadiusM, F.FrameMs, F.GameMs, F.RenderMs, F.GpuMs, F.Stats.LoadProgress, F.Stats.TilesLoaded, F.Stats.TilesRendered,
			F.Stats.SplatTilesRendered, F.Stats.SplatsRendered, F.Resident, F.Stats.DeepestRenderedDepth, F.Stats.MaxDepthVisited,
			F.Stats.MinRenderedGeometricErrorM, F.Stats.WorkerLoadQueue, F.Stats.MainLoadQueue, F.bScreenshotFrame ? 1 : 0);
	}
	FFileHelper::SaveStringToFile(Csv, *OutputPath(TEXT("TEST_STAND_IN_not_for_booth_frames.csv")));

	FString Trace = TEXT("# TEST STAND-IN, NOT FOR BOOTH\nsse,t_s,radius_m,deepest_rendered_depth,max_depth_visited,tiles_rendered,splat_tiles_rendered,splats_rendered,min_rendered_geometric_error,resident_splats\n");
	Trace += FString::Join(LodTrace, TEXT("\n"));
	FFileHelper::SaveStringToFile(Trace, *OutputPath(TEXT("TEST_STAND_IN_not_for_booth_lod_trace.csv")));

	// Capability-log event (the SHOWCASE_THREAD.md shape). Internal evidence only: booth_eligible is always false.
	const FString Event = FString::Printf(
		TEXT("{\"event\":\"splat_spike\",\"label\":\"%s\",\"test_stand_in\":%s,\"booth_eligible\":false,\"flight\":\"spike-%s\",\"caps\":{\"splats\":{\"ready\":%s,\"peak\":%lld,\"peak_resident\":%lld,\"deepest_lod\":%d,\"wording\":\"%s\",\"window_s\":[%.2f,%.2f]}}}\n"),
		StandInLabel, Entry.bTestStandIn ? TEXT("true") : TEXT("false"), *RunStamp, bRendered ? TEXT("true") : TEXT("false"),
		PeakSplatsRendered, PeakResident, DeepestRenderedDepthSeen, *Wording, ScopeOpenTime, ScopeCloseTime >= 0.0 ? ScopeCloseTime : RunTime);
	FFileHelper::SaveStringToFile(Event, *OutputPath(TEXT("TEST_STAND_IN_not_for_booth_capability_event.jsonl")));

	UE_LOG(LogGTSplat, Display,
		TEXT("GTSPLAT RESULT %s: selected_for_render=%s peak_splats_rendered=%lld peak_resident=%lld deepest_rendered_depth=%d wording=\"%s\" playable_p95_24_64=%s booth_p95_24_64=%s post_restored=%s fail=\"%s\" results=%s"),
		StandInLabel, bRendered ? TEXT("true") : TEXT("false"), PeakSplatsRendered, PeakResident, DeepestRenderedDepthSeen, *Wording,
		bPlayable ? TEXT("true") : TEXT("false"), bBooth ? TEXT("true") : TEXT("false"), bScopeRestored ? TEXT("true") : TEXT("false"),
		*FailReason, *FPaths::ConvertRelativePathToFull(ResultsFile));

	Phase = EGTSplatSpikePhase::Done;
	if (bQuitWhenDone)
	{
		FPlatformMisc::RequestExit(false, TEXT("GTSplatSpike"));
	}
}

void AGTSplatSpikeDirector::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (LoadFailureHandle.IsValid())
	{
		OnCesium3DTilesetLoadFailure.Remove(LoadFailureHandle);
		LoadFailureHandle.Reset();
	}
	if (PostScope && PostScope->IsScopeActive())
	{
		PostScope->EndScope();
	}
	Super::EndPlay(EndPlayReason);
}
