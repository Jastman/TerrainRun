#if WITH_DEV_AUTOMATION_TESTS

#include "CesiumAsync/AsyncSystem.h"
#include "CesiumAsync/IAssetRequest.h"
#include "CesiumAsync/IAssetResponse.h"
#include "CesiumRuntime.h"
#include "FOBCesiumRasterTileObservation.h"
#include "FOBObservedAssetAccessor.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"

namespace {
class FTestResponse final : public CesiumAsync::IAssetResponse {
public:
  uint16_t Status = 503;
  uint16_t statusCode() const override { return Status; }
  std::string contentType() const override { return "text/plain"; }
  const CesiumAsync::HttpHeaders& headers() const override { return Headers; }
  std::span<const std::byte> data() const override { return {}; }

private:
  CesiumAsync::HttpHeaders Headers;
};

class FTestRequest final : public CesiumAsync::IAssetRequest {
public:
  FTestResponse Response;
  const std::string& method() const override { return Method; }
  const std::string& url() const override { return Url; }
  const CesiumAsync::HttpHeaders& headers() const override { return Headers; }
  const CesiumAsync::IAssetResponse* response() const override { return &Response; }

private:
  std::string Method = "GET";
  std::string Url = "https://example.invalid/tile";
  CesiumAsync::HttpHeaders Headers;
};

class FTestAccessor final : public CesiumAsync::IAssetAccessor {
public:
  std::vector<THeader> Headers;
  std::string Verb;
  std::vector<std::byte> Payload;
  std::shared_ptr<CesiumAsync::IAssetRequest> Result = std::make_shared<FTestRequest>();
  bool bReject = false;
  int Ticks = 0;

  CesiumAsync::Future<std::shared_ptr<CesiumAsync::IAssetRequest>> get(
      const CesiumAsync::AsyncSystem& asyncSystem,
      const std::string&,
      const std::vector<THeader>& headers) override {
    Headers = headers;
    return asyncSystem.createFuture<std::shared_ptr<CesiumAsync::IAssetRequest>>(
        [this](const auto& promise) {
          if (bReject) {
            promise.reject(std::runtime_error("expected transport error"));
          } else {
            promise.resolve(Result);
          }
        });
  }

  CesiumAsync::Future<std::shared_ptr<CesiumAsync::IAssetRequest>> request(
      const CesiumAsync::AsyncSystem& asyncSystem,
      const std::string& verb,
      const std::string& url,
      const std::vector<THeader>& headers,
      const std::span<const std::byte>& payload) override {
    Verb = verb;
    Payload.assign(payload.begin(), payload.end());
    return get(asyncSystem, url, headers);
  }

  void tick() noexcept override { ++Ticks; }
};

struct FObservedEvents {
  FString Id;
  TArray<FFOBCesiumRasterTileResult> Results;
  FDelegateHandle Handle;
  double Started = FPlatformTime::Seconds();
  bool bAllOnGameThread = true;
};

class FCheckObservedEvents final : public IAutomationLatentCommand {
public:
  FCheckObservedEvents(TSharedRef<FObservedEvents> events, FAutomationTestBase* test)
      : Events(std::move(events)), Test(test) {}

  bool Update() override {
    const double elapsed = FPlatformTime::Seconds() - Events->Started;
    if (elapsed < 0.25 || (Events->Results.Num() < 2 && elapsed < 5.0)) {
      return false;
    }
    OnFOBCesiumRasterTileCompleted.Remove(Events->Handle);
    Test->TestEqual(TEXT("Only observed failing GETs are reported"), Events->Results.Num(), 2);
    Test->TestTrue(TEXT("Observations are delivered on the game thread"), Events->bAllOnGameThread);
    if (Events->Results.Num() == 2) {
      bool bSawHttpFailure = false;
      bool bSawTransportFailure = false;
      for (const FFOBCesiumRasterTileResult& result : Events->Results) {
        bSawHttpFailure |= result.HttpStatusCode == 503;
        bSawTransportFailure |= result.HttpStatusCode == 0;
      }
      Test->TestTrue(TEXT("An HTTP failure retains its status"), bSawHttpFailure);
      Test->TestTrue(TEXT("A transport rejection is reported as unavailable"), bSawTransportFailure);
    }
    return true;
  }

private:
  TSharedRef<FObservedEvents> Events;
  FAutomationTestBase* Test;
};
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FFOBObservedAssetAccessorTest,
    "Cesium.FOBOffline.ObservedAssetAccessor",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FFOBObservedAssetAccessorTest::RunTest(const FString& Parameters) {
  const auto source = std::make_shared<FTestAccessor>();
  FOBObservedAssetAccessor accessor(source);
  const TSharedRef<FObservedEvents> events = MakeShared<FObservedEvents>();
  events->Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
  events->Handle = OnFOBCesiumRasterTileCompleted.AddLambda(
      [events](const FFOBCesiumRasterTileResult& result) {
        if (result.ObservationId == events->Id) {
          events->bAllOnGameThread &= IsInGameThread();
          events->Results.Add(result);
        }
      });
  const std::vector<CesiumAsync::IAssetAccessor::THeader> headers = {
      {"Accept", "image/jpeg"},
      {"x-fob-raster-observer", TCHAR_TO_UTF8(*events->Id)},
      {"X-Example", "value"}};

  const auto result = accessor.get(getAsyncSystem(), "https://example.invalid/tile", headers).wait();
  TestTrue(TEXT("The original response is preserved"), result == source->Result);
  TestEqual(TEXT("Only the internal marker is removed"), static_cast<int32>(source->Headers.size()), 2);
  if (source->Headers.size() == 2) {
    TestTrue(TEXT("The request headers retain their order and values"),
        source->Headers[0] == headers[0] && source->Headers[1] == headers[2]);
  }
  const std::vector<CesiumAsync::IAssetAccessor::THeader> ordinary = {{"Accept", "image/png"}};
  accessor.get(getAsyncSystem(), "https://example.invalid/ordinary", ordinary).wait();
  TestTrue(TEXT("Unobserved requests retain all headers"), source->Headers == ordinary);

  static_cast<FTestRequest*>(source->Result.get())->Response.Status = 200;
  accessor.get(getAsyncSystem(), "https://example.invalid/healthy", headers).wait();

  const std::byte payload[] = {std::byte{1}, std::byte{2}};
  accessor.request(getAsyncSystem(), "POST", "https://example.invalid/request", headers, payload).wait();
  TestTrue(TEXT("Other request verbs are preserved"), source->Verb == "POST");
  TestTrue(TEXT("Other request payloads are preserved"),
      source->Payload == std::vector<std::byte>(std::begin(payload), std::end(payload)));
  TestEqual(TEXT("The marker is also stripped from other verbs"), static_cast<int32>(source->Headers.size()), 2);
  accessor.tick();
  TestEqual(TEXT("Tick reaches the underlying accessor"), source->Ticks, 1);

  source->bReject = true;
  bool caught = false;
  try {
    accessor.get(getAsyncSystem(), "https://example.invalid/tile", headers).wait();
  } catch (const std::runtime_error& error) {
    caught = std::string(error.what()) == "expected transport error";
  }
  TestTrue(TEXT("A transport rejection is propagated without replacement"), caught);
  ADD_LATENT_AUTOMATION_COMMAND(FCheckObservedEvents(events, this));
  return true;
}

#endif
