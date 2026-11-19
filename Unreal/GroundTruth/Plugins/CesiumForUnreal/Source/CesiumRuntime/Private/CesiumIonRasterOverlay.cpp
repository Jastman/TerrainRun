// Copyright 2020-2026 CesiumGS, Inc. and Contributors

#include "CesiumIonRasterOverlay.h"
#include "Cesium3DTilesSelection/Tileset.h"
#include "CesiumActors.h"
#include "CesiumCustomVersion.h"
#include "CesiumIonServer.h"
#include "CesiumRasterOverlays/IonRasterOverlay.h"
#include "CesiumRuntime.h"
#include "CesiumRuntimeSettings.h"
#include "FOBIonSourceCredit.h"

#if WITH_EDITOR
#include "FileHelpers.h"
#endif

namespace {
class FIonRasterOverlayWithSourceCredit final
    : public CesiumRasterOverlays::IonRasterOverlay {
public:
  FIonRasterOverlayWithSourceCredit(
      const std::string& name,
      int64_t assetId,
      const std::string& token,
      const CesiumRasterOverlays::RasterOverlayOptions& options,
      const std::string& apiUrl,
      std::string credit)
      : IonRasterOverlay(name, assetId, token, options, apiUrl),
        Credit(std::move(credit)) {}

  virtual CesiumAsync::Future<CreateTileProviderResult> createTileProvider(
      const CesiumRasterOverlays::CreateRasterOverlayTileProviderParameters&
          parameters) const override {
    auto future = IonRasterOverlay::createTileProvider(parameters);
    if (Credit.empty()) {
      return future;
    }

    return std::move(future).thenInMainThread(
        [credit = Credit,
         showOnScreen = this->getOptions().showCreditsOnScreen,
         name = this->getName()](CreateTileProviderResult&& result) {
          const bool hadProvider = static_cast<bool>(result);
          auto credited = FOBIonSourceCredit::Apply(
              std::move(result), credit, showOnScreen);
          if (hadProvider && !credited) {
            UE_LOG(
                LogCesium,
                Error,
                TEXT("Cannot add the source credit for ion raster overlay '%s'."),
                UTF8_TO_TCHAR(name.c_str()));
          }
          return credited;
        });
  }

private:
  std::string Credit;
};
} // namespace

void UCesiumIonRasterOverlay::TroubleshootToken() {
  OnCesiumRasterOverlayIonTroubleshooting.Broadcast(this);
}

std::unique_ptr<CesiumRasterOverlays::RasterOverlay>
UCesiumIonRasterOverlay::CreateOverlay(
    const CesiumRasterOverlays::RasterOverlayOptions& options) {
  if (this->IonAssetID <= 0) {
    // Don't create an overlay for an invalid asset ID.
    return nullptr;
  }

  // Make sure we have a valid Cesium ion server.
  if (!IsValid(this->CesiumIonServer)) {
    this->CesiumIonServer = UCesiumIonServer::GetServerForNewObjects();
  }

  FString token = this->IonAccessToken.IsEmpty()
                      ? this->CesiumIonServer->GetEffectiveIonAccessToken()
                      : this->IonAccessToken;

#if WITH_EDITOR
  this->CesiumIonServer->ResolveApiUrl();
#endif

  // Make sure the URL ends with a slash
  std::string apiUrl = TCHAR_TO_UTF8(*this->CesiumIonServer->ApiUrl);
  if (apiUrl.empty())
    return nullptr;

  if (*apiUrl.rbegin() != '/')
    apiUrl += '/';

  auto pOverlay = std::make_unique<FIonRasterOverlayWithSourceCredit>(
      TCHAR_TO_UTF8(*this->MaterialLayerKey),
      this->IonAssetID,
      TCHAR_TO_UTF8(*token),
      options,
      apiUrl,
      TCHAR_TO_UTF8(*this->AdditionalCredit));

  if (!this->AssetOptions.IsEmpty()) {
    pOverlay->setAssetOptions(TCHAR_TO_UTF8(*this->AssetOptions));
  }

  return pOverlay;
}

void UCesiumIonRasterOverlay::PostLoad() {
  Super::PostLoad();

  if (CesiumActors::shouldValidateFlags(this))
    CesiumActors::validateActorComponentFlags(this);

#if WITH_EDITOR
  const int32 CesiumVersion =
      this->GetLinkerCustomVersion(FCesiumCustomVersion::GUID);

  PRAGMA_DISABLE_DEPRECATION_WARNINGS
  if (CesiumVersion < FCesiumCustomVersion::CesiumIonServer) {
    this->CesiumIonServer = UCesiumIonServer::GetBackwardCompatibleServer(
        this->IonAssetEndpointUrl_DEPRECATED);
  }
  PRAGMA_ENABLE_DEPRECATION_WARNINGS
#endif
}
