#include "relation_index.hpp"

#include <algorithm>

#include "sorted_id_index.hpp"

namespace dillen::world {

namespace {

const std::vector<kernel::RelationId>& EmptyRelationIds()
{
    static const std::vector<kernel::RelationId> empty;
    return empty;
}

}

RelationAddResult RelationIndex::Add(
    kernel::RelationTypeId type,
    kernel::EntityId source,
    kernel::EntityId target,
    const EntityRegistry& entities,
    kernel::RelationId& outputId
)
{
    outputId = {};
    if (!type || !source || !target)
    {
        return RelationAddResult::InvalidRelation;
    }
    if (entities.Find(source) == nullptr)
    {
        return RelationAddResult::SourceMissing;
    }
    if (entities.Find(target) == nullptr)
    {
        return RelationAddResult::TargetMissing;
    }
    const kernel::RelationId id = kernel::StableRelationId(
        type,
        source,
        target
    );
    const RelationRecord* existing = Find(id);
    if (existing != nullptr)
    {
        const RelationRecord& relation = *existing;
        return relation.type == type
            && relation.source == source
            && relation.target == target
            ? RelationAddResult::DuplicateRelation
            : RelationAddResult::IdCollision;
    }
    Data& data = Mutable();
    data.relations.emplace(id, RelationRecord{id, type, source, target});
    kernel::InsertSortedId(data.relationsByType[type], id);
    kernel::InsertSortedId(data.outgoing[{type, source}], id);
    kernel::InsertSortedId(data.incoming[{type, target}], id);
    outputId = id;
    return RelationAddResult::Added;
}

RelationAddResult RelationIndex::Add(
    kernel::RelationTypeId type,
    kernel::EntityId source,
    kernel::EntityId target,
    const EntityRegistry& entities,
    const kernel::FrozenRuntimeCatalog& catalog,
    kernel::RelationId& outputId
)
{
    const kernel::CompiledRelationLayout* schema =
        catalog.FindRelationLayout(type);
    if (schema == nullptr)
    {
        if (catalog.RelationLayoutCount() == 0)
        {
            return Add(type, source, target, entities, outputId);
        }
        return RelationAddResult::SchemaMissing;
    }
    const EntityRecord* sourceEntity = entities.Find(source);
    const EntityRecord* targetEntity = entities.Find(target);
    if (sourceEntity == nullptr)
    {
        return RelationAddResult::SourceMissing;
    }
    if (targetEntity == nullptr)
    {
        return RelationAddResult::TargetMissing;
    }
    if (schema->sourceType && sourceEntity->type != *schema->sourceType)
    {
        return RelationAddResult::SourceTypeMismatch;
    }
    if (schema->targetType && targetEntity->type != *schema->targetType)
    {
        return RelationAddResult::TargetTypeMismatch;
    }
    if (!schema->allowSelf && source == target)
    {
        return RelationAddResult::SelfRelationRejected;
    }
    return Add(type, source, target, entities, outputId);
}

RelationRemoveResult RelationIndex::Remove(
    kernel::RelationId relation,
    RelationRecord& removed
)
{
    removed = {};
    const RelationRecord* reader = Find(relation);
    if (reader == nullptr)
    {
        return RelationRemoveResult::RelationMissing;
    }
    removed = *reader;
    Data& data = Mutable();
    auto& byType = data.relationsByType[removed.type];
    byType.erase(
        std::remove(byType.begin(), byType.end(), relation),
        byType.end()
    );
    if (byType.empty())
    {
        data.relationsByType.erase(removed.type);
    }
    auto& outgoing = data.outgoing[{removed.type, removed.source}];
    outgoing.erase(
        std::remove(outgoing.begin(), outgoing.end(), relation),
        outgoing.end()
    );
    if (outgoing.empty())
    {
        data.outgoing.erase({removed.type, removed.source});
    }
    auto& incoming = data.incoming[{removed.type, removed.target}];
    incoming.erase(
        std::remove(incoming.begin(), incoming.end(), relation),
        incoming.end()
    );
    if (incoming.empty())
    {
        data.incoming.erase({removed.type, removed.target});
    }
    data.relations.erase(relation);
    return RelationRemoveResult::Removed;
}

std::vector<RelationRecord> RelationIndex::RemoveConnected(
    kernel::EntityId entity
)
{
    std::vector<kernel::RelationId> ids;
    for (const auto& entry : Read().relationsByType)
    {
        const auto& outgoing = Outgoing(entry.first, entity);
        const auto& incoming = Incoming(entry.first, entity);
        ids.insert(ids.end(), outgoing.begin(), outgoing.end());
        ids.insert(ids.end(), incoming.begin(), incoming.end());
    }
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    std::vector<RelationRecord> removed;
    removed.reserve(ids.size());
    for (const kernel::RelationId id : ids)
    {
        RelationRecord record;
        if (Remove(id, record) == RelationRemoveResult::Removed)
        {
            removed.push_back(std::move(record));
        }
    }
    return removed;
}

void RelationIndex::Clear()
{
    if (Empty()) return;
    if (data_.use_count() > 1)
    {
        data_ = std::make_shared<Data>();
        return;
    }
    Data& data = Mutable();
    data.relations.clear();
    data.relationsByType.clear();
    data.outgoing.clear();
    data.incoming.clear();
}

bool RelationIndex::Empty() const noexcept
{
    return Read().relations.empty();
}

std::size_t RelationIndex::Size() const noexcept
{
    return Read().relations.size();
}

const RelationRecord* RelationIndex::Find(kernel::RelationId id) const
{
    return Read().relations.get(id);
}

const std::vector<kernel::RelationId>& RelationIndex::FindByType(
    kernel::RelationTypeId type
) const
{
    const auto* relations = Read().relationsByType.get(type);
    return relations == nullptr
        ? EmptyRelationIds()
        : *relations;
}

const std::vector<kernel::RelationId>& RelationIndex::Outgoing(
    kernel::RelationTypeId type,
    kernel::EntityId source
) const
{
    const auto* relations = Read().outgoing.get({type, source});
    return relations == nullptr
        ? EmptyRelationIds()
        : *relations;
}

const std::vector<kernel::RelationId>& RelationIndex::Incoming(
    kernel::RelationTypeId type,
    kernel::EntityId target
) const
{
    const auto* relations = Read().incoming.get({type, target});
    return relations == nullptr
        ? EmptyRelationIds()
        : *relations;
}

const RelationIndex::RelationMap& RelationIndex::All() const noexcept
{
    return Read().relations;
}

}
