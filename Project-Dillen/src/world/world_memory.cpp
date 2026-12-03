#include "world_memory.hpp"

#include <algorithm>
#include <set>
#include <string>
#include <variant>
#include <vector>

#include "authoritative_world.hpp"

namespace dillen::world {

namespace {

void Add(WorldMemoryBytes& bytes, std::uint64_t amount, bool shared)
{
    (shared ? bytes.shared : bytes.exclusive) += amount;
}

void Add(WorldMemoryBytes& bytes, const WorldMemoryBytes& addition)
{
    bytes.exclusive += addition.exclusive;
    bytes.shared += addition.shared;
}

template <class Value>
std::uint64_t CapacityBytes(const std::vector<Value>& values, WorldMemorySection& section)
{
    ++section.vectorCount;
    if (values.empty()) ++section.emptyVectors;
    if (values.capacity() != 0) ++section.vectorAllocations;
    return static_cast<std::uint64_t>(values.capacity()) * sizeof(Value);
}

template <class Value>
std::uint64_t CapacityBytes(const kernel::PersistentList<Value>& values, WorldMemorySection& section)
{
    ++section.vectorCount;
    if (values.empty()) ++section.emptyVectors;
    if (values.capacity() == 0) return 0;
    ++section.vectorAllocations;
    return kernel::PersistentList<Value>::HeaderBytes()
        + static_cast<std::uint64_t>(values.capacity()) * sizeof(Value);
}

template <class Value>
struct MsvcTreeNodeLayoutEstimate
{
    void* left;
    void* parent;
    void* right;
    char color;
    char nil;
    Value value;
};

template <class Map>
void MeasureStandardMap(const Map& values, WorldMemorySection& section, bool shared)
{
    ++section.standardMapCount;
    if (values.empty()) ++section.emptyStandardMaps;
    section.standardMapEntries += values.size();
    if (HasStandardMapOverheadEstimate())
    {
        using Value = typename Map::value_type;
        constexpr std::uint64_t nodeBytes = sizeof(MsvcTreeNodeLayoutEstimate<Value>);
        Add(section.standardMapOverheadEstimateBytes,
            nodeBytes + static_cast<std::uint64_t>(values.size()) * (nodeBytes - sizeof(Value)), shared);
    }
}

void MeasureString(const std::string& value, WorldMemorySection& section, bool shared)
{
    section.textCharacters += value.size();
    if (value.empty()) ++section.emptyStrings;
    const auto objectAddress = reinterpret_cast<std::uintptr_t>(&value);
    const auto dataAddress = reinterpret_cast<std::uintptr_t>(value.data());
    if (dataAddress >= objectAddress && dataAddress - objectAddress < sizeof(value))
    {
        ++section.inlineStrings;
        return;
    }
    ++section.heapStrings;
    Add(section.stringCapacityBytes, static_cast<std::uint64_t>(value.capacity()) + 1, shared);
}

void MeasureValue(const kernel::MechanismValue& value,
    WorldMemorySection& section, bool shared, std::uint64_t depth = 0)
{
    struct Work
    {
        const kernel::MechanismValue* value;
        bool shared;
        std::uint64_t depth;
    };
    std::vector<Work> pending{{&value, shared, depth}};
    while (!pending.empty())
    {
        const Work work = pending.back();
        pending.pop_back();
        ++section.valueCount;
        ++section.valueKinds[static_cast<std::size_t>(work.value->Kind())];
        section.maximumValueDepth = std::max(
            section.maximumValueDepth, work.depth);
        if (const auto* text = std::get_if<std::string>(&work.value->data))
        {
            MeasureString(*text, section, work.shared);
        }
        else if (const auto* list =
            std::get_if<kernel::MechanismValue::List>(&work.value->data))
        {
            section.listElements += list->size();
            if (list->empty()) ++section.emptyLists;
            const bool bufferShared = work.shared || list->StorageUseCount() > 1;
            Add(section.valueCapacityBytes, CapacityBytes(*list, section), bufferShared);
            for (auto it = list->rbegin(); it != list->rend(); ++it)
                pending.push_back({&*it, bufferShared, work.depth + 1});
        }
        else if (const auto* object =
            std::get_if<kernel::MechanismValue::Object>(&work.value->data))
        {
            section.objectMembers += object->size();
            if (object->empty()) ++section.emptyObjects;
            ++section.standardMapCount;
            if (object->empty()) ++section.emptyStandardMaps;
            section.standardMapEntries += object->size();
            object->InspectStorage([&](const auto& member,
                const kernel::PersistentStorageVisit& node)
            {
                const bool memberShared = work.shared || node.shared;
                Add(section.standardMapOverheadEstimateBytes,
                    node.bytes - sizeof(member), memberShared);
                Add(section.objectEntryBytes, sizeof(member), memberShared);
                MeasureString(member.first, section, memberShared);
                pending.push_back({&member.second, memberShared, work.depth + 1});
            });
        }
    }
}


void MeasureValues(const std::vector<kernel::MechanismValue>& values,
    WorldMemorySection& section, bool shared)
{
    Add(section.valueCapacityBytes, CapacityBytes(values, section), shared);
    for (const auto& value : values) MeasureValue(value, section, shared);
}

void MeasureEntry(const kernel::SharedMapStorageEntry& entry, WorldMemorySection& section)
{
    Add(section.structureBytes, entry.nodeBytes, entry.nodeShared);
    Add(section.structureBytes, entry.entryBytes, entry.entryShared);
    section.sharedOwnershipAllocations += 2;
}

template <class Map>
void MeasureIndex(const Map& index, WorldMemorySection& section, bool shared)
{
    section.indexRecords += index.size();
    index.InspectStorage([&](const auto& entry, const kernel::SharedMapStorageEntry& storage) {
        MeasureEntry(storage, section);
        Add(section.indexCapacityBytes, CapacityBytes(entry.second, section), storage.entryShared);
    }, shared);
}

}

struct WorldMemoryInspector
{
    static WorldMemorySection Entities(const EntityRegistry& store)
    {
        WorldMemorySection section;
        if (!store.data_) return section;
        const auto& data = *store.data_;
        const bool shared = store.data_.use_count() > 1;
        section.records = data.entities.size();
        Add(section.structureBytes, sizeof(data), shared);
        ++section.sharedOwnershipAllocations;
        data.entities.InspectStorage([&](const auto&, const kernel::SharedMapStorageEntry& entry) {
            MeasureEntry(entry, section);
        }, shared);
        MeasureIndex(data.entitiesByDefinition, section, shared);
        MeasureIndex(data.entitiesByType, section, shared);
        return section;
    }

