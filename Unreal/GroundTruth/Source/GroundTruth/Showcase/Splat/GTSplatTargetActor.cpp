#include "Showcase/Splat/GTSplatTargetActor.h"

#include "Cesium3DTileset.h"
#include "CesiumCartographicPolygon.h"
#include "CesiumGeoreference.h"
#include "CesiumPolygonRasterOverlay.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Camera/PlayerCameraManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Showcase/Splat/GTSplatLibrary.h"

namespace
{
	constexpr int64 CesiumWorldTerrainAssetId = 1;
}

AGTSplatTargetActor::AGTSplatTargetActor()
{
	PrimaryActorTick.bCanEverTick = true;
	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);
}

FString AGTSplatTargetActor::ReadSplatToken()
{
	FString Value = FPlatformMisc::GetEnvironmentVariable(TEXT("GT_SPLAT_ION_TOKEN"));
	if (Value.IsEmpty())
	{
		FString Home = FPlatformMisc::GetEnvironmentVariable(TEXT("HOME"));
		if (!Home.IsEmpty())
		{
			FFileHelper::LoadFileToString(Value, *FPaths::Combine(Home, TEXT(".config/groundtruth/cesium_ion_splat_token")));
		}
	}
	return Value.TrimStartAndEnd();
}

bool AGTSplatTargetActor::ParseMissionConfig(const FString& JsonText, const FString& MissionId, FGTSplatTargetConfig& OutConfig)
{
	TSharedPtr<FJsonObject> Root;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(JsonText), Root) || !Root.IsValid()) { return false; }
	const TSharedPtr<FJsonObject>* Targets = nullptr;
	const TSharedPtr<FJsonObject>* Entry = nullptr;
	if (!Root->TryGetObjectField(TEXT("targets"), Targets) || !(*Targets)->TryGetObjectField(MissionId, Entry)) { return false; }
	FGTSplatTargetConfig C;
	const TArray<TSharedPtr<FJsonValue>>* Ids = nullptr;
	if ((*Entry)->TryGetArrayField(TEXT("lod_asset_ids"), Ids))
	{
		for (const TSharedPtr<FJsonValue>& V : *Ids) { C.LodAssetIds.Add(static_cast<int64>(V->AsNumber())); }
	}
	const TArray<TSharedPtr<FJsonValue>>* Dist = nullptr;
	if ((*Entry)->TryGetArrayField(TEXT("switch_distances_m"), Dist))
	{
		for (const TSharedPtr<FJsonValue>& V : *Dist) { C.SwitchDistancesM.Add(V->AsNumber()); }
	}
	const TArray<TSharedPtr<FJsonValue>>* Origin = nullptr;
	if ((*Entry)->TryGetArrayField(TEXT("source_origin_lon_lat_height"), Origin) && Origin->Num() == 3)
	{
		C.SourceOriginLonLatHeight = FVector((*Origin)[0]->AsNumber(), (*Origin)[1]->AsNumber(), (*Origin)[2]->AsNumber());
	}
	FString AnchorMode;
	if ((*Entry)->TryGetStringField(TEXT("anchor"), AnchorMode)) { C.bLocalFrameScan = AnchorMode.Equals(TEXT("tileset_point"), ESearchCase::IgnoreCase); }
	const TArray<TSharedPtr<FJsonValue>>* Vec = nullptr;
	if ((*Entry)->TryGetArrayField(TEXT("tileset_point"), Vec) && Vec->Num() == 3)
	{
		C.LocalTilesetPoint = FVector((*Vec)[0]->AsNumber(), (*Vec)[1]->AsNumber(), (*Vec)[2]->AsNumber());
	}
	if ((*Entry)->TryGetArrayField(TEXT("local_up_axis"), Vec) && Vec->Num() == 3)
	{
		C.LocalUpAxis = FVector((*Vec)[0]->AsNumber(), (*Vec)[1]->AsNumber(), (*Vec)[2]->AsNumber());
	}
	(*Entry)->TryGetNumberField(TEXT("uniform_scale"), C.LocalUniformScale);
	(*Entry)->TryGetNumberField(TEXT("source_heading_deg"), C.SourceHeadingDeg);
	(*Entry)->TryGetNumberField(TEXT("target_heading_deg"), C.TargetHeadingDeg);
	(*Entry)->TryGetNumberField(TEXT("vertical_offset_m"), C.VerticalOffsetM);
	(*Entry)->TryGetNumberField(TEXT("terrain_hole_radius_m"), C.TerrainHoleRadiusM);
	(*Entry)->TryGetNumberField(TEXT("hysteresis_m"), C.HysteresisM);
	(*Entry)->TryGetNumberField(TEXT("prewarm_margin_m"), C.PrewarmMarginM);
	(*Entry)->TryGetNumberField(TEXT("activate_distance_m"), C.ActivateDistanceM);
	double Sse = C.MaximumScreenSpaceError;
	if ((*Entry)->TryGetNumberField(TEXT("maximum_screen_space_error"), Sse)) { C.MaximumScreenSpaceError = static_cast<float>(Sse); }
	OutConfig = C;
	return true;
}

