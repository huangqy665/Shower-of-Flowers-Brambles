#include "region_definition.hpp"

#include "hash_primitive.hpp"

#include <algorithm>

namespace dillen::compatibility::hoi3::content {

RegionDefinitionId::operator bool() const noexcept
{
    return value != 0;
}

bool operator==(
    RegionDefinitionId first,
    RegionDefinitionId second
) noexcept
{
    return first.value == second.value;
}

bool operator!=(
    RegionDefinitionId first,
    RegionDefinitionId second
) noexcept
{
    return !(first == second);
}

bool operator<(
    RegionDefinitionId first,
    RegionDefinitionId second
) noexcept
{
    return first.value < second.value;
}

RegionDefinitionId StableRegionDefinitionId(
    std::string_view name
) noexcept
{
    return {hash_register::HashSymbol("hoi3_region:", name)};
}

bool RegionDefinition::HasFlag(std::string_view flag) const noexcept
{
    return std::find(flags.begin(), flags.end(), flag) != flags.end();
}

}