    static WorldMemorySection Components(const ComponentStore& store)
    {
        WorldMemorySection section;
        if (!store.data_) return section;
        const auto& data = *store.data_;
        const bool shared = store.data_.use_count() > 1;
        section.records = data.components.size();
        Add(section.structureBytes, sizeof(data), shared);
        ++section.sharedOwnershipAllocations;
        std::set<const void*> valueStorages;
        std::set<const void*> payloadStorages;
        data.components.InspectStorage([&](const auto& entry, const kernel::SharedMapStorageEntry& storage) {
            Component(entry.second, storage, section, valueStorages, payloadStorages);
        }, shared);
        MeasureIndex(data.ownersByType, section, shared);
        MeasureIndex(data.typesByOwner, section, shared);
        return section;
    }

    static void Component(const ComponentRecord& component,
        const kernel::SharedMapStorageEntry& storage, WorldMemorySection& section,
        std::set<const void*>& valueStorages, std::set<const void*>& payloadStorages)
    {
        MeasureEntry(storage, section);
        section.logicalValueSlots += component.values.size();
        const void* identity = component.values.StorageIdentity();
        if (identity == nullptr) return;
        ++section.valueStorageReferences;
        if (!valueStorages.insert(identity).second)
        {
            ++section.repeatedValueStorageReferences;
            return;
        }
        ++section.uniqueValueStorages;
        const auto& values = component.values.values_;
        const bool shared = storage.entryShared || component.values.StorageUseCount() > 1;
        ++section.sharedOwnershipAllocations;
        Add(section.structureBytes, values.StorageBytes(), shared);
        Add(section.valueCapacityBytes, CapacityBytes(values.ReadHandles(), section), shared);
        for (const auto& value : values.ReadHandles())
        {
            const auto* owned = value.OwnedValue();
            if (owned == nullptr)
            {
                MeasureValue(value.Read(), section, shared);
                continue;
            }
            if (!payloadStorages.insert(owned).second) continue;
            const bool payloadShared = shared || value.StorageUseCount() > 1;
            ++section.sharedOwnershipAllocations;
            Add(section.structureBytes, sizeof(*owned), payloadShared);
            MeasureValue(*owned, section, payloadShared);
        }
        const auto materialized = values.MaterializedValues();
        if (materialized)
        {
            ++section.sharedOwnershipAllocations;
            Add(section.structureBytes, sizeof(*materialized), shared);
            MeasureValues(*materialized, section, shared);
        }
    }

