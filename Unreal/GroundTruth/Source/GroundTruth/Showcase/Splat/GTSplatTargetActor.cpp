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
#include "HAL/IConsoleManager.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Showcase/Splat/GTSplatLibrary.h"
#include "Showcase/Splat/GTSplatPostScopeComponent.h"

namespace
{
	constexpr int64 CesiumWorldTerrainAssetId = 1;

	// [Gemini GEM-LOOK] Fallback timeout when a splat tileset stalls with 0 tiles loaded (e.g. HTTP 401/404 or offline) so the early terrain hole is cleanly removed.
	TAutoConsoleVariable<float> GTCVarSplatLoadTimeoutSeconds(TEXT("gt.Splat.LoadTimeoutSeconds"), 15.0f,
		TEXT("Seconds a splat target may stall with 0 tiles loaded before removing the terrain hole and falling back to the placeholder compound (<= 0 disables)."), ECVF_Default);

	// [Gemini GEM-LOOK] Single-pass entry parser shared by ParseMissionConfig and ParseStructureLayout (avoids double-deserializing splat_targets.json).
	void ParseMissionConfigFromEntry(const TSharedPtr<FJsonObject>& Entry, FGTSplatTargetConfig& OutConfig)
	{
		FGTSplatTargetConfig C;
		const TArray<TSharedPtr<FJsonValue>>* Ids = nullptr;
		if (Entry->TryGetArrayField(TEXT("lod_asset_ids"), Ids))
		{
			for (const TSharedPtr<FJsonValue>& V : *Ids) { C.LodAssetIds.Add(static_cast<int64>(V->AsNumber())); }
		}
		const TArray<TSharedPtr<FJsonValue>>* Dist = nullptr;
		if (Entry->TryGetArrayField(TEXT("switch_distances_m"), Dist))
		{
			for (const TSharedPtr<FJsonValue>& V : *Dist) { C.SwitchDistancesM.Add(V->AsNumber()); }
		}
		const TArray<TSharedPtr<FJsonValue>>* Origin = nullptr;
		if (Entry->TryGetArrayField(TEXT("source_origin_lon_lat_height"), Origin) && Origin->Num() == 3)
		{
			C.SourceOriginLonLatHeight = FVector((*Origin)[0]->AsNumber(), (*Origin)[1]->AsNumber(), (*Origin)[2]->AsNumber());
		}
		FString AnchorMode;
		if (Entry->TryGetStringField(TEXT("anchor"), AnchorMode)) { C.bLocalFrameScan = AnchorMode.Equals(TEXT("tileset_point"), ESearchCase::IgnoreCase); }
		const TArray<TSharedPtr<FJsonValue>>* Vec = nullptr;
		if (Entry->TryGetArrayField(TEXT("tileset_point"), Vec) && Vec->Num() == 3)
		{
			C.LocalTilesetPoint = FVector((*Vec)[0]->AsNumber(), (*Vec)[1]->AsNumber(), (*Vec)[2]->AsNumber());
		}
		if (Entry->TryGetArrayField(TEXT("local_up_axis"), Vec) && Vec->Num() == 3)
		{
			C.LocalUpAxis = FVector((*Vec)[0]->AsNumber(), (*Vec)[1]->AsNumber(), (*Vec)[2]->AsNumber());
		}
		Entry->TryGetNumberField(TEXT("uniform_scale"), C.LocalUniformScale);
		Entry->TryGetNumberField(TEXT("source_heading_deg"), C.SourceHeadingDeg);
		Entry->TryGetNumberField(TEXT("target_heading_deg"), C.TargetHeadingDeg);
		Entry->TryGetNumberField(TEXT("vertical_offset_m"), C.VerticalOffsetM);
		Entry->TryGetNumberField(TEXT("terrain_hole_radius_m"), C.TerrainHoleRadiusM);
		Entry->TryGetNumberField(TEXT("splat_color_scale"), C.SplatColorScale);
		Entry->TryGetNumberField(TEXT("finest_within_m"), C.FinestWithinM);
		Entry->TryGetNumberField(TEXT("hysteresis_m"), C.HysteresisM);
		Entry->TryGetNumberField(TEXT("prewarm_margin_m"), C.PrewarmMarginM);
		Entry->TryGetNumberField(TEXT("activate_distance_m"), C.ActivateDistanceM);
		double Sse = C.MaximumScreenSpaceError;
		if (Entry->TryGetNumberField(TEXT("maximum_screen_space_error"), Sse)) { C.MaximumScreenSpaceError = static_cast<float>(Sse); }
		Entry->TryGetBoolField(TEXT("scene_target"), C.bSceneTarget);
		OutConfig = C;
	}
}

