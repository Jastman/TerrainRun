#pragma once

#include "CoreMinimal.h"

namespace FOBCesiumRasterTileObservation {
inline constexpr const char* HeaderName = "X-FOB-Raster-Observer";
}

struct CESIUMRUNTIME_API FFOBCesiumRasterTileResult {
  FString ObservationId;
  FString Url;
  int32 HttpStatusCode = 0;
  double StartedAt = 0.0;
};

DECLARE_MULTICAST_DELEGATE_OneParam(
    FFOBCesiumRasterTileCompleted,
    const FFOBCesiumRasterTileResult&);

CESIUMRUNTIME_API extern FFOBCesiumRasterTileCompleted
    OnFOBCesiumRasterTileCompleted;
