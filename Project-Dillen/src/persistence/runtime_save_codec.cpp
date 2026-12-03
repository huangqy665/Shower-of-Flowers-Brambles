#include "runtime_save_codec.hpp"

#include <algorithm>
#include <cstring>
#include <limits>
#include <type_traits>
#include <utility>
#include <vector>
#include <variant>

namespace dillen::persistence {

namespace {

constexpr std::uint8_t kSaveMagic[] = {
    'D', 'I', 'L', 'S', 'A', 'V', 'E', 0
};
constexpr std::uint8_t kFactMagic[] = {
    'D', 'I', 'L', 'F', 'A', 'C', 'T', 0
};
constexpr std::uint32_t kMaximumContainerItems = 16U * 1024U * 1024U;
constexpr std::uint32_t kMaximumStringBytes = 16U * 1024U * 1024U;
constexpr std::size_t kMaximumValueDepth = 64;

// ─────────────────────────────────────────────────────────────────────────
// Frozen on-disk variant tags (Demo 0.2 Kernel Contract Freeze).
//
// Three std::variant types are serialised by writing `.index()` straight out
// as the on-disk / on-wire discriminator:
//
//   kernel::MechanismCommandOperation -> WriteMechanismCommand
//   kernel::WorldCommandPayload       -> WriteWorldCommand
//   kernel::WorldEventPayload         -> WriteWorldEventPayload (Fact Stream,
//                                        i.e. the deterministic replay checksum)
//
// That makes each alternative's POSITION part of the save format and of the
// replay checksum. Inserting an alternative anywhere but the end, or
// reordering two of them, silently rewrites every existing save and shifts
// every replay checksum -- with no compile error and no guaranteed test
// failure.
//
// The asserts below pin every position. Adding an alternative at the END is
// still fine and needs one new assert; anything else stops the build here, on
// purpose. If a reorder is genuinely intended, it is a save-format break:
// bump kCurrentRuntimeSaveFormatVersion, provide a migration, and update
// memo section 4.2.
// ─────────────────────────────────────────────────────────────────────────

template <class T, class Variant>
struct VariantAlternativeIndex;

template <class T, class... Rest>
struct VariantAlternativeIndex<T, std::variant<T, Rest...>>
{
    static constexpr std::size_t value = 0;
};

template <class T, class First, class... Rest>
struct VariantAlternativeIndex<T, std::variant<First, Rest...>>
{
    static constexpr std::size_t value =
        1 + VariantAlternativeIndex<T, std::variant<Rest...>>::value;
};

// A type that is not an alternative recurses to std::variant<>, which has no
// specialisation -- that is the compile error, by design.

template <class T, class Variant, std::size_t Expected>
inline constexpr bool kVariantTagIs =
    VariantAlternativeIndex<T, Variant>::value == Expected;

#define DILLEN_FROZEN_VARIANT_TAG(Alternative, Variant, Expected)             \
    static_assert(                                                            \
        kVariantTagIs<Alternative, Variant, Expected>,                        \
        "frozen on-disk tag for " #Alternative " in " #Variant                \
        " moved; see the note above -- this is a save-format break"           \
    )

// kernel::MechanismCommandOperation -- 7 alternatives, tags 0..6.
DILLEN_FROZEN_VARIANT_TAG(
    kernel::MechanismSetFieldOperation, kernel::MechanismCommandOperation, 0);
DILLEN_FROZEN_VARIANT_TAG(
    kernel::MechanismTransitionLifecycleOperation,
    kernel::MechanismCommandOperation, 1);
DILLEN_FROZEN_VARIANT_TAG(
    kernel::MechanismCompleteAlgorithmCreateOperation,
    kernel::MechanismCommandOperation, 2);
DILLEN_FROZEN_VARIANT_TAG(
    kernel::MechanismRecordAlgorithmFaultOperation,
    kernel::MechanismCommandOperation, 3);
DILLEN_FROZEN_VARIANT_TAG(
    kernel::MechanismClearAlgorithmFaultOperation,
    kernel::MechanismCommandOperation, 4);
DILLEN_FROZEN_VARIANT_TAG(
    kernel::MechanismDestroyOperation,
    kernel::MechanismCommandOperation, 5);
DILLEN_FROZEN_VARIANT_TAG(
    kernel::MechanismReplaceAlgorithmStateOperation,
    kernel::MechanismCommandOperation, 6);
DILLEN_FROZEN_VARIANT_TAG(kernel::MechanismAddFieldOperation,
    kernel::MechanismCommandOperation, 7);
static_assert(
    std::variant_size_v<kernel::MechanismCommandOperation> == 8,
    "MechanismCommandOperation gained an alternative; pin its tag above"
);

DILLEN_FROZEN_VARIANT_TAG(
    kernel::EntityCreateCommand, kernel::WorldCommandPayload, 0);
DILLEN_FROZEN_VARIANT_TAG(
    kernel::ComponentSetFieldCommand, kernel::WorldCommandPayload, 1);
DILLEN_FROZEN_VARIANT_TAG(
    kernel::RelationAddCommand, kernel::WorldCommandPayload, 2);
DILLEN_FROZEN_VARIANT_TAG(
    kernel::RelationRemoveCommand, kernel::WorldCommandPayload, 3);
DILLEN_FROZEN_VARIANT_TAG(
    kernel::MechanismSpawnCommand, kernel::WorldCommandPayload, 4);
DILLEN_FROZEN_VARIANT_TAG(
    kernel::MechanismCommand, kernel::WorldCommandPayload, 5);
DILLEN_FROZEN_VARIANT_TAG(
    kernel::ScheduledEventScheduleCommand, kernel::WorldCommandPayload, 6);
DILLEN_FROZEN_VARIANT_TAG(
    kernel::ScheduledEventCancelCommand, kernel::WorldCommandPayload, 7);
DILLEN_FROZEN_VARIANT_TAG(
    kernel::RngStreamCreateCommand, kernel::WorldCommandPayload, 8);
DILLEN_FROZEN_VARIANT_TAG(
    kernel::RngStreamAdvanceCommand, kernel::WorldCommandPayload, 9);
DILLEN_FROZEN_VARIANT_TAG(
    kernel::InvokeCapabilityCommand, kernel::WorldCommandPayload, 10);
DILLEN_FROZEN_VARIANT_TAG(
    kernel::EntityDestroyCommand, kernel::WorldCommandPayload, 11);
DILLEN_FROZEN_VARIANT_TAG(
    kernel::EntityInstantiateCommand, kernel::WorldCommandPayload, 12);
static_assert(
    std::variant_size_v<kernel::WorldCommandPayload> == 13,
    "WorldCommandPayload gained an alternative; pin its tag above"
);

// kernel::WorldEventPayload -- 20 alternatives, tags 0..19. Never read back,
// but it encodes the Fact Stream the replay checksum is taken over, so the
// positions are just as frozen as the save ones.
DILLEN_FROZEN_VARIANT_TAG(
    kernel::WorldTransactionCommittedEvent, kernel::WorldEventPayload, 0);
DILLEN_FROZEN_VARIANT_TAG(
    kernel::WorldTransactionRejectedEvent, kernel::WorldEventPayload, 1);
DILLEN_FROZEN_VARIANT_TAG(
    kernel::EntityCreatedChange, kernel::WorldEventPayload, 2);
DILLEN_FROZEN_VARIANT_TAG(
    kernel::ComponentAttachedChange, kernel::WorldEventPayload, 3);
DILLEN_FROZEN_VARIANT_TAG(
    kernel::ComponentFieldChange, kernel::WorldEventPayload, 4);
DILLEN_FROZEN_VARIANT_TAG(
    kernel::RelationAddedChange, kernel::WorldEventPayload, 5);
DILLEN_FROZEN_VARIANT_TAG(
    kernel::RelationRemovedChange, kernel::WorldEventPayload, 6);
DILLEN_FROZEN_VARIANT_TAG(
    kernel::MechanismSpawnedChange, kernel::WorldEventPayload, 7);
DILLEN_FROZEN_VARIANT_TAG(
    kernel::MechanismFieldChange, kernel::WorldEventPayload, 8);
DILLEN_FROZEN_VARIANT_TAG(
    kernel::MechanismLifecycleChange, kernel::WorldEventPayload, 9);
DILLEN_FROZEN_VARIANT_TAG(
    kernel::MechanismAlgorithmInitializedChange,
    kernel::WorldEventPayload, 10);
DILLEN_FROZEN_VARIANT_TAG(
    kernel::MechanismAlgorithmFaultChange, kernel::WorldEventPayload, 11);
DILLEN_FROZEN_VARIANT_TAG(
    kernel::MechanismDestroyedChange, kernel::WorldEventPayload, 12);
DILLEN_FROZEN_VARIANT_TAG(
    kernel::ScheduledEventAddedChange, kernel::WorldEventPayload, 13);
DILLEN_FROZEN_VARIANT_TAG(
    kernel::ScheduledEventCancelledChange, kernel::WorldEventPayload, 14);
DILLEN_FROZEN_VARIANT_TAG(
    kernel::RngStreamCreatedChange, kernel::WorldEventPayload, 15);
DILLEN_FROZEN_VARIANT_TAG(
    kernel::RngStreamAdvancedChange, kernel::WorldEventPayload, 16);
DILLEN_FROZEN_VARIANT_TAG(
    kernel::MechanismAlgorithmStateChange, kernel::WorldEventPayload, 17);
DILLEN_FROZEN_VARIANT_TAG(
    kernel::EntityDestroyedChange, kernel::WorldEventPayload, 18);
DILLEN_FROZEN_VARIANT_TAG(
    kernel::ComponentDetachedChange, kernel::WorldEventPayload, 19);
static_assert(
    std::variant_size_v<kernel::WorldEventPayload> == 20,
    "WorldEventPayload gained an alternative; pin its tag above"
);

#undef DILLEN_FROZEN_VARIANT_TAG

std::uint64_t Checksum(
    const std::uint8_t* bytes,
    std::size_t size
) noexcept
{
    std::uint64_t value = 1469598103934665603ULL;
    for (std::size_t index = 0; index < size; ++index)
    {
        value ^= bytes[index];
        value *= 1099511628211ULL;
    }
    return value;
}

class Writer
{
public:
    explicit Writer(std::vector<std::uint8_t>& bytes) : bytes_(bytes) {}

