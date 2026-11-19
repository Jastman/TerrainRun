#include "FOBObservedAssetAccessor.h"

#include "Async/Async.h"
#include "CesiumAsync/IAssetRequest.h"
#include "CesiumAsync/IAssetResponse.h"
#include "FOBCesiumRasterTileObservation.h"
#include "HAL/PlatformTime.h"

FFOBCesiumRasterTileCompleted OnFOBCesiumRasterTileCompleted;

namespace {
struct FObservedHeaders {
  std::vector<CesiumAsync::IAssetAccessor::THeader> Forwarded;
  FString ObservationId;
};

bool hasObserver(const std::vector<CesiumAsync::IAssetAccessor::THeader>& headers) {
  for (const auto& header : headers) {
    if (FCStringAnsi::Stricmp(
            header.first.c_str(),
            FOBCesiumRasterTileObservation::HeaderName) == 0) {
      return true;
    }
  }
  return false;
}

FObservedHeaders stripObserver(
    const std::vector<CesiumAsync::IAssetAccessor::THeader>& headers) {
  FObservedHeaders result;
  result.Forwarded.reserve(headers.size());
  for (const auto& header : headers) {
    if (FCStringAnsi::Stricmp(
            header.first.c_str(),
            FOBCesiumRasterTileObservation::HeaderName) == 0) {
      result.ObservationId = UTF8_TO_TCHAR(header.second.c_str());
    } else {
      result.Forwarded.push_back(header);
    }
  }
  return result;
}

void report(FFOBCesiumRasterTileResult result) {
  AsyncTask(
      ENamedThreads::GameThread,
      [result = std::move(result)]() {
        OnFOBCesiumRasterTileCompleted.Broadcast(result);
      });
}
} // namespace

FOBObservedAssetAccessor::FOBObservedAssetAccessor(
    std::shared_ptr<CesiumAsync::IAssetAccessor> source)
    : _source(std::move(source)) {}

CesiumAsync::Future<std::shared_ptr<CesiumAsync::IAssetRequest>>
FOBObservedAssetAccessor::get(
    const CesiumAsync::AsyncSystem& asyncSystem,
    const std::string& url,
    const std::vector<THeader>& headers) {
  if (!hasObserver(headers)) {
    return this->_source->get(asyncSystem, url, headers);
  }
  const double startedAt = FPlatformTime::Seconds();
  FObservedHeaders observed = stripObserver(headers);
  auto future = this->_source->get(asyncSystem, url, observed.Forwarded);
  if (observed.ObservationId.IsEmpty()) {
    return future;
  }

  FFOBCesiumRasterTileResult result;
  result.ObservationId = std::move(observed.ObservationId);
  result.Url = UTF8_TO_TCHAR(url.c_str());
  result.StartedAt = startedAt;
  return std::move(future)
      .thenImmediately(
          [result](std::shared_ptr<CesiumAsync::IAssetRequest> request) mutable {
            if (request && request->response()) {
              result.HttpStatusCode = request->response()->statusCode();
            }
            if (result.HttpStatusCode < 200 || result.HttpStatusCode >= 300) {
              report(std::move(result));
            }
            return request;
          })
      .catchImmediately(
          [result](std::exception&&) mutable
          -> std::shared_ptr<CesiumAsync::IAssetRequest> {
            report(std::move(result));
            throw;
          });
}

CesiumAsync::Future<std::shared_ptr<CesiumAsync::IAssetRequest>>
FOBObservedAssetAccessor::request(
    const CesiumAsync::AsyncSystem& asyncSystem,
    const std::string& verb,
    const std::string& url,
    const std::vector<THeader>& headers,
    const std::span<const std::byte>& contentPayload) {
  if (!hasObserver(headers)) {
    return this->_source->request(asyncSystem, verb, url, headers, contentPayload);
  }
  FObservedHeaders observed = stripObserver(headers);
  return this->_source->request(
      asyncSystem,
      verb,
      url,
      observed.Forwarded,
      contentPayload);
}

void FOBObservedAssetAccessor::tick() noexcept { this->_source->tick(); }