namespace
{
	std::string ToStd(const FString& Text) { return std::string(TCHAR_TO_UTF8(*Text)); }

	FString TextField(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field)
	{
		FString Value;
		Object->TryGetStringField(Field, Value);
		return Value;
	}

	double NumberField(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, double Fallback)
	{
		double Value = Fallback;
		Object->TryGetNumberField(Field, Value);
		return Value;
	}

	bool ReadCategory(const FString& Text, EGTStructureCategory& Out)
	{
		if (Text.Equals(TEXT("comms"), ESearchCase::IgnoreCase)) { Out = EGTStructureCategory::Comms; return true; }
		if (Text.Equals(TEXT("power"), ESearchCase::IgnoreCase)) { Out = EGTStructureCategory::Power; return true; }
		if (Text.Equals(TEXT("storage"), ESearchCase::IgnoreCase)) { Out = EGTStructureCategory::Storage; return true; }
		if (Text.Equals(TEXT("shelter"), ESearchCase::IgnoreCase)) { Out = EGTStructureCategory::Shelter; return true; }
		return false;
	}

	bool ReadPartShape(const FString& Text, EGTPartShape& Out)
	{
		if (Text.Equals(TEXT("box"), ESearchCase::IgnoreCase)) { Out = EGTPartShape::Box; return true; }
		if (Text.Equals(TEXT("mast"), ESearchCase::IgnoreCase)) { Out = EGTPartShape::Mast; return true; }
		if (Text.Equals(TEXT("round"), ESearchCase::IgnoreCase)) { Out = EGTPartShape::Round; return true; }
		return false;
	}

	bool ReadComponentShape(const FString& Text, EGTComponentShape& Out)
	{
		if (Text.Equals(TEXT("box"), ESearchCase::IgnoreCase)) { Out = EGTComponentShape::Box; return true; }
		if (Text.Equals(TEXT("disc"), ESearchCase::IgnoreCase)) { Out = EGTComponentShape::Disc; return true; }
		return false;
	}
}