    void U8(std::uint8_t value)
    {
        bytes_.push_back(value);
    }

    void U32(std::uint32_t value)
    {
        for (unsigned shift = 0; shift < 32; shift += 8)
        {
            U8(static_cast<std::uint8_t>(value >> shift));
        }
    }

    void U64(std::uint64_t value)
    {
        for (unsigned shift = 0; shift < 64; shift += 8)
        {
            U8(static_cast<std::uint8_t>(value >> shift));
        }
    }

    void I32(std::int32_t value)
    {
        U32(static_cast<std::uint32_t>(value));
    }

    void I64(std::int64_t value)
    {
        U64(static_cast<std::uint64_t>(value));
    }

    void Double(double value)
    {
        std::uint64_t bits = 0;
        static_assert(sizeof(bits) == sizeof(value));
        std::memcpy(&bits, &value, sizeof(bits));
        U64(bits);
    }

    void Boolean(bool value)
    {
        U8(value ? 1 : 0);
    }

    bool Count(std::size_t value)
    {
        if (value > kMaximumContainerItems)
        {
            return false;
        }
        U32(static_cast<std::uint32_t>(value));
        return true;
    }

    bool String(const std::string& value)
    {
        if (value.size() > kMaximumStringBytes || !Count(value.size()))
        {
            return false;
        }
        bytes_.insert(bytes_.end(), value.begin(), value.end());
        return true;
    }

    void Raw(const std::uint8_t* bytes, std::size_t size)
    {
        bytes_.insert(bytes_.end(), bytes, bytes + size);
    }

private:
    std::vector<std::uint8_t>& bytes_;
};

class Reader
{
public:
    Reader(const std::vector<std::uint8_t>& bytes, std::size_t limit)
        : bytes_(bytes), limit_(limit)
    {
    }

    bool U8(std::uint8_t& value)
    {
        if (offset_ >= limit_)
        {
            return false;
        }
        value = bytes_[offset_++];
        return true;
    }

    bool U32(std::uint32_t& value)
    {
        value = 0;
        for (unsigned shift = 0; shift < 32; shift += 8)
        {
            std::uint8_t byte = 0;
            if (!U8(byte))
            {
                return false;
            }
            value |= static_cast<std::uint32_t>(byte) << shift;
        }
        return true;
    }

    bool U64(std::uint64_t& value)
    {
        value = 0;
        for (unsigned shift = 0; shift < 64; shift += 8)
        {
            std::uint8_t byte = 0;
            if (!U8(byte))
            {
                return false;
            }
            value |= static_cast<std::uint64_t>(byte) << shift;
        }
        return true;
    }

    bool I32(std::int32_t& value)
    {
        std::uint32_t raw = 0;
        if (!U32(raw))
        {
            return false;
        }
        value = static_cast<std::int32_t>(raw);
        return true;
    }

    bool I64(std::int64_t& value)
    {
        std::uint64_t raw = 0;
        if (!U64(raw))
        {
            return false;
        }
        value = static_cast<std::int64_t>(raw);
        return true;
    }

    bool Double(double& value)
    {
        std::uint64_t bits = 0;
        if (!U64(bits))
        {
            return false;
        }
        std::memcpy(&value, &bits, sizeof(value));
        return true;
    }

    bool Boolean(bool& value)
    {
        std::uint8_t raw = 0;
        if (!U8(raw) || raw > 1)
        {
            return false;
        }
        value = raw != 0;
        return true;
    }

    bool Count(std::uint32_t& value)
    {
        return U32(value) && value <= kMaximumContainerItems;
    }

    bool String(std::string& value)
    {
        std::uint32_t size = 0;
        if (!U32(size)
            || size > kMaximumStringBytes
            || offset_ > limit_
            || size > limit_ - offset_)
        {
            return false;
        }
        value.assign(
            reinterpret_cast<const char*>(bytes_.data() + offset_),
            size
        );
        offset_ += size;
        return true;
    }

    bool Raw(const std::uint8_t* expected, std::size_t size)
    {
        if (offset_ > limit_
            || size > limit_ - offset_
            || !std::equal(
                expected,
                expected + size,
                bytes_.begin() + static_cast<std::ptrdiff_t>(offset_)))
        {
            return false;
        }
        offset_ += size;
        return true;
    }