AGTSplatTargetActor::AGTSplatTargetActor()
{
	PrimaryActorTick.bCanEverTick = true;
	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);
	// [Gemini GEM-LOOK] Attach UGTSplatPostScopeComponent (driven manually by SetShownLod / EndPlay; disables AO, Lumen ShortRangeAO & DOF while splats render).
	PostScope = CreateDefaultSubobject<UGTSplatPostScopeComponent>(TEXT("SplatPostScope"));
	if (PostScope)
	{
		PostScope->PrimaryComponentTick.bStartWithTickEnabled = false;
	}
}

FString AGTSplatTargetActor::ReadSplatToken()
{
	FString Value = FPlatformMisc::GetEnvironmentVariable(TEXT("GT_SPLAT_ION_TOKEN"));
	if (Value.IsEmpty())
	{
		FString Home = FPlatformMisc::GetEnvironmentVariable(TEXT("HOME"));
		// [Gemini GEM-LOOK] Fallback to USERPROFILE on Windows when HOME is unset.
		if (Home.IsEmpty())
		{
			Home = FPlatformMisc::GetEnvironmentVariable(TEXT("USERPROFILE"));
		}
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
	ParseMissionConfigFromEntry(*Entry, OutConfig);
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
	// [Gemini GEM-LOOK] Single JSON deserialization pass (reuses Root/Targets/Entry for both config and structures).
	TSharedPtr<FJsonObject> Root;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(JsonText), Root) || !Root.IsValid()) { OutWhy = TEXT("splat_targets.json is not valid JSON"); return false; }
	const TSharedPtr<FJsonObject>* Targets = nullptr;
	const TSharedPtr<FJsonObject>* Entry = nullptr;
	if (!Root->TryGetObjectField(TEXT("targets"), Targets) || !(*Targets)->TryGetObjectField(MissionId, Entry)) { OutWhy = TEXT("no splat target for this mission"); return false; }
	FGTSplatTargetConfig Mission;
	ParseMissionConfigFromEntry(*Entry, Mission);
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
	// Optional: the Acquire eye's own lift (default: scan_height_add_m, as before). A skyscraper wants a high Scan orbit but an Acquire eye near the street.
	if ((*Structures)->HasField(TEXT("acquire_eye_add_m")))
	{
		Layout.bHasAcquireEyeAdd = true;
		Layout.AcquireEyeAddM = NumberField(*Structures, TEXT("acquire_eye_add_m"), 0.0);
	}
	// Optional Acquire knobs for a tall target (0 = the booth defaults): the eye's distance behind the aircraft, and the clearance stencil radius and margin of the Acquire eye.
	Layout.AcquireBackM = NumberField(*Structures, TEXT("acquire_back_m"), 0.0);
	Layout.AcquireStencilM = NumberField(*Structures, TEXT("acquire_stencil_m"), 0.0);
	Layout.AcquireMarginM = NumberField(*Structures, TEXT("acquire_margin_m"), 0.0);
	// Optional Recap orbit around the pick (0 radius = the booth orbit around the relay): radius, camera height and look height above the pick's base.
	Layout.RecapRadiusM = NumberField(*Structures, TEXT("recap_radius_m"), 0.0);
	Layout.RecapHeightM = NumberField(*Structures, TEXT("recap_height_m"), 0.0);
	Layout.RecapLookM = NumberField(*Structures, TEXT("recap_look_m"), 0.0);
	// Optional: the components' "Mounted at" heights are read from the lowest structure's base instead of the pick's base (a building whose pick is an upper part).
	(*Structures)->TryGetBoolField(TEXT("component_height_from_ground"), Layout.bComponentHeightFromGround);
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
		// Optional floor probe: where the radar floor is read for this part (layout-frame metres), when not at the part's own centre.
		if ((*PartObject)->HasField(TEXT("probe_east_m")) && (*PartObject)->HasField(TEXT("probe_north_m")))
		{
			Part.bHasProbe = true;
			Part.ProbeEastM = NumberField(*PartObject, TEXT("probe_east_m"), 0.0);
			Part.ProbeNorthM = NumberField(*PartObject, TEXT("probe_north_m"), 0.0);
		}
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

