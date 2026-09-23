#include "building_definition.hpp"

#include "hash_primitive.hpp"

namespace dillen::compatibility::hoi3::content {

BuildingDefinitionId::operator bool() const noexcept
{
    return value != 0;
}

bool operator==(
    BuildingDefinitionId first,
    BuildingDefinitionId second
) noexcept
{
    return first.value == second.value;
}

bool operator!=(
    BuildingDefinitionId first,
    BuildingDefinitionId second
) noexcept
{
    return !(first == second);
}

bool operator<(
    BuildingDefinitionId first,
    BuildingDefinitionId second
) noexcept
{
    return first.value < second.value;
}

BuildingDefinitionId StableBuildingDefinitionId(
    std::string_view name
) noexcept
{
    return {hash_register::HashSymbol("hoi3_building:", name)};
}

}