    bool AtEnd() const noexcept
    {
        return offset_ == limit_;
    }

private:
    const std::vector<std::uint8_t>& bytes_;
    std::size_t limit_ = 0;
    std::size_t offset_ = 0;
};

template<typename Id>
void WriteId(Writer& writer, Id id)
{
    writer.U64(id.value);
}

template<typename Id>
bool ReadId(Reader& reader, Id& id)
{
    return reader.U64(id.value);
}

template<typename Slot>
void WriteSlot(Writer& writer, Slot slot)
{
    writer.U32(slot.value);
}

template<typename Slot>
bool ReadSlot(Reader& reader, Slot& slot)
{
    return reader.U32(slot.value);
}

void WriteVersion(Writer& writer, kernel::PackageVersion version)
{
    writer.U32(version.major);
    writer.U32(version.minor);
    writer.U32(version.patch);
}

bool ReadVersion(Reader& reader, kernel::PackageVersion& version)
{
    return reader.U32(version.major)
        && reader.U32(version.minor)
        && reader.U32(version.patch);
}

void WriteReference(
    Writer& writer,
    const kernel::MechanismReference& reference
)
{
    writer.U8(static_cast<std::uint8_t>(reference.kind));
    writer.U64(reference.type);
    writer.U64(reference.value);
}

bool ReadReference(
    Reader& reader,
    kernel::MechanismReference& reference
)
{
    std::uint8_t kind = 0;
    if (!reader.U8(kind)
        || kind > static_cast<std::uint8_t>(
            kernel::MechanismReferenceKind::Relation)
        || !reader.U64(reference.type)
        || !reader.U64(reference.value))
    {
        return false;
    }
    reference.kind = static_cast<kernel::MechanismReferenceKind>(kind);
    return true;
}

bool WriteValue(
    Writer& writer,
    const kernel::MechanismValue& value,
    std::size_t depth = 0
)
{
    // Same preorder wire format as the recursive version: discriminator,
    // container count, then items (object key before each value).
    struct Frame
    {
        const kernel::MechanismValue* value;
        std::size_t depth;
        bool entered = false;
        std::size_t next = 0;
        kernel::MechanismValue::Object::const_iterator objectNext;
    };
    std::vector<Frame> pending{{&value, depth}};
    while (!pending.empty())
    {
        Frame& frame = pending.back();
        const auto kind = frame.value->Kind();
        if (!frame.entered)
        {
            if (frame.depth > kMaximumValueDepth) return false;
            writer.U8(static_cast<std::uint8_t>(kind));
            frame.entered = true;
            switch (kind)
            {
            case kernel::MechanismValueKind::Null:
                pending.pop_back();
                continue;
            case kernel::MechanismValueKind::Boolean:
                writer.Boolean(std::get<bool>(frame.value->data));
                pending.pop_back();
                continue;
            case kernel::MechanismValueKind::Integer:
                writer.I64(std::get<std::int64_t>(frame.value->data));
                pending.pop_back();
                continue;
            case kernel::MechanismValueKind::Decimal:
                writer.Double(std::get<double>(frame.value->data));
                pending.pop_back();
                continue;
            case kernel::MechanismValueKind::String:
                if (!writer.String(std::get<std::string>(frame.value->data)))
                    return false;
                pending.pop_back();
                continue;
            case kernel::MechanismValueKind::Reference:
                WriteReference(writer, std::get<kernel::MechanismReference>(
                    frame.value->data));
                pending.pop_back();
                continue;
            case kernel::MechanismValueKind::List:
                if (!writer.Count(std::get<kernel::MechanismValue::List>(
                        frame.value->data).size())) return false;
                break;
            case kernel::MechanismValueKind::Object:
            {
                const auto& object = std::get<kernel::MechanismValue::Object>(
                    frame.value->data);
                if (!writer.Count(object.size())) return false;
                frame.objectNext = object.begin();
                break;
            }
            default:
                return false;
            }
        }
        if (kind == kernel::MechanismValueKind::List)
        {
            const auto& list = std::get<kernel::MechanismValue::List>(
                frame.value->data);
            if (frame.next == list.size())
            {
                pending.pop_back();
                continue;
            }
            const auto* child = &list[frame.next++];
            const std::size_t childDepth = frame.depth + 1;
            pending.push_back({child, childDepth});
        }
        else
        {
            const auto& object = std::get<kernel::MechanismValue::Object>(
                frame.value->data);
            if (frame.objectNext == object.end())
            {
                pending.pop_back();
                continue;
            }
            const auto& item = *frame.objectNext++;
            if (!writer.String(item.first)) return false;
            const std::size_t childDepth = frame.depth + 1;
            pending.push_back({&item.second, childDepth});
        }
    }
    return true;
}

bool ReadValue(
    Reader& reader,
    kernel::MechanismValue& value,
    std::size_t depth = 0
)
{
    // A completed child is moved into its parent only after successfully
    // decoding the entire child. The caller's value is changed only on success.
    struct Frame
    {
        kernel::MechanismValueKind kind;
        std::size_t depth;
        std::uint32_t count;
        std::uint32_t next = 0;
        kernel::MechanismValue::List list;
        kernel::MechanismValue::Object object;
        std::string key;
    };
    std::vector<Frame> pending;
    std::optional<kernel::MechanismValue> completed;

    const auto beginValue = [&](std::size_t level) -> bool
    {
        if (level > kMaximumValueDepth) return false;
        std::uint8_t raw = 0;
        if (!reader.U8(raw)
            || raw > static_cast<std::uint8_t>(
                kernel::MechanismValueKind::Object)) return false;
        const auto kind = static_cast<kernel::MechanismValueKind>(raw);
        switch (kind)
        {
        case kernel::MechanismValueKind::Null:
            completed.emplace();
            return true;
        case kernel::MechanismValueKind::Boolean:
        {
            bool stored = false;
            if (!reader.Boolean(stored)) return false;
            completed.emplace(stored);
            return true;
        }
        case kernel::MechanismValueKind::Integer:
        {
            std::int64_t stored = 0;
            if (!reader.I64(stored)) return false;
            completed.emplace(stored);
            return true;
        }
        case kernel::MechanismValueKind::Decimal:
        {
            double stored = 0.0;
            if (!reader.Double(stored)) return false;
            completed.emplace(stored);
            return true;
        }
        case kernel::MechanismValueKind::String:
        {
            std::string stored;
            if (!reader.String(stored)) return false;
            completed.emplace(std::move(stored));
            return true;
        }
        case kernel::MechanismValueKind::Reference:
        {
            kernel::MechanismReference stored;
            if (!ReadReference(reader, stored)) return false;
            completed.emplace(stored);
            return true;
        }
        case kernel::MechanismValueKind::List:
        case kernel::MechanismValueKind::Object:
        {
            std::uint32_t count = 0;
            if (!reader.Count(count)) return false;
            Frame frame{kind, level, count};
            if (kind == kernel::MechanismValueKind::List)
                frame.list.reserve(count);
            pending.push_back(std::move(frame));
            return true;
        }
        }
        return false;
    };

    if (!beginValue(depth)) return false;
    while (true)
    {
        if (completed)
        {
            if (pending.empty())
            {
                value = std::move(*completed);
                return true;
            }
            Frame& frame = pending.back();
            if (frame.kind == kernel::MechanismValueKind::List)
            {
                frame.list.push_back(std::move(*completed));
            }
            else if (!frame.object.emplace(
                    std::move(frame.key), std::move(*completed)).second)
            {
                return false;
            }
            completed.reset();
        }

        Frame& frame = pending.back();
        if (frame.next == frame.count)
        {
            if (frame.kind == kernel::MechanismValueKind::List)
                completed.emplace(std::move(frame.list));
            else
                completed.emplace(std::move(frame.object));
            pending.pop_back();
            continue;
        }
        if (frame.kind == kernel::MechanismValueKind::Object
            && !reader.String(frame.key)) return false;
        const std::size_t childDepth = frame.depth + 1;
        ++frame.next;
        if (!beginValue(childDepth)) return false;
    }
}

template <class Values>
bool WriteValues(
    Writer& writer,
    const Values& values
)
{
    if (!writer.Count(values.size()))
    {
        return false;
    }
    for (const kernel::MechanismValue& value : values)
    {
        if (!WriteValue(writer, value))
        {
            return false;
        }
    }
    return true;
}

bool ReadValues(
    Reader& reader,
    std::vector<kernel::MechanismValue>& values
)
{
    std::uint32_t count = 0;
    if (!reader.Count(count))
    {
        return false;
    }
    values.clear();
    values.reserve(count);
    for (std::uint32_t index = 0; index < count; ++index)
    {
        kernel::MechanismValue value;
        if (!ReadValue(reader, value))
        {
            return false;
        }
        values.push_back(std::move(value));
    }
    return true;
}

void WriteFault(
    Writer& writer,
    const kernel::AlgorithmFaultState& fault
)
{
    writer.Boolean(fault.isolated);
    writer.U32(fault.failureCount);
    writer.U8(static_cast<std::uint8_t>(fault.code));
    writer.U8(static_cast<std::uint8_t>(fault.stage));
    writer.U64(fault.tick);
}

bool ReadFault(Reader& reader, kernel::AlgorithmFaultState& fault)
{
    std::uint8_t code = 0;
    std::uint8_t stage = 0;
    if (!reader.Boolean(fault.isolated)
        || !reader.U32(fault.failureCount)
        || !reader.U8(code)
        || !reader.U8(stage)
        || stage > static_cast<std::uint8_t>(
            kernel::AlgorithmFaultStage::Destroy)
        || !reader.U64(fault.tick))
    {
        return false;
    }
    const kernel::AlgorithmFaultCode parsedCode =
        static_cast<kernel::AlgorithmFaultCode>(code);
    if (parsedCode != kernel::AlgorithmFaultCode::None
        && !kernel::IsAuthoritativeAlgorithmFaultCode(parsedCode))
    {
        return false;
    }
    fault.code = parsedCode;
    fault.stage = static_cast<kernel::AlgorithmFaultStage>(stage);
    return true;
}

bool WriteMechanismCommand(
    Writer& writer,
    const kernel::MechanismCommand& command
)
{
    WriteId(writer, command.target);
    if (command.operation.index() > std::numeric_limits<std::uint8_t>::max())
    {
        return false;
    }
    writer.U8(static_cast<std::uint8_t>(command.operation.index()));
    return std::visit(
        [&](const auto& operation) -> bool
        {
            using Operation = std::decay_t<decltype(operation)>;
            if constexpr (std::is_same_v<
                    Operation,
                    kernel::MechanismSetFieldOperation>)
            {
                WriteSlot(writer, operation.field);
                return WriteValue(writer, operation.value);
            }
            else if constexpr (std::is_same_v<
                    Operation,
                    kernel::MechanismAddFieldOperation>)
            {
                WriteSlot(writer, operation.field);
                return WriteValue(writer, operation.delta);
            }
            else if constexpr (std::is_same_v<
                    Operation,
                    kernel::MechanismTransitionLifecycleOperation>)
            {
                writer.U8(static_cast<std::uint8_t>(operation.target));
            }
            else if constexpr (std::is_same_v<
                    Operation,
                    kernel::MechanismRecordAlgorithmFaultOperation>)
            {
                writer.U8(static_cast<std::uint8_t>(operation.code));
                writer.U8(static_cast<std::uint8_t>(operation.stage));
            }
            else if constexpr (std::is_same_v<
                    Operation,
                    kernel::MechanismReplaceAlgorithmStateOperation>)
            {
                if (!WriteValues(writer, operation.state)
                    || !writer.Count(operation.continuations.size()))
                {
                    return false;
                }
                for (const kernel::ControlledScriptContinuation& continuation
                    : operation.continuations)
                {
                    writer.U32(static_cast<std::uint32_t>(
                        continuation.entryPoint
                    ));
                    writer.U32(continuation.programCounter);
                }
            }
            return true;
        },
        command.operation
    );
}

bool ReadMechanismCommand(
    Reader& reader,
    kernel::MechanismCommand& command
)
{
    std::uint8_t kind = 0;
    if (!ReadId(reader, command.target) || !reader.U8(kind))
    {
        return false;
    }
    switch (kind)
    {
    case 0:
    {
        kernel::MechanismSetFieldOperation operation;
        if (!ReadSlot(reader, operation.field)
            || !ReadValue(reader, operation.value))
        {
            return false;
        }
        command.operation = std::move(operation);
        return true;
    }
    case 1:
    {
        std::uint8_t state = 0;
        if (!reader.U8(state)
            || state > static_cast<std::uint8_t>(
                kernel::MechanismLifecycleState::Failed))
        {
            return false;
        }
        command.operation = kernel::MechanismTransitionLifecycleOperation{
            static_cast<kernel::MechanismLifecycleState>(state)
        };
        return true;
    }
    case 2:
        command.operation = kernel::MechanismCompleteAlgorithmCreateOperation{};
        return true;
    case 3:
    {
        std::uint8_t code = 0;
        std::uint8_t stage = 0;
        if (!reader.U8(code)
            || !reader.U8(stage)
            || stage > static_cast<std::uint8_t>(
                kernel::AlgorithmFaultStage::Destroy))
        {
            return false;
        }
        const kernel::AlgorithmFaultCode parsedCode =
            static_cast<kernel::AlgorithmFaultCode>(code);
        if (!kernel::IsAuthoritativeAlgorithmFaultCode(parsedCode))
        {
            return false;
        }
        command.operation = kernel::MechanismRecordAlgorithmFaultOperation{
            parsedCode,
            static_cast<kernel::AlgorithmFaultStage>(stage)
        };
        return true;
    }
    case 4:
        command.operation = kernel::MechanismClearAlgorithmFaultOperation{};
        return true;
    case 5:
        command.operation = kernel::MechanismDestroyOperation{};
        return true;
    case 6:
    {
        kernel::MechanismReplaceAlgorithmStateOperation operation;
        std::uint32_t count = 0;
        if (!ReadValues(reader, operation.state) || !reader.Count(count))
        {
            return false;
        }
        operation.continuations.reserve(count);
        for (std::uint32_t index = 0; index < count; ++index)
        {
            std::uint32_t entryPoint = 0;
            kernel::ControlledScriptContinuation continuation;
            if (!reader.U32(entryPoint)
                || !reader.U32(continuation.programCounter))
            {
                return false;
            }
            continuation.entryPoint =
                static_cast<kernel::AlgorithmEntryPoint>(entryPoint);
            operation.continuations.push_back(continuation);
        }
        command.operation = std::move(operation);
        return true;
    }
    case 7:
    {
        kernel::MechanismAddFieldOperation operation;
        if (!ReadSlot(reader, operation.field)
            || !ReadValue(reader, operation.delta))
        {
            return false;
        }
        command.operation = std::move(operation);
        return true;
    }
    default:
        return false;
    }
}

bool WriteWorldCommand(
    Writer& writer,
    const kernel::WorldCommand& command,
    std::uint32_t formatVersion
)
{
    if (command.payload.index() > std::numeric_limits<std::uint8_t>::max())
    {
        return false;
    }
    writer.U8(static_cast<std::uint8_t>(command.payload.index()));
    return std::visit(
        [&](const auto& operation) -> bool
        {
            using Operation = std::decay_t<decltype(operation)>;
            if constexpr (std::is_same_v<
                    Operation,
                    kernel::EntityCreateCommand>)
            {
                WriteId(writer, operation.definition);
            }
            else if constexpr (std::is_same_v<
                    Operation,
                    kernel::ComponentSetFieldCommand>)
            {
                WriteId(writer, operation.owner);
                WriteId(writer, operation.component);
                WriteSlot(writer, operation.field);
                return WriteValue(writer, operation.value.Read());
            }
            else if constexpr (std::is_same_v<
                    Operation,
                    kernel::RelationAddCommand>)
            {
                WriteId(writer, operation.type);
                WriteId(writer, operation.source);
                WriteId(writer, operation.target);
            }
            else if constexpr (std::is_same_v<
                    Operation,
                    kernel::RelationRemoveCommand>)
            {
                WriteId(writer, operation.relation);
            }
            else if constexpr (std::is_same_v<
                    Operation,
                    kernel::MechanismSpawnCommand>)
            {
                WriteId(writer, operation.spawn);
            }
            else if constexpr (std::is_same_v<
                    Operation,
                    kernel::MechanismCommand>)
            {
                return WriteMechanismCommand(writer, operation);
            }
            else if constexpr (std::is_same_v<
                    Operation,
                    kernel::ScheduledEventScheduleCommand>)
            {
                WriteId(writer, operation.type);
                WriteId(writer, operation.target);
                writer.U64(operation.dueTick);
                writer.I32(operation.priority);
                return WriteValue(writer, operation.payload);
            }
            else if constexpr (std::is_same_v<
                    Operation,
                    kernel::ScheduledEventCancelCommand>)
            {
                writer.U64(operation.sequence);
            }
            else if constexpr (std::is_same_v<
                    Operation,
                    kernel::RngStreamCreateCommand>)
            {
                WriteId(writer, operation.stream);
                writer.U64(operation.seed);
            }
            else if constexpr (std::is_same_v<
                    Operation,
                    kernel::RngStreamAdvanceCommand>)
            {
                WriteId(writer, operation.stream);
                writer.U64(operation.expectedDrawCount);
                writer.U64(operation.count);
            }
            else if constexpr (std::is_same_v<
                    Operation,
                    kernel::InvokeCapabilityCommand>)
            {
                WriteId(writer, operation.capability);
                WriteId(writer, operation.deliveryType);
                writer.U64(operation.dueTick);
                writer.I32(operation.priority);
                if (!WriteValue(writer, operation.payload)) return false;
                WriteId(writer, operation.targetInstance);
                writer.U32(operation.capabilityVersion);
            }
            else if constexpr (std::is_same_v<
                    Operation,
                    kernel::EntityInstantiateCommand>)
            {
                if (formatVersion < 8) return false;
                WriteId(writer, operation.definition);
                writer.U64(operation.ordinal);
            }
            else
            {
                WriteId(writer, operation.entity);
            }
            return true;
        },
        command.payload
    );
}

bool ReadWorldCommand(
    Reader& reader,
    kernel::WorldCommand& command,
    std::uint32_t formatVersion
)
{
    std::uint8_t kind = 0;
    if (!reader.U8(kind))
    {
        return false;
    }
    switch (kind)
    {
    case 0:
    {
        kernel::EntityCreateCommand value;
        if (!ReadId(reader, value.definition)) return false;
        command.payload = value;
        return true;
    }
    case 1:
    {
        kernel::ComponentSetFieldCommand value;
        kernel::MechanismValue payload;
        if (!ReadId(reader, value.owner)
            || !ReadId(reader, value.component)
            || !ReadSlot(reader, value.field)
            || !ReadValue(reader, payload)) return false;
        value.value = std::move(payload);
        command.payload = std::move(value);
        return true;
    }
    case 2:
    {
        kernel::RelationAddCommand value;
        if (!ReadId(reader, value.type)
            || !ReadId(reader, value.source)
            || !ReadId(reader, value.target)) return false;
        command.payload = value;
        return true;
    }
    case 3:
    {
        kernel::RelationRemoveCommand value;
        if (!ReadId(reader, value.relation)) return false;
        command.payload = value;
        return true;
    }
    case 4:
    {
        kernel::MechanismSpawnCommand value;
        if (!ReadId(reader, value.spawn)) return false;
        command.payload = value;
        return true;
    }
    case 5:
    {
        kernel::MechanismCommand value;
        if (!ReadMechanismCommand(reader, value)) return false;
        command.payload = std::move(value);
        return true;
    }
    case 6:
    {
        kernel::ScheduledEventScheduleCommand value;
        if (!ReadId(reader, value.type)
            || !ReadId(reader, value.target)
            || !reader.U64(value.dueTick)
            || !reader.I32(value.priority)
            || !ReadValue(reader, value.payload)) return false;
        command.payload = std::move(value);
        return true;
    }
    case 7:
    {
        kernel::ScheduledEventCancelCommand value;
        if (!reader.U64(value.sequence)) return false;
        command.payload = value;
        return true;
    }
    case 8:
    {
        kernel::RngStreamCreateCommand value;
        if (!ReadId(reader, value.stream)
            || !reader.U64(value.seed)) return false;
        command.payload = value;
        return true;
    }
    case 9:
    {
        kernel::RngStreamAdvanceCommand value;
        if (!ReadId(reader, value.stream)
            || !reader.U64(value.expectedDrawCount)
            || !reader.U64(value.count)) return false;
        command.payload = value;
        return true;
    }
    case 10:
    {
        kernel::InvokeCapabilityCommand value;
        if (!ReadId(reader, value.capability)
            || !ReadId(reader, value.deliveryType)
            || !reader.U64(value.dueTick)
            || !reader.I32(value.priority)
            || !ReadValue(reader, value.payload)
            || !ReadId(reader, value.targetInstance)
            || !reader.U32(value.capabilityVersion)) return false;
        command.payload = std::move(value);
        return true;
    }
    case 11:
    {
        kernel::EntityDestroyCommand value;
        if (!ReadId(reader, value.entity)) return false;
        command.payload = value;
        return true;
    }
    case 12:
    {
        kernel::EntityInstantiateCommand value;
        if (formatVersion < 8
            || !ReadId(reader, value.definition)
            || !reader.U64(value.ordinal)) return false;
        command.payload = value;
        return true;
    }
    default:
        return false;
    }
}

bool WriteTransaction(
    Writer& writer,
    const kernel::WorldTransaction& transaction,
    std::uint32_t formatVersion
)
{
    if (!writer.Count(transaction.commands.size()))
    {
        return false;
    }
    for (const kernel::WorldCommand& command : transaction.commands)
    {
        if (!WriteWorldCommand(writer, command, formatVersion))
        {
            return false;
        }
    }
    return true;
}

bool ReadTransaction(
    Reader& reader,
    kernel::WorldTransaction& transaction,
    std::uint32_t formatVersion
)
{
    std::uint32_t count = 0;
    if (!reader.Count(count))
    {
        return false;
    }
    transaction.commands.clear();
    transaction.commands.reserve(count);
    for (std::uint32_t index = 0; index < count; ++index)
    {
        kernel::WorldCommand command;
        if (!ReadWorldCommand(reader, command, formatVersion))
        {
            return false;
        }
        transaction.commands.push_back(std::move(command));
    }
    return true;
}

bool WriteIdentity(Writer& writer, const RuntimeSaveIdentity& identity)
{
    writer.U32(identity.formatVersion);
    WriteId(writer, identity.ruleset);
    writer.U32(identity.rulesetVersion);
    writer.U64(identity.rulesetFingerprint.high);
    writer.U64(identity.rulesetFingerprint.low);
    if (!writer.Count(identity.rulesetExtensions.size())) return false;
    for (const kernel::AppliedRulesetExtension& extension
        : identity.rulesetExtensions)
    {
        WriteId(writer, extension.id);
        if (!writer.String(extension.canonicalName)) return false;
        writer.U32(extension.version);
        writer.I32(extension.priority);
    }
    if (!writer.Count(identity.packageLock.size())) return false;
    for (const kernel::PackageLockEntry& package : identity.packageLock)
    {
        WriteId(writer, package.package);
        if (!writer.String(package.canonicalName)) return false;
        WriteVersion(writer, package.version);
        if (!writer.String(package.contentDigest)) return false;
        writer.U64(static_cast<std::uint64_t>(package.loadIndex));
        if (!writer.Count(package.dependencies.size())) return false;
        for (const kernel::LockedPackageDependency& dependency
            : package.dependencies)
        {
            WriteId(writer, dependency.package);
            WriteVersion(writer, dependency.version);
        }
        if (!writer.Count(package.providedCapabilities.size())) return false;
        for (const kernel::CapabilityProvision& capability
            : package.providedCapabilities)
        {
            WriteId(writer, capability.capability);
            if (!writer.String(capability.canonicalName)) return false;
            writer.U32(capability.version);
        }
    }
    if (!writer.Count(identity.sourceLock.size())) return false;
    for (const RuntimeSourceLockEntry& source : identity.sourceLock)
    {
        WriteId(writer, source.package);
        WriteVersion(writer, source.packageVersion);
        if (!writer.String(source.sourceLayer)
            || !writer.String(source.virtualPath)) return false;
        writer.U64(source.fingerprint);
        writer.U64(source.size);
    }
    if (identity.formatVersion >= 7
        && !writer.String(identity.sourceMapDigest)) return false;
    return true;
}

bool ReadIdentity(Reader& reader, RuntimeSaveIdentity& identity)
{
    if (!reader.U32(identity.formatVersion)
        || !ReadId(reader, identity.ruleset)
        || !reader.U32(identity.rulesetVersion)
        || !reader.U64(identity.rulesetFingerprint.high)
        || !reader.U64(identity.rulesetFingerprint.low))
    {
        return false;
    }
    std::uint32_t count = 0;
    if (!reader.Count(count)) return false;
    identity.rulesetExtensions.clear();
    identity.rulesetExtensions.reserve(count);
    for (std::uint32_t index = 0; index < count; ++index)
    {
        kernel::AppliedRulesetExtension extension;
        if (!ReadId(reader, extension.id)
            || !reader.String(extension.canonicalName)
            || !reader.U32(extension.version)
            || !reader.I32(extension.priority)) return false;
        identity.rulesetExtensions.push_back(std::move(extension));
    }
    if (!reader.Count(count)) return false;
    identity.packageLock.clear();
    identity.packageLock.reserve(count);
    for (std::uint32_t index = 0; index < count; ++index)
    {
        kernel::PackageLockEntry package;
        std::uint64_t loadIndex = 0;
        if (!ReadId(reader, package.package)
            || !reader.String(package.canonicalName)
            || !ReadVersion(reader, package.version)
            || !reader.String(package.contentDigest)
            || !reader.U64(loadIndex)
            || loadIndex > std::numeric_limits<std::size_t>::max())
        {
            return false;
        }
        package.loadIndex = static_cast<std::size_t>(loadIndex);
        std::uint32_t dependencyCount = 0;
        if (!reader.Count(dependencyCount)) return false;
        package.dependencies.reserve(dependencyCount);
        for (std::uint32_t dependencyIndex = 0;
            dependencyIndex < dependencyCount;
            ++dependencyIndex)
        {
            kernel::LockedPackageDependency dependency;
            if (!ReadId(reader, dependency.package)
                || !ReadVersion(reader, dependency.version)) return false;
            package.dependencies.push_back(dependency);
        }
        std::uint32_t capabilityCount = 0;
        if (!reader.Count(capabilityCount)) return false;
        package.providedCapabilities.reserve(capabilityCount);
        for (std::uint32_t capabilityIndex = 0;
            capabilityIndex < capabilityCount;
            ++capabilityIndex)
        {
            kernel::CapabilityProvision capability;
            if (!ReadId(reader, capability.capability)
                || !reader.String(capability.canonicalName)
                || !reader.U32(capability.version)) return false;
            package.providedCapabilities.push_back(std::move(capability));
        }
        identity.packageLock.push_back(std::move(package));
    }
    if (!reader.Count(count)) return false;
    identity.sourceLock.clear();
    identity.sourceLock.reserve(count);
    for (std::uint32_t index = 0; index < count; ++index)
    {
        RuntimeSourceLockEntry source;
        if (!ReadId(reader, source.package)
            || !ReadVersion(reader, source.packageVersion)
            || !reader.String(source.sourceLayer)
            || !reader.String(source.virtualPath)
            || !reader.U64(source.fingerprint)
            || !reader.U64(source.size)) return false;
        identity.sourceLock.push_back(std::move(source));
    }
    identity.sourceMapDigest.clear();
    if (identity.formatVersion >= 7
        && !reader.String(identity.sourceMapDigest)) return false;
    return true;
}

bool WriteImage(Writer& writer, const RuntimeSaveImage& image)
{
    if (!WriteIdentity(writer, image.identity)) return false;
    writer.U64(image.worldTick);
    writer.U64(image.worldRevision);
    if (!writer.Count(image.entities.size())) return false;
    for (const world::EntityRecord& entity : image.entities)
    {
        WriteId(writer, entity.id);
        WriteId(writer, entity.definition);
        WriteId(writer, entity.type);
        if (image.identity.formatVersion >= 8)
        {
            writer.U64(entity.creationOrdinal);
        }
        else if (entity.creationOrdinal != 0)
        {
            return false;
        }
    }
    if (!writer.Count(image.components.size())) return false;
    for (const world::ComponentRecord& component : image.components)
    {
        WriteId(writer, component.owner);
        WriteId(writer, component.type);
        writer.U32(component.schemaVersion);
        if (!WriteValues(writer, component.values)) return false;
    }
    if (!writer.Count(image.relations.size())) return false;
    for (const world::RelationRecord& relation : image.relations)
    {
        WriteId(writer, relation.id);
        WriteId(writer, relation.type);
        WriteId(writer, relation.source);
        WriteId(writer, relation.target);
    }
    if (!writer.Count(image.mechanisms.size())) return false;
    for (const kernel::MechanismInstance& mechanism : image.mechanisms)
    {
        WriteId(writer, mechanism.id);
        WriteId(writer, mechanism.definition);
        WriteId(writer, mechanism.type);
        writer.U32(mechanism.schemaVersion);
        WriteId(writer, mechanism.algorithm);
        writer.U32(mechanism.algorithmVersion);
        writer.U64(mechanism.creationOrdinal);
        writer.U8(static_cast<std::uint8_t>(mechanism.lifecycle));
        if (!WriteValues(writer, mechanism.values)
            || !writer.Count(mechanism.roles.size())) return false;
        for (const auto& role : mechanism.roles)
        {
            if (!writer.Count(role.size())) return false;
            for (const kernel::MechanismReference& reference : role)
            {
                WriteReference(writer, reference);
            }
        }
        if (!WriteValues(writer, mechanism.algorithmState)) return false;
        if (image.identity.formatVersion >= 4)
        {
            if (!writer.Count(mechanism.algorithmContinuations.size()))
                return false;
            for (const kernel::ControlledScriptContinuation& continuation
                : mechanism.algorithmContinuations)
            {
                writer.U32(static_cast<std::uint32_t>(
                    continuation.entryPoint
                ));
                writer.U32(continuation.programCounter);
            }
        }
        writer.Boolean(mechanism.algorithmInitialized);
        WriteFault(writer, mechanism.algorithmFault);
        writer.U64(mechanism.createdTick);
        writer.U64(mechanism.updatedTick);
    }
    if (!writer.Count(image.nextMechanismOrdinalByDefinition.size()))
        return false;
    for (const auto& next : image.nextMechanismOrdinalByDefinition)
    {
        WriteId(writer, next.first);
        writer.U64(next.second);
    }
    if (!writer.Count(image.scheduledInbox.size())) return false;
    for (const kernel::ScheduledAlgorithmEvent& event : image.scheduledInbox)
    {
        writer.U64(event.sequence);
        WriteId(writer, event.type);
        WriteId(writer, event.target);
        writer.U64(event.dueTick);
        writer.I32(event.priority);
        if (!WriteValue(writer, event.payload)) return false;
    }
    writer.U64(image.nextScheduledEventSequence);
    if (!writer.Count(image.rngStreams.size())) return false;
    for (const kernel::DeterministicRngStream& stream : image.rngStreams)
    {
        WriteId(writer, stream.id);
        writer.U64(stream.seed);
        writer.U64(stream.drawCount);
    }
    if (!writer.Count(image.commandQueue.size())) return false;
    for (const kernel::QueuedWorldTransaction& queued : image.commandQueue)
    {
        writer.U64(queued.sequence);
        writer.U64(queued.notBeforeTick);
        writer.I32(queued.priority);
        if (!WriteTransaction(
                writer,
                queued.transaction,
                image.identity.formatVersion)) return false;
    }
    writer.U64(image.nextCommandSequence);
    writer.U64(image.nextFactSequence);
    return true;
}

bool ReadImage(Reader& reader, RuntimeSaveImage& image)
{
    if (!ReadIdentity(reader, image.identity)
        || !reader.U64(image.worldTick)
        || !reader.U64(image.worldRevision)) return false;
    std::uint32_t count = 0;
    if (!reader.Count(count)) return false;
    image.entities.clear();
    image.entities.reserve(count);
    for (std::uint32_t index = 0; index < count; ++index)
    {
        world::EntityRecord entity;
        if (!ReadId(reader, entity.id)
            || !ReadId(reader, entity.definition)
            || !ReadId(reader, entity.type)) return false;
        if (image.identity.formatVersion >= 8
            && !reader.U64(entity.creationOrdinal)) return false;
        image.entities.push_back(entity);
    }
    if (!reader.Count(count)) return false;
    image.components.clear();
    image.components.reserve(count);
    for (std::uint32_t index = 0; index < count; ++index)
    {
        world::ComponentRecord component;
        std::vector<kernel::MechanismValue> values;
        if (!ReadId(reader, component.owner)
            || !ReadId(reader, component.type)
            || !reader.U32(component.schemaVersion)
            || !ReadValues(reader, values)) return false;
        component.values = std::move(values);
        image.components.push_back(std::move(component));
    }
    if (!reader.Count(count)) return false;
    image.relations.clear();
    image.relations.reserve(count);
    for (std::uint32_t index = 0; index < count; ++index)
    {
        world::RelationRecord relation;
        if (!ReadId(reader, relation.id)
            || !ReadId(reader, relation.type)
            || !ReadId(reader, relation.source)
            || !ReadId(reader, relation.target)) return false;
        image.relations.push_back(relation);
    }
    if (!reader.Count(count)) return false;
    image.mechanisms.clear();
    image.mechanisms.reserve(count);
    for (std::uint32_t index = 0; index < count; ++index)
    {
        kernel::MechanismInstance mechanism;
        std::uint8_t lifecycle = 0;
        if (!ReadId(reader, mechanism.id)
            || !ReadId(reader, mechanism.definition)
            || !ReadId(reader, mechanism.type)
            || !reader.U32(mechanism.schemaVersion)
            || !ReadId(reader, mechanism.algorithm)
            || !reader.U32(mechanism.algorithmVersion)
            || !reader.U64(mechanism.creationOrdinal)
            || !reader.U8(lifecycle)
            || lifecycle > static_cast<std::uint8_t>(
                kernel::MechanismLifecycleState::Failed)
            || !ReadValues(reader, mechanism.values)) return false;
        mechanism.lifecycle = static_cast<kernel::MechanismLifecycleState>(
            lifecycle
        );
        std::uint32_t roleCount = 0;
        if (!reader.Count(roleCount)) return false;
        mechanism.roles.resize(roleCount);
        for (auto& role : mechanism.roles)
        {
            std::uint32_t referenceCount = 0;
            if (!reader.Count(referenceCount)) return false;
            role.reserve(referenceCount);
            for (std::uint32_t referenceIndex = 0;
                referenceIndex < referenceCount;
                ++referenceIndex)
            {
                kernel::MechanismReference reference;
                if (!ReadReference(reader, reference)) return false;
                role.push_back(reference);
            }
        }
        if (!ReadValues(reader, mechanism.algorithmState)) return false;
        if (image.identity.formatVersion >= 4)
        {
            std::uint32_t continuationCount = 0;
            if (!reader.Count(continuationCount)) return false;
            mechanism.algorithmContinuations.reserve(continuationCount);
            for (std::uint32_t continuationIndex = 0;
                continuationIndex < continuationCount;
                ++continuationIndex)
            {
                std::uint32_t entryPoint = 0;
                kernel::ControlledScriptContinuation continuation;
                if (!reader.U32(entryPoint)
                    || !reader.U32(continuation.programCounter)) return false;
                continuation.entryPoint =
                    static_cast<kernel::AlgorithmEntryPoint>(entryPoint);
                mechanism.algorithmContinuations.push_back(continuation);
            }
        }
        if (!reader.Boolean(mechanism.algorithmInitialized)
            || !ReadFault(reader, mechanism.algorithmFault)
            || !reader.U64(mechanism.createdTick)
            || !reader.U64(mechanism.updatedTick)) return false;
        image.mechanisms.push_back(std::move(mechanism));
    }
    if (!reader.Count(count)) return false;
    image.nextMechanismOrdinalByDefinition.clear();
    for (std::uint32_t index = 0; index < count; ++index)
    {
        kernel::MechanismDefinitionId definition;
        std::uint64_t ordinal = 0;
        if (!ReadId(reader, definition)
            || !reader.U64(ordinal)
            || !image.nextMechanismOrdinalByDefinition.emplace(
                definition,
                ordinal).second) return false;
    }
    if (!reader.Count(count)) return false;
    image.scheduledInbox.clear();
    image.scheduledInbox.reserve(count);
    for (std::uint32_t index = 0; index < count; ++index)
    {
        kernel::ScheduledAlgorithmEvent event;
        if (!reader.U64(event.sequence)
            || !ReadId(reader, event.type)
            || !ReadId(reader, event.target)
            || !reader.U64(event.dueTick)
            || !reader.I32(event.priority)
            || !ReadValue(reader, event.payload)) return false;
        image.scheduledInbox.push_back(std::move(event));
    }
    if (!reader.U64(image.nextScheduledEventSequence)
        || !reader.Count(count)) return false;
    image.rngStreams.clear();
    image.rngStreams.reserve(count);
    for (std::uint32_t index = 0; index < count; ++index)
    {
        kernel::DeterministicRngStream stream;
        if (!ReadId(reader, stream.id)
            || !reader.U64(stream.seed)
            || !reader.U64(stream.drawCount)) return false;
        image.rngStreams.push_back(stream);
    }
    if (!reader.Count(count)) return false;
    image.commandQueue.clear();
    image.commandQueue.reserve(count);
    for (std::uint32_t index = 0; index < count; ++index)
    {
        kernel::QueuedWorldTransaction queued;
        if (!reader.U64(queued.sequence)
            || !reader.U64(queued.notBeforeTick)
            || !reader.I32(queued.priority)
            || !ReadTransaction(
                reader,
                queued.transaction,
                image.identity.formatVersion)) return false;
        image.commandQueue.push_back(std::move(queued));
    }
    return reader.U64(image.nextCommandSequence)
        && reader.U64(image.nextFactSequence);
}

bool WriteOptionalValue(
    Writer& writer,
    const std::optional<kernel::MechanismValue>& value
)
{
    writer.Boolean(value.has_value());
    return !value || WriteValue(writer, *value);
}

bool WriteWorldEventPayload(
    Writer& writer,
    const kernel::WorldEventPayload& payload
)
{
    writer.U8(static_cast<std::uint8_t>(payload.index()));
    return std::visit(
        [&](const auto& value) -> bool
        {
            using Value = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<Value,
                    kernel::WorldTransactionCommittedEvent>)
            {
                writer.U64(value.changedInstances);
                writer.U64(value.changedObjects);
            }
            else if constexpr (std::is_same_v<Value,
                    kernel::WorldTransactionRejectedEvent>)
            {
                writer.U32(static_cast<std::uint32_t>(value.status));
                writer.U32(static_cast<std::uint32_t>(value.mechanismStatus));
                writer.U64(value.commandIndex);
                writer.U64(value.subject);
                WriteId(writer, value.target);
            }
            else if constexpr (std::is_same_v<Value,
                    kernel::EntityCreatedChange>)
            {
                WriteId(writer, value.entity);
                WriteId(writer, value.definition);
            }
            else if constexpr (std::is_same_v<Value,
                    kernel::ComponentAttachedChange>)
            {
                WriteId(writer, value.owner);
                WriteId(writer, value.component);
            }
            else if constexpr (std::is_same_v<Value,
                    kernel::ComponentFieldChange>)
            {
                WriteId(writer, value.owner);
                WriteId(writer, value.component);
                WriteSlot(writer, value.field);
                return WriteValue(writer, value.previousValue.Read())
                    && WriteValue(writer, value.currentValue.Read());
            }
            else if constexpr (std::is_same_v<Value,
                    kernel::RelationAddedChange>
                || std::is_same_v<Value,
                    kernel::RelationRemovedChange>)
            {
                WriteId(writer, value.relation);
                WriteId(writer, value.type);
                WriteId(writer, value.source);
                WriteId(writer, value.target);
            }
            else if constexpr (std::is_same_v<Value,
                    kernel::MechanismSpawnedChange>)
            {
                WriteId(writer, value.instance);
                WriteId(writer, value.spawn);
            }
            else if constexpr (std::is_same_v<Value,
                    kernel::MechanismFieldChange>)
            {
                WriteId(writer, value.target);
                WriteSlot(writer, value.field);
                return WriteOptionalValue(writer, value.previousValue)
                    && WriteValue(writer, value.currentValue);
            }
            else if constexpr (std::is_same_v<Value,
                    kernel::MechanismLifecycleChange>)
            {
                WriteId(writer, value.target);
                writer.U8(static_cast<std::uint8_t>(value.previousState));
                writer.U8(static_cast<std::uint8_t>(value.currentState));
            }
            else if constexpr (std::is_same_v<Value,
                    kernel::MechanismAlgorithmInitializedChange>)
            {
                WriteId(writer, value.target);
            }
            else if constexpr (std::is_same_v<Value,
                    kernel::MechanismAlgorithmFaultChange>)
            {
                WriteId(writer, value.target);
                WriteFault(writer, value.previousState);
                WriteFault(writer, value.currentState);
            }
            else if constexpr (std::is_same_v<Value,
                    kernel::MechanismDestroyedChange>)
            {
                WriteId(writer, value.target);
                WriteId(writer, value.definition);
                WriteId(writer, value.type);
            }
            else if constexpr (std::is_same_v<Value,
                    kernel::ScheduledEventAddedChange>
                || std::is_same_v<Value,
                    kernel::ScheduledEventCancelledChange>)
            {
                writer.U64(value.event.sequence);
                WriteId(writer, value.event.type);
                WriteId(writer, value.event.target);
                writer.U64(value.event.dueTick);
                writer.I32(value.event.priority);
                return WriteValue(writer, value.event.payload);
            }
            else if constexpr (std::is_same_v<Value,
                    kernel::RngStreamCreatedChange>)
            {
                WriteId(writer, value.stream);
                writer.U64(value.seed);
            }
            else if constexpr (std::is_same_v<Value,
                    kernel::MechanismAlgorithmStateChange>)
            {
                WriteId(writer, value.target);
                if (!WriteValues(writer, value.previousState)
                    || !WriteValues(writer, value.currentState)
                    || !writer.Count(value.previousContinuations.size()))
                {
                    return false;
                }
                for (const auto& continuation
                    : value.previousContinuations)
                {
                    writer.U32(static_cast<std::uint32_t>(
                        continuation.entryPoint
                    ));
                    writer.U32(continuation.programCounter);
                }
                if (!writer.Count(value.currentContinuations.size()))
                {
                    return false;
                }
                for (const auto& continuation
                    : value.currentContinuations)
                {
                    writer.U32(static_cast<std::uint32_t>(
                        continuation.entryPoint
                    ));
                    writer.U32(continuation.programCounter);
                }
            }
            else if constexpr (std::is_same_v<Value,
                    kernel::RngStreamAdvancedChange>)
            {
                WriteId(writer, value.stream);
                writer.U64(value.previousDrawCount);
                writer.U64(value.currentDrawCount);
            }
            else if constexpr (std::is_same_v<Value,
                    kernel::EntityDestroyedChange>)
            {
                WriteId(writer, value.entity);
                WriteId(writer, value.definition);
            }
            else
            {
                WriteId(writer, value.owner);
                WriteId(writer, value.component);
            }
            return true;
        },
        payload
    );
}

RuntimeSaveCodecReport CodecFailure(
    RuntimeSaveCodecStatus status,
    std::string message
)
{
    return {status, std::move(message)};
}

}