bool AGTSplatTargetActor::ParseStructureLayout(const FString& JsonText, const FString& MissionId, FGTRelayLayout& OutLayout, FGTLayoutPlacement& OutPlacement, FString& OutWhy)
{
	FGTSplatTargetConfig Mission;
	if (!ParseMissionConfig(JsonText, MissionId, Mission)) { OutWhy = TEXT("no splat target for this mission"); return false; }
	TSharedPtr<FJsonObject> Root;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(JsonText), Root) || !Root.IsValid()) { OutWhy = TEXT("splat_targets.json is not valid JSON"); return false; }
	const TSharedPtr<FJsonObject>* Targets = nullptr;
	const TSharedPtr<FJsonObject>* Entry = nullptr;
	if (!Root->TryGetObjectField(TEXT("targets"), Targets) || !(*Targets)->TryGetObjectField(MissionId, Entry)) { OutWhy = TEXT("no splat target for this mission"); return false; }
	// The structures come from this entry, or from the entry it names (the same scan under another mission); the placement is always this entry's own.
	const TSharedPtr<FJsonObject>* Owner = Entry;
	const FString From = TextField(*Entry, TEXT("structures_from"));
	if (!From.IsEmpty() && !(*Targets)->TryGetObjectField(From, Owner)) { OutWhy = FString::Printf(TEXT("structures_from names '%s', which is not a splat target"), *From); return false; }
	const TSharedPtr<FJsonObject>* Structures = nullptr;
	if (!(*Owner)->TryGetObjectField(TEXT("structures"), Structures)) { OutWhy = TEXT("no structures for this splat target"); return false; }

	FGTRelayLayout Layout;
	Layout.Name = ToStd(TextField(*Structures, TEXT("name")));
	Layout.ScanRadiusScale = NumberField(*Structures, TEXT("scan_radius_scale"), 1.0);
	Layout.ScanHeightAddM = NumberField(*Structures, TEXT("scan_height_add_m"), 0.0);
	const TArray<TSharedPtr<FJsonValue>>* PartList = nullptr;
	if (!(*Structures)->TryGetArrayField(TEXT("parts"), PartList)) { OutWhy = TEXT("structures has no parts list"); return false; }
	for (const TSharedPtr<FJsonValue>& PartValue : *PartList)
	{
		const TSharedPtr<FJsonObject>* PartObject = nullptr;
		if (!PartValue.IsValid() || !PartValue->TryGetObject(PartObject)) { OutWhy = TEXT("a structure is not an object"); return false; }
		FGTRelayLayoutPart Part;
		const FString PartName = TextField(*PartObject, TEXT("name"));
		Part.Name = ToStd(PartName);
		const FString CategoryText = TextField(*PartObject, TEXT("category"));
		if (!ReadCategory(CategoryText, Part.Category)) { OutWhy = FString::Printf(TEXT("structure '%s' has category '%s' (comms, power, storage or shelter)"), *PartName, *CategoryText); return false; }
		const FString ShapeText = TextField(*PartObject, TEXT("shape"));
		if (!ReadPartShape(ShapeText, Part.Shape)) { OutWhy = FString::Printf(TEXT("structure '%s' has shape '%s' (box, mast or round)"), *PartName, *ShapeText); return false; }
		Part.EastM = NumberField(*PartObject, TEXT("east_m"), 0.0);
		Part.NorthM = NumberField(*PartObject, TEXT("north_m"), 0.0);
		Part.BaseM = NumberField(*PartObject, TEXT("base_m"), 0.0);
		Part.SizeXM = NumberField(*PartObject, TEXT("size_x_m"), 0.0);
		Part.SizeYM = NumberField(*PartObject, TEXT("size_y_m"), Part.SizeXM);
		Part.HeightM = NumberField(*PartObject, TEXT("height_m"), 0.0);
		Part.HeadingDeg = NumberField(*PartObject, TEXT("heading_deg"), 0.0);
		Part.Note = ToStd(TextField(*PartObject, TEXT("note")));
		Layout.Parts.push_back(Part);
	}
	const TArray<TSharedPtr<FJsonValue>>* ComponentList = nullptr;
	if ((*Structures)->TryGetArrayField(TEXT("components"), ComponentList))
	{
		for (const TSharedPtr<FJsonValue>& ComponentValue : *ComponentList)
		{
			const TSharedPtr<FJsonObject>* ComponentObject = nullptr;
			if (!ComponentValue.IsValid() || !ComponentValue->TryGetObject(ComponentObject)) { OutWhy = TEXT("a component is not an object"); return false; }
			FGTRelayLayoutComponent Component;
			const FString ComponentName = TextField(*ComponentObject, TEXT("name"));
			Component.Info.Name = ToStd(ComponentName);
			Component.Info.Role = ToStd(TextField(*ComponentObject, TEXT("role")));
			Component.Info.Spec = ToStd(TextField(*ComponentObject, TEXT("spec")));
			const FString ShapeText = TextField(*ComponentObject, TEXT("shape"));
			if (!ReadComponentShape(ShapeText, Component.Shape)) { OutWhy = FString::Printf(TEXT("component '%s' has shape '%s' (box or disc)"), *ComponentName, *ShapeText); return false; }
			Component.SideM = NumberField(*ComponentObject, TEXT("side_m"), 0.0);
			Component.AlongM = NumberField(*ComponentObject, TEXT("along_m"), 0.0);
			Component.ZM = NumberField(*ComponentObject, TEXT("z_m"), 0.0);
			Component.SizeXM = NumberField(*ComponentObject, TEXT("size_x_m"), 0.0);
			Component.SizeYM = NumberField(*ComponentObject, TEXT("size_y_m"), 0.0);
			Component.SizeZM = NumberField(*ComponentObject, TEXT("size_z_m"), 0.0);
			Component.PitchDegrees = NumberField(*ComponentObject, TEXT("pitch_deg"), 0.0);
			Layout.Components.push_back(Component);
		}
	}
	std::string Why;
	if (!Layout.IsValid(&Why)) { OutWhy = FString(UTF8_TO_TCHAR(Why.c_str())); return false; }

	// The splat's own placement (UGTSplatLibrary::ComputeReanchorTransform): a compass turn by target - source heading about the anchor,
	// the uniform scale of a local-frame scan about the same point, and the vertical offset added to the site height unscaled.
	OutLayout = Layout;
	OutPlacement.YawRadians = FMath::DegreesToRadians(Mission.TargetHeadingDeg - Mission.SourceHeadingDeg);
	OutPlacement.Scale = (Mission.bLocalFrameScan && Mission.LocalUniformScale > 0.0) ? Mission.LocalUniformScale : 1.0;
	OutPlacement.VerticalOffsetM = Mission.VerticalOffsetM;
	OutWhy.Reset();
	return true;
}