    static WorldComponentMemoryBreakdown ComponentTypes(const ComponentStore& store)
    {
        WorldComponentMemoryBreakdown report;
        if (!store.data_) return report;
        const auto& data = *store.data_;
        const bool shared = store.data_.use_count() > 1;
        Add(report.unattributed.structureBytes, sizeof(data), shared);
        ++report.unattributed.sharedOwnershipAllocations;
        MeasureIndex(data.typesByOwner, report.unattributed, shared);
        report.types.reserve(data.ownersByType.size());
        data.ownersByType.InspectStorage([&](const auto& entry, const kernel::SharedMapStorageEntry& storage) {
            WorldComponentTypeMemory row;
            row.type = entry.first;
            ++row.memory.indexRecords;
            MeasureEntry(storage, row.memory);
            Add(row.memory.indexCapacityBytes, CapacityBytes(entry.second, row.memory), storage.entryShared);
            report.types.push_back(std::move(row));
        }, shared);
        std::set<const void*> valueStorages;
        std::set<const void*> payloadStorages;
        data.components.InspectStorage([&](const auto& entry, const kernel::SharedMapStorageEntry& storage) {
            const auto type = entry.second.type;
            auto found = std::lower_bound(report.types.begin(), report.types.end(), type,
                [](const WorldComponentTypeMemory& row, kernel::ComponentTypeId candidate) {
                    return row.type < candidate;
                });
            if (found == report.types.end() || found->type != type)
                found = report.types.insert(found, WorldComponentTypeMemory{type, {}});
            ++found->memory.records;
            Component(entry.second, storage, found->memory, valueStorages, payloadStorages);
        }, shared);
        return report;
    }

    static WorldMemorySection Relations(const RelationIndex& store)
    {
        WorldMemorySection section;
        if (!store.data_) return section;
        const auto& data = *store.data_;
        const bool shared = store.data_.use_count() > 1;
        section.records = data.relations.size();
        Add(section.structureBytes, sizeof(data), shared);
        ++section.sharedOwnershipAllocations;
        data.relations.InspectStorage([&](const auto&, const kernel::SharedMapStorageEntry& entry) {
            MeasureEntry(entry, section);
        }, shared);
        MeasureIndex(data.relationsByType, section, shared);
        MeasureIndex(data.outgoing, section, shared);
        MeasureIndex(data.incoming, section, shared);
        return section;
    }

    static WorldMemorySection Mechanisms(const kernel::MechanismInstanceStore& store)
    {
        WorldMemorySection section;
        if (!store.data_) return section;
        const auto& data = *store.data_;
        const bool shared = store.data_.use_count() > 1;
        section.records = data.instances.size();
        Add(section.structureBytes, sizeof(data), shared);
        ++section.sharedOwnershipAllocations;
        data.instances.InspectStorage([&](const auto& entry, const kernel::SharedMapStorageEntry& storage) {
            MeasureEntry(storage, section);
            const auto& instance = entry.second;
            MeasureValues(instance.values, section, storage.entryShared);
            MeasureValues(instance.algorithmState, section, storage.entryShared);
            Add(section.valueCapacityBytes, CapacityBytes(instance.roles, section), storage.entryShared);
            for (const auto& role : instance.roles)
                Add(section.valueCapacityBytes, CapacityBytes(role, section), storage.entryShared);
            Add(section.valueCapacityBytes, CapacityBytes(instance.algorithmContinuations, section), storage.entryShared);
        }, shared);
        MeasureIndex(data.instancesByDefinition, section, shared);
        MeasureIndex(data.instancesByType, section, shared);
        section.indexRecords += data.nextOrdinalByDefinition.size();
        data.nextOrdinalByDefinition.InspectStorage(
            [&](const auto&, const kernel::SharedMapStorageEntry& entry) {
                MeasureEntry(entry, section);
            }, shared);
        return section;
    }

