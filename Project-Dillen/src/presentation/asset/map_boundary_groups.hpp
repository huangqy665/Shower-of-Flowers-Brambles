#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "presentation_asset.hpp"

namespace dillen::presentation {

enum class MapBoundaryGroupsStatus
{
    Ok,
    AssetKindMismatch,
    PropertyInvalid,
    ContentInvalid
};

struct MapBoundaryGroups
{
    MapBoundaryGroupsStatus status = MapBoundaryGroupsStatus::Ok;
    std::string message;
    std::uint32_t provinceCount = 0;
    std::uint32_t groupCount = 0;
    std::vector<std::uint16_t> groupsByProvinceIndex;

    explicit operator bool() const noexcept
    {
        return status == MapBoundaryGroupsStatus::Ok;
    }
};

MapBoundaryGroups LoadMapBoundaryGroups(
    const presentation_contract::PresentationAsset& asset
);

}
