#if WITH_DEV_AUTOMATION_TESTS

#include "Cesium3DTileset.h"
#include "CesiumIonRasterOverlay.h"
#include "CesiumPolygonRasterOverlay.h"
#include "Engine/World.h"
#include "FOBOfflinePolicy.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"

THIRD_PARTY_INCLUDES_START
#include "Cesium3DTilesSelection/RasterOverlayCollection.h"
#include "Cesium3DTilesSelection/Tileset.h"
THIRD_PARTY_INCLUDES_END

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FFOBOfflinePolicyTest,
    "Cesium.FOBOffline.Policy",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FFOBOfflinePolicyTest::RunTest(const FString& Parameters) {
  const FString remote(TEXT("https://example.invalid/tileset.json"));
  const FString local(TEXT("file:///tmp/tileset.json"));
  TestFalse(
      TEXT("Online ion tilesets remain enabled"),
      FOBOfflinePolicy::SkipTileset(false, ETilesetSource::FromCesiumIon, remote));
  TestFalse(
      TEXT("Online URL tilesets remain enabled"),
      FOBOfflinePolicy::SkipTileset(false, ETilesetSource::FromUrl, remote));
  TestTrue(
      TEXT("Forced offline skips ion tilesets"),
      FOBOfflinePolicy::SkipTileset(true, ETilesetSource::FromCesiumIon, local));
  TestTrue(
      TEXT("Forced offline skips remote URL tilesets"),
      FOBOfflinePolicy::SkipTileset(true, ETilesetSource::FromUrl, remote));
  TestTrue(
      TEXT("Forced offline skips empty URL tilesets"),
      FOBOfflinePolicy::SkipTileset(true, ETilesetSource::FromUrl, FString()));
  TestFalse(
      TEXT("Forced offline permits local file tilesets"),
      FOBOfflinePolicy::SkipTileset(true, ETilesetSource::FromUrl, local));
  TestTrue(
      TEXT("Forced offline skips file URLs with a host"),
      FOBOfflinePolicy::SkipTileset(
          true,
          ETilesetSource::FromUrl,
          TEXT("file://example.invalid/tileset.json")));
  TestTrue(
      TEXT("Forced offline skips file URLs the accessor cannot recognize"),
      FOBOfflinePolicy::SkipTileset(
          true, ETilesetSource::FromUrl, TEXT("FILE:///tmp/tileset.json")));
  TestFalse(
      TEXT("Forced offline permits ellipsoid tilesets"),
      FOBOfflinePolicy::SkipTileset(true, ETilesetSource::FromEllipsoid, FString()));
  TestFalse(TEXT("Online overlays remain enabled"), FOBOfflinePolicy::SkipOverlay(false, false));
  TestTrue(TEXT("Forced offline skips raster providers"), FOBOfflinePolicy::SkipOverlay(true, false));
  TestFalse(TEXT("Forced offline permits polygon clipping"), FOBOfflinePolicy::SkipOverlay(true, true));
  return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FFOBOfflineStartupTest,
    "Cesium.FOBOffline.Startup",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FFOBOfflineStartupTest::RunTest(const FString& Parameters) {
  if (!FOBOfflinePolicy::IsEnabled()) {
    AddWarning(TEXT("SKIPPED: actor startup requires -FOBForceOffline."));
    return true;
  }

  const FName worldName = MakeUniqueObjectName(
      GetTransientPackage(), UWorld::StaticClass(), TEXT("FOBOfflineStartupWorld"));
  UWorld* world = UWorld::CreateWorld(
      EWorldType::Game, false, worldName, GetTransientPackage(), false);
  if (!TestNotNull(TEXT("Transient world"), world)) {
    return false;
  }
  world->GetWorldSettings()->bEnableWorldBoundsChecks = false;

  AddExpectedError(
      TEXT("No game viewport was found"),
      EAutomationExpectedMessageFlags::Contains,
      1);
  ACesium3DTileset* tileset = world->SpawnActor<ACesium3DTileset>();
  if (TestNotNull(TEXT("Tileset actor"), tileset)) {
    TestNull(TEXT("Ion tileset is not created during construction"), tileset->GetTileset());
    tileset->Tick(0.0f);
    TestNull(TEXT("Ion tileset is not created during tick"), tileset->GetTileset());

    struct FSampleState {
      bool invoked = false;
      TArray<FCesiumSampleHeightResult> results;
      TArray<FString> warnings;
    };
    const TSharedRef<FSampleState> sample = MakeShared<FSampleState>();
    tileset->SampleHeightMostDetailed(
        {FVector(1.0, 2.0, 3.0)},
        FCesiumSampleHeightMostDetailedCallback::CreateLambda(
            [sample](
                ACesium3DTileset*,
                const TArray<FCesiumSampleHeightResult>& results,
                const TArray<FString>& warnings) {
              sample->invoked = true;
              sample->results = results;
              sample->warnings = warnings;
            }));
    TestTrue(TEXT("Unavailable height sample reports a result"), sample->invoked);
    TestEqual(TEXT("Unavailable height sample preserves result count"), sample->results.Num(), 1);
    if (sample->results.Num() == 1) {
      TestFalse(TEXT("Unavailable height sample is unsuccessful"), sample->results[0].SampleSuccess);
    }
    TestTrue(TEXT("Unavailable height sample reports a warning"), !sample->warnings.IsEmpty());

    tileset->SetTilesetSource(ETilesetSource::FromUrl);
    tileset->SetUrl(TEXT("https://example.invalid/tileset.json"));
    tileset->Tick(0.0f);
    TestNull(TEXT("Remote URL tileset is not created"), tileset->GetTileset());

    tileset->SetTilesetSource(ETilesetSource::FromEllipsoid);
    tileset->Tick(0.0f);
    if (TestNotNull(TEXT("Local ellipsoid tileset is created"), tileset->GetTileset())) {
      UCesiumIonRasterOverlay* overlay = NewObject<UCesiumIonRasterOverlay>(tileset);
      overlay->IonAssetID = 2;
      tileset->AddInstanceComponent(overlay);
      overlay->RegisterComponent();
      overlay->AddToTileset();
      TestTrue(
          TEXT("Ion overlay is not attached to the local tileset"),
          tileset->GetTileset()->getOverlays().size() == 0);

      UCesiumPolygonRasterOverlay* polygon = NewObject<UCesiumPolygonRasterOverlay>(tileset);
      tileset->AddInstanceComponent(polygon);
      polygon->RegisterComponent();
      polygon->AddToTileset();
      TestTrue(
          TEXT("Local polygon clipping remains available"),
          tileset->GetTileset()->getOverlays().size() == 1);
    }
  }
  world->DestroyWorld(false);
  return true;
}

#endif