bool AGTSplatTargetActor::LoadIsSceneTarget(const FString& MissionId)
{
	if (FParse::Param(FCommandLine::Get(), TEXT("GTNoSplatTarget"))) { return false; }
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *FPaths::Combine(FPaths::ProjectConfigDir(), TEXT("splat_targets.json")))) { return false; }
	FGTSplatTargetConfig C;
	return ParseMissionConfig(Text, MissionId, C) && C.bSceneTarget;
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
	if (C.bSceneTarget) { return nullptr; }   // a real building in the map: nothing to stream, the flow draws its structure volumes (AGTFlowDirector::RebuildCompound)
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
	bFailedLoad = false;
	LoadStallSeconds = 0.0f;
	LoadWaitSeconds = 0.0f;
	const int32 Count = Config.LodAssetIds.Num();
	Tilesets.Init(nullptr, Count);
	Placed.Init(false, Count);
	// Thresholds must be descending and one fewer than the LOD count; all asset IDs must be positive and non-scene.
	bConfigured = !Config.bSceneTarget && Count > 0 && Config.SwitchDistancesM.Num() == Count - 1;
	for (int32 i = 0; bConfigured && i < Count; ++i)
	{
		bConfigured = Config.LodAssetIds[i] > 0;
	}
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
		UE_LOG(LogGTSplat, Warning, TEXT("GTSPLAT target: bad LOD config (%d assets, %d thresholds, scene_target=%d); splat target disabled."), Count, Config.SwitchDistancesM.Num(), Config.bSceneTarget ? 1 : 0);
	}
	SetActorLocation(GroundWorldCm);
	// WINDOWS-FIX 2026-11-29 (Jake: "near the end of the Halcyon mission there is a lot of fog or greyness"): adding the hole overlay reloads the whole terrain tileset, and the old rule
	// (cut it once a scan is on screen) fired about 1.5 km before the goal on Lauterbrunnen, whose relay is 12 km from the start: at jet speed the last 7 seconds and the Acquire/Scan flew over
	// coarse, untextured parent tiles (a flat grey-green wash) while the terrain streamed back. Cut it here instead, at mission load, with the camera far away and the reload finished
	// long before the run. Only when a token exists (without one nothing can ever fill the hole). If the terrain tileset is not found yet, Tick falls back to the old rule.
	// gt.Splat.EarlyHole 0 restores the old behaviour.
	static TAutoConsoleVariable<int32> GTCVarSplatEarlyHole(TEXT("gt.Splat.EarlyHole"), 1,
		TEXT("1 = cut the splat target's terrain hole when the mission loads (no terrain reload during the approach); 0 = only once a scan is on screen (the old rule)."), ECVF_Default);
	// [Gemini GEM-LOOK] Gate early terrain hole strictly on valid splat token + configured non-scene positive asset ID.
	const bool bCanCutEarlyHole = bConfigured && !Config.bSceneTarget && !bFailedToken && !Token.IsEmpty() && Count > 0 && Config.LodAssetIds[0] > 0;
	if (bCanCutEarlyHole && GTCVarSplatEarlyHole.GetValueOnGameThread() != 0) { CreateTerrainHole(); }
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
	const bool bNowShowing = ShownLod >= 0;
	if (bNowShowing != bWasShowing)
	{
		// [Gemini GEM-LOOK] Suppress AO / Lumen ShortRangeAO / DOF while Gaussian splats are on screen, and restore cleanly on hide/exit.
		if (PostScope)
		{
			if (bNowShowing)
			{
				// Per-target splat brightness: the scope sets the plugin's colour scale for this window and puts the prior value back at EndScope.
				PostScope->CVarOverrides.RemoveAll([](const FGTSplatCVarOverride& O) { return O.Name == TEXT("cesium.Splat.ColorScale"); });
				if (!FMath::IsNearlyEqual(Config.SplatColorScale, 1.0))
				{
					FGTSplatCVarOverride Scale;
					Scale.Name = TEXT("cesium.Splat.ColorScale");
					Scale.Value = FString::SanitizeFloat(Config.SplatColorScale);
					PostScope->CVarOverrides.Add(Scale);
				}
				PostScope->BeginScope();
			}
			else { PostScope->EndScope(); }
		}
		OnShowingChanged.Broadcast(bNowShowing);
	}
}

