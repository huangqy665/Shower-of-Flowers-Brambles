#include "world_query_snapshot.hpp"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <variant>

namespace dillen::runtime {

void EntityQuerySnapshot::Publish(
    const world::EntityRegistry& entities
)
{
    entities_ = entities;
}

std::size_t EntityQuerySnapshot::Size() const noexcept
{
    kernel::NoteWorldQueryRead({kernel::WorldAccessKind::EntityCount});
    return entities_.Size();
}

const world::EntityRecord* EntityQuerySnapshot::Find(
    kernel::EntityId id
) const
{
    kernel::NoteWorldQueryRead({kernel::WorldAccessKind::EntityRecord, id.value});
    return entities_.Find(id);
}

const std::vector<kernel::EntityId>&
EntityQuerySnapshot::FindByDefinition(
    kernel::EntityDefinitionId definition
) const
{
    kernel::NoteWorldQueryRead({kernel::WorldAccessKind::EntityDefinition, definition.value});
    return entities_.FindByDefinition(definition);
}

const std::vector<kernel::EntityId>& EntityQuerySnapshot::FindByType(
    kernel::EntityTypeId type
) const
{
    kernel::NoteWorldQueryRead({kernel::WorldAccessKind::EntityType, type.value});
    return entities_.FindByType(type);
}

const EntityQuerySnapshot::EntityMap&
EntityQuerySnapshot::All() const noexcept
{
    kernel::NoteWorldQueryRead({kernel::WorldAccessKind::EntityAll});
    return entities_.All();
}

void ComponentQuerySnapshot::Publish(
    const world::ComponentStore& components
)
{
    components_ = components;
}

std::size_t ComponentQuerySnapshot::Size() const noexcept
{
    kernel::NoteWorldQueryRead({kernel::WorldAccessKind::ComponentCount});
    return components_.Size();
}

const world::ComponentRecord* ComponentQuerySnapshot::Find(
    kernel::EntityId owner,
    kernel::ComponentTypeId type
) const
{
    kernel::NoteWorldRead(kernel::WorldAccessKind::ComponentRecord, owner.value, type.value);
    return components_.Find(owner, type);
}

const kernel::SharedMechanismValue* ComponentQuerySnapshot::FindFieldHandle(
    kernel::EntityId owner,
    kernel::ComponentTypeId type,
    kernel::ComponentFieldSlotId field
) const
{
    kernel::NoteWorldRead(kernel::WorldAccessKind::ComponentField, owner.value, type.value, field.value);
    const auto* component = components_.Find(owner, type);
    return component && field.value < component->values.size() ? &component->values.Handle(field.value) : nullptr;
}

const kernel::MechanismValue* ComponentQuerySnapshot::FindField(
    kernel::EntityId owner,
    kernel::ComponentTypeId type,
    kernel::ComponentFieldSlotId field
) const
{
    const auto* handle = FindFieldHandle(owner, type, field);
    return handle ? &handle->Read() : nullptr;
}

const std::vector<kernel::EntityId>& ComponentQuerySnapshot::FindOwners(
    kernel::ComponentTypeId type
) const
{
    kernel::NoteWorldQueryRead({kernel::WorldAccessKind::ComponentOwners, type.value});
    return components_.FindOwners(type);
}

const std::vector<kernel::ComponentTypeId>&
ComponentQuerySnapshot::FindTypes(kernel::EntityId owner) const
{
    kernel::NoteWorldQueryRead({kernel::WorldAccessKind::ComponentTypes, owner.value});
    return components_.FindTypes(owner);
}

const ComponentQuerySnapshot::ComponentMap&
ComponentQuerySnapshot::All() const noexcept
{
    kernel::NoteWorldQueryRead({kernel::WorldAccessKind::ComponentAll}, {kernel::WorldAccessKind::Everything});
    return components_.All();
}

void RelationQuerySnapshot::Publish(
    const world::RelationIndex& relations
)
{
    relations_ = relations;
}

std::size_t RelationQuerySnapshot::Size() const noexcept
{
    kernel::NoteWorldQueryRead({kernel::WorldAccessKind::RelationCount}, {kernel::WorldAccessKind::Everything});
    return relations_.Size();
}

const world::RelationRecord* RelationQuerySnapshot::Find(
    kernel::RelationId id
) const
{
    kernel::NoteWorldRead(kernel::WorldAccessKind::RelationRecord, id.value);
    return relations_.Find(id);
}

const std::vector<kernel::RelationId>& RelationQuerySnapshot::FindByType(
    kernel::RelationTypeId type
) const
{
    kernel::NoteWorldRead(kernel::WorldAccessKind::RelationType, type.value);
    return relations_.FindByType(type);
}

const std::vector<kernel::RelationId>& RelationQuerySnapshot::Outgoing(
    kernel::RelationTypeId type,
    kernel::EntityId source
) const
{
    kernel::NoteWorldRead(kernel::WorldAccessKind::RelationOutgoing, type.value, source.value);
    return relations_.Outgoing(type, source);
}

const std::vector<kernel::RelationId>& RelationQuerySnapshot::Incoming(
    kernel::RelationTypeId type,
    kernel::EntityId target
) const
{
    kernel::NoteWorldRead(kernel::WorldAccessKind::RelationIncoming, type.value, target.value);
    return relations_.Incoming(type, target);
}

const RelationQuerySnapshot::RelationMap&
RelationQuerySnapshot::All() const noexcept
{
    kernel::NoteWorldQueryRead({kernel::WorldAccessKind::RelationAll}, {kernel::WorldAccessKind::Everything});
    return relations_.All();
}

void ScheduledEventQuerySnapshot::Publish(const kernel::AlgorithmInbox& inbox)
{
    inbox_ = inbox;
}

std::size_t ScheduledEventQuerySnapshot::Size() const noexcept
{
    kernel::NoteWorldRead(kernel::WorldAccessKind::ScheduledEvents);
    return inbox_.Size();
}

bool ScheduledEventQuerySnapshot::Empty() const noexcept
{
    kernel::NoteWorldRead(kernel::WorldAccessKind::ScheduledEvents);
    return inbox_.Empty();
}

const std::vector<kernel::ScheduledAlgorithmEvent>&
ScheduledEventQuerySnapshot::Pending() const noexcept
{
    kernel::NoteWorldRead(kernel::WorldAccessKind::ScheduledEvents);
    return inbox_.Pending();
}

void WorldQuerySnapshot::Publish(
    const world::AuthoritativeWorld& world,
    std::uint64_t publication
)
{
    entities_.Publish(world.Entities());
    components_.Publish(world.Components());
    relations_.Publish(world.Relations());
    mechanisms_.Publish(
        world.Mechanisms(),
        world.Tick(),
        world.Revision()
    );
    scheduledEvents_.Publish(world.AlgorithmEvents());
    stamp_ = {publication, world.Tick(), world.Revision()};
    published_ = true;
}

bool WorldQuerySnapshot::IsPublished() const noexcept
{
    return published_;
}

std::array<bool, 5> WorldQuerySnapshot::SharedStores(const WorldQuerySnapshot& other) const noexcept
{
    if (!lineage_ || lineage_ != other.lineage_) return {};
    const kernel::WorldReadScope pause(nullptr);
    return {
        &entities_.All() == &other.entities_.All(),
        &components_.All() == &other.components_.All(),
        &relations_.All() == &other.relations_.All(),
        &mechanisms_.All() == &other.mechanisms_.All(),
        &scheduledEvents_.Pending() == &other.scheduledEvents_.Pending()
    };
}

bool WorldQuerySnapshot::SameLineage(const WorldQuerySnapshot& other) const noexcept
{
    kernel::NoteWorldQueryRead({kernel::WorldAccessKind::Everything});
    const auto shared = SharedStores(other);
    return std::find(shared.begin(), shared.end(), true) != shared.end();
}

const WorldQueryStamp& WorldQuerySnapshot::Stamp() const noexcept
{
    if (auto* reads = kernel::ActiveWorldQueryReads())
        reads->publication = reads->tick = reads->revision = true;
    return stamp_;
}

std::uint64_t WorldQuerySnapshot::Publication() const noexcept
{
    if (auto* reads = kernel::ActiveWorldQueryReads()) reads->publication = true;
    return stamp_.publication;
}

std::uint64_t WorldQuerySnapshot::Tick() const noexcept
{
    if (auto* reads = kernel::ActiveWorldQueryReads()) reads->tick = true;
    return stamp_.tick;
}

std::uint64_t WorldQuerySnapshot::Revision() const noexcept
{
    if (auto* reads = kernel::ActiveWorldQueryReads()) reads->revision = true;
    return stamp_.revision;
}

const EntityQuerySnapshot& WorldQuerySnapshot::Entities() const noexcept
{
    return entities_;
}

const ComponentQuerySnapshot&
WorldQuerySnapshot::Components() const noexcept
{
    return components_;
}

const RelationQuerySnapshot& WorldQuerySnapshot::Relations() const noexcept
{
    return relations_;
}

const kernel::MechanismQuerySnapshot&
WorldQuerySnapshot::Mechanisms() const noexcept
{
    return mechanisms_;
}

const ScheduledEventQuerySnapshot& WorldQuerySnapshot::ScheduledEvents()
    const noexcept
{
    return scheduledEvents_;
}

namespace {

template <typename Value>
bool SameIndex(const std::vector<Value>& prior, const std::vector<Value>& next)
{
    return &prior == &next || prior == next;
}

bool SameField(const kernel::MechanismValue* prior, const kernel::MechanismValue* next)
{
    if (prior == next) return true;
    if (!prior || !next || prior->Kind() != next->Kind()) return false;
    if (const auto* decimal = std::get_if<double>(&prior->data))
        return std::memcmp(decimal, &std::get<double>(next->data), sizeof(double)) == 0;
    if (const auto* list = std::get_if<kernel::MechanismValue::List>(&prior->data))
    {
        const auto& other = std::get<kernel::MechanismValue::List>(next->data);
        return list->size() == other.size() && list->StorageIdentity() == other.StorageIdentity();
    }
    if (const auto* object = std::get_if<kernel::MechanismValue::Object>(&prior->data))
        return object->StorageIdentity() == std::get<kernel::MechanismValue::Object>(next->data).StorageIdentity();
    return prior->data == next->data;
}

using AccessIterator = std::vector<kernel::WorldAccess>::const_iterator;

bool Intersects(AccessIterator first, AccessIterator last, AccessIterator search, AccessIterator end)
{
    if (last - first > end - search)
    {
        std::swap(first, search);
        std::swap(last, end);
    }
    for (; first != last && search != end; ++first)
    {
        search = std::lower_bound(search, end, *first);
        if (search != end && *search == *first) return true;
    }
    return false;
}

}

WorldQueryTransition::WorldQueryTransition(const WorldQuerySnapshot& prior, const WorldQuerySnapshot& next)
    : prior_(prior), next_(next), shared_(prior.SharedStores(next))
{
    if (shared_[1] || !prior.IsPublished() || !next.IsPublished()
        || std::none_of(shared_.begin(), shared_.end(), [](bool same) { return same; })) return;
    const kernel::WorldReadScope pause(nullptr);
    std::size_t remaining = 32768;
    aligned_ = prior.Components().All().VisitAlignedChanges(next.Components().All(), [&](const auto& before, const auto& after) {
        const auto& priorValues = before.second.values;
        const auto& nextValues = after.second.values;
        if (priorValues.size() != nextValues.size() || priorValues.size() >= remaining) return false;
        remaining -= priorValues.size() + 1;
        const auto owner = before.first.first.value;
        const auto type = before.first.second.value;
        changedRecords_.push_back({kernel::WorldAccessKind::ComponentRecord, owner, type});
        if (priorValues.StorageIdentity() == nextValues.StorageIdentity()) return true;
        for (std::uint32_t slot = 0; slot < priorValues.size(); ++slot)
            if (!SameField(&priorValues[slot], &nextValues[slot]))
                changedFields_.push_back({kernel::WorldAccessKind::ComponentField, owner, type, slot});
        return true;
    });
}

void WorldQueryDependencies::Seal()
{
    sealed_ = false;
    if (!log_.query) return;
    auto& accesses = log_.query->accesses;
    if (log_.everything || log_.overflowed || !log_.reads.empty())
    {
        std::vector<kernel::WorldAccess>().swap(accesses);
        return;
    }
    std::sort(accesses.begin(), accesses.end());
    accesses.erase(std::unique(accesses.begin(), accesses.end()), accesses.end());
    log_.query->sorted = accesses.size();
    if (accesses.size() < accesses.capacity() / 2) accesses.shrink_to_fit();
    sealed_ = true;
}

bool WorldQueryDependencies::Unchanged(const WorldQuerySnapshot& prior, const WorldQuerySnapshot& next) const
{
    return Unchanged(WorldQueryTransition(prior, next));
}

bool WorldQueryDependencies::Unchanged(const WorldQueryTransition& transition) const
{
    const auto& prior = transition.prior_;
    const auto& next = transition.next_;
    if (!sealed_ || !log_.query || log_.everything || log_.overflowed || !log_.reads.empty()
        || !prior.IsPublished() || !next.IsPublished())
        return false;
    const kernel::WorldReadScope pause(nullptr);
    const auto& reads = *log_.query;
    if ((&prior != &next && next.Publication() <= prior.Publication())
        || next.Tick() < prior.Tick() || next.Revision() < prior.Revision()
        || (reads.publication && prior.Publication() != next.Publication())
        || (reads.tick && prior.Tick() != next.Tick())
        || (reads.revision && prior.Revision() != next.Revision()))
        return false;

    const auto [entities, components, relations, mechanisms, events] = transition.shared_;
    if (!entities && !components && !relations && !mechanisms && !events) return false;
    if (entities && components && relations && mechanisms && events) return true;

    using Kind = kernel::WorldAccessKind;
    const auto shared = [&](Kind kind) {
        switch (kind)
        {
        case Kind::EntityRecord:
        case Kind::EntityDefinition:
        case Kind::EntityType:
        case Kind::EntityAll:
        case Kind::EntityCount: return entities;
        case Kind::ComponentRecord:
        case Kind::ComponentField:
        case Kind::ComponentAll: return components;
        case Kind::ComponentOwners:
        case Kind::ComponentTypes:
        case Kind::ComponentCount: return components || transition.aligned_;
        case Kind::RelationRecord:
        case Kind::RelationType:
        case Kind::RelationOutgoing:
        case Kind::RelationIncoming:
        case Kind::RelationAll:
        case Kind::RelationCount: return relations;
        case Kind::Mechanism:
        case Kind::MechanismField:
        case Kind::MechanismRole:
        case Kind::MechanismDefinition:
        case Kind::MechanismType:
        case Kind::MechanismAll:
        case Kind::MechanismCount: return mechanisms;
        case Kind::ScheduledEvents: return events;
        default: return false;
        }
    };
    const auto unchanged = [&](const kernel::WorldAccess& access) {
        const kernel::EntityId owner{access.a};
        const kernel::ComponentTypeId component{access.b};
        const kernel::RelationTypeId relationType{access.a};
        const kernel::EntityId endpoint{access.b};
        const kernel::MechanismInstanceId instance{access.a};
        switch (access.kind)
        {
        case Kind::EntityAll: return entities;
        case Kind::EntityCount: return entities || prior.Entities().Size() == next.Entities().Size();
        case Kind::EntityRecord:
            return entities || prior.Entities().Find(owner) == next.Entities().Find(owner);
        case Kind::EntityDefinition:
            return entities || SameIndex(prior.Entities().FindByDefinition({access.a}),
                next.Entities().FindByDefinition({access.a}));
        case Kind::EntityType:
            return entities || SameIndex(prior.Entities().FindByType({access.a}), next.Entities().FindByType({access.a}));
        case Kind::ComponentAll: return components;
        case Kind::ComponentCount: return components || prior.Components().Size() == next.Components().Size();
        case Kind::ComponentRecord:
            return components || prior.Components().Find(owner, component) == next.Components().Find(owner, component);
        case Kind::ComponentField:
            return components || SameField(prior.Components().FindField(owner, component, {access.c}),
                next.Components().FindField(owner, component, {access.c}));
        case Kind::ComponentOwners:
            return components || SameIndex(prior.Components().FindOwners({access.a}), next.Components().FindOwners({access.a}));
        case Kind::ComponentTypes:
            return components || SameIndex(prior.Components().FindTypes(owner), next.Components().FindTypes(owner));
        case Kind::RelationAll: return relations;
        case Kind::RelationCount: return relations || prior.Relations().Size() == next.Relations().Size();
        case Kind::RelationRecord:
            return relations || prior.Relations().Find({access.a}) == next.Relations().Find({access.a});
        case Kind::RelationType:
            return relations || SameIndex(prior.Relations().FindByType(relationType), next.Relations().FindByType(relationType));
        case Kind::RelationOutgoing:
            return relations || SameIndex(prior.Relations().Outgoing(relationType, endpoint),
                next.Relations().Outgoing(relationType, endpoint));
        case Kind::RelationIncoming:
            return relations || SameIndex(prior.Relations().Incoming(relationType, endpoint),
                next.Relations().Incoming(relationType, endpoint));
        case Kind::MechanismAll: return mechanisms;
        case Kind::MechanismCount: return mechanisms || prior.Mechanisms().Size() == next.Mechanisms().Size();
        case Kind::Mechanism:
            return mechanisms || prior.Mechanisms().Find(instance) == next.Mechanisms().Find(instance);
        case Kind::MechanismField:
            return mechanisms || SameField(prior.Mechanisms().FindField(instance, {access.c}),
                next.Mechanisms().FindField(instance, {access.c}));
        case Kind::MechanismRole:
        {
            if (mechanisms) return true;
            const auto* before = prior.Mechanisms().FindRole(instance, {access.c});
            const auto* after = next.Mechanisms().FindRole(instance, {access.c});
            return before == after || (before && after && *before == *after);
        }
        case Kind::MechanismDefinition:
            return mechanisms || SameIndex(prior.Mechanisms().FindByDefinition({access.a}),
                next.Mechanisms().FindByDefinition({access.a}));
        case Kind::MechanismType:
            return mechanisms || SameIndex(prior.Mechanisms().FindByType({access.a}), next.Mechanisms().FindByType({access.a}));
        case Kind::ScheduledEvents: return events;
        default: return false;
        }
    };
    for (auto current = reads.accesses.begin(); current != reads.accesses.end();)
    {
        const auto limit = std::upper_bound(current, reads.accesses.end(), current->kind,
            [](Kind kind, const kernel::WorldAccess& access) { return kind < access.kind; });
        if (transition.aligned_ && (current->kind == Kind::ComponentRecord || current->kind == Kind::ComponentField))
        {
            const auto& changes = current->kind == Kind::ComponentRecord
                ? transition.changedRecords_ : transition.changedFields_;
            if (Intersects(current, limit, changes.cbegin(), changes.cend())) return false;
        }
        else if (!shared(current->kind) && !std::all_of(current, limit, unchanged)) return false;
        current = limit;
    }
    return true;
}

WorldQuerySnapshotHandle WorldQueryService::Publish(
    const world::AuthoritativeWorld& world
)
{
    auto candidate = std::make_shared<WorldQuerySnapshot>();
    candidate->lineage_ = lineage_;
    candidate->Publish(world, nextPublication_++);
    WorldQuerySnapshotHandle published = std::move(candidate);
    std::atomic_store_explicit(
        &current_,
        published,
        std::memory_order_release
    );
    return published;
}

world::AuthoritativeWorld WorldQuerySnapshot::ForkWorld(
    const kernel::DeterministicRngSnapshot& rng,
    std::uint64_t tick
) const
{
    kernel::NoteWorldQueryRead({kernel::WorldAccessKind::Everything});
    return world::AuthoritativeWorld(entities_.entities_, components_.components_,
        relations_.relations_, mechanisms_.instances_, scheduledEvents_.inbox_,
        rng.registry_, tick, Revision());
}

WorldQuerySnapshotHandle WorldQueryService::Acquire() const noexcept
{
    return std::atomic_load_explicit(
        &current_,
        std::memory_order_acquire
    );
}

}
