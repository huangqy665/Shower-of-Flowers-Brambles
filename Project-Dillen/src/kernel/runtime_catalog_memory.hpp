#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace dillen::kernel {

class FrozenRuntimeCatalog;
struct MechanismValue;

struct RuntimeCatalogMemorySection
{
    std::string name;
    std::uint64_t records = 0;
    std::uint64_t knownPayloadBytes = 0;
    std::uint64_t knownCapacityBytes = 0;
    std::uint64_t vectorElements = 0;
    std::uint64_t vectorCapacity = 0;
    std::uint64_t mapNodes = 0;
    std::uint64_t mapContainers = 0;
    std::uint64_t emptyMaps = 0;
    std::uint64_t stringCharacters = 0;
    std::uint64_t valueNodes = 0;
    std::uint64_t objectCount = 0;
    std::uint64_t listCount = 0;
    std::uint64_t expressionNodes = 0;
    std::uint64_t scopeNodes = 0;
    std::uint64_t predicateNodes = 0;
    std::uint64_t effectNodes = 0;
    std::uint64_t blockNodes = 0;
    std::uint64_t sharedReferences = 0;
    std::uint64_t uniqueSharedObjects = 0;
    std::uint64_t repeatedSharedReferences = 0;
    std::uint64_t uninspectedContainers = 0;
};

struct RuntimeCatalogComponentMemory
{
    std::uint64_t component = 0;
    std::uint32_t schemaVersion = 0;
    std::uint64_t initialValueSlots = 0;
    std::uint64_t initialValueCapacity = 0;
    RuntimeCatalogMemorySection storage;
};

struct RuntimeCatalogMemoryReport
{
    std::vector<RuntimeCatalogMemorySection> sections;
    std::vector<RuntimeCatalogComponentMemory> entityComponents;
    std::uint64_t knownPayloadBytes = 0;
    std::uint64_t knownCapacityBytes = 0;
    static constexpr const char* accounting =
        "Read-only reachable storage lower bound, not OS private bytes. "
        "Payload counts occupied object/container storage; capacity counts reserved storage. "
        "Inline strings are already included in object storage. "
        "Shared pointees are counted once by address across this report, not across other owners. "
        "Shared references count non-null pointer slots reached in distinct visited owners, "
        "not every expanded path; each is either a unique object or a repeated reference. "
        "Entity component details are a non-additive breakdown already in entity_definitions; "
        "they exclude unused component-vector slots and entity-level storage. "
        "Component slot counts are logical; value-array byte counts are deduplicated by storage identity. "
        "Allocator metadata, map links/sentinels, shared control blocks, and uninspected "
        "private indexes are excluded. The inspector's temporary storage is also excluded.";
};

RuntimeCatalogMemoryReport InspectRuntimeCatalogMemory(
    const FrozenRuntimeCatalog& catalog);
RuntimeCatalogMemorySection InspectMechanismValueMemory(
    const MechanismValue& value);

}
