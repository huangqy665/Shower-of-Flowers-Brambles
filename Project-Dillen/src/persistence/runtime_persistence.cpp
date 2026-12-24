#include "runtime_persistence.hpp"

#include <algorithm>
#include <limits>
#include <map>
#include <set>
#include <type_traits>
#include <utility>
#include <vector>

#include "mechanism_schema.hpp"
#include "context_call.hpp"

namespace dillen::persistence {

namespace {

RuntimePersistenceReport Failure(
    RuntimePersistenceStatus status,
    std::string message
)
{
    RuntimePersistenceReport report;
    report.status = status;
    report.message = std::move(message);
    return report;
}

bool ValidReferenceKind(kernel::MechanismReferenceKind kind) noexcept
{
    return kind >= kernel::MechanismReferenceKind::Entity
        && kind <= kernel::MechanismReferenceKind::Relation;
}

bool ValidLifecycle(kernel::MechanismLifecycleState state) noexcept
{
    return state >= kernel::MechanismLifecycleState::Created
        && state <= kernel::MechanismLifecycleState::Failed;
}

bool ValidFaultCode(kernel::AlgorithmFaultCode code) noexcept
{
    return code == kernel::AlgorithmFaultCode::None
        || kernel::IsAuthoritativeAlgorithmFaultCode(code);
}

bool ValidFaultStage(kernel::AlgorithmFaultStage stage) noexcept
{
    return stage >= kernel::AlgorithmFaultStage::Create
        && stage <= kernel::AlgorithmFaultStage::Destroy;
}

bool ValidateReference(
    const kernel::MechanismReference& reference,
    const world::EntityRegistry& entities,
    const kernel::MechanismInstanceStore& mechanisms,
    const kernel::FrozenRuntimeCatalog& catalog,
    bool allowMissingSubjects = false
)
{
    if (!ValidReferenceKind(reference.kind) || reference.value == 0)
    {
        return false;
    }
    switch (reference.kind)
    {
    case kernel::MechanismReferenceKind::Entity:
    {
        const world::EntityRecord* entity = entities.Find(
            kernel::EntityId{reference.value}
        );
        if (!entity && allowMissingSubjects) return reference.type != 0;
        return entity != nullptr
            && (reference.type == 0 || entity->type.value == reference.type);
    }
    case kernel::MechanismReferenceKind::MechanismDefinition:
        return catalog.FindDefinition(
            kernel::MechanismDefinitionId{reference.value}) != nullptr;
    case kernel::MechanismReferenceKind::MechanismInstance:
    {
        const auto* instance = mechanisms.Find(kernel::MechanismInstanceId{reference.value});
        return instance ? (!allowMissingSubjects || instance->type.value == reference.type)
            : allowMissingSubjects && reference.type != 0;
    }
    case kernel::MechanismReferenceKind::StaticDefinition:
    {
        const kernel::CompiledStaticDefinition* definition =
            catalog.FindStaticDefinition(
                kernel::StaticDefinitionId{reference.value}
            );
        return definition != nullptr
            && (reference.type == 0
                || definition->type.value == reference.type);
    }
    case kernel::MechanismReferenceKind::Relation:
    case kernel::MechanismReferenceKind::Resource:
    case kernel::MechanismReferenceKind::Custom:
        return reference.type != 0;
    }
    return false;
}

bool ValidateValueReferences(
    const kernel::MechanismValue& value,
    const world::EntityRegistry& entities,
    const kernel::MechanismInstanceStore& mechanisms,
    const kernel::FrozenRuntimeCatalog& catalog,
    std::size_t depth = 0,
    bool allowMissingSubjects = false,
    std::string* issue = nullptr
)
{
    struct Work { const kernel::MechanismValue* value; std::size_t depth; };
    std::vector<Work> pending{{&value, depth}};
    while (!pending.empty())
    {
        const Work work = pending.back();
        pending.pop_back();
        if (work.depth > 64)
        {
            if (issue) *issue = "Component value exceeds the reference validation depth limit";
            return false;
        }
        if (const auto* ref = std::get_if<kernel::MechanismReference>(
                &work.value->data))
        {
            if (!ValidateReference(*ref, entities, mechanisms, catalog, allowMissingSubjects))
            {
                if (issue)
                    *issue = "Component value contains a dangling authority reference: target="
                        + std::to_string(ref->value) + " type=" + std::to_string(ref->type);
                return false;
            }
        }
        else if (const auto* list = std::get_if<kernel::MechanismValue::List>(
                &work.value->data))
        {
            for (auto it = list->rbegin(); it != list->rend(); ++it)
                pending.push_back({&*it, work.depth + 1});
        }
        else if (const auto* object = std::get_if<kernel::MechanismValue::Object>(
                &work.value->data))
        {
            for (auto it = object->rbegin(); it != object->rend(); ++it)
                pending.push_back({&it->second, work.depth + 1});
        }
    }
    return true;
}


bool ValidCommand(const kernel::WorldCommand& command)
{
    return std::visit(
        [](const auto& operation) -> bool
        {
            using Operation = std::decay_t<decltype(operation)>;
            if constexpr (std::is_same_v<
                    Operation,
                    kernel::EntityCreateCommand>
                || std::is_same_v<Operation, kernel::EntityInstantiateCommand>)
            {
                return static_cast<bool>(operation.definition);
            }
            else if constexpr (std::is_same_v<
                    Operation,
                    kernel::ComponentSetFieldCommand>)
            {
                return operation.owner
                    && operation.component
                    && operation.field;
            }
            else if constexpr (std::is_same_v<
                    Operation,
                    kernel::RelationAddCommand>)
            {
                return operation.type && operation.source && operation.target;
            }
            else if constexpr (std::is_same_v<
                    Operation,
                    kernel::RelationRemoveCommand>)
            {
                return static_cast<bool>(operation.relation);
            }
            else if constexpr (std::is_same_v<
                    Operation,
                    kernel::MechanismSpawnCommand>)
            {
                return static_cast<bool>(operation.spawn);
            }
            else if constexpr (std::is_same_v<
                    Operation,
                    kernel::MechanismCommand>)
            {
                return operation.target
                    && std::visit(
                        [](const auto& mechanismOperation) -> bool
                        {
                            using MechanismOperation = std::decay_t<
                                decltype(mechanismOperation)>;
                            if constexpr (std::is_same_v<
                                    MechanismOperation,
                                    kernel::MechanismSetFieldOperation>)
                            {
                                return static_cast<bool>(
                                    mechanismOperation.field
                                );
                            }
                            else if constexpr (std::is_same_v<
                                    MechanismOperation,
                                    kernel::MechanismReplaceAlgorithmStateOperation>)
                            {
                                return true;
                            }
                            else if constexpr (std::is_same_v<
                                    MechanismOperation,
                                    kernel::MechanismTransitionLifecycleOperation>)
                            {
                                return ValidLifecycle(
                                    mechanismOperation.target
                                );
                            }
                            else if constexpr (std::is_same_v<
                                    MechanismOperation,
                                    kernel::MechanismRecordAlgorithmFaultOperation>)
                            {
                                return mechanismOperation.code
                                        != kernel::AlgorithmFaultCode::None
                                    && ValidFaultCode(mechanismOperation.code)
                                    && ValidFaultStage(mechanismOperation.stage);
                            }
                            return true;
                        },
                        operation.operation
                    );
            }
            else if constexpr (std::is_same_v<
                    Operation,
                    kernel::ScheduledEventScheduleCommand>)
            {
                return operation.type && operation.dueTick != 0;
            }
            else if constexpr (std::is_same_v<
                    Operation,
                    kernel::ScheduledEventCancelCommand>)
            {
                return operation.sequence != 0;
            }
            else if constexpr (std::is_same_v<
                    Operation,
                    kernel::RngStreamCreateCommand>)
            {
                return static_cast<bool>(operation.stream);
            }
            else if constexpr (std::is_same_v<
                    Operation,
                    kernel::RngStreamAdvanceCommand>)
            {
                return operation.stream && operation.count != 0;
            }
            else if constexpr (std::is_same_v<
                    Operation,
                    kernel::InvokeCapabilityCommand>)
            {
                return operation.capability
                    && operation.deliveryType
                    && operation.dueTick != 0
                    && operation.capabilityVersion != 0;
            }
            else
            {
                return static_cast<bool>(operation.entity);
            }
        },
        command.payload
    );
}

}

bool RuntimePersistenceService::BuildCandidate(
    const RuntimeSaveImage& image,
    const kernel::FrozenRuntimeCatalog& catalog,
    world::AuthoritativeWorld& world,
    kernel::WorldCommandQueue& commands,
    std::uint64_t& nextFactSequence,
    std::string& message
)
{
    world::EntityRegistry entities;
    for (const world::EntityRecord& record : image.entities)
    {
        const kernel::CompiledEntityDefinition* definition =
            catalog.FindEntityDefinition(record.definition);
        if (!record.id
            || definition == nullptr
            || definition->type != record.type
            || record.id != kernel::StableEntityId(
                record.definition,
                record.creationOrdinal)
            || !entities.Mutable().entities.emplace(
                    record.id, record).second)
        {
            message = "Entity state is incompatible with the Runtime "
                "Catalog: " + catalog.Describe(record.definition);
            return false;
        }
    }
    // Walking the primary map yields ascending ids, which is exactly the order
    // the secondary indexes are contracted to hold (kernel/sorted_id_index.hpp),
    // so a plain push_back rebuilds them correctly and in one pass.
    for (const auto& entry : entities.Read().entities)
    {
        entities.Mutable().entitiesByDefinition[entry.second.definition]
            .push_back(entry.first);
        entities.Mutable().entitiesByType[entry.second.type].push_back(
            entry.first);
    }

    world::ComponentStore components;
    for (const world::ComponentRecord& record : image.components)
    {
        const kernel::CompiledComponentLayout* layout =
            catalog.FindComponentLayout(record.type, record.schemaVersion);
        if (!record.owner
            || !record.type
            || entities.Find(record.owner) == nullptr
            || layout == nullptr
            || layout->fields.size() != record.values.size())
        {
            message = "Component state is incompatible with the Runtime "
                "Catalog: " + catalog.Describe(record.type);
            return false;
        }
        for (std::size_t index = 0; index < record.values.size(); ++index)
        {
            if (!kernel::MechanismValueMatchesSchema(
                    layout->fields[index],
                    record.values[index]))
            {
                message = "Component field value violates its frozen layout";
                return false;
            }
        }
        const world::ComponentStore::ComponentKey key{
            record.owner,
            record.type
        };
        if (!components.Mutable().components.emplace(key, record).second)
        {
            message = "Component state contains a duplicate key";
            return false;
        }
    }
    for (const auto& entry : components.Read().components)
    {
        components.Mutable().ownersByType[entry.second.type].push_back(
            entry.second.owner
        );
        components.Mutable().typesByOwner[entry.second.owner].push_back(
            entry.second.type
        );
    }
    for (const auto& entry : entities.Read().entities)
    {
        const kernel::CompiledEntityDefinition* definition =
            catalog.FindEntityDefinition(entry.second.definition);
        for (const kernel::CompiledEntityComponentDefinition& required
            : definition->components)
        {
            const world::ComponentRecord* component = components.Find(
                entry.first,
                required.type
            );
            if (component == nullptr
                || component->schemaVersion != required.schemaVersion)
            {
                message = "Entity state is missing a required Component";
                return false;
            }
        }
    }

    world::RelationIndex relations;
    for (const world::RelationRecord& record : image.relations)
    {
        if (!record.id
            || !record.type
            || entities.Find(record.source) == nullptr
            || entities.Find(record.target) == nullptr
            || record.id != kernel::StableRelationId(
                record.type,
                record.source,
                record.target)
            || !relations.Mutable().relations.emplace(
                    record.id, record).second)
        {
            message = "Relation state is invalid or references a missing Entity";
            return false;
        }
    }
    for (const auto& entry : relations.Read().relations)
    {
        const world::RelationRecord& record = entry.second;
        relations.Mutable().relationsByType[record.type].push_back(record.id);
        relations.Mutable().outgoing[{record.type, record.source}]
            .push_back(record.id);
        relations.Mutable().incoming[{record.type, record.target}]
            .push_back(record.id);
    }

    kernel::MechanismInstanceStore mechanisms;
    mechanisms.Mutable().nextOrdinalByDefinition =
        image.nextMechanismOrdinalByDefinition;
    for (const auto& next : mechanisms.Read().nextOrdinalByDefinition)
    {
        if (catalog.FindDefinition(next.first) == nullptr)
        {
            message = "Mechanism ordinal state names an unknown "
                "Definition: " + catalog.Describe(next.first);
            return false;
        }
    }
    for (const kernel::MechanismInstance& instance : image.mechanisms)
    {
        const kernel::CompiledMechanismDefinition* definition =
            catalog.FindDefinition(instance.definition);
        const kernel::CompiledMechanismLayout* layout =
            catalog.FindLayout(instance.type, instance.schemaVersion);
        const kernel::AlgorithmDescriptor* algorithm = instance.algorithm
            ? catalog.FindAlgorithm(
                instance.algorithm,
                instance.algorithmVersion)
            : nullptr;
        const kernel::CompiledControlledScriptProgram* script =
            catalog.FindControlledScriptProgram(instance.definition);
        const auto nextOrdinal =
            mechanisms.Read().nextOrdinalByDefinition.find(
            instance.definition
        );
        if (!instance.id
            || definition == nullptr
            || layout == nullptr
            || definition->type != instance.type
            || definition->schemaVersion != instance.schemaVersion
            || definition->algorithm != instance.algorithm
            || definition->algorithmVersion != instance.algorithmVersion
            || instance.id != kernel::StableMechanismInstanceId(
                instance.definition,
                instance.creationOrdinal)
            || instance.values.size() != layout->fields.size()
            || instance.roles.size() != layout->roles.size()
            || (algorithm != nullptr
                && algorithm->backend == kernel::AlgorithmBackend::Script
                && (script == nullptr
                    || !kernel::IsValidControlledScriptRuntimeState(
                        *script,
                        instance.algorithmState,
                        instance.algorithmContinuations,
                        algorithm->executionPolicy.scriptMemoryLimitBytes)))
            || ((algorithm == nullptr
                    || algorithm->backend != kernel::AlgorithmBackend::Script)
                && !instance.algorithmContinuations.empty())
            || !ValidLifecycle(instance.lifecycle)
            || !ValidFaultCode(instance.algorithmFault.code)
            || !ValidFaultStage(instance.algorithmFault.stage)
            || (instance.algorithmFault.isolated
                && (instance.algorithmFault.code
                        == kernel::AlgorithmFaultCode::None
                    || instance.algorithmFault.failureCount == 0
                    || instance.algorithmFault.tick > image.worldTick))
            || (!instance.algorithmFault.isolated
                && (instance.algorithmFault.code
                        != kernel::AlgorithmFaultCode::None
                    || instance.algorithmFault.failureCount != 0
                    || instance.algorithmFault.tick != 0))
            || instance.updatedTick < instance.createdTick
            || instance.updatedTick > image.worldTick
            || nextOrdinal == mechanisms.Read().nextOrdinalByDefinition.end()
            || nextOrdinal->second <= instance.creationOrdinal
            || !mechanisms.Mutable().instances.emplace(
                    instance.id, instance).second)
        {
            message = "Mechanism state is incompatible with its frozen "
                "Definition: " + catalog.Describe(instance.definition);
            return false;
        }
        for (std::size_t index = 0; index < instance.values.size(); ++index)
        {
            if (!kernel::MechanismValueMatchesSchema(
                    layout->fields[index],
                    instance.values[index]))
            {
                message = "Mechanism field value violates its frozen layout";
                return false;
            }
        }
        for (std::size_t index = 0; index < instance.roles.size(); ++index)
        {
            const kernel::MechanismRoleSchema& role = layout->roles[index];
            const auto& references = instance.roles[index];
            if (references.size() < role.minimumCount
                || (role.maximumCount
                    && references.size() > *role.maximumCount))
            {
                message = "Mechanism role cardinality violates its frozen layout";
                return false;
            }
            for (const kernel::MechanismReference& reference : references)
            {
                if (reference.kind != role.referenceKind
                    || (role.referenceType
                        && reference.type != *role.referenceType))
                {
                    message = "Mechanism role reference violates its frozen layout";
                    return false;
                }
            }
        }
    }
    for (const auto& entry : mechanisms.Read().instances)
    {
        const kernel::MechanismInstance& instance = entry.second;
        mechanisms.Mutable().instancesByDefinition[instance.definition]
            .push_back(
            instance.id
        );
        mechanisms.Mutable().instancesByType[instance.type].push_back(
            instance.id);
    }

    for (const auto& entry : components.Read().components)
    {
        const auto& record = entry.second;
        for (std::size_t index = 0; index < record.values.size(); ++index)
        {
            if (!ValidateValueReferences(record.values[index], entities, mechanisms, catalog, 0, false, &message))
            {
                const auto* layout = catalog.FindComponentLayout(record.type, record.schemaVersion);
                message += " owner=" + std::to_string(record.owner.value) + " field="
                    + catalog.Describe(record.type) + "." + layout->fields[index].name;
                return false;
            }
        }
    }
    for (const auto& entry : mechanisms.Read().instances)
    {
        const kernel::MechanismInstance& instance = entry.second;
        for (const kernel::MechanismValue& value : instance.values)
        {
            if (!ValidateValueReferences(value, entities, mechanisms, catalog))
            {
                message = "Mechanism value contains a dangling authority reference";
                return false;
            }
        }
        for (const auto& role : instance.roles)
        {
            for (const kernel::MechanismReference& reference : role)
            {
                if (!ValidateReference(reference, entities, mechanisms, catalog))
                {
                    message = "Mechanism role contains a dangling authority reference";
                    return false;
                }
            }
        }
        for (const kernel::MechanismValue& value : instance.algorithmState)
        {
            if (!ValidateValueReferences(value, entities, mechanisms, catalog))
            {
                message = "Algorithm state contains a dangling authority reference";
                return false;
            }
        }
    }

    kernel::AlgorithmInbox inbox;
    inbox.Mutable().pending = image.scheduledInbox;
    inbox.Mutable().nextSequence = image.nextScheduledEventSequence;
    std::set<std::uint64_t> inboxSequences;
    std::uint64_t maximumInboxSequence = 0;
    for (const kernel::ScheduledAlgorithmEvent& event : inbox.Read().pending)
    {
        if (event.sequence == 0
            || !event.type
            || (event.type == kernel::ContextCallEventType()
                ? !kernel::ValidateContextCall(event, catalog)
                : event.dueTick <= image.worldTick)
            || (event.target && mechanisms.Find(event.target) == nullptr)
            || !ValidateValueReferences(
                event.payload,
                entities,
                mechanisms,
                catalog,
                0,
                event.type == kernel::ContextCallEventType())
            || !inboxSequences.insert(event.sequence).second)
        {
            message = "Scheduled Algorithm Inbox contains an invalid event";
            return false;
        }
        maximumInboxSequence = std::max(maximumInboxSequence, event.sequence);
    }
    if (inbox.Read().nextSequence == 0
        || inbox.Read().nextSequence <= maximumInboxSequence)
    {
        message = "Scheduled Algorithm Inbox sequence regressed";
        return false;
    }
    inbox.SortPending();

    kernel::DeterministicRngRegistry rngStreams;
    for (const kernel::DeterministicRngStream& stream : image.rngStreams)
    {
        if (!stream.id
            || !rngStreams.Mutable().streams.emplace(
                    stream.id, stream).second)
        {
            message = "RNG Registry contains an invalid or duplicate stream";
            return false;
        }
    }

    kernel::WorldCommandQueue commandQueue;
    commandQueue.pending_ = image.commandQueue;
    commandQueue.nextSequence_ = image.nextCommandSequence;
    std::set<std::uint64_t> commandSequences;
    std::uint64_t maximumCommandSequence = 0;
    for (const kernel::QueuedWorldTransaction& queued : commandQueue.pending_)
    {
        if (queued.sequence == 0
            || !commandSequences.insert(queued.sequence).second
            || !std::all_of(
                queued.transaction.commands.begin(),
                queued.transaction.commands.end(),
                ValidCommand))
        {
            message = "World Command Queue contains an invalid transaction";
            return false;
        }
        maximumCommandSequence = std::max(
            maximumCommandSequence,
            queued.sequence
        );
    }
    if (commandQueue.nextSequence_ == 0
        || commandQueue.nextSequence_ <= maximumCommandSequence)
    {
        message = "World Command Queue sequence regressed";
        return false;
    }
    if (image.nextFactSequence == 0)
    {
        message = "Fact Stream sequence is invalid";
        return false;
    }

    world = world::AuthoritativeWorld(
        std::move(entities),
        std::move(components),
        std::move(relations),
        std::move(mechanisms),
        std::move(inbox),
        std::move(rngStreams),
        image.worldTick,
        image.worldRevision
    );
    commands = std::move(commandQueue);
    nextFactSequence = image.nextFactSequence;
    return true;
}

RuntimePersistenceReport::operator bool() const noexcept
{
    return status == RuntimePersistenceStatus::Completed;
}

RuntimeSaveIdentity RuntimePersistenceService::IdentityFor(
    const kernel::FrozenRuntimeCatalog& catalog
)
{
    RuntimeSaveIdentity identity;
    identity.ruleset = catalog.ActiveRuleset();
    identity.rulesetVersion = catalog.ActiveRulesetVersion();
    identity.rulesetExtensions = catalog.RulesetExtensions();
    identity.rulesetFingerprint = catalog.Fingerprint();
    identity.packageLock = catalog.LockedPackages().Entries();
    identity.sourceLock = catalog.LockedSources().Entries();
    identity.sourceMapDigest = catalog.LockedSources().SourceMapDigest();
    return identity;
}

RuntimePersistenceReport RuntimePersistenceService::Capture(
    const runtime::KernelRuntime& runtime,
    RuntimeSaveImage& output
) const
{
    if (!runtime.catalog_.IsFrozen())
    {
        return Failure(
            RuntimePersistenceStatus::RuntimeCatalogNotFrozen,
            "Frozen Runtime Catalog is required for persistence"
        );
    }
    RuntimeSaveImage image;
    image.identity = IdentityFor(runtime.catalog_);
    image.worldTick = runtime.world_.tick_;
    image.worldRevision = runtime.world_.revision_;
    for (const auto& entry : runtime.world_.entities_.Read().entities)
    {
        image.entities.push_back(entry.second);
    }
    for (const auto& entry : runtime.world_.components_.Read().components)
    {
        image.components.push_back(entry.second);
    }
    for (const auto& entry : runtime.world_.relations_.Read().relations)
    {
        image.relations.push_back(entry.second);
    }
    for (const auto& entry : runtime.world_.mechanisms_.Read().instances)
    {
        image.mechanisms.push_back(entry.second);
    }
    image.nextMechanismOrdinalByDefinition =
        runtime.world_.mechanisms_.Read().nextOrdinalByDefinition;
    image.scheduledInbox = runtime.world_.algorithmInbox_.Read().pending;
    image.nextScheduledEventSequence =
        runtime.world_.algorithmInbox_.Read().nextSequence;
    for (const auto& entry : runtime.world_.rngStreams_.Read().streams)
    {
        image.rngStreams.push_back(entry.second);
    }
    image.commandQueue = runtime.commands_.pending_;
    image.nextCommandSequence = runtime.commands_.nextSequence_;
    image.nextFactSequence = runtime.events_.nextSequence_;

    world::AuthoritativeWorld candidateWorld;
    kernel::WorldCommandQueue candidateCommands;
    std::uint64_t candidateFactSequence = 0;
    std::string message;
    if (!BuildCandidate(
            image,
            runtime.catalog_,
            candidateWorld,
            candidateCommands,
            candidateFactSequence,
            message))
    {
        return Failure(
            RuntimePersistenceStatus::InvalidWorldState,
            std::move(message)
        );
    }
    output = std::move(image);
    return {};
}

RuntimePersistenceReport RuntimePersistenceService::Save(
    const runtime::KernelRuntime& runtime,
    std::vector<std::uint8_t>& output
) const
{
    RuntimeSaveImage image;
    RuntimePersistenceReport report = Capture(runtime, image);
    if (!report)
    {
        return report;
    }
    report.codec = RuntimeSaveCodec{}.Encode(image, output);
    if (!report.codec)
    {
        report.status = RuntimePersistenceStatus::CodecFailed;
        report.message = report.codec.message;
    }
    return report;
}

RuntimePersistenceReport RuntimePersistenceService::Restore(
    runtime::KernelRuntime& runtime,
    RuntimeSaveImage image,
    const RuntimeMigrationRegistry* migrations
) const
{
    if (!runtime.catalog_.IsFrozen())
    {
        return Failure(
            RuntimePersistenceStatus::RuntimeCatalogNotFrozen,
            "Frozen Runtime Catalog is required for persistence"
        );
    }
    const RuntimeSaveIdentity target = IdentityFor(runtime.catalog_);
    RuntimePersistenceReport report;
    if (!SameRuntimeSaveIdentity(image.identity, target))
    {
        if (migrations == nullptr)
        {
            return Failure(
                RuntimePersistenceStatus::IdentityMismatch,
                "Save Package Lock, Source Lock, Ruleset or format is incompatible"
            );
        }
        report.migration = migrations->Migrate(image, target);
        if (!report.migration)
        {
            report.status = RuntimePersistenceStatus::MigrationFailed;
            report.message = report.migration.message;
            return report;
        }
    }

    world::AuthoritativeWorld candidateWorld;
    kernel::WorldCommandQueue candidateCommands;
    std::uint64_t nextFactSequence = 0;
    if (!BuildCandidate(
            image,
            runtime.catalog_,
            candidateWorld,
            candidateCommands,
            nextFactSequence,
            report.message))
    {
        report.status = RuntimePersistenceStatus::InvalidWorldState;
        return report;
    }

    runtime.world_ = std::move(candidateWorld);
    runtime.commands_ = std::move(candidateCommands);
    runtime.events_.pending_.clear();
    runtime.events_.nextSequence_ = nextFactSequence;
    runtime.pendingAlgorithmEvents_.clear();
    runtime.lastAlgorithmEventSequence_ = nextFactSequence - 1;
    runtime.lastCreateAlgorithms_ = {};
    runtime.lastTickAlgorithms_ = {};
    runtime.lastEventAlgorithms_ = {};
    runtime.lastCommandAlgorithms_ = {};
    runtime.lastDestroyAlgorithms_ = {};
    runtime.PublishSnapshots();
    return report;
}

RuntimePersistenceReport RuntimePersistenceService::Load(
    runtime::KernelRuntime& runtime,
    const std::vector<std::uint8_t>& bytes,
    const RuntimeMigrationRegistry* migrations
) const
{
    RuntimeSaveImage image;
    RuntimePersistenceReport report;
    report.codec = RuntimeSaveCodec{}.Decode(bytes, image);
    if (!report.codec)
    {
        report.status = RuntimePersistenceStatus::CodecFailed;
        report.message = report.codec.message;
        return report;
    }
    RuntimePersistenceReport restored = Restore(
        runtime,
        std::move(image),
        migrations
    );
    restored.codec = report.codec;
    return restored;
}

}
