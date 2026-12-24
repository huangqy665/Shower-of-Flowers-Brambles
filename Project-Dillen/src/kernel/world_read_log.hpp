#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <tuple>
#include <vector>

namespace dillen::kernel {

// What a speculative evaluation observed of the staged world, and what it
// changed.
//
// A parallel Effect Block evaluates its iterations on copies of the staged
// world taken as earlier ones are committed. Before an iteration's result is
// used, everything it observed is checked against everything committed since
// its copy was taken; an iteration that observed any of it is evaluated
// again. The accepted result is therefore the one serial execution produces,
// whatever the thread count.
//
// Keys are coarse where precision would need cooperation the stores cannot
// give: a Component read through the stores is a read of the whole record,
// and a change to which Entities, Components or Mechanisms exist is a write of
// Everything.
enum class WorldAccessKind : std::uint8_t
{
    // Cannot be bounded: conflicts with any write, or with any read.
    Everything,
    // Which Entities, Components and Mechanism instances exist. Only an
    // Everything write changes it, and that already conflicts with every
    // later iteration, so these reads are not kept.
    Topology,
    // a = owner Entity, b = Component type. A read of the record through the
    // stores, which cannot say which field is used.
    ComponentRecord,
    // a = owner Entity, b = Component type, c = field slot.
    ComponentField,
    // a = Relation id.
    RelationRecord,
    // a = Relation type.
    RelationType,
    // a = Relation type, b = source Entity.
    RelationOutgoing,
    // a = Relation type, b = target Entity.
    RelationIncoming,
    // a = Mechanism instance.
    Mechanism,
    ScheduledEvents,
    // a = RNG stream.
    RngStream,
    EntityRecord,
    EntityDefinition,
    EntityType,
    EntityCount,
    EntityAll,
    ComponentOwners,
    ComponentTypes,
    ComponentCount,
    ComponentAll,
    RelationCount,
    RelationAll,
    MechanismDefinition,
    MechanismType,
    MechanismField,
    MechanismRole,
    MechanismCount,
    MechanismAll,
    ComponentColumn
};

struct WorldAccess
{
    WorldAccessKind kind = WorldAccessKind::Everything;
    std::uint64_t a = 0;
    std::uint64_t b = 0;
    std::uint32_t c = 0;

    friend bool operator==(const WorldAccess& left, const WorldAccess& right) noexcept
    {
        return left.kind == right.kind && left.a == right.a && left.b == right.b && left.c == right.c;
    }

    friend bool operator<(const WorldAccess& left, const WorldAccess& right) noexcept
    {
        return std::tie(left.kind, left.a, left.b, left.c) < std::tie(right.kind, right.a, right.b, right.c);
    }
};

// Reads and writes are compared as 64-bit digests of their keys. Two keys
// with one digest can only make an iteration look like it conflicts -- it then
// runs again in order -- so a collision costs time, never a result.
constexpr std::uint64_t DigestWorldAccess(
    WorldAccessKind kind, std::uint64_t a, std::uint64_t b, std::uint32_t c) noexcept
{
    const auto mix = [](std::uint64_t value) {
        value ^= value >> 30;
        value *= 0xBF58476D1CE4E5B9ULL;
        value ^= value >> 27;
        value *= 0x94D049BB133111EBULL;
        value ^= value >> 31;
        return value;
    };
    std::uint64_t hash = mix(static_cast<std::uint64_t>(kind) + 0x9E3779B97F4A7C15ULL);
    hash = mix(hash ^ a);
    hash = mix(hash ^ (b + 0x9E3779B97F4A7C15ULL));
    return mix(hash ^ c);
}

constexpr std::uint64_t DigestWorldAccess(const WorldAccess& access) noexcept
{
    return DigestWorldAccess(access.kind, access.a, access.b, access.c);
}

struct WorldQueryReads
{
    static constexpr std::size_t MaxAccesses = 262144;
    std::vector<WorldAccess> accesses;
    std::size_t sorted = 0;

    bool Record(WorldAccess access)
    {
        if (!accesses.empty() && accesses.back() == access) return true;
        if (accesses.size() == MaxAccesses && sorted < MaxAccesses * 3 / 4)
        {
            std::sort(accesses.begin(), accesses.end());
            accesses.erase(std::unique(accesses.begin(), accesses.end()), accesses.end());
            sorted = accesses.size();
        }
        if (sorted && std::binary_search(accesses.begin(), accesses.begin() + sorted, access)) return true;
        if (accesses.size() == MaxAccesses) return false;
        accesses.push_back(access);
        return true;
    }
    bool tick = false;
    bool revision = false;
    bool publication = false;
};

struct WorldReadLog
{
    // Digests of what was read, in no particular order and with repeats.
    std::vector<std::uint64_t> reads;
    // Something was read whose extent cannot be bounded.
    bool everything = false;
    // A read could not be recorded. The evaluation then counts as having
    // observed everything.
    bool overflowed = false;
    std::optional<WorldQueryReads> query;
};

// The log of the speculative evaluation running on this thread, if any.
inline thread_local WorldReadLog* activeWorldReadLog = nullptr;

inline WorldQueryReads* ActiveWorldQueryReads() noexcept
{
    return activeWorldReadLog && activeWorldReadLog->query ? &*activeWorldReadLog->query : nullptr;
}

// Callable from noexcept readers: a failed append marks the log instead of
// throwing.
inline void NoteWorldRead(WorldAccessKind kind, std::uint64_t a = 0, std::uint64_t b = 0,
    std::uint32_t c = 0) noexcept
{
    WorldReadLog* log = activeWorldReadLog;
    if (!log) return;
    if (kind == WorldAccessKind::Everything)
    {
        log->everything = true;
        return;
    }
    try
    {
        if (log->query)
        {
            if (log->overflowed || log->everything) return;
            if (kind == WorldAccessKind::Topology || kind == WorldAccessKind::RngStream
                || kind > WorldAccessKind::MechanismAll)
            {
                log->everything = true;
                return;
            }
            if (!log->query->Record({kind, a, b, c})) log->overflowed = true;
        }
        else if (kind != WorldAccessKind::Topology)
            log->reads.push_back(DigestWorldAccess(kind, a, b, c));
    }
    catch (...)
    {
        log->overflowed = true;
    }
}

inline void NoteWorldQueryRead(const WorldAccess& query,
    const WorldAccess& replay = {WorldAccessKind::Topology}) noexcept
{
    if (!activeWorldReadLog) return;
    const auto& access = activeWorldReadLog->query ? query : replay;
    NoteWorldRead(access.kind, access.a, access.b, access.c);
}

// Routes this thread's reads into `log` until destroyed. A null log pauses
// recording, for lookups made on the evaluation's behalf rather than by it.
class WorldReadScope
{
public:
    explicit WorldReadScope(WorldReadLog* log) noexcept : previous_(activeWorldReadLog)
    {
        activeWorldReadLog = log;
    }
    ~WorldReadScope() { activeWorldReadLog = previous_; }
    WorldReadScope(const WorldReadScope&) = delete;
    WorldReadScope& operator=(const WorldReadScope&) = delete;

private:
    WorldReadLog* previous_;
};

}
