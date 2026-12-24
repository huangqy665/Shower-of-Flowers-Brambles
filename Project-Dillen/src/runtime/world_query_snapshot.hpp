#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <utility>
#include <vector>

#include "algorithm_inbox.hpp"
#include "authoritative_world.hpp"
#include "mechanism_query_snapshot.hpp"
#include "world_read_log.hpp"

namespace dillen::runtime {

struct WorldQueryStamp
{
    std::uint64_t publication = 0;
    std::uint64_t tick = 0;
    std::uint64_t revision = 0;
};

// Each sub-snapshot holds its store by value. The stores are copy-on-write, so
// publishing is a refcount bump instead of a deep copy plus an index rebuild --
// which made every tick cost O(world) even when the tick changed nothing. The
// snapshot copy is frozen by construction: the Kernel Runtime never writes
// through it, and any write to the authoritative store clones away from the
// payload the snapshot holds.
//
// This is only sound because the stores now maintain every index a snapshot
// exposes, in the order the snapshot used to rebuild them (ascending id, see
// kernel/sorted_id_index.hpp). Rebuilding lazily inside the snapshot is not an
// option: worker threads read published snapshots during algorithm dispatch
// (memo section 3.9), so a lazily-filled index would be a data race.
class EntityQuerySnapshot
{
public:
    using EntityMap = world::EntityRegistry::EntityMap;

    std::size_t Size() const noexcept;
    const world::EntityRecord* Find(kernel::EntityId id) const;
    const std::vector<kernel::EntityId>& FindByDefinition(
        kernel::EntityDefinitionId definition
    ) const;
    const std::vector<kernel::EntityId>& FindByType(
        kernel::EntityTypeId type
    ) const;
    const EntityMap& All() const noexcept;

private:
    friend class WorldQuerySnapshot;

    void Publish(const world::EntityRegistry& entities);

    world::EntityRegistry entities_;
};

class ComponentQuerySnapshot
{
public:
    using ComponentMap = world::ComponentStore::ComponentMap;

    std::size_t Size() const noexcept;
    const world::ComponentRecord* Find(
        kernel::EntityId owner,
        kernel::ComponentTypeId type
    ) const;
    const kernel::SharedMechanismValue* FindFieldHandle(
        kernel::EntityId owner,
        kernel::ComponentTypeId type,
        kernel::ComponentFieldSlotId field
    ) const;
    const kernel::MechanismValue* FindField(
        kernel::EntityId owner,
        kernel::ComponentTypeId type,
        kernel::ComponentFieldSlotId field
    ) const;
    const std::vector<kernel::EntityId>& FindOwners(
        kernel::ComponentTypeId type
    ) const;
    const std::vector<kernel::ComponentTypeId>& FindTypes(
        kernel::EntityId owner
    ) const;
    const ComponentMap& All() const noexcept;

private:
    friend class WorldQuerySnapshot;

    void Publish(const world::ComponentStore& components);

    world::ComponentStore components_;
};

class RelationQuerySnapshot
{
public:
    using RelationMap = world::RelationIndex::RelationMap;

    std::size_t Size() const noexcept;
    const world::RelationRecord* Find(kernel::RelationId id) const;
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
    friend class WorldQuerySnapshot;

    void Publish(const world::RelationIndex& relations);

    world::RelationIndex relations_;
};

// The authoritative Scheduled Event Inbox, made readable by algorithms.
//
// It was previously invisible to them: AlgorithmInvocationContext carried the
// Query, the Mechanism view and the RNG, and nothing else. An algorithm could
// therefore schedule an event but never see, and so never cancel, one it had
// already scheduled -- cancellation takes a sequence number the Inbox assigns
// at commit time, which the VM has no way to learn.
//
// Holding the Inbox by value costs a refcount bump: it is copy-on-write like
// the stores. Pending() is kept ordered by (dueTick, priority, sequence), so
// enumerating it is deterministic without any extra sorting here.
class ScheduledEventQuerySnapshot
{
public:
    std::size_t Size() const noexcept;
    bool Empty() const noexcept;
    const std::vector<kernel::ScheduledAlgorithmEvent>& Pending()
        const noexcept;

private:
    friend class WorldQuerySnapshot;

    void Publish(const kernel::AlgorithmInbox& inbox);

    kernel::AlgorithmInbox inbox_;
};

class WorldQuerySnapshot
{
public:
    bool IsPublished() const noexcept;
    bool SameLineage(const WorldQuerySnapshot& other) const noexcept;
    const WorldQueryStamp& Stamp() const noexcept;
    std::uint64_t Publication() const noexcept;
    std::uint64_t Tick() const noexcept;
    std::uint64_t Revision() const noexcept;
    const EntityQuerySnapshot& Entities() const noexcept;
    const ComponentQuerySnapshot& Components() const noexcept;
    const RelationQuerySnapshot& Relations() const noexcept;
    const kernel::MechanismQuerySnapshot& Mechanisms() const noexcept;
    const ScheduledEventQuerySnapshot& ScheduledEvents() const noexcept;
    world::AuthoritativeWorld ForkWorld(
        const kernel::DeterministicRngSnapshot& rng,
        std::uint64_t tick
    ) const;

private:
    friend class WorldQueryService;
    friend class WorldQueryDependencies;
    friend class WorldQueryTransition;
    struct Lineage {};

    std::array<bool, 5> SharedStores(const WorldQuerySnapshot& other) const noexcept;
    void Publish(
        const world::AuthoritativeWorld& world,
        std::uint64_t publication
    );

    std::shared_ptr<const Lineage> lineage_;
    WorldQueryStamp stamp_;
    EntityQuerySnapshot entities_;
    ComponentQuerySnapshot components_;
    RelationQuerySnapshot relations_;
    kernel::MechanismQuerySnapshot mechanisms_;
    ScheduledEventQuerySnapshot scheduledEvents_;
    bool published_ = false;
};

class WorldQueryTransition
{
public:
    WorldQueryTransition(const WorldQuerySnapshot& prior, const WorldQuerySnapshot& next);

private:
    friend class WorldQueryDependencies;
    const WorldQuerySnapshot& prior_;
    const WorldQuerySnapshot& next_;
    std::array<bool, 5> shared_;
    std::vector<kernel::WorldAccess> changedRecords_;
    std::vector<kernel::WorldAccess> changedFields_;
    bool aligned_ = false;
};

class WorldQueryDependencies
{
public:
    WorldQueryDependencies() { log_.query.emplace(); }
    kernel::WorldReadLog& Log() noexcept { return log_; }
    void Seal();
    bool Unchanged(const WorldQuerySnapshot& prior, const WorldQuerySnapshot& next) const;
    bool Unchanged(const WorldQueryTransition& transition) const;

private:
    kernel::WorldReadLog log_;
    bool sealed_ = false;
};

using WorldQuerySnapshotHandle =
    std::shared_ptr<const WorldQuerySnapshot>;

class WorldQueryService
{
public:
    WorldQueryService() = default;
    WorldQueryService(const WorldQueryService&) = delete;
    WorldQueryService& operator=(const WorldQueryService&) = delete;

    WorldQuerySnapshotHandle Publish(
        const world::AuthoritativeWorld& world
    );
    WorldQuerySnapshotHandle Acquire() const noexcept;

private:
    std::shared_ptr<const WorldQuerySnapshot::Lineage> lineage_ =
        std::make_shared<WorldQuerySnapshot::Lineage>();
    WorldQuerySnapshotHandle current_;
    std::uint64_t nextPublication_ = 1;
};

}
