#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>
#include <memory>

#include "frozen_runtime_catalog.hpp"
#include "ordered_shared_map.hpp"

namespace dillen::persistence {
class RuntimePersistenceService;
}

namespace dillen::world {

struct WorldMemoryInspector;

struct EntityRecord
{
    kernel::EntityId id;
    kernel::EntityDefinitionId definition;
    kernel::EntityTypeId type;
    std::uint64_t creationOrdinal = 0;
};

enum class EntityCreateResult
{
    Created,
    RuntimeCatalogNotFrozen,
    DefinitionMissing,
    IdCollision
};

enum class EntityRemoveResult
{
    Removed,
    EntityMissing
};

class EntityRegistry
{
public:
    using EntityMap = kernel::OrderedSharedMap<kernel::EntityId, EntityRecord>;

    EntityCreateResult CreateFromDefinition(
        kernel::EntityDefinitionId definition,
        const kernel::FrozenRuntimeCatalog& catalog,
        kernel::EntityId& outputId,
        std::uint64_t creationOrdinal = 0
    );
    EntityRemoveResult Remove(
        kernel::EntityId entity,
        EntityRecord& removed
    );
    void Clear();
    bool Empty() const noexcept;
    std::size_t Size() const noexcept;
    const EntityRecord* Find(kernel::EntityId id) const;
    const std::vector<kernel::EntityId>& FindByDefinition(
        kernel::EntityDefinitionId definition
    ) const;
    const std::vector<kernel::EntityId>& FindByType(
        kernel::EntityTypeId type
    ) const;
    const EntityMap& All() const noexcept;

private:
    friend class persistence::RuntimePersistenceService;
    friend struct WorldMemoryInspector;

    struct Data
    {
        EntityMap entities;
        kernel::OrderedSharedMap<kernel::EntityDefinitionId, std::vector<kernel::EntityId>>
            entitiesByDefinition;
        kernel::OrderedSharedMap<kernel::EntityTypeId, std::vector<kernel::EntityId>>
            entitiesByType;
    };

    const Data& Read() const noexcept { return *data_; }
    Data& Mutable()
    {
        if (data_.use_count() > 1)
        {
            data_ = std::make_shared<Data>(*data_);
        }
        return *data_;
    }

    std::shared_ptr<Data> data_ = std::make_shared<Data>();
};

}
