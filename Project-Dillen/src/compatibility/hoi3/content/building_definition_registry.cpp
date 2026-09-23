#include "building_definition_registry.hpp"

#include <algorithm>
#include <utility>

namespace dillen::compatibility::hoi3::content {

BuildingDeclareResult BuildingDefinitionRegistry::Declare(
    BuildingDefinition definition
)
{
    if (frozen_)
    {
        return BuildingDeclareResult::Frozen;
    }
    if (definition.name.empty()
        || !definition.id
        || definition.id != StableBuildingDefinitionId(definition.name)
        || definition.origin.virtualPath.empty())
    {
        return BuildingDeclareResult::InvalidDefinition;
    }
    if (indexByName_.find(definition.name) != indexByName_.end())
    {
        return BuildingDeclareResult::DuplicateName;
    }
    if (indexById_.find(definition.id.value) != indexById_.end())
    {
        return BuildingDeclareResult::IdCollision;
    }

    const std::size_t index = definitions_.size();
    indexById_[definition.id.value] = index;
    indexByName_[definition.name] = index;
    definitions_.push_back(std::move(definition));
    return BuildingDeclareResult::Added;
}

void BuildingDefinitionRegistry::Clear()
{
    if (frozen_)
    {
        return;
    }
    definitions_.clear();
    indexById_.clear();
    indexByName_.clear();
}

void BuildingDefinitionRegistry::Freeze()
{
    if (frozen_)
    {
        return;
    }
    std::sort(
        definitions_.begin(),
        definitions_.end(),
        [](const BuildingDefinition& first,
           const BuildingDefinition& second)
        {
            return first.id < second.id;
        }
    );
    RebuildIndexes();
    frozen_ = true;
}

bool BuildingDefinitionRegistry::IsFrozen() const noexcept
{
    return frozen_;
}

std::size_t BuildingDefinitionRegistry::Size() const noexcept
{
    return definitions_.size();
}

const BuildingDefinition* BuildingDefinitionRegistry::Find(
    BuildingDefinitionId id
) const
{
    const auto iterator = indexById_.find(id.value);
    return iterator == indexById_.end()
        ? nullptr
        : &definitions_[iterator->second];
}

const BuildingDefinition* BuildingDefinitionRegistry::Find(
    std::string_view name
) const
{
    const auto iterator = indexByName_.find(std::string(name));
    return iterator == indexByName_.end()
        ? nullptr
        : &definitions_[iterator->second];
}

const std::vector<BuildingDefinition>&
BuildingDefinitionRegistry::All() const noexcept
{
    return definitions_;
}

void BuildingDefinitionRegistry::RebuildIndexes()
{
    indexById_.clear();
    indexByName_.clear();
    indexById_.reserve(definitions_.size());
    indexByName_.reserve(definitions_.size());
    for (std::size_t index = 0; index < definitions_.size(); ++index)
    {
        indexById_[definitions_[index].id.value] = index;
        indexByName_[definitions_[index].name] = index;
    }
}

}
