// Copyright 2020-2026 CesiumGS, Inc. and Contributors

#pragma once

#include "CoreMinimal.h"

namespace CesiumLogSanitizer {

/** Redact access-token query values, bearer values, and JWT-shaped strings. */
CESIUMRUNTIME_API FString RedactCredentials(const FString& text);

} // namespace CesiumLogSanitizer
