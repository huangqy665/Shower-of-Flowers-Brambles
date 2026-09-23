#include "map_boundary_groups.hpp"

#include <limits>
#include <utility>

#include "parse_unsigned.hpp"

namespace dillen::presentation {

namespace {

MapBoundaryGroups Fail(MapBoundaryGroupsStatus status, std::string message)
{
    MapBoundaryGroups groups;
    groups.status = status;
    groups.message = std::move(message);
    return groups;
}

bool ReadProperty(
    const presentation_contract::PresentationAsset& asset,
    const std::string& name,
    std::uint32_t limit,
    std::uint32_t& output
)
{
    const auto found = asset.properties.find(name);
    std::uint64_t value = 0;
    if (found == asset.properties.end()
        || !ParseUnsignedDecimal(found->second, limit, value))
    {
        return false;
    }
    output = static_cast<std::uint32_t>(value);
    return true;
}

}

MapBoundaryGroups LoadMapBoundaryGroups(
    const presentation_contract::PresentationAsset& asset
)
{
    if (asset.kind != "map_boundary_groups")
    {
        return Fail(
            MapBoundaryGroupsStatus::AssetKindMismatch,
            "asset '" + asset.canonicalName + "' is a " + asset.kind
        );
    }

    MapBoundaryGroups result;
    if (!ReadProperty(
            asset,
            "province_count",
            std::numeric_limits<std::uint16_t>::max(),
            result.provinceCount)
        || !ReadProperty(
            asset,
            "group_count",
            std::numeric_limits<std::uint16_t>::max(),
            result.groupCount))
    {
        return Fail(
            MapBoundaryGroupsStatus::PropertyInvalid,
            "province_count and group_count must be unsigned 16-bit values"
        );
    }

    result.groupsByProvinceIndex.assign(result.provinceCount + 1u, 0u);
    std::vector<bool> seenGroups(result.groupCount + 1u, false);
    for (const presentation_contract::PresentationAssetNode& node : asset.content)
    {
        if (node.key != "group" || !node.block)
        {
            return Fail(
                MapBoundaryGroupsStatus::ContentInvalid,
                "map boundary content may contain only group blocks"
            );
        }

        std::uint32_t group = 0;
        bool hasGroup = false;
        std::vector<std::uint32_t> provinces;
        for (const presentation_contract::PresentationAssetNode& child : node.children)
        {
            std::uint64_t value = 0;
            if (child.block
                || !ParseUnsignedDecimal(
                    child.value,
                    std::numeric_limits<std::uint16_t>::max(),
                    value))
            {
                return Fail(
                    MapBoundaryGroupsStatus::ContentInvalid,
                    "group fields must be unsigned 16-bit scalars"
                );
            }
            if (child.key == "id" && !hasGroup)
            {
                group = static_cast<std::uint32_t>(value);
                hasGroup = true;
            }
            else if (child.key == "province")
            {
                provinces.push_back(static_cast<std::uint32_t>(value));
            }
            else
            {
                return Fail(
                    MapBoundaryGroupsStatus::ContentInvalid,
                    "a group may contain one id and repeated province fields"
                );
            }
        }
        if (!hasGroup || group == 0u || group > result.groupCount
            || seenGroups[group])
        {
            return Fail(
                MapBoundaryGroupsStatus::ContentInvalid,
                "a group id is missing, duplicated, or outside group_count"
            );
        }
        seenGroups[group] = true;
        for (const std::uint32_t province : provinces)
        {
            if (province == 0u || province > result.provinceCount
                || result.groupsByProvinceIndex[province] != 0u)
            {
                return Fail(
                    MapBoundaryGroupsStatus::ContentInvalid,
                    "a province index is duplicated or outside province_count"
                );
            }
            result.groupsByProvinceIndex[province] =
                static_cast<std::uint16_t>(group);
        }
    }

    for (std::uint32_t group = 1u; group <= result.groupCount; ++group)
    {
        if (!seenGroups[group])
        {
            return Fail(
                MapBoundaryGroupsStatus::ContentInvalid,
                "not every declared group has a content block"
            );
        }
    }
    return result;
}

}