bool AGTSplatTargetActor::LoadStructureLayout(const FString& MissionId, FGTRelayLayout& OutLayout, FGTLayoutPlacement& OutPlacement, FString& OutWhy)
{
	if (FParse::Param(FCommandLine::Get(), TEXT("GTNoSplatTarget"))) { OutWhy = TEXT("run with -GTNoSplatTarget"); return false; }
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *FPaths::Combine(FPaths::ProjectConfigDir(), TEXT("splat_targets.json")))) { OutWhy = TEXT("no Config/splat_targets.json"); return false; }
	return ParseStructureLayout(Text, MissionId, OutLayout, OutPlacement, OutWhy);
}

static TAutoConsoleVariable<int32> GTCVarSplatTargets(TEXT("gt.Splat.Targets"), 1,
	TEXT("1 = spawn the mission's captured-scene target (Config/splat_targets.json); 0 = none (2026-11-19 freeze: the splat patch and its 50 m terrain hole leave a hard-edged tile on the Waimea valley floor)."),
	ECVF_Default);

AGTSplatTargetActor* AGTSplatTargetActor::SpawnForMission(UWorld* World, const FString& MissionId, const FVector& GroundWorldCm)
{
	if (!World) { return nullptr; }
	for (TActorIterator<AGTSplatTargetActor> It(World); It; ++It) { It->Destroy(); }
	if (GTCVarSplatTargets.GetValueOnGameThread() == 0) { return nullptr; }
	if (FParse::Param(FCommandLine::Get(), TEXT("GTNoSplatTarget"))) { return nullptr; }   // kept diagnostic switch (documented in GLOBE_PICKER.md): run without the splat target to tell a Drop wash from the terrain-hole overlay; never set in booth runs
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *FPaths::Combine(FPaths::ProjectConfigDir(), TEXT("splat_targets.json")))) { return nullptr; }
	FGTSplatTargetConfig C;
	if (!ParseMissionConfig(Text, MissionId, C)) { return nullptr; }
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AGTSplatTargetActor* Actor = World->SpawnActor<AGTSplatTargetActor>(AGTSplatTargetActor::StaticClass(), FTransform::Identity, Params);
	if (Actor) { Actor->Configure(C, GroundWorldCm); }
	return Actor;
}

