#pragma once

#include "CesiumAsync/IAssetAccessor.h"

class FOBObservedAssetAccessor final : public CesiumAsync::IAssetAccessor {
public:
  explicit FOBObservedAssetAccessor(
      std::shared_ptr<CesiumAsync::IAssetAccessor> source);

  CesiumAsync::Future<std::shared_ptr<CesiumAsync::IAssetRequest>> get(
      const CesiumAsync::AsyncSystem& asyncSystem,
      const std::string& url,
      const std::vector<THeader>& headers) override;

  CesiumAsync::Future<std::shared_ptr<CesiumAsync::IAssetRequest>> request(
      const CesiumAsync::AsyncSystem& asyncSystem,
      const std::string& verb,
      const std::string& url,
      const std::vector<THeader>& headers,
      const std::span<const std::byte>& contentPayload) override;

  void tick() noexcept override;

private:
  std::shared_ptr<CesiumAsync::IAssetAccessor> _source;
};