void AGTSplatTargetActor::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	UWorld* World = GetWorld();
	if (!bConfigured || bFailedToken || bFailedLoad || !World) { return; }
	APlayerController* PC = World->GetFirstPlayerController();
	if (!PC || !PC->PlayerCameraManager) { return; }
	const double DistM = FVector::Dist(PC->PlayerCameraManager->GetCameraLocation(), GroundWorld) / 100.0;

	if (DistM > Config.ActivateDistanceM)
	{
		// Out of range: free everything (only when it was loaded).
		LoadStallSeconds = 0.0f;
		LoadWaitSeconds = 0.0f;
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
			RemoveTerrainHole();
			UE_LOG(LogGTSplat, Warning, TEXT("GTSPLAT target: no splat ion token (set GT_SPLAT_ION_TOKEN or the token file); target not shown."));
			return;
		}
	}
	ACesiumGeoreference* Georeference = ACesiumGeoreference::GetDefaultGeoreference(this);
	if (!Georeference) { return; }

	int32 Desired = ChooseLod(DistM, Config.SwitchDistancesM, Config.HysteresisM, ShownLod >= 0 ? ShownLod : -1);
	const int32 Count = Tilesets.Num();
	if (Config.FinestWithinM > 0.0 && DistM < Config.FinestWithinM && Count > 0) { Desired = Count - 1; }   // close up (Acquire, Scan, Debrief): always the finest LOD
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

	// [Gemini GEM-LOOK] Gate LOD swap on SplatsRendered > 0 in addition to GetLoadProgress() >= 100% so empty/failed LOD2/3 tilesets never replace a visible scan.
	ACesium3DTileset* DesiredTileset = Tilesets.IsValidIndex(Desired) ? Tilesets[Desired].Get() : nullptr;
	const FGTSplatFrameStats DesiredStats = IsValid(DesiredTileset) ? UGTSplatLibrary::SampleSplatStats(DesiredTileset) : FGTSplatFrameStats();
	const bool bDesiredReady = IsValid(DesiredTileset) && Placed.IsValidIndex(Desired) && Placed[Desired]
		&& DesiredTileset->GetLoadProgress() >= 100.0f
		&& DesiredStats.SplatsRendered > 0;
	if (bDesiredReady && Desired != ShownLod)
	{
		if (Tilesets.IsValidIndex(ShownLod) && IsValid(Tilesets[ShownLod])) { Tilesets[ShownLod]->SetActorHiddenInGame(true); }
		DesiredTileset->SetActorHiddenInGame(false);
		SetShownLod(Desired);
		UE_LOG(LogGTSplat, Display, TEXT("GTSPLAT target: showing LOD%d at %.0f m (%lld splats)"), ShownLod, DistM, DesiredStats.SplatsRendered);
	}

	// [Gemini GEM-LOOK] Splat load failure / timeout fallback: if no LOD ever loads while in range, cleanly remove the early terrain hole so terrain is restored under the placeholder compound.
	if (ShownLod >= 0 || DesiredStats.TilesLoaded > 0)
	{
		LoadStallSeconds = 0.0f;
		LoadWaitSeconds = 0.0f;
	}
	else if (IsValid(DesiredTileset))
	{
		LoadWaitSeconds += DeltaSeconds;
		const bool bIdleEmpty = DesiredStats.bValid && DesiredTileset->GetLoadProgress() >= 100.0f
			&& DesiredStats.WorkerLoadQueue == 0 && DesiredStats.MainLoadQueue == 0;
		LoadStallSeconds = bIdleEmpty ? (LoadStallSeconds + DeltaSeconds) : 0.0f;
		const float TimeoutS = GTCVarSplatLoadTimeoutSeconds.GetValueOnGameThread();
		if (TimeoutS > 0.0f && (LoadStallSeconds >= TimeoutS || LoadWaitSeconds >= FMath::Max(TimeoutS * 2.0f, 30.0f)))
		{
			bFailedLoad = true;
			UE_LOG(LogGTSplat, Warning, TEXT("GTSPLAT target: LOD%d failed/timed out with 0 tiles loaded (stall=%.1fs wait=%.1fs); removing terrain hole and keeping placeholder compound."),
				Desired, LoadStallSeconds, LoadWaitSeconds);
			for (int32 i = 0; i < Tilesets.Num(); ++i) { DestroyLod(i); }
			SetShownLod(-1);
			RemoveTerrainHole();
			return;
		}
	}

	// Only once a scan is on screen (2026-11-18): the hole is a raster overlay on the terrain, and adding it reloads the whole terrain tileset. Made at 1000 m
	// during the Drop it turned the final approach into a flat wash, and when the scan never loads (ion 401) the hole would be empty ground for nothing.
	if (!bHoleDone && ShownLod >= 0) { CreateTerrainHole(); }
}