int32 AGTSplatTargetActor::ChooseLod(double DistanceM, const TArray<double>& SwitchDistancesM, double HysteresisM, int32 Current)
{
	const int32 Count = SwitchDistancesM.Num();
	int32 Lod = Current;
	if (Lod < 0)
	{
		Lod = 0;
		while (Lod < Count && DistanceM < SwitchDistancesM[Lod]) { ++Lod; }
		return Lod;
	}
	Lod = FMath::Clamp(Lod, 0, Count);
	while (Lod < Count && DistanceM < SwitchDistancesM[Lod] - HysteresisM) { ++Lod; }
	while (Lod > 0 && DistanceM > SwitchDistancesM[Lod - 1] + HysteresisM) { --Lod; }
	return Lod;
}

void AGTSplatTargetActor::Configure(const FGTSplatTargetConfig& InConfig, const FVector& GroundWorldCm)
{
	Config = InConfig;
	GroundWorld = GroundWorldCm;
	const int32 Count = Config.LodAssetIds.Num();
	Tilesets.Init(nullptr, Count);
	Placed.Init(false, Count);
	// Thresholds must be descending and one fewer than the LOD count; anything else is a data error, so fail safe.
	bConfigured = Count > 0 && Config.SwitchDistancesM.Num() == Count - 1;
	for (int32 i = 1; bConfigured && i < Config.SwitchDistancesM.Num(); ++i)
	{
		bConfigured = Config.SwitchDistancesM[i] < Config.SwitchDistancesM[i - 1];
	}
	// No token means nothing can ever load: say so now and spawn nothing, so the placeholder boxes stay (never log the token).
	if (bConfigured)
	{
		Token = ReadSplatToken();
		if (Token.IsEmpty())
		{
			bFailedToken = true;
			UE_LOG(LogGTSplat, Warning, TEXT("GTSPLAT target: no splat ion token (set GT_SPLAT_ION_TOKEN or the token file); the placeholder compound stays."));
		}
	}
	if (!bConfigured)
	{
		UE_LOG(LogGTSplat, Warning, TEXT("GTSPLAT target: bad LOD config (%d assets, %d thresholds); splat target disabled."), Count, Config.SwitchDistancesM.Num());
	}
	SetActorLocation(GroundWorldCm);
}

ACesium3DTileset* AGTSplatTargetActor::SpawnLod(int32 Lod)
{
	UWorld* World = GetWorld();
	if (!World || !Tilesets.IsValidIndex(Lod)) { return nullptr; }
	ACesium3DTileset* Tileset = World->SpawnActorDeferred<ACesium3DTileset>(ACesium3DTileset::StaticClass(), FTransform::Identity, this, nullptr,
		ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!Tileset) { return nullptr; }
	// Movable root so the actor transform can re-anchor it once the root tile is known.
	Tileset->GetRootComponent()->SetMobility(EComponentMobility::Movable);
	Tileset->SetTilesetSource(ETilesetSource::FromCesiumIon);
	Tileset->SetIonAssetID(Config.LodAssetIds[Lod]);
	Tileset->SetIonAccessToken(Token);
	Tileset->SetMaximumScreenSpaceError(Config.MaximumScreenSpaceError);
	Tileset->SetCreatePhysicsMeshes(false); // no collision against splats
	Tileset->FinishSpawning(FTransform::Identity);
	Tileset->SetActorHiddenInGame(true); // shown only once loaded and placed
#if WITH_EDITOR
	Tileset->SetActorLabel(FString::Printf(TEXT("GTSplatTarget_LOD%d"), Lod));
#endif
	Tilesets[Lod] = Tileset;
	Placed[Lod] = false;
	UE_LOG(LogGTSplat, Display, TEXT("GTSPLAT target: spawned LOD%d (ion %lld)"), Lod, Config.LodAssetIds[Lod]);
	return Tileset;
}

void AGTSplatTargetActor::DestroyLod(int32 Lod)
{
	if (Tilesets.IsValidIndex(Lod) && IsValid(Tilesets[Lod]))
	{
		Tilesets[Lod]->Destroy();
	}
	if (Tilesets.IsValidIndex(Lod)) { Tilesets[Lod] = nullptr; Placed[Lod] = false; }
}

