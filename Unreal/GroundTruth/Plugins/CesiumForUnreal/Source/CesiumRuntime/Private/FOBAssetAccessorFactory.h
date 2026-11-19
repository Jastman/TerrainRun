#pragma once

#include <CesiumAsync/CachingAssetAccessor.h>
#include <CesiumAsync/GunzipAssetAccessor.h>

#include <cstdint>
#include <memory>

namespace FOBAssetAccessorFactory {

template <typename CacheFactory>
std::shared_ptr<CesiumAsync::IAssetAccessor> create(
    bool disableRequestCache,
    const std::shared_ptr<CesiumAsync::IAssetAccessor>& source,
    const std::shared_ptr<spdlog::logger>& logger,
    int32_t requestsPerCachePrune,
    CacheFactory&& createCache) {
  std::shared_ptr<CesiumAsync::IAssetAccessor> accessor = source;
  if (!disableRequestCache) {
    accessor = std::make_shared<CesiumAsync::CachingAssetAccessor>(
        logger,
        accessor,
        createCache(),
        requestsPerCachePrune);
  }
  return std::make_shared<CesiumAsync::GunzipAssetAccessor>(accessor);
}

} // namespace FOBAssetAccessorFactory
