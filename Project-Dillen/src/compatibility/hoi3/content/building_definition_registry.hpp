#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "building_definition.hpp"

namespace dillen::compatibility::hoi3::content {

enum class BuildingDeclareResult
{
    Added,
    InvalidDefinition,
    DuplicateName,
    IdCollision,
    Frozen
};

class BuildingDefinitionRegistry
{
public:
    BuildingDeclareResult Declare(BuildingDefinition definition);
    void Clear();
    void Freeze();
    bool IsFrozen() const noexcept;
    std::size_t Size() const noexcept;
    const BuildingDefinition* Find(BuildingDefinitionId id) const;
    const BuildingDefinition* Find(std::string_view name) const;
    const std::vector<BuildingDefinition>& All() const noexcept;

private:
    void RebuildIndexes();

    std::vector<BuildingDefinition> definitions_;
    std::unordered_map<std::uint64_t, std::size_t> indexById_;
    std::unordered_map<std::string, std::size_t> indexByName_;
    bool frozen_ = false;
};

}
