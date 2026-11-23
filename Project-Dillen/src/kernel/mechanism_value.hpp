#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <type_traits>
#include <variant>
#include <vector>

#include "persistent_collections.hpp"

namespace dillen::kernel {

enum class MechanismReferenceKind
{
    Entity,
    MechanismDefinition,
    MechanismInstance,
    Resource,
    Custom,
    StaticDefinition,
    Relation
};

struct MechanismReference
{
    MechanismReferenceKind kind = MechanismReferenceKind::Entity;
    std::uint64_t type = 0;
    std::uint64_t value = 0;
};

bool operator==(
    const MechanismReference& first,
    const MechanismReference& second
) noexcept;
bool operator!=(
    const MechanismReference& first,
    const MechanismReference& second
) noexcept;

enum class MechanismValueKind
{
    Null,
    Boolean,
    Integer,
    Decimal,
    String,
    Reference,
    List,
    Object
};

struct MechanismValue
{
    // Structurally shared: copying a List or Object is O(1) and versions of
    // one collection share whatever they have in common. Iteration order,
    // equality and every read are those of std::vector / std::map; writes go
    // through operator[], at(), Mutable() or the insert/erase members.
    using List = PersistentList<MechanismValue>;
    using Object = PersistentMap<std::string, MechanismValue>;
    using Storage = std::variant<
        std::monostate,
        bool,
        std::int64_t,
        double,
        std::string,
        MechanismReference,
        List,
        Object
    >;

    MechanismValue() = default;
    explicit MechanismValue(bool value);
    explicit MechanismValue(std::int64_t value);
    explicit MechanismValue(double value);
    explicit MechanismValue(std::string value);
    explicit MechanismValue(const char* value);
    explicit MechanismValue(MechanismReference value);
    explicit MechanismValue(List value);
    explicit MechanismValue(Object value);

    MechanismValueKind Kind() const noexcept;
    bool IsScalar() const noexcept;

    Storage data;
};

bool operator==(
    const MechanismValue& first,
    const MechanismValue& second
);
bool operator!=(
    const MechanismValue& first,
    const MechanismValue& second
);

// Vectors of values, commands and events grow by moving only if this holds;
// otherwise every reallocation copies each element.
static_assert(std::is_nothrow_move_constructible_v<MechanismValue>,
    "MechanismValue must move without throwing");

// Whether `value` holds, at any depth, a List stored in `buffer`.
template <>
struct PersistentBufferReach<MechanismValue>
{
    static bool Reaches(const MechanismValue& value, const void* buffer);
};

}
