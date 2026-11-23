#include "entity_registry.hpp"

#include <algorithm>
#include <utility>

#include "sorted_id_index.hpp"

namespace dillen::world {

namespace {

const std::vector<kernel::EntityId>& EmptyEntityIds()
{
    static const std::vector<kernel::EntityId> empty;
    return empty;
}

}

EntityCreateResult EntityRegistry::CreateFromDefinition(
    kernel::EntityDefinitionId definitionId,
    const kernel::FrozenRuntimeCatalog& catalog,
    kernel::EntityId& outputId,
    std::uint64_t creationOrdinal
)
{
    outputId = {};
    if (!catalog.IsFrozen())
    {
        return EntityCreateResult::RuntimeCatalogNotFrozen;
    }
    const kernel::CompiledEntityDefinition* definition =
        catalog.FindEntityDefinition(definitionId);
    if (definition == nullptr)
    {
        return EntityCreateResult::DefinitionMissing;
    }
    const kernel::EntityId entityId = kernel::StableEntityId(
        definitionId,
        creationOrdinal
    );
    if (Read().entities.count(entityId) != 0)
    {
        return EntityCreateResult::IdCollision;
    }
    Data& data = Mutable();
    data.entities.emplace(entityId, EntityRecord{
        entityId,
        definitionId,
        definition->type,
        creationOrdinal
    });
    kernel::InsertSortedId(data.entitiesByDefinition[definitionId], entityId);
    kernel::InsertSortedId(data.entitiesByType[definition->type], entityId);
    outputId = entityId;
    return EntityCreateResult::Created;
}

EntityRemoveResult EntityRegistry::Remove(
    kernel::EntityId entity,
    EntityRecord& removed
)
{
    removed = {};
    const EntityRecord* found = Find(entity);
    if (found == nullptr)
    {
        return EntityRemoveResult::EntityMissing;
    }
    removed = *found;
    Data& data = Mutable();
    const auto eraseFrom = [entity](auto& index, const auto& key)
    {
        if (index.count(key) == 0) return;
        auto& ids = index.at(key);
        ids.erase(std::remove(ids.begin(), ids.end(), entity), ids.end());
        if (ids.empty()) index.erase(key);
    };
    eraseFrom(data.entitiesByDefinition, removed.definition);
    eraseFrom(data.entitiesByType, removed.type);
    data.entities.erase(entity);
    return EntityRemoveResult::Removed;
}

void EntityRegistry::Clear()
{
    if (Empty()) return;
    if (data_.use_count() > 1)
    {
        data_ = std::make_shared<Data>();
        return;
    }
    Data& data = Mutable();
    data.entities.clear();
    data.entitiesByDefinition.clear();
    data.entitiesByType.clear();
}

bool EntityRegistry::Empty() const noexcept
{
    return Read().entities.empty();
}

std::size_t EntityRegistry::Size() const noexcept
{
    return Read().entities.size();
}

const EntityRecord* EntityRegistry::Find(kernel::EntityId id) const
{
    return Read().entities.get(id);
}

const std::vector<kernel::EntityId>& EntityRegistry::FindByDefinition(
    kernel::EntityDefinitionId definition
) const
{
    const auto* entities = Read().entitiesByDefinition.get(definition);
    return entities == nullptr
        ? EmptyEntityIds()
        : *entities;
}

const std::vector<kernel::EntityId>& EntityRegistry::FindByType(
    kernel::EntityTypeId type
) const
{
    const auto* entities = Read().entitiesByType.get(type);
    return entities == nullptr
        ? EmptyEntityIds()
        : *entities;
}

const EntityRegistry::EntityMap& EntityRegistry::All() const noexcept
{
    return Read().entities;
}

}