void AGTSplatTargetActor::SetShownLod(int32 Lod)
{
	const bool bWasShowing = ShownLod >= 0;
	ShownLod = Lod;
	if ((ShownLod >= 0) != bWasShowing) { OnShowingChanged.Broadcast(ShownLod >= 0); }
}

void AGTSplatTargetActor::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	UWorld* World = GetWorld();
	if (!bConfigured || bFailedToken || !World) { return; }
	APlayerController* PC = World->GetFirstPlayerController();
	if (!PC || !PC->PlayerCameraManager) { return; }
	const double DistM = FVector::Dist(PC->PlayerCameraManager->GetCameraLocation(), GroundWorld) / 100.0;

	if (DistM > Config.ActivateDistanceM)
	{
		// Out of range: free everything (only when it was loaded).
		for (int32 i = 0; i < Tilesets.Num(); ++i) { DestroyLod(i); }
		SetShownLod(-1);
		return;
	}
	if (Token.IsEmpty())
	{
		Token = ReadSplatToken();
		if (Token.IsEmpty())
		{
			bFailedToken = true;
			UE_LOG(LogGTSplat, Warning, TEXT("GTSPLAT target: no splat ion token (set GT_SPLAT_ION_TOKEN or the token file); target not shown."));
			return;
		}
	}
	ACesiumGeoreference* Georeference = ACesiumGeoreference::GetDefaultGeoreference(this);
	if (!Georeference) { return; }

	const int32 Desired = ChooseLod(DistM, Config.SwitchDistancesM, Config.HysteresisM, ShownLod >= 0 ? ShownLod : -1);
	const int32 Count = Tilesets.Num();
	for (int32 Lod = 0; Lod < Count; ++Lod)
	{
		const bool bNextFiner = Lod == Desired + 1 && Config.SwitchDistancesM.IsValidIndex(Desired) && DistM < Config.SwitchDistancesM[Desired] + Config.PrewarmMarginM;
		const bool bNextCoarser = Lod == Desired - 1 && Config.SwitchDistancesM.IsValidIndex(Desired - 1) && DistM > Config.SwitchDistancesM[Desired - 1] - Config.PrewarmMarginM;
		const bool bWanted = Lod == Desired || Lod == ShownLod || bNextFiner || bNextCoarser;
		if (bWanted && !IsValid(Tilesets[Lod])) { SpawnLod(Lod); }
		if (!bWanted && IsValid(Tilesets[Lod])) { DestroyLod(Lod); }
	}

	// Place each live tileset once its root tile is known (ApplyRelayAnchor returns false until then).
	const FVector Llh = Georeference->TransformUnrealPositionToLongitudeLatitudeHeight(GroundWorld);
	FGTSplatSite Site;
	Site.Id = TEXT("splat_target");
	Site.LongitudeDeg = Llh.X;
	Site.LatitudeDeg = Llh.Y;
	Site.HeightM = Llh.Z + Config.VerticalOffsetM;
	Site.HeadingDeg = Config.TargetHeadingDeg;
	Site.bSynthetic = false;
	FGTSplatSourceAnchor Source;
	if (Config.bLocalFrameScan)
	{
		Source.Mode = EGTSplatSourceAnchorMode::TilesetPoint;
		Source.TilesetPoint = Config.LocalTilesetPoint;
		Source.LocalUpAxis = Config.LocalUpAxis;
		Source.UniformScale = Config.LocalUniformScale;
	}
	else
	{
		Source.Mode = EGTSplatSourceAnchorMode::ExplicitLongitudeLatitudeHeight;
		Source.LongitudeLatitudeHeight = Config.SourceOriginLonLatHeight;
	}
	Source.HeadingDeg = Config.SourceHeadingDeg;
	for (int32 Lod = 0; Lod < Count; ++Lod)
	{
		if (IsValid(Tilesets[Lod]) && !Placed[Lod])
		{
			FTransform Applied;
			Placed[Lod] = UGTSplatLibrary::ApplyRelayAnchor(Tilesets[Lod], Source, Site, Applied);
		}
	}

	// One splat tileset on screen at a time: swap only once the desired one is loaded and placed.
	const bool bDesiredReady = IsValid(Tilesets[Desired]) && Placed[Desired] && Tilesets[Desired]->GetLoadProgress() >= 100.0f;
	if (bDesiredReady && Desired != ShownLod)
	{
		if (Tilesets.IsValidIndex(ShownLod) && IsValid(Tilesets[ShownLod])) { Tilesets[ShownLod]->SetActorHiddenInGame(true); }
		Tilesets[Desired]->SetActorHiddenInGame(false);
		SetShownLod(Desired);
		UE_LOG(LogGTSplat, Display, TEXT("GTSPLAT target: showing LOD%d at %.0f m"), ShownLod, DistM);
	}
	// Only once a scan is on screen (2026-11-18): the hole is a raster overlay on the terrain, and adding it reloads the whole terrain tileset. Made at 1000 m
	// during the Drop it turned the final approach into a flat wash, and when the scan never loads (ion 401) the hole would be empty ground for nothing.
	if (!bHoleDone && ShownLod >= 0) { CreateTerrainHole(); }
}