RuntimeSaveCodecReport::operator bool() const noexcept
{
    return status == RuntimeSaveCodecStatus::Completed;
}

std::uint64_t StableRuntimeChecksum(
    const std::vector<std::uint8_t>& bytes
) noexcept
{
    return Checksum(bytes.data(), bytes.size());
}

RuntimeSaveCodecReport RuntimeSaveCodec::Encode(
    const RuntimeSaveImage& image,
    std::vector<std::uint8_t>& output
) const
{
    std::vector<std::uint8_t> bytes;
    Writer writer(bytes);
    writer.Raw(kSaveMagic, sizeof(kSaveMagic));
    if (!WriteImage(writer, image))
    {
        return CodecFailure(
            RuntimeSaveCodecStatus::InvalidImage,
            "Runtime Save Image exceeds codec limits or uses unsupported versioned fields"
        );
    }
    writer.U64(Checksum(bytes.data(), bytes.size()));
    output = std::move(bytes);
    return {};
}

RuntimeSaveCodecReport RuntimeSaveCodec::Decode(
    const std::vector<std::uint8_t>& bytes,
    RuntimeSaveImage& output
) const
{
    if (bytes.size() < sizeof(kSaveMagic) + sizeof(std::uint64_t))
    {
        return CodecFailure(
            RuntimeSaveCodecStatus::Truncated,
            "Runtime save is shorter than its envelope"
        );
    }
    const std::size_t payloadSize = bytes.size() - sizeof(std::uint64_t);
    std::uint64_t storedChecksum = 0;
    for (unsigned shift = 0; shift < 64; shift += 8)
    {
        storedChecksum |= static_cast<std::uint64_t>(
            bytes[payloadSize + shift / 8]
        ) << shift;
    }
    if (storedChecksum != Checksum(bytes.data(), payloadSize))
    {
        return CodecFailure(
            RuntimeSaveCodecStatus::ChecksumMismatch,
            "Runtime save checksum does not match its payload"
        );
    }
    Reader reader(bytes, payloadSize);
    if (!reader.Raw(kSaveMagic, sizeof(kSaveMagic)))
    {
        return CodecFailure(
            RuntimeSaveCodecStatus::InvalidMagic,
            "Runtime save magic is invalid"
        );
    }
    RuntimeSaveImage image;
    if (!ReadImage(reader, image))
    {
        return CodecFailure(
            RuntimeSaveCodecStatus::InvalidValue,
            "Runtime save contains a truncated or invalid field"
        );
    }
    if (!reader.AtEnd())
    {
        return CodecFailure(
            RuntimeSaveCodecStatus::TrailingBytes,
            "Runtime save contains unrecognized trailing fields"
        );
    }
    output = std::move(image);
    return {};
}

RuntimeSaveCodecReport RuntimeSaveCodec::EncodeFactStream(
    const std::vector<kernel::WorldEvent>& events,
    std::vector<std::uint8_t>& output
) const
{
    std::vector<std::uint8_t> bytes;
    Writer writer(bytes);
    writer.Raw(kFactMagic, sizeof(kFactMagic));
    if (!writer.Count(events.size()))
    {
        return CodecFailure(
            RuntimeSaveCodecStatus::LimitExceeded,
            "Fact Stream exceeds codec limits"
        );
    }
    for (const kernel::WorldEvent& event : events)
    {
        writer.U64(event.sequence);
        writer.U64(event.tick);
        writer.U64(event.transactionSequence);
        if (!WriteWorldEventPayload(writer, event.payload))
        {
            return CodecFailure(
                RuntimeSaveCodecStatus::InvalidValue,
                "Fact Stream contains an unsupported payload"
            );
        }
    }
    output = std::move(bytes);
    return {};
}

}
