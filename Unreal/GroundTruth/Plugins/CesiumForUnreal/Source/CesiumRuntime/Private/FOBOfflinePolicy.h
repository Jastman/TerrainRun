#pragma once

#include "Cesium3DTileset.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

namespace FOBOfflinePolicy {

inline bool IsEnabled() {
  return FParse::Param(FCommandLine::Get(), TEXT("FOBForceOffline"));
}

inline bool SkipTileset(
    bool forcedOffline,
    ETilesetSource source,
    const FString& url) {
  // Match UnrealAssetAccessor's case-sensitive local-file URI prefix.
  return forcedOffline &&
         (source == ETilesetSource::FromCesiumIon ||
          (source == ETilesetSource::FromUrl &&
           !url.StartsWith(TEXT("file:///"), ESearchCase::CaseSensitive)));
}

inline bool SkipOverlay(bool forcedOffline, bool polygonOverlay) {
  return forcedOffline && !polygonOverlay;
}

} // namespace FOBOfflinePolicy