void AGTSplatTargetActor::CreateTerrainHole()
{
	bHoleDone = true;
	if (Config.TerrainHoleRadiusM <= 0.0) { return; }
	UWorld* World = GetWorld();
	ACesiumGeoreference* Georeference = ACesiumGeoreference::GetDefaultGeoreference(this);
	ACesium3DTileset* Terrain = nullptr;
	for (TActorIterator<ACesium3DTileset> It(World); It; ++It)
	{
		if (It->GetIonAssetID() == CesiumWorldTerrainAssetId) { Terrain = *It; break; }
	}
	if (!Terrain || !Georeference) { return; } // Cesium World Terrain only; never Google tiles
	const FVector Llh = Georeference->TransformUnrealPositionToLongitudeLatitudeHeight(GroundWorld);
	const double MetersPerDegLat = 111320.0;
	const double MetersPerDegLon = 111320.0 * FMath::Max(0.01, FMath::Cos(FMath::DegreesToRadians(Llh.Y)));
	TArray<FVector> Points;
	for (int32 i = 0; i < 8; ++i)
	{
		const double A = FMath::DegreesToRadians(22.5 + 45.0 * i);
		Points.Add(FVector(Llh.X + Config.TerrainHoleRadiusM * FMath::Sin(A) / MetersPerDegLon,
			Llh.Y + Config.TerrainHoleRadiusM * FMath::Cos(A) / MetersPerDegLat, Llh.Z));
	}
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	HolePolygon = World->SpawnActor<ACesiumCartographicPolygon>(ACesiumCartographicPolygon::StaticClass(), GroundWorld, FRotator::ZeroRotator, Params);
	if (!HolePolygon) { return; }
	HolePolygon->SetPolygonPoints(ECesiumCoordinateReferenceSystem::LongitudeLatitudeHeight, Points);
	UCesiumPolygonRasterOverlay* Clip = NewObject<UCesiumPolygonRasterOverlay>(Terrain, TEXT("GTSplatTarget_TerrainHole"));
	Clip->Polygons.Add(TSoftObjectPtr<ACesiumCartographicPolygon>(HolePolygon.Get()));
	Clip->InvertSelection = false;
	Clip->ExcludeSelectedTiles = true;
	Terrain->AddInstanceComponent(Clip);
	Clip->RegisterComponent();
	Clip->Refresh();
	UE_LOG(LogGTSplat, Display, TEXT("GTSPLAT target: terrain hole radius %.1f m (Cesium World Terrain only)"), Config.TerrainHoleRadiusM);
}

void AGTSplatTargetActor::EndPlay(const EEndPlayReason::Type Reason)
{
	SetShownLod(-1); // the placeholder boxes come back if the scan goes away while the compound stays
	for (int32 i = 0; i < Tilesets.Num(); ++i) { DestroyLod(i); }
	if (IsValid(HolePolygon)) { HolePolygon->Destroy(); }
	Super::EndPlay(Reason);
}
