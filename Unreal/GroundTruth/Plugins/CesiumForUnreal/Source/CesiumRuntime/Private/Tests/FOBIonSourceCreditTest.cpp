#if WITH_DEV_AUTOMATION_TESTS

#include "CesiumRuntime.h"
#include "FOBIonSourceCredit.h"
#include "Misc/AutomationTest.h"

#include <CesiumGeometry/Rectangle.h>
#include <CesiumGeospatial/GeographicProjection.h>
#include <CesiumRasterOverlays/CreateRasterOverlayTileProviderParameters.h>
#include <CesiumRasterOverlays/IonRasterOverlay.h>
#include <CesiumUtility/CreditReferencer.h>

namespace {
class FTestCreditProvider final
    : public CesiumRasterOverlays::RasterOverlayTileProvider {
public:
  FTestCreditProvider(
      const CesiumUtility::IntrusivePointer<
          const CesiumRasterOverlays::RasterOverlay>& creator,
      const CesiumRasterOverlays::CreateRasterOverlayTileProviderParameters&
          parameters)
      : RasterOverlayTileProvider(
            creator,
            parameters,
            CesiumGeospatial::GeographicProjection(),
            CesiumGeometry::Rectangle(-1.0, -1.0, 1.0, 1.0)) {}

  virtual CesiumAsync::Future<CesiumRasterOverlays::LoadedRasterOverlayImage>
  loadTileImage(const CesiumRasterOverlays::RasterOverlayTile&) override {
    return getAsyncSystem().createResolvedFuture(
        CesiumRasterOverlays::LoadedRasterOverlayImage{});
  }
};
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FFOBIonSourceCreditTest,
    "Cesium.FOBOffline.IonSourceCredit",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FFOBIonSourceCreditTest::RunTest(const FString& Parameters) {
  const auto system = std::make_shared<CesiumUtility::CreditSystem>();
  const CesiumUtility::IntrusivePointer<const CesiumRasterOverlays::RasterOverlay>
      overlay = new CesiumRasterOverlays::IonRasterOverlay("test", 1, "");
  CesiumRasterOverlays::RasterOverlayExternals externals{
      nullptr, nullptr, getAsyncSystem(), system};
  CesiumRasterOverlays::CreateRasterOverlayTileProviderParameters parameters{
      externals};
  CesiumUtility::IntrusivePointer<FTestCreditProvider> provider =
      new FTestCreditProvider(overlay, parameters);

  const auto nativeCredit = system->createCredit(
      provider->getCreditSource(), "Native ion credit", false);
  provider->getCredits().push_back(nativeCredit);
  TestTrue(
      TEXT("An empty additional credit is a no-op"),
      FOBIonSourceCredit::Add(*provider, "", true));
  TestEqual(
      TEXT("The existing credit remains the only credit"),
      static_cast<int32>(provider->getCredits().size()),
      1);
  TestTrue(
      TEXT("A source credit can be added"),
      FOBIonSourceCredit::Add(*provider, "Regional source credit", true));
  TestEqual(
      TEXT("The native credit is preserved alongside the source credit"),
      static_cast<int32>(provider->getCredits().size()),
      2);
  if (provider->getCredits().size() != 2) {
    return false;
  }

  const auto sourceCredit = provider->getCredits()[1];
  TestTrue(TEXT("The native credit is unchanged"), provider->getCredits()[0] == nativeCredit);
  TestTrue(
      TEXT("The source credit belongs to the provider"),
      system->getCreditSource(sourceCredit) == &provider->getCreditSource());
  TestTrue(
      TEXT("The source credit is visible on screen"),
      system->shouldBeShownOnScreen(sourceCredit));
  TestTrue(
      TEXT("The source credit has the expected text"),
      system->getHtml(sourceCredit) == "Regional source credit");

  CesiumUtility::CreditReferencer references(system);
  provider->addCredits(references);
  TestEqual(
      TEXT("Both credits are active while the provider is referenced"),
      static_cast<int32>(system->getSnapshot().currentCredits.size()),
      2);
  references.releaseAllReferences();
  const auto& removed = system->getSnapshot();
  TestEqual(TEXT("No provider credits remain active"), static_cast<int32>(removed.currentCredits.size()), 0);
  TestEqual(TEXT("Both provider credits were removed"), static_cast<int32>(removed.removedCredits.size()), 2);

  provider->addCredits(references);
  TestEqual(TEXT("Credits can be restored"), static_cast<int32>(system->getSnapshot().currentCredits.size()), 2);
  provider.reset();
  const auto& destroyed = system->getSnapshot();
  TestEqual(TEXT("Destroyed provider has no active credits"), static_cast<int32>(destroyed.currentCredits.size()), 0);
  TestEqual(TEXT("Destroyed provider removes both credits"), static_cast<int32>(destroyed.removedCredits.size()), 2);
  references.releaseAllReferences();

  externals.pCreditSystem = nullptr;
  CesiumRasterOverlays::CreateRasterOverlayTileProviderParameters missingSystem{
      externals};
  CesiumUtility::IntrusivePointer<FTestCreditProvider> withoutSystem =
      new FTestCreditProvider(overlay, missingSystem);
  TestTrue(
      TEXT("An empty credit does not require a credit system"),
      FOBIonSourceCredit::Add(*withoutSystem, "", true));
  TestFalse(
      TEXT("A source credit requires a credit system"),
      FOBIonSourceCredit::Add(*withoutSystem, "Regional source credit", true));

  using Provider = CesiumUtility::IntrusivePointer<
      CesiumRasterOverlays::RasterOverlayTileProvider>;
  using Result = CesiumRasterOverlays::RasterOverlay::CreateTileProviderResult;
  CesiumUtility::IntrusivePointer<FTestCreditProvider> validProvider =
      new FTestCreditProvider(overlay, parameters);
  const auto withCredit = FOBIonSourceCredit::Apply(
      Result(Provider(validProvider)), "Regional source credit", true);
  TestTrue(
      TEXT("A credited provider remains available"),
      static_cast<bool>(withCredit));
  TestEqual(
      TEXT("The provider receives its source credit"),
      static_cast<int32>(validProvider->getCredits().size()),
      1);
  const auto noCredit = FOBIonSourceCredit::Apply(
      Result(Provider(withoutSystem)), "", true);
  TestTrue(
      TEXT("No configured credit preserves a successful provider"),
      static_cast<bool>(noCredit));
  const auto missingCredit = FOBIonSourceCredit::Apply(
      Result(Provider(withoutSystem)), "Regional source credit", true);
  TestFalse(
      TEXT("A missing credit system fails provider creation"),
      static_cast<bool>(missingCredit));
  if (!missingCredit) {
    TestTrue(
        TEXT("A missing credit system reports a tile-provider failure"),
        missingCredit.error().type ==
            CesiumRasterOverlays::RasterOverlayLoadType::TileProvider);
  }
  const auto missingProvider = FOBIonSourceCredit::Apply(
      Result(Provider()), "Regional source credit", true);
  TestFalse(
      TEXT("A null provider is reported as a failure"),
      static_cast<bool>(missingProvider));

  CesiumRasterOverlays::RasterOverlayLoadFailureDetails nativeFailure;
  nativeFailure.type = CesiumRasterOverlays::RasterOverlayLoadType::CesiumIon;
  nativeFailure.message = "Original ion failure";
  const auto propagated = FOBIonSourceCredit::Apply(
      Result(nonstd::make_unexpected(nativeFailure)),
      "Regional source credit",
      true);
  TestFalse(
      TEXT("The original provider failure propagates"),
      static_cast<bool>(propagated));
  if (!propagated) {
    TestTrue(
        TEXT("The original failure details are unchanged"),
        propagated.error().type == nativeFailure.type &&
            propagated.error().message == nativeFailure.message);
  }
  return true;
}

#endif