    static WorldMemorySection AlgorithmEvents(const kernel::AlgorithmInbox& store)
    {
        WorldMemorySection section;
        if (!store.data_) return section;
        const auto& data = *store.data_;
        const bool shared = store.data_.use_count() > 1;
        section.records = data.pending.size();
        Add(section.structureBytes, sizeof(data), shared);
        ++section.sharedOwnershipAllocations;
        Add(section.structureBytes, CapacityBytes(data.pending, section), shared);
        for (const auto& event : data.pending) MeasureValue(event.payload, section, shared);
        return section;
    }

    static WorldMemorySection RngStreams(const kernel::DeterministicRngRegistry& store)
    {
        WorldMemorySection section;
        if (!store.data_) return section;
        const auto& data = *store.data_;
        const bool shared = store.data_.use_count() > 1;
        section.records = data.streams.size();
        Add(section.structureBytes, sizeof(data), shared);
        ++section.sharedOwnershipAllocations;
        MeasureStandardMap(data.streams, section, shared);
        Add(section.structureBytes,
            static_cast<std::uint64_t>(data.streams.size())
                * sizeof(kernel::DeterministicRngRegistry::StreamMap::value_type), shared);
        return section;
    }
};

WorldMemoryBytes WorldMemorySection::EstimatedBytes() const noexcept
{
    WorldMemoryBytes bytes;
    Add(bytes, structureBytes);
    Add(bytes, indexCapacityBytes);
    Add(bytes, valueCapacityBytes);
    Add(bytes, objectEntryBytes);
    Add(bytes, stringCapacityBytes);
    return bytes;
}

WorldMemoryBytes WorldMemoryReport::EstimatedStorageBytes() const noexcept
{
    WorldMemoryBytes bytes;
    Add(bytes, entities.EstimatedBytes());
    Add(bytes, components.EstimatedBytes());
    Add(bytes, relations.EstimatedBytes());
    Add(bytes, mechanisms.EstimatedBytes());
    Add(bytes, algorithmEvents.EstimatedBytes());
    Add(bytes, rngStreams.EstimatedBytes());
    return bytes;
}

std::uint64_t WorldMemoryReport::TotalEstimatedBytes() const noexcept
{
    return worldObjectBytes + EstimatedStorageBytes().Total();
}

WorldMemoryReport MeasureWorldMemory(const AuthoritativeWorld& world)
{
    WorldMemoryReport report;
    report.worldObjectBytes = sizeof(world);
    report.entities = WorldMemoryInspector::Entities(world.Entities());
    report.components = WorldMemoryInspector::Components(world.Components());
    report.relations = WorldMemoryInspector::Relations(world.Relations());
    report.mechanisms = WorldMemoryInspector::Mechanisms(world.Mechanisms());
    report.algorithmEvents = WorldMemoryInspector::AlgorithmEvents(world.AlgorithmEvents());
    report.rngStreams = WorldMemoryInspector::RngStreams(world.RngStreams());
    return report;
}

WorldComponentMemoryBreakdown MeasureWorldComponentMemory(const ComponentStore& components)
{
    return WorldMemoryInspector::ComponentTypes(components);
}

bool HasStandardMapOverheadEstimate() noexcept
{
#if defined(_MSVC_STL_VERSION) && _MSVC_STL_VERSION == 143 && _ITERATOR_DEBUG_LEVEL == 0
    return true;
#else
    return false;
#endif
}

}
