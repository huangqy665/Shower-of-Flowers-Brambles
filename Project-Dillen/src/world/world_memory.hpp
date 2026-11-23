#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "mechanism_ids.hpp"

namespace dillen::world {

class AuthoritativeWorld;
class ComponentStore;

struct WorldMemoryBytes
{
    std::uint64_t exclusive = 0;
    std::uint64_t shared = 0;

    std::uint64_t Total() const noexcept { return exclusive + shared; }
};

struct WorldMemorySection
{
    std::uint64_t records = 0;
    std::uint64_t indexRecords = 0;
    std::uint64_t valueCount = 0;
    std::uint64_t listElements = 0;
    std::uint64_t objectMembers = 0;
    std::uint64_t textCharacters = 0;
    std::array<std::uint64_t, 8> valueKinds{};
    std::uint64_t emptyLists = 0;
    std::uint64_t emptyObjects = 0;
    std::uint64_t maximumValueDepth = 0;
    std::uint64_t vectorCount = 0;
    std::uint64_t emptyVectors = 0;
    std::uint64_t vectorAllocations = 0;
    std::uint64_t standardMapCount = 0;
    std::uint64_t emptyStandardMaps = 0;
    std::uint64_t standardMapEntries = 0;
    std::uint64_t inlineStrings = 0;
    std::uint64_t heapStrings = 0;
    std::uint64_t emptyStrings = 0;
    std::uint64_t sharedOwnershipAllocations = 0;
    std::uint64_t valueStorageReferences = 0;
    std::uint64_t uniqueValueStorages = 0;
    std::uint64_t repeatedValueStorageReferences = 0;
    std::uint64_t logicalValueSlots = 0;
    WorldMemoryBytes structureBytes;
    WorldMemoryBytes indexCapacityBytes;
    WorldMemoryBytes valueCapacityBytes;
    WorldMemoryBytes objectEntryBytes;
    WorldMemoryBytes stringCapacityBytes;
    WorldMemoryBytes standardMapOverheadEstimateBytes;

    WorldMemoryBytes EstimatedBytes() const noexcept;
};

struct WorldMemoryReport
{
    std::uint64_t worldObjectBytes = 0;
    WorldMemorySection entities;
    WorldMemorySection components;
    WorldMemorySection relations;
    WorldMemorySection mechanisms;
    WorldMemorySection algorithmEvents;
    WorldMemorySection rngStreams;

    WorldMemoryBytes EstimatedStorageBytes() const noexcept;
    std::uint64_t TotalEstimatedBytes() const noexcept;
};

struct WorldComponentTypeMemory
{
    kernel::ComponentTypeId type;
    WorldMemorySection memory;
};

struct WorldComponentMemoryBreakdown
{
    std::vector<WorldComponentTypeMemory> types;
    WorldMemorySection unattributed;
};

WorldMemoryReport MeasureWorldMemory(const AuthoritativeWorld& world);
WorldComponentMemoryBreakdown MeasureWorldComponentMemory(const ComponentStore& components);
bool HasStandardMapOverheadEstimate() noexcept;

}
