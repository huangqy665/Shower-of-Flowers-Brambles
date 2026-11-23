#pragma once

#include <cstddef>
#include <utility>
#include <vector>
#include <memory>

#include "entity_registry.hpp"
#include "ordered_shared_map.hpp"

namespace dillen::persistence {
class RuntimePersistenceService;
}

namespace dillen::world {

struct RelationRecord
{
    kernel::RelationId id;
    kernel::RelationTypeId type;
    kernel::EntityId source;
    kernel::EntityId target;
};

enum class RelationAddResult
{
    Added,
    InvalidRelation,
    SourceMissing,
    TargetMissing,
    SchemaMissing,
    SourceTypeMismatch,
    TargetTypeMismatch,
    SelfRelationRejected,
    DuplicateRelation,
    IdCollision
};

enum class RelationRemoveResult
{
    Removed,
    RelationMissing
};

class RelationIndex
{
public:
    using RelationMap = kernel::OrderedSharedMap<kernel::RelationId, RelationRecord>;

    RelationAddResult Add(
        kernel::RelationTypeId type,
        kernel::EntityId source,
        kernel::EntityId target,
        const EntityRegistry& entities,
        kernel::RelationId& outputId
    );
    RelationAddResult Add(
        kernel::RelationTypeId type,
        kernel::EntityId source,
        kernel::EntityId target,
        const EntityRegistry& entities,
        const kernel::FrozenRuntimeCatalog& catalog,
        kernel::RelationId& outputId
    );
    RelationRemoveResult Remove(
        kernel::RelationId relation,
        RelationRecord& removed
    );
    std::vector<RelationRecord> RemoveConnected(kernel::EntityId entity);
    void Clear();
    bool Empty() const noexcept;
    std::size_t Size() const noexcept;
    const RelationRecord* Find(kernel::RelationId id) const;
    const std::vector<kernel::RelationId>& FindByType(
        kernel::RelationTypeId type
    ) const;
    const std::vector<kernel::RelationId>& Outgoing(
        kernel::RelationTypeId type,
        kernel::EntityId source
    ) const;
    const std::vector<kernel::RelationId>& Incoming(
        kernel::RelationTypeId type,
        kernel::EntityId target
    ) const;
    const RelationMap& All() const noexcept;

private:
    friend class persistence::RuntimePersistenceService;
    friend struct WorldMemoryInspector;

    using TypedEntityKey = std::pair<kernel::RelationTypeId, kernel::EntityId>;

    struct Data
    {
        RelationMap relations;
        kernel::OrderedSharedMap<kernel::RelationTypeId, std::vector<kernel::RelationId>>
            relationsByType;
        kernel::OrderedSharedMap<TypedEntityKey, std::vector<kernel::RelationId>> outgoing;
        kernel::OrderedSharedMap<TypedEntityKey, std::vector<kernel::RelationId>> incoming;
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
