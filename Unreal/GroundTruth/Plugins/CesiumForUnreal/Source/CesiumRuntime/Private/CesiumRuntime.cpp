// Copyright 2020-2026 CesiumGS, Inc. and Contributors

#include "CesiumRuntime.h"
#include "CesiumRuntimeSettings.h"
#include "FOBAssetAccessorFactory.h"
#include "FOBObservedAssetAccessor.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HttpModule.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "ShaderCore.h"
#include "SpdlogUnrealLoggerSink.h"
#include "UnrealAssetAccessor.h"
#include "UnrealTaskProcessor.h"

#include <Cesium3DTilesContent/registerAllTileContentTypes.h>
#include <CesiumAsync/AsyncSystem.h>
#include <CesiumAsync/IAssetAccessor.h>
#include <CesiumAsync/SqliteCache.h>
#include <CesiumUtility/Tracing.h>
#include <Modules/ModuleManager.h>
#include <spdlog/spdlog.h>

#if CESIUM_TRACING_ENABLED
#include <chrono>
#endif

#define LOCTEXT_NAMESPACE "FCesiumRuntimeModule"

DEFINE_LOG_CATEGORY(LogCesium);

void FCesiumRuntimeModule::StartupModule() {
  Cesium3DTilesContent::registerAllTileContentTypes();

  std::shared_ptr<spdlog::logger> pLogger = spdlog::default_logger();
  pLogger->sinks() = {std::make_shared<SpdlogUnrealLoggerSink>()};

  FModuleManager::Get().LoadModuleChecked(TEXT("HTTP"));

  CESIUM_TRACE_INIT(
      "cesium-trace-" +
      std::to_string(std::chrono::time_point_cast<std::chrono::microseconds>(
                         std::chrono::steady_clock::now())
                         .time_since_epoch()
                         .count()) +
      ".json");

  FString PluginShaderDir = FPaths::Combine(
      IPluginManager::Get().FindPlugin(TEXT("CesiumForUnreal"))->GetBaseDir(),
      TEXT("Shaders"));
  AddShaderSourceDirectoryMapping(
      TEXT("/Plugin/CesiumForUnreal"),
      PluginShaderDir);
}

void FCesiumRuntimeModule::ShutdownModule() { CESIUM_TRACE_SHUTDOWN(); }

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FCesiumRuntimeModule, CesiumRuntime)

FCesium3DTilesetIonTroubleshooting OnCesium3DTilesetIonTroubleshooting{};
FCesiumRasterOverlayIonTroubleshooting
    OnCesiumRasterOverlayIonTroubleshooting{};
FCesiumFeaturesMetadataAddProperties OnCesiumFeaturesMetadataAddProperties{};
FCesiumVoxelMetadataBuildShader OnCesiumVoxelMetadataBuildShader{};

CesiumAsync::AsyncSystem& getAsyncSystem() noexcept {
  static CesiumAsync::AsyncSystem asyncSystem(
      std::make_shared<UnrealTaskProcessor>());
  return asyncSystem;
}

namespace {

std::string getCacheDatabaseName() {
#if PLATFORM_ANDROID
  FString BaseDirectory = FPaths::ProjectPersistentDownloadDir();
#elif PLATFORM_IOS
  FString BaseDirectory =
      FPaths::Combine(*FPaths::ProjectSavedDir(), TEXT("Cesium"));
  if (!IFileManager::Get().DirectoryExists(*BaseDirectory)) {
    IFileManager::Get().MakeDirectory(*BaseDirectory, true);
  }
#elif PLATFORM_WINDOWS
  // [Gemini GEM-OPS] Keep SQLite cache in %LOCALAPPDATA%\TerrainRun so OneDrive-synced repos avoid SQLite lock storms.
  FString LocalAppData =
      FPlatformMisc::GetEnvironmentVariable(TEXT("LOCALAPPDATA"));
  LocalAppData.TrimStartAndEndInline();
  FString BaseDirectory;
  if (!LocalAppData.IsEmpty()) {
    BaseDirectory = FPaths::Combine(*LocalAppData, TEXT("TerrainRun"));
    if (!IFileManager::Get().DirectoryExists(*BaseDirectory)) {
      IFileManager::Get().MakeDirectory(*BaseDirectory, true);
    }
  } else {
    BaseDirectory = FPaths::ProjectUserDir();
  }
#else
  FString BaseDirectory = FPaths::ProjectUserDir();
#endif

  FString CesiumDBFile =
      FPaths::Combine(*BaseDirectory, TEXT("cesium-request-cache.sqlite"));
  FString PlatformAbsolutePath =
      IFileManager::Get().ConvertToAbsolutePathForExternalAppForWrite(
          *CesiumDBFile);

  UE_LOG(
      LogCesium,
      Display,
      TEXT("Caching Cesium requests in %s"),
      *PlatformAbsolutePath);

  return TCHAR_TO_UTF8(*PlatformAbsolutePath);
}

} // namespace

std::shared_ptr<CesiumAsync::ICacheDatabase>& getCacheDatabase() {
  static int MaxCacheItems =
      GetDefault<UCesiumRuntimeSettings>()->MaxCacheItems;

  static std::shared_ptr<CesiumAsync::ICacheDatabase> pCacheDatabase =
      std::make_shared<CesiumAsync::SqliteCache>(
          spdlog::default_logger(),
          getCacheDatabaseName(),
          MaxCacheItems);

  return pCacheDatabase;
}

const std::shared_ptr<CesiumAsync::IAssetAccessor>& getAssetAccessor() {
  static std::shared_ptr<CesiumAsync::IAssetAccessor> pAssetAccessor = []() {
    const bool DisableRequestCache =
        FParse::Param(FCommandLine::Get(), TEXT("FOBDisableRequestCache"));
    if (DisableRequestCache) {
      UE_LOG(
          LogCesium,
          Warning,
          TEXT("Cesium request caching is disabled for this process; "
               "network usage may increase."));
    }
    return std::make_shared<FOBObservedAssetAccessor>(
        FOBAssetAccessorFactory::create(
            DisableRequestCache,
            std::make_shared<UnrealAssetAccessor>(),
            spdlog::default_logger(),
            GetDefault<UCesiumRuntimeSettings>()->RequestsPerCachePrune,
            []() { return getCacheDatabase(); }));
  }();
  return pAssetAccessor;
}