bool AGTSplatTargetActor::CreateTerrainHole()
{
	if (bHoleDone) { return true; }
	if (Config.TerrainHoleRadiusM <= 0.0 || Config.bSceneTarget || bFailedToken || bFailedLoad || Token.IsEmpty()) { bHoleDone = true; return true; }
	UWorld* World = GetWorld();
	ACesiumGeoreference* Georeference = ACesiumGeoreference::GetDefaultGeoreference(this);
	ACesium3DTileset* Terrain = nullptr;
	if (World)
	{
		for (TActorIterator<ACesium3DTileset> It(World); It; ++It)
		{
			if (It->GetIonAssetID() == CesiumWorldTerrainAssetId && !It->Tags.Contains(FName(TEXT("gt:brief-holo"))) && !It->Tags.Contains(FName(TEXT("gt:scenery")))) { Terrain = *It; break; }
		}
	}
	if (!Terrain || !Georeference) { return false; } // Cesium World Terrain only; never Google tiles. Not marked done: the caller may try again later.
	bHoleDone = true;
	const FVector Llh = Georeference->TransformUnrealPositionToLongitudeLatitudeHeight(GroundWorld);
	const double MetersPerDegLat = 111320.0;
	const double MetersPerDegLon = 111320.0 * FMath::Max(0.01, FMath::Cos(FMath::DegreesToRadians(Llh.Y)));
	// WINDOWS-FIX 2026-11-29: 24 sides, not 8. An octagon's straight edges (inscribed radius 0.92 R) showed as hard straight cuts around the scan; this one is within 2 % of a circle.
	constexpr int32 HoleSides = 24;
	TArray<FVector> Points;
	for (int32 i = 0; i < HoleSides; ++i)
	{
		const double A = FMath::DegreesToRadians(0.5 * 360.0 / HoleSides + 360.0 / HoleSides * i);
		Points.Add(FVector(Llh.X + Config.TerrainHoleRadiusM * FMath::Sin(A) / MetersPerDegLon,
			Llh.Y + Config.TerrainHoleRadiusM * FMath::Cos(A) / MetersPerDegLat, Llh.Z));
	}
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	HolePolygon = World->SpawnActor<ACesiumCartographicPolygon>(ACesiumCartographicPolygon::StaticClass(), GroundWorld, FRotator::ZeroRotator, Params);
	if (!HolePolygon) { return true; }
	HolePolygon->SetPolygonPoints(ECesiumCoordinateReferenceSystem::LongitudeLatitudeHeight, Points);
	// Holes left by earlier missions' targets (their polygon actors are gone, the overlay components stay on the shared terrain) are removed first: the hole is now cut at every mission
	// load, and the terrain material only has room for a few overlay layers. The new one gets a unique name so it never clashes with an object still waiting for garbage collection.
	{
		TArray<UCesiumPolygonRasterOverlay*> Stale;
		Terrain->GetComponents<UCesiumPolygonRasterOverlay>(Stale);
		for (UCesiumPolygonRasterOverlay* Old : Stale)
		{
			if (Old && Old->GetName().StartsWith(TEXT("GTSplatTarget_TerrainHole")))
			{
				Old->RemoveFromTileset();
				Old->DestroyComponent();
			}
		}
	}
	UCesiumPolygonRasterOverlay* Clip = NewObject<UCesiumPolygonRasterOverlay>(Terrain, MakeUniqueObjectName(Terrain, UCesiumPolygonRasterOverlay::StaticClass(), TEXT("GTSplatTarget_TerrainHole")));
	Clip->Polygons.Add(TSoftObjectPtr<ACesiumCartographicPolygon>(HolePolygon.Get()));
	Clip->InvertSelection = false;
	Clip->ExcludeSelectedTiles = true;
	Terrain->AddInstanceComponent(Clip);
	Clip->RegisterComponent();
	Clip->Refresh();
	HoleOverlay = Clip;
	UE_LOG(LogGTSplat, Display, TEXT("GTSPLAT target: terrain hole radius %.1f m (Cesium World Terrain only)"), Config.TerrainHoleRadiusM);
	return true;
}

void AGTSplatTargetActor::RemoveTerrainHole()
{
	if (UCesiumPolygonRasterOverlay* Overlay = HoleOverlay.Get())
	{
		Overlay->RemoveFromTileset();
		Overlay->DestroyComponent();
	}
	HoleOverlay.Reset();
	if (IsValid(HolePolygon)) { HolePolygon->Destroy(); }
	HolePolygon = nullptr;
	bHoleDone = false;
}

void AGTSplatTargetActor::EndPlay(const EEndPlayReason::Type Reason)
{
	SetShownLod(-1); // the placeholder boxes come back if the scan goes away while the compound stays
	if (PostScope) { PostScope->EndScope(); }
	for (int32 i = 0; i < Tilesets.Num(); ++i) { DestroyLod(i); }
	RemoveTerrainHole();
	Super::EndPlay(Reason);
}
