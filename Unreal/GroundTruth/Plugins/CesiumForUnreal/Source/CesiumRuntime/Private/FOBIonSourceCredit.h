#pragma once

#include <CesiumRasterOverlays/RasterOverlay.h>
#include <CesiumRasterOverlays/RasterOverlayTileProvider.h>
#include <CesiumUtility/CreditSystem.h>

#include <string>
#include <utility>

namespace FOBIonSourceCredit {
inline bool Add(
    CesiumRasterOverlays::RasterOverlayTileProvider& provider,
    const std::string& html,
    bool showOnScreen) {
  if (html.empty()) {
    return true;
  }

  const auto& creditSystem = provider.getCreditSystem();
  const auto& source = provider.getCreditSource();
  if (!creditSystem || source.getCreditSystem() != creditSystem.get()) {
    return false;
  }

  provider.getCredits().push_back(
      creditSystem->createCredit(source, html, showOnScreen));
  return true;
}

inline CesiumRasterOverlays::RasterOverlay::CreateTileProviderResult Apply(
    CesiumRasterOverlays::RasterOverlay::CreateTileProviderResult result,
    const std::string& html,
    bool showOnScreen) {
  if (!result || html.empty()) {
    return result;
  }
  if (result.value() && Add(*result.value(), html, showOnScreen)) {
    return result;
  }

  CesiumRasterOverlays::RasterOverlayLoadFailureDetails failure;
  failure.type = CesiumRasterOverlays::RasterOverlayLoadType::TileProvider;
  failure.message = "Cannot register the required source credit.";
  return nonstd::make_unexpected(std::move(failure));
}
} // namespace FOBIonSourceCredit
