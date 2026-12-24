#include "semantic_algorithm_executor.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <atomic>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <coroutine>
#include <exception>
#include <stdexcept>
#include <cstdint>
#include <cstring>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <memory_resource>
#include <mutex>
#include <optional>
#include <queue>
#include <set>
#include <string>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <cmath>

#include "algorithm_runtime.hpp"
#include "context_call.hpp"
#include "fixed_point.hpp"
#include "fixed_calendar.hpp"
#include "fifo_partition_fold.hpp"
#include "read_path.hpp"
#include "world_transaction_executor.hpp"
#include "execution_profile.hpp"
#include "shared_mechanism_value.hpp"
#include "parallel_block_history.hpp"
#include "worker_pool.hpp"
#include "world_read_log.hpp"

namespace dillen::runtime {

namespace {

using kernel::AlgorithmSemanticPredicateOutcome;
using kernel::MechanismValue;
using kernel::MechanismValueKind;
using kernel::SharedMechanismValue;

std::optional<std::int64_t> SeededStep(std::uint32_t seed, std::uint32_t index, double spread,
    std::int64_t scale, bool rounded)
{
    if (!std::isfinite(spread) || spread < 0 || scale <= 0) return std::nullopt;
    constexpr std::size_t count = 624;
    std::array<std::uint32_t, count> words;
    words[0] = seed;
    const auto shifted = [](std::uint32_t value, unsigned bits) {
        return static_cast<std::uint32_t>(static_cast<std::int32_t>(value) >> bits);
    };
    for (std::uint32_t offset = 1; offset < count; ++offset)
    {
        const auto previous = words[offset - 1];
        words[offset] = 1812433253u * (previous ^ shifted(previous, 30)) + offset;
    }
    for (std::uint32_t draw = 0; draw <= index; ++draw)
    {
        const auto slot = draw % count;
        const auto bits = (words[slot] & 0x80000000u) | (words[(slot + 1) % count] & 0x7fffffffu);
        words[slot] = words[(slot + 397) % count] ^ shifted(bits, 1)
            ^ ((bits & 0x80000001u) == 1 ? 0x9908b0dfu : 0u);
    }
    auto word = words[index % count];
    word ^= shifted(word, 11);
    word ^= (word & 0xff3a58adu) << 7;
    word ^= (word & 0xffffdf8cu) << 15;
    word ^= shifted(word, 18);
    const float unit = static_cast<float>((word & 0x7fffffffu) * 0x1p-31);
    const float centred = (unit - 0.5f) * static_cast<float>(spread);
    const float factor = static_cast<float>(scale);
    const float result = rounded ? std::floor((centred + 0.5f / factor) * factor) : std::trunc(centred * factor);
    if (!std::isfinite(result) || result < -0x1p63 || result >= 0x1p63) return std::nullopt;
    return static_cast<std::int64_t>(result);
}

// Which Effect Blocks are worth evaluating on worker threads, learnt as the
// process runs. Only the choice of path depends on it, never a result.
ParallelBlockHistory& BlockHistory()
{
    static ParallelBlockHistory history;
    return history;
}

enum class SemanticStatus
{
    Ok,
    Missing,
    Empty,
    Fault
};

// The public name is SemanticScopeSubject, because a Scope's resolved
// subjects are now an answer somebody outside this file receives. The short
// alias stays so the ~60 uses below read as they always did.
using ScopeValue = SemanticScopeSubject;

struct ExpressionResult
{
    SemanticStatus status = SemanticStatus::Ok;
    std::optional<MechanismValue> value;
    std::string message;
};

template<typename Value>
struct ScopeChainResult
{
    SemanticStatus status = SemanticStatus::Ok;
    std::vector<Value> values;
    std::string message;
    // A Fault whose cause is the CONTEXT rather than the Scope: a root that
    // needs an invoking Mechanism, evaluated where there is none.
    //
    // Carried as a flag beside Fault instead of as a fifth SemanticStatus,
    // because the enum is compared against directly in 34 places and none of
    // them switch over it -- a new state would have to be added to each
    // `== Fault` test by hand, and the one that was missed would turn an
    // unavailable root into a silent success.
    bool unavailable = false;
    bool ordered = false;
};

using ScopeResult = ScopeChainResult<ScopeValue>;

const ScopeValue& ScopeSubject(const ScopeValue& value) noexcept
{
    return value;
}

const ScopeValue& ScopeSubject(const SemanticProjectionItem& value) noexcept
{
    return value.subject;
}

struct PredicateResult
{
    AlgorithmSemanticPredicateOutcome outcome =
        AlgorithmSemanticPredicateOutcome::NoMatch;
    std::string message;
};

AlgorithmSemanticPredicateOutcome MergeIndeterminate(
    AlgorithmSemanticPredicateOutcome current,
    AlgorithmSemanticPredicateOutcome candidate
) noexcept
{
    if (current == AlgorithmSemanticPredicateOutcome::Missing
        || candidate == AlgorithmSemanticPredicateOutcome::Missing)
    {
        return AlgorithmSemanticPredicateOutcome::Missing;
    }
    return AlgorithmSemanticPredicateOutcome::Empty;
}

using Frames = std::vector<std::optional<ScopeValue>>;

BytecodeTransactionOutcome Reject(std::string message)
{
    BytecodeTransactionOutcome output;
    output.status = BytecodeTransactionStatus::OperandTypeMismatch;
    output.message = std::move(message);
    return output;
}

BytecodeTransactionOutcome RejectBudget(std::string message)
{
    BytecodeTransactionOutcome output;
    output.status = BytecodeTransactionStatus::InstructionBudgetExceeded;
    output.message = std::move(message);
    return output;
}

ExpressionResult ExpressionFault(std::string message)
{
    ExpressionResult output;
    output.status = SemanticStatus::Fault;
    output.message = std::move(message);
    return output;
}

ScopeResult ScopeFault(std::string message)
{
    ScopeResult output;
    output.status = SemanticStatus::Fault;
    output.message = std::move(message);
    return output;
}

ScopeResult ScopeUnavailable(std::string message)
{
    ScopeResult output = ScopeFault(std::move(message));
    output.unavailable = true;
    return output;
}

bool ToScaled(
    const MechanismValue& value,
    std::int64_t& output,
    MechanismValueKind& kind
)
{
    if (const auto* integer = std::get_if<std::int64_t>(&value.data))
    {
        const kernel::FixedPointValue converted =
            kernel::IntegerToInternal(*integer);
        if (!converted) return false;
        output = converted.scaled;
        kind = MechanismValueKind::Integer;
        return true;
    }
    if (const auto* decimal = std::get_if<double>(&value.data))
    {
        const kernel::FixedPointValue converted =
            kernel::DecimalToInternal(*decimal);
        if (!converted) return false;
        output = converted.scaled;
        kind = MechanismValueKind::Decimal;
        return true;
    }
    return false;
}

bool NumericValue(
    std::int64_t scaled,
    MechanismValueKind kind,
    MechanismValue& output
)
{
    if (kind == MechanismValueKind::Decimal)
    {
        double stored = 0.0;
        if (!kernel::InternalToStorage(scaled, stored)) return false;
        output = MechanismValue(stored);
        return true;
    }
    std::int64_t stored = 0;
    if (!kernel::InternalToInteger(scaled, stored)) return false;
    output = MechanismValue(stored);
    return true;
}

bool AddValues(
    const MechanismValue& current,
    const MechanismValue& delta,
    MechanismValue& output
)
{
    if (const auto* currentInteger =
        std::get_if<std::int64_t>(&current.data))
    {
        const auto* deltaInteger = std::get_if<std::int64_t>(&delta.data);
        if (deltaInteger == nullptr) return false;
        if ((*deltaInteger > 0
                && *currentInteger
                    > std::numeric_limits<std::int64_t>::max()
                        - *deltaInteger)
            || (*deltaInteger < 0
                && *currentInteger
                    < std::numeric_limits<std::int64_t>::min()
                        - *deltaInteger))
        {
            return false;
        }
        output = MechanismValue(*currentInteger + *deltaInteger);
        return true;
    }
    const auto* currentDecimal = std::get_if<double>(&current.data);
    const auto* deltaDecimal = std::get_if<double>(&delta.data);
    if (currentDecimal == nullptr || deltaDecimal == nullptr) return false;
    const kernel::FixedPointValue left =
        kernel::DecimalToInternal(*currentDecimal);
    const kernel::FixedPointValue right =
        kernel::DecimalToInternal(*deltaDecimal);
    if (!left || !right) return false;
    const kernel::FixedPointValue sum = kernel::FixedAdd(
        left.scaled, right.scaled);
    double stored = 0.0;
    if (!sum || !kernel::InternalToStorage(sum.scaled, stored)) return false;
    output = MechanismValue(stored);
    return true;
}

kernel::FixedPointValue IntegerBinary(kernel::AlgorithmBinaryOperator operation,
    std::int64_t left, std::int64_t right)
{
    using Operator = kernel::AlgorithmBinaryOperator;
    if (operation == Operator::Add) return kernel::FixedAdd(left, right);
    if (operation == Operator::Subtract) return kernel::FixedSubtract(left, right);
    if (operation == Operator::Minimum) return {std::min(left, right), kernel::FixedPointStatus::Ok};
    if (operation == Operator::Maximum) return {std::max(left, right), kernel::FixedPointStatus::Ok};
    const auto minimum = std::numeric_limits<std::int64_t>::min();
    const auto maximum = std::numeric_limits<std::int64_t>::max();
    if (operation != Operator::Multiply
        || (left > 0 && ((right > 0 && left > maximum / right) || (right < 0 && right < minimum / left)))
        || (left < 0 && ((right > 0 && left < minimum / right) || (right < 0 && left < maximum / right))))
        return {0, kernel::FixedPointStatus::Overflow};
    return {left * right, kernel::FixedPointStatus::Ok};
}

bool CompareValues(
    kernel::AlgorithmCompareOperator operation,
    const MechanismValue& left,
    const MechanismValue& right,
    bool& output
)
{
    std::int64_t leftScaled = 0;
    std::int64_t rightScaled = 0;
    MechanismValueKind leftKind = MechanismValueKind::Null;
    MechanismValueKind rightKind = MechanismValueKind::Null;
    const auto* leftInteger = std::get_if<std::int64_t>(&left.data);
    const auto* rightInteger = std::get_if<std::int64_t>(&right.data);
    const bool integers = leftInteger && rightInteger;
    const bool leftNumeric = integers || ToScaled(left, leftScaled, leftKind);
    const bool rightNumeric = integers || ToScaled(right, rightScaled, rightKind);
    if (integers) { leftScaled = *leftInteger; rightScaled = *rightInteger; }
    if (leftNumeric != rightNumeric)
    {
        return false;
    }
    if (leftNumeric)
    {
        switch (operation)
        {
        case kernel::AlgorithmCompareOperator::Equal:
            output = leftScaled == rightScaled; return true;
        case kernel::AlgorithmCompareOperator::NotEqual:
            output = leftScaled != rightScaled; return true;
        case kernel::AlgorithmCompareOperator::Less:
            output = leftScaled < rightScaled; return true;
        case kernel::AlgorithmCompareOperator::LessOrEqual:
            output = leftScaled <= rightScaled; return true;
        case kernel::AlgorithmCompareOperator::Greater:
            output = leftScaled > rightScaled; return true;
        case kernel::AlgorithmCompareOperator::GreaterOrEqual:
            output = leftScaled >= rightScaled; return true;
        }
    }
    if (operation == kernel::AlgorithmCompareOperator::Equal)
    {
        output = left == right;
        return true;
    }
    if (operation == kernel::AlgorithmCompareOperator::NotEqual)
    {
        output = left != right;
        return true;
    }
    const auto* leftString = std::get_if<std::string>(&left.data);
    const auto* rightString = std::get_if<std::string>(&right.data);
    if (leftString == nullptr || rightString == nullptr) return false;
    switch (operation)
    {
    case kernel::AlgorithmCompareOperator::Less:
        output = *leftString < *rightString; return true;
    case kernel::AlgorithmCompareOperator::LessOrEqual:
        output = *leftString <= *rightString; return true;
    case kernel::AlgorithmCompareOperator::Greater:
        output = *leftString > *rightString; return true;
    case kernel::AlgorithmCompareOperator::GreaterOrEqual:
        output = *leftString >= *rightString; return true;
    default:
        return false;
    }
}

MechanismValue ScopeAsValue(const ScopeValue& source)
{
    if (source.kind == kernel::AlgorithmSemanticScopeSubjectKind::Value)
    {
        return source.value;
    }
    kernel::MechanismReference reference;
    reference.type = source.type;
    reference.value = source.id;
    switch (source.kind)
    {
    case kernel::AlgorithmSemanticScopeSubjectKind::Entity:
        reference.kind = kernel::MechanismReferenceKind::Entity;
        break;
    case kernel::AlgorithmSemanticScopeSubjectKind::MechanismInstance:
        reference.kind = kernel::MechanismReferenceKind::MechanismInstance;
        break;
    case kernel::AlgorithmSemanticScopeSubjectKind::Relation:
        reference.kind = kernel::MechanismReferenceKind::Relation;
        break;
    case kernel::AlgorithmSemanticScopeSubjectKind::StaticDefinition:
        reference.kind = kernel::MechanismReferenceKind::StaticDefinition;
        break;
    case kernel::AlgorithmSemanticScopeSubjectKind::Value:
        break;
    }
    return MechanismValue(reference);
}

// Bit for bit the same value: Decimals compare by representation, so -0.0 is
// not 0.0 and a NaN is itself. Collections sharing storage are the same
// collection.
bool IdenticalValues(const MechanismValue& first, const MechanismValue& second)
{
    if (first.data.index() != second.data.index()) return false;
    if (const auto* left = std::get_if<double>(&first.data))
    {
        const double right = std::get<double>(second.data);
        return std::memcmp(left, &right, sizeof(double)) == 0;
    }
    if (const auto* left = std::get_if<MechanismValue::List>(&first.data))
    {
        const auto& right = std::get<MechanismValue::List>(second.data);
        if (left->size() != right.size()) return false;
        if (left->StorageIdentity() != nullptr && left->StorageIdentity() == right.StorageIdentity()) return true;
        for (std::size_t index = 0; index < left->size(); ++index)
            if (!IdenticalValues((*left)[index], right[index])) return false;
        return true;
    }
    if (const auto* left = std::get_if<MechanismValue::Object>(&first.data))
    {
        const auto& right = std::get<MechanismValue::Object>(second.data);
        if (left->size() != right.size()) return false;
        if (left->StorageIdentity() != nullptr && left->StorageIdentity() == right.StorageIdentity()) return true;
        auto other = right.begin();
        for (const auto& member : *left)
        {
            if (member.first != other->first || !IdenticalValues(member.second, other->second)) return false;
            ++other;
        }
        return true;
    }
    return first.data == second.data;
}

class StagedSemanticWorld
{
    struct Column
    {
        std::pair<std::uint64_t, std::uint64_t> generation;
        std::unordered_map<std::int64_t, std::vector<kernel::EntityId>> integers;
        std::unordered_map<std::string, std::vector<kernel::EntityId>> strings;
        kernel::EntityId last{};
        std::size_t rows = 0;
    };

    using ColumnKey = std::tuple<kernel::AlgorithmSemanticScopeRootKind, std::uint64_t,
        std::uint64_t, std::uint32_t, MechanismValueKind>;
    struct ColumnIndex
    {
        std::map<ColumnKey, std::shared_ptr<const Column>> columns;
        std::size_t rows = 0;
    };

public:
    explicit StagedSemanticWorld(const AlgorithmInvocationContext& context)
        : world_(context.query.ForkWorld(context.rng, context.tick)), catalog_(context.catalog)
    {
        Publish();
    }

    explicit StagedSemanticWorld(const SemanticEffectContext& context)
        : world_(context.world.Entities(), context.world.Components(),
              context.world.Relations(), context.world.Mechanisms(),
              context.world.AlgorithmEvents(), context.world.RngStreams(),
              context.tick, context.world.Revision()),
          catalog_(context.catalog)
    {
        Publish();
    }

    // A staging's state with nothing pending, kept apart from the staging so
    // that speculative copies can be made from it on other threads while the
    // staging itself moves on. Everything in it is shared, never mutated:
    // the staging copies whatever it changes while this still refers to it.
    struct ForkState
    {
        WorldQuerySnapshot query;
        kernel::DeterministicRngSnapshot rng;
        std::uint64_t tick = 0;
        const kernel::FrozenRuntimeCatalog* catalog = nullptr;
        kernel::AlgorithmSourceSpan failureSpan;
        std::map<std::pair<std::uint64_t, std::uint32_t>, std::uint64_t> fieldEpochs;
        std::uint64_t topologyEpoch = 0;
        ColumnIndex index;
    };

    // Empty while writes are pending: a copy must not have to carry them.
    std::optional<ForkState> Fork() const
    {
        if (pendingFirst_ != commands_.size()) return std::nullopt;
        return ForkState{query_, rng_, world_.Tick(), &catalog_, failureSpan_, fieldEpochs_, topologyEpoch_, index_};
    }

    // A private copy for speculative iterations of a parallel Effect Block.
    // What they observe is what serial execution would show them -- unless
    // an iteration committed since the state was taken changed it, which is
    // what the read log is for.
    explicit StagedSemanticWorld(const ForkState& state)
        : world_(state.query.ForkWorld(state.rng, state.tick)),
          catalog_(*state.catalog),
          failureSpan_(state.failureSpan),
          fieldEpochs_(state.fieldEpochs),
          topologyEpoch_(state.topologyEpoch),
          index_(state.index),
          speculative_(true)
    {
        Publish();
    }

    const WorldQuerySnapshot& Query() const { return query_; }
    const kernel::DeterministicRngSnapshot& Rng() const { return rng_; }
    std::uint64_t Tick() const { return world_.Tick(); }
    std::size_t CommandCount() const { return commands_.size(); }


    // Every command applied from now on is also recorded as the world state
    // it changes. Null stops recording. With `keepBefore`, the value each
    // Component field had before its first write is kept as well, so
    // DropUnchanged can tell which writes left it as it was.
    void LogWrites(std::vector<kernel::WorldAccess>* writes, bool keepBefore = false)
    {
        writes_ = writes;
        keepBefore_ = writes && keepBefore;
        before_.clear();
    }

    // Removes from `writes` the Component fields now identical to what they
    // were before the first logged write, and the records whose written
    // fields all are: whoever reads them later cannot tell the writes
    // happened. Sound only for writes applied to this staging, whose
    // "before" is what every later reader would otherwise have seen.
    void DropUnchanged(std::vector<kernel::WorldAccess>& writes)
    {
        using Field = std::tuple<std::uint64_t, std::uint64_t, std::uint32_t>;
        std::set<Field> unchanged;
        std::set<std::pair<std::uint64_t, std::uint64_t>> changedRecords;
        for (const auto& [key, previous] : before_)
        {
            const auto& [owner, component, field] = key;
            const auto* now = ComponentField(kernel::EntityId{owner}, kernel::ComponentTypeId{component},
                kernel::ComponentFieldSlotId{field});
            if (previous && now && IdenticalValues(previous->Read(), now->Read())) unchanged.insert(key);
            else changedRecords.insert({owner, component});
        }
        writes.erase(std::remove_if(writes.begin(), writes.end(), [&](const kernel::WorldAccess& access) {
            if (access.kind == kernel::WorldAccessKind::ComponentField)
                return unchanged.count({access.a, access.b, access.c}) != 0;
            if (access.kind == kernel::WorldAccessKind::ComponentRecord)
                return changedRecords.count({access.a, access.b}) == 0;
            return false;
        }), writes.end());
        before_.clear();
    }

    // A flush the executor asked for, as opposed to the one Apply makes
    // before a structural command. A speculative copy remembers where.
    world::StagedWorldTransactionResult FlushStaged()
    {
        if (speculative_)
        {
            journal_.push_back({true, 0, 0, {}});
            structural_ = true;
        }
        return Flush();
    }

    // Applies the pending Component writes to the staged world now, if they
    // apply cleanly, so speculative copies start with nothing pending to
    // carry. Field values are only ever read through the pending overlay (a
    // read path flushes first), so flushing early changes nothing anyone
    // observes -- except a write the staged world rejects, whose failure
    // must surface where serial execution meets it. Then nothing changes and
    // the result is false.
    bool TryFlushPending()
    {
        if (pendingFirst_ == commands_.size()) return true;
        const auto result = world::WorldTransactionExecutor{}.ApplyStaged(
            world_, commands_, pendingFirst_, commands_.size() - pendingFirst_, catalog_, Tick());
        if (!result) return false;
        pendingFirst_ = commands_.size();
        pendingSpans_.clear();
        fields_.clear();
        Publish();
        return true;
    }

    // True when the iteration only wrote Component fields and never asked
    // for a flush: its replay cannot be rejected.
    bool JournalOnlyFields() const noexcept { return !structural_; }

    // Everything needed to undo a replay that was rejected part way.
    struct Checkpoint
    {
        world::AuthoritativeWorld world;
        WorldQuerySnapshot query;
        kernel::DeterministicRngSnapshot rng;
        std::size_t commands = 0;
        std::size_t pendingFirst = 0;
        std::vector<kernel::AlgorithmSourceSpan> pendingSpans;
        kernel::AlgorithmSourceSpan failureSpan;
        std::map<std::tuple<std::uint64_t, std::uint64_t, std::uint32_t>, std::size_t> fields;
        std::map<std::pair<std::uint64_t, std::uint32_t>, std::uint64_t> fieldEpochs;
        std::uint64_t topologyEpoch = 0;
    };

    Checkpoint Save() const
    {
        return {world_, query_, rng_, commands_.size(), pendingFirst_, pendingSpans_, failureSpan_,
            fields_, fieldEpochs_, topologyEpoch_};
    }

    void Restore(Checkpoint saved)
    {
        world_ = std::move(saved.world);
        query_ = std::move(saved.query);
        rng_ = std::move(saved.rng);
        commands_.erase(commands_.begin() + static_cast<std::ptrdiff_t>(saved.commands), commands_.end());
        pendingFirst_ = saved.pendingFirst;
        pendingSpans_ = std::move(saved.pendingSpans);
        failureSpan_ = saved.failureSpan;
        fields_ = std::move(saved.fields);
        fieldEpochs_ = std::move(saved.fieldEpochs);
        topologyEpoch_ = saved.topologyEpoch;
        index_ = {};
    }

    // Re-applies an accepted speculative iteration: its batches and flushes
    // in the order it made them, so this staging ends where serial execution
    // of the iteration would have left it. The copy's commands are consumed.
    world::StagedWorldTransactionResult Replay(StagedSemanticWorld& copy)
    {
        for (const auto& step : copy.journal_)
        {
            if (step.flush)
            {
                const auto flushed = Flush();
                if (!flushed) return flushed;
                continue;
            }
            const auto first = copy.commands_.begin() + static_cast<std::ptrdiff_t>(step.first);
            std::vector<kernel::WorldCommand> batch(std::make_move_iterator(first),
                std::make_move_iterator(first + static_cast<std::ptrdiff_t>(step.count)));
            const auto applied = Apply(std::move(batch), step.span);
            if (!applied) return applied;
        }
        return {};
    }

    std::pair<std::uint64_t, std::uint64_t> WatchComponentField(
        kernel::ComponentTypeId component, kernel::ComponentFieldSlotId field)
    {
        return {topologyEpoch_, fieldEpochs_.try_emplace({component.value, field.value}, 0).first->second};
    }

    const std::vector<kernel::EntityId>* Lookup(
        const kernel::AlgorithmSemanticScope& scope, const kernel::AlgorithmSemanticExpressionNode& field,
        const MechanismValue& needle, const std::vector<kernel::EntityId>& candidates, kernel::EntityId& last)
    {
        const auto component = field.component;
        const auto slot = field.componentField;
        const auto generation = WatchComponentField(component, slot);
        const ColumnKey key{scope.root, scope.queryType, component.value, slot.value, needle.Kind()};
        kernel::NoteWorldRead(kernel::WorldAccessKind::ComponentColumn, component.value, 0, slot.value);
        auto found = index_.columns.find(key);
        if (found != index_.columns.end() && found->second->generation != generation)
        {
            index_.rows -= found->second->rows;
            index_.columns.erase(found);
            found = index_.columns.end();
        }
        if (found == index_.columns.end())
        {
            if (index_.columns.size() >= 32 || candidates.size() > 131072 - index_.rows) return nullptr;
            const kernel::WorldReadScope alreadyRecorded(nullptr);
            auto column = std::make_shared<Column>();
            column->generation = generation;
            column->rows = candidates.size();
            std::vector<std::pair<std::uint64_t, std::uint64_t>> ordered;
            if (scope.root == kernel::AlgorithmSemanticScopeRootKind::ComponentOwners)
            {
                ordered.reserve(candidates.size());
                for (const auto owner : candidates)
                {
                    const auto* record = query_.Entities().Find(owner);
                    ordered.emplace_back(record ? record->type.value : 0, owner.value);
                }
                if (!std::is_sorted(ordered.begin(), ordered.end())) std::sort(ordered.begin(), ordered.end());
            }
            column->last = ordered.empty() ? candidates.back() : kernel::EntityId{ordered.back().second};
            for (std::size_t index = 0; index < candidates.size(); ++index)
            {
                const auto owner = ordered.empty() ? candidates[index] : kernel::EntityId{ordered[index].second};
                const auto* handle = ComponentField(owner, component, slot);
                if (!handle || handle->Read().Kind() == MechanismValueKind::Null) continue;
                const auto& value = handle->Read();
                if (value.Kind() != needle.Kind()) return nullptr;
                if (const auto* integer = std::get_if<std::int64_t>(&value.data))
                    column->integers[*integer].push_back(owner);
                else
                {
                    const auto& text = std::get<std::string>(value.data);
                    if (text.size() > 1024) return nullptr;
                    column->strings[text].push_back(owner);
                }
            }
            index_.rows += column->rows;
            found = index_.columns.emplace(key, std::move(column)).first;
        }
        last = found->second->last;
        static const std::vector<kernel::EntityId> empty;
        const auto find = [](const auto& groups, const auto& value) {
            const auto group = groups.find(value);
            return group == groups.end() ? &empty : &group->second;
        };
        if (const auto* integer = std::get_if<std::int64_t>(&needle.data))
            return find(found->second->integers, *integer);
        return find(found->second->strings, std::get<std::string>(needle.data));
    }

    // Advances whenever a staged command could change which Entities exist,
    // their types or the Components they own. Field writes never do.
    std::uint64_t TopologyEpoch() const noexcept { return topologyEpoch_; }

    const SharedMechanismValue* ComponentField(kernel::EntityId owner,
        kernel::ComponentTypeId component, kernel::ComponentFieldSlotId field) const
    {
        // A pending write is this staging's own: a copy starts with none, so
        // no earlier iteration decides what it holds.
        const auto found = fields_.find({owner.value, component.value, field.value});
        if (found != fields_.end())
            return &std::get<kernel::ComponentSetFieldCommand>(commands_[found->second].payload).value;
        // One field, recorded as such: the record lookup below is how it is
        // read, not a read of the whole record. A field this copy wrote and
        // then flushed is its own value, which no earlier iteration decides.
        if (ownFields_.count({owner.value, component.value, field.value}) == 0)
            kernel::NoteWorldRead(kernel::WorldAccessKind::ComponentField,
                owner.value, component.value, field.value);
        const kernel::WorldReadScope fieldRead(nullptr);
        const auto* record = query_.Components().Find(owner, component);
        return record && field.value < record->values.size() ? &record->values.Handle(field.value) : nullptr;
    }

    world::StagedWorldTransactionResult Flush()
    {
        if (pendingFirst_ == commands_.size()) return {};
        ExecutionProfileSpan profile("staged_flush");
        const auto result = world::WorldTransactionExecutor{}.ApplyStaged(
            world_, commands_, pendingFirst_, commands_.size() - pendingFirst_, catalog_, Tick());
        profile.Finish(&commands_, 0, pendingFirst_);
        if (!result && result.commandIndex < pendingSpans_.size()) failureSpan_ = pendingSpans_[result.commandIndex];
        pendingFirst_ = commands_.size();
        pendingSpans_.clear();
        fields_.clear();
        if (result) Publish();
        return result;
    }

    BytecodeTransactionOutcome Complete(BytecodeTransactionOutcome outcome)
    {
        if (outcome && !Flush())
        {
            outcome.status = BytecodeTransactionStatus::OperandTypeMismatch;
            outcome.message = "staged world rejected component writes";
            outcome.commands.clear();
            outcome.sourceSpan = failureSpan_;
        }
        if (outcome) outcome.commands = std::move(commands_);
        return outcome;
    }

    world::StagedWorldTransactionResult Apply(std::vector<kernel::WorldCommand> commands,
        kernel::AlgorithmSourceSpan span)
    {
        if (keepBefore_)
        {
            const kernel::WorldReadScope pause(nullptr);
            for (const auto& command : commands)
                if (const auto* field = std::get_if<kernel::ComponentSetFieldCommand>(&command.payload))
                {
                    const std::tuple<std::uint64_t, std::uint64_t, std::uint32_t> key{
                        field->owner.value, field->component.value, field->field.value};
                    if (before_.count(key) != 0) continue;
                    const auto* current = ComponentField(field->owner, field->component, field->field);
                    before_.emplace(key, current ? std::optional<SharedMechanismValue>(*current) : std::nullopt);
                }
        }
        if (writes_) NoteWrites(commands);
        if (speculative_)
        {
            journal_.push_back({false, commands_.size(), commands.size(), span});
            if (!std::all_of(commands.begin(), commands.end(), [](const auto& command) {
                    return std::holds_alternative<kernel::ComponentSetFieldCommand>(command.payload);
                })) structural_ = true;
        }
        if (std::all_of(commands.begin(), commands.end(), [](const auto& command) {
                return std::holds_alternative<kernel::ComponentSetFieldCommand>(command.payload);
            }))
        {
            for (auto& command : commands)
            {
                const auto& field = std::get<kernel::ComponentSetFieldCommand>(command.payload);
                const auto watched = fieldEpochs_.find({field.component.value, field.field.value});
                if (watched != fieldEpochs_.end()) ++watched->second;
                fields_.insert_or_assign({field.owner.value, field.component.value, field.field.value}, commands_.size());
                commands_.push_back(std::move(command));
                pendingSpans_.push_back(span);
            }
            return {};
        }
        const auto flushed = Flush();
        if (!flushed) return flushed;
        ++topologyEpoch_;
        ExecutionProfileSpan profile("staged_apply");
        commands_.insert(commands_.end(), std::make_move_iterator(commands.begin()),
            std::make_move_iterator(commands.end()));
        const auto result = world::WorldTransactionExecutor{}.ApplyStaged(
            world_, commands_, pendingFirst_, commands_.size() - pendingFirst_, catalog_, Tick());
        profile.Finish(&commands_, 0, pendingFirst_);
        pendingFirst_ = commands_.size();
        if (result) Publish();
        return result;
    }

private:
    struct JournalStep
    {
        bool flush = false;
        std::size_t first = 0;
        std::size_t count = 0;
        kernel::AlgorithmSourceSpan span;
    };

    void Publish()
    {
        query_ = *service_.Publish(world_);
        rng_.Publish(world_.RngStreams(), world_.Tick(), world_.Revision());
    }

    // What each command changes, at the granularity reads are recorded in.
    // Anything that changes which Entities, Components or Mechanisms exist
    // is Everything.
    void NoteWrites(const std::vector<kernel::WorldCommand>& commands)
    {
        using kernel::WorldAccessKind;
        // The lookup below is made for the log, not by the evaluation.
        const kernel::WorldReadScope pause(nullptr);
        auto& out = *writes_;
        for (const auto& command : commands)
        {
            if (const auto* field = std::get_if<kernel::ComponentSetFieldCommand>(&command.payload))
            {
                out.push_back({WorldAccessKind::ComponentRecord, field->owner.value, field->component.value});
                out.push_back({WorldAccessKind::ComponentField, field->owner.value, field->component.value,
                    field->field.value});
                if (speculative_) ownFields_.insert({field->owner.value, field->component.value, field->field.value});
            }
            else if (const auto* added = std::get_if<kernel::RelationAddCommand>(&command.payload))
            {
                out.push_back({WorldAccessKind::RelationRecord,
                    kernel::StableRelationId(added->type, added->source, added->target).value});
                out.push_back({WorldAccessKind::RelationType, added->type.value});
                out.push_back({WorldAccessKind::RelationOutgoing, added->type.value, added->source.value});
                out.push_back({WorldAccessKind::RelationIncoming, added->type.value, added->target.value});
            }
            else if (const auto* removed = std::get_if<kernel::RelationRemoveCommand>(&command.payload))
            {
                out.push_back({WorldAccessKind::RelationRecord, removed->relation.value});
                if (const auto* record = query_.Relations().Find(removed->relation))
                {
                    out.push_back({WorldAccessKind::RelationType, record->type.value});
                    out.push_back({WorldAccessKind::RelationOutgoing, record->type.value, record->source.value});
                    out.push_back({WorldAccessKind::RelationIncoming, record->type.value, record->target.value});
                }
                else out.push_back({WorldAccessKind::Everything});
            }
            else if (const auto* mechanism = std::get_if<kernel::MechanismCommand>(&command.payload))
            {
                const bool fieldsOnly =
                    std::holds_alternative<kernel::MechanismSetFieldOperation>(mechanism->operation)
                    || std::holds_alternative<kernel::MechanismAddFieldOperation>(mechanism->operation)
                    || std::holds_alternative<kernel::MechanismReplaceAlgorithmStateOperation>(mechanism->operation);
                out.push_back(fieldsOnly
                    ? kernel::WorldAccess{WorldAccessKind::Mechanism, mechanism->target.value}
                    : kernel::WorldAccess{WorldAccessKind::Everything});
            }
            else if (std::holds_alternative<kernel::ScheduledEventScheduleCommand>(command.payload)
                || std::holds_alternative<kernel::ScheduledEventCancelCommand>(command.payload)
                || std::holds_alternative<kernel::InvokeCapabilityCommand>(command.payload))
                out.push_back({WorldAccessKind::ScheduledEvents});
            else if (const auto* created = std::get_if<kernel::RngStreamCreateCommand>(&command.payload))
                out.push_back({WorldAccessKind::RngStream, created->stream.value});
            else if (const auto* advanced = std::get_if<kernel::RngStreamAdvanceCommand>(&command.payload))
                out.push_back({WorldAccessKind::RngStream, advanced->stream.value});
            else out.push_back({WorldAccessKind::Everything});
        }
    }

    world::AuthoritativeWorld world_;
    const kernel::FrozenRuntimeCatalog& catalog_;
    WorldQueryService service_;
    WorldQuerySnapshot query_;
    kernel::DeterministicRngSnapshot rng_;
    std::vector<kernel::WorldCommand> commands_;
    std::size_t pendingFirst_ = 0;
    std::vector<kernel::AlgorithmSourceSpan> pendingSpans_;
    kernel::AlgorithmSourceSpan failureSpan_;
    std::map<std::tuple<std::uint64_t, std::uint64_t, std::uint32_t>, std::size_t> fields_;
    std::map<std::pair<std::uint64_t, std::uint32_t>, std::uint64_t> fieldEpochs_;
    std::uint64_t topologyEpoch_ = 0;
    ColumnIndex index_;
    // Speculative copies only: journal_ records what the iterations applied.
    bool speculative_ = false;
    bool structural_ = false;
    bool keepBefore_ = false;
    std::map<std::tuple<std::uint64_t, std::uint64_t, std::uint32_t>, std::optional<SharedMechanismValue>> before_;
    std::set<std::tuple<std::uint64_t, std::uint64_t, std::uint32_t>> ownFields_;
    std::vector<JournalStep> journal_;
    std::vector<kernel::WorldAccess>* writes_ = nullptr;
};


// All semantic continuations are resumed from a single flat loop.
// A direct coroutine_handle return from await_suspend may still accumulate
// native stack frames in non-optimised compiler builds. This trampoline never
// calls resume() from another coroutine's resume() frame.
inline thread_local std::coroutine_handle<> semanticNextContinuation{};

inline void ScheduleSemanticContinuation(std::coroutine_handle<> next) noexcept
{
    // Only one continuation is runnable at a time: all semantic operations
    // suspend their caller before scheduling their callee, or vice versa.
    if (semanticNextContinuation) std::terminate();
    semanticNextContinuation = next;
}

#if defined(_MSC_VER)
class SemanticFrameCache
{
    struct Slot { void* pointer; std::size_t bytes; };
    static constexpr std::size_t capacity = 32;
    static constexpr std::size_t maximumBytes = 512 * 1024;
    Slot slots_[capacity]{};
    std::size_t count_ = 0;
    std::size_t retained_ = 0;

public:
    ~SemanticFrameCache()
    {
        while (count_) ::operator delete(slots_[--count_].pointer);
    }

    void* Acquire(std::size_t bytes)
    {
        for (auto index = count_; index != 0; --index)
        {
            auto& slot = slots_[index - 1];
            if (slot.bytes != bytes) continue;
            auto* pointer = slot.pointer;
            slot = slots_[--count_];
            retained_ -= bytes;
            return pointer;
        }
        return ::operator new(bytes);
    }

    void Release(void* pointer, std::size_t bytes) noexcept
    {
        if (count_ == capacity || bytes > maximumBytes - retained_)
            return ::operator delete(pointer);
        slots_[count_++] = {pointer, bytes};
        retained_ += bytes;
    }
};

thread_local SemanticFrameCache semanticFrames;
#endif

template <class T>
class SemanticTask
{
public:
    struct promise_type;
    using Handle = std::coroutine_handle<promise_type>;

    struct promise_type
    {
#if defined(_MSC_VER)
        static void* operator new(std::size_t bytes) { return semanticFrames.Acquire(bytes); }
        static void operator delete(void* pointer, std::size_t bytes) noexcept { semanticFrames.Release(pointer, bytes); }
#endif
        std::optional<T> result;
        std::exception_ptr error;
        std::coroutine_handle<> continuation;

        SemanticTask get_return_object() noexcept
        {
            return SemanticTask{Handle::from_promise(*this)};
        }
        std::suspend_always initial_suspend() const noexcept { return {}; }
        struct FinalAwaiter
        {
            bool await_ready() const noexcept { return false; }
            void await_suspend(Handle done) const noexcept
            {
                if (auto parent = done.promise().continuation)
                    ScheduleSemanticContinuation(parent);
            }
            void await_resume() const noexcept {}
        };
        FinalAwaiter final_suspend() const noexcept { return {}; }
        void return_value(T value) { result.emplace(std::move(value)); }
        void unhandled_exception() noexcept { error = std::current_exception(); }
    };

    explicit SemanticTask(Handle handle) noexcept : handle_(handle) {}
    SemanticTask(const SemanticTask&) = delete;
    SemanticTask& operator=(const SemanticTask&) = delete;
    SemanticTask(SemanticTask&& other) noexcept : handle_(std::exchange(other.handle_, {})) {}
    SemanticTask& operator=(SemanticTask&& other) noexcept
    {
        if (this != &other)
        {
            if (handle_) handle_.destroy();
            handle_ = std::exchange(other.handle_, {});
        }
        return *this;
    }
    ~SemanticTask() { if (handle_) handle_.destroy(); }

    bool await_ready() const noexcept { return false; }
    void await_suspend(std::coroutine_handle<> parent) noexcept
    {
        handle_.promise().continuation = parent;
        ScheduleSemanticContinuation(handle_);
    }
    T await_resume()
    {
        auto& promise = handle_.promise();
        if (promise.error) std::rethrow_exception(promise.error);
        return std::move(*promise.result);
    }

    T Run()
    {
        if (!handle_) throw std::logic_error("invalid semantic coroutine");
        // A nested synchronous use (the independent identity-lookup fast
        // path) keeps the suspended outer run's continuation untouched.
        const auto previous = std::exchange(semanticNextContinuation, {});
        semanticNextContinuation = handle_;
        try
        {
            while (semanticNextContinuation)
            {
                auto current = std::exchange(semanticNextContinuation, {});
                current.resume();
            }
        }
        catch (...)
        {
            semanticNextContinuation = previous;
            throw;
        }
        semanticNextContinuation = previous;
        if (!handle_.done())
            throw std::logic_error("semantic task suspended without completion");
        return await_resume();
    }

private:
    Handle handle_{};
};

template <class T>
T SyncSemanticTask(SemanticTask<T> task)
{
    return task.Run();
}

class SemanticExecutor
{
    struct FrameCheckpoint
    {
        SemanticExecutor& executor;
        FrameCheckpoint* parent;
        std::map<std::size_t, std::optional<ScopeValue>> saved;

        explicit FrameCheckpoint(SemanticExecutor& owner)
            : executor(owner), parent(owner.frameCheckpoint_)
        {
            executor.frameCheckpoint_ = this;
        }

        FrameCheckpoint(const FrameCheckpoint&) = delete;
        FrameCheckpoint& operator=(const FrameCheckpoint&) = delete;

        ~FrameCheckpoint()
        {
            for (auto& [slot, value] : saved)
                executor.frames_[slot] = std::move(value);
            executor.frameCheckpoint_ = parent;
        }
    };

public:
    // From an Algorithm invocation: everything is available.
    SemanticExecutor(
        const kernel::AlgorithmSemanticProgram& program,
        const AlgorithmInvocationContext& context,
        std::vector<MechanismValue>& selfValues,
        kernel::MechanismLifecycleState& lifecycle,
        StagedSemanticWorld* staging = nullptr
    )
        : program_(program),
          query_{
              staging ? staging->Query() : context.query,
              staging ? staging->Query().Mechanisms() : context.snapshot,
              context.catalog,
              context.budget,
              &context.instance,
              staging ? &staging->Rng() : &context.rng,
              context.scheduledEvent,
              // An Algorithm has no Query subject. The EntityId an invocation
              // may carry is for AlgorithmReadRoot::SubjectEntity, which
              // read_path resolves from the invocation context directly --
              // routing it here as well would give `root = subject` a
              // meaning inside an Algorithm, and the resolver rejects it
              // there on purpose.
              std::nullopt
          },
          invocation_(&context),
          selfValues_(selfValues),
          lifecycle_(lifecycle),
          frames_(program.contextSlotCount),
          staging_(staging),
          workers_(context.workers)
    {
    }

    SemanticExecutor(
        const kernel::AlgorithmSemanticProgram& program,
        const SemanticQueryContext& context,
        std::vector<MechanismValue>& selfValues,
        kernel::MechanismLifecycleState& lifecycle,
        StagedSemanticWorld* staging = nullptr
    )
        : program_(program),
          query_(context),
          invocation_(nullptr),
          selfValues_(selfValues),
          lifecycle_(lifecycle),
          frames_(program.contextSlotCount),
          staging_(staging)
    {
    }

    // What a speculative iteration of a parallel Effect Block takes from the
    // executor running the block, copied when the block starts: that
    // executor then runs iterations in place and changes its own state while
    // speculation goes on. An iteration binds every context it reads, or
    // reads a context enclosing the block, which no iteration changes -- so
    // the frames as the block starts serve each of them.
    struct ForkFrame
    {
        const kernel::AlgorithmSemanticProgram* program = nullptr;
        const kernel::FrozenRuntimeCatalog* catalog = nullptr;
        const kernel::MechanismInstance* instance = nullptr;
        const kernel::ScheduledAlgorithmEvent* scheduledEvent = nullptr;
        std::optional<SemanticScopeSubject> subject;
        std::vector<std::optional<std::vector<kernel::MechanismReference>>> roles;
        const MechanismValue::Object* inputs = nullptr;
        const AlgorithmInvocationContext* invocation = nullptr;
        Frames frames;
        const std::vector<MechanismValue>* templateParameters = nullptr;
        std::vector<const kernel::AlgorithmSemanticEffectTemplate*> activeTemplates;
        std::size_t legacyVisible = 0;
        std::size_t expressionDepth = 0;
        std::size_t contextConditionDepth = 0;
        std::size_t contextInvocationDepth = 0;
        kernel::AlgorithmSourceSpan currentSpan;
        kernel::AlgorithmSourceSpan predicateSpan;
    };

    ForkFrame CaptureForkFrame() const
    {
        return {&program_, &query_.catalog, query_.instance, query_.scheduledEvent, query_.subject,
            query_.roles, query_.inputs, invocation_, frames_, templateParameters_, activeTemplates_, legacyVisible_,
            expressionDepth_, contextConditionDepth_, contextInvocationDepth_, currentSpan_, predicateSpan_};
    }

    // Speculative iterations of a parallel Effect Block: the block's program,
    // frames and template state, over a private staged copy, a private
    // budget and private copies of the invoking instance's fields. `cancel`
    // set makes the evaluation stop as if out of budget.
    SemanticExecutor(
        const ForkFrame& frame,
        StagedSemanticWorld& staging,
        AlgorithmExecutionBudget& budget,
        std::vector<MechanismValue>& selfValues,
        kernel::MechanismLifecycleState& lifecycle,
        const std::atomic<bool>& cancel
    )
        : program_(*frame.program),
          query_{staging.Query(), staging.Query().Mechanisms(), *frame.catalog, budget,
              frame.instance, &staging.Rng(), frame.scheduledEvent, frame.subject, frame.roles, frame.inputs},
          invocation_(frame.invocation),
          selfValues_(selfValues),
          lifecycle_(lifecycle),
          frames_(frame.frames),
          templateParameters_(frame.templateParameters),
          activeTemplates_(frame.activeTemplates),
          legacyVisible_(frame.legacyVisible),
          expressionDepth_(frame.expressionDepth),
          contextConditionDepth_(frame.contextConditionDepth),
          contextInvocationDepth_(frame.contextInvocationDepth),
          staging_(&staging),
          currentSpan_(frame.currentSpan),
          predicateSpan_(frame.predicateSpan),
          speculative_(true),
          cancel_(&cancel)
    {
    }

    void SetWorkers(const kernel::WorkerPool* workers) noexcept { workers_ = workers; }

    // One Scope, no Algorithm. The public shape of what EvaluateScope has
    // always done privately.
    SemanticScopeResult EvaluateScopeStandalone(
        const kernel::AlgorithmSemanticScope& scope
    )
    {
        SemanticScopeResult output;
        if (scope.contextSlot.value >= frames_.size())
        {
            output.status = SemanticScopeStatus::Fault;
            output.message =
                "Scope binds a context slot outside the program's frame";
            return output;
        }
        ScopeResult result = EvaluateScope(scope);
        output.message = std::move(result.message);
        output.values = std::move(result.values);
        if (budgetExceeded_)
        {
            output.status = SemanticScopeStatus::BudgetExceeded;
            return output;
        }
        switch (result.status)
        {
        case SemanticStatus::Ok:
            output.status = SemanticScopeStatus::Ok;
            break;
        case SemanticStatus::Empty:
        // Missing means a root resolved to nothing -- an unset role, an
        // unbound frame. From outside, "the Scope named no subjects" is one
        // answer, not two; Unavailable is reserved for the case where the
        // CONTEXT could not supply the root at all, which is a different
        // conversation with the author.
        case SemanticStatus::Missing:
            output.status = SemanticScopeStatus::Empty;
            break;
        case SemanticStatus::Fault:
            output.status = result.unavailable
                ? SemanticScopeStatus::Unavailable
                : SemanticScopeStatus::Fault;
            break;
        }
        return output;
    }

    // C1: a Query's Scope chain no longer calls itself recursively.
    template<typename Value, typename Project>
    ScopeChainResult<Value> EvaluateScopeChain(
        const std::vector<kernel::AlgorithmSemanticScope>& scopes,
        Project project)
    {
        using Result = ScopeChainResult<Value>;
        const auto fault = [](std::string message)
        {
            Result output;
            output.status = SemanticStatus::Fault;
            output.message = std::move(message);
            return output;
        };
        if (scopes.empty()) return fault("Query Scope chain is empty");
        struct WorkFrame
        {
            std::size_t index = 0;
            bool entered = false;
            std::size_t next = 0;
            ScopeResult selected;
            Result combined;
        };
        std::vector<WorkFrame> work{{0}};
        std::optional<Result> completed;
        while (!work.empty())
        {
            WorkFrame& frame = work.back();
            const auto& scope = scopes[frame.index];
            if (!frame.entered)
            {
                if (scope.contextSlot.value >= frames_.size())
                {
                    completed = fault("Scope binds a context slot outside the program's frame");
                    work.pop_back();
                    continue;
                }
                frame.selected = EvaluateScope(scope);
                if (frame.selected.status != SemanticStatus::Ok
                    || frame.index + 1 == scopes.size())
                {
                    if constexpr (std::is_same_v<Value, ScopeValue>)
                        completed = std::move(frame.selected);
                    else
                    {
                        completed.emplace();
                        completed->status = frame.selected.status;
                        completed->message = std::move(frame.selected.message);
                        completed->unavailable = frame.selected.unavailable;
                        completed->ordered = frame.selected.ordered;
                        if (frame.selected.status == SemanticStatus::Ok)
                        {
                            completed->values.reserve(frame.selected.values.size());
                            for (auto& value : frame.selected.values)
                            {
                                completed->values.push_back(project(std::move(value)));
                                if (budgetExceeded_)
                                {
                                    completed = fault("Query Scope projection exceeded the instruction budget");
                                    break;
                                }
                            }
                        }
                    }
                    work.pop_back();
                    continue;
                }
                frame.combined.ordered = frame.selected.ordered;
                frame.entered = true;
                continue;
            }
            if (completed)
            {
                Result nested = std::move(*completed);
                completed.reset();
                if (nested.status == SemanticStatus::Fault)
                {
                    completed = std::move(nested);
                    work.pop_back();
                    continue;
                }
                frame.combined.ordered = frame.combined.ordered || nested.ordered;
                if (!ConsumeWork(nested.values.size()))
                {
                    completed = fault("Query Scope chain exceeded the instruction budget");
                    work.pop_back();
                    continue;
                }
                frame.combined.values.insert(frame.combined.values.end(),
                    std::make_move_iterator(nested.values.begin()),
                    std::make_move_iterator(nested.values.end()));
            }
            if (frame.next < frame.selected.values.size())
            {
                frames_[scope.contextSlot.value] = frame.selected.values[frame.next++];
                work.push_back({frame.index + 1});
                continue;
            }
            if (std::none_of(frame.combined.values.begin(), frame.combined.values.end(),
                [](const auto& value) {
                    return ScopeSubject(value).kind == kernel::AlgorithmSemanticScopeSubjectKind::Value;
                }))
            {
                if (frame.combined.ordered)
                {
                    if (!ConsumeWork(frame.combined.values.size()))
                    {
                        completed = fault("Ordered Query deduplication exceeded the instruction budget");
                        work.pop_back();
                        continue;
                    }
                    std::set<std::tuple<kernel::AlgorithmSemanticScopeSubjectKind,
                        std::uint64_t, std::uint64_t>> seen;
                    frame.combined.values.erase(std::remove_if(frame.combined.values.begin(),
                        frame.combined.values.end(), [&seen](const Value& item) {
                            const auto& value = ScopeSubject(item);
                            return !seen.emplace(value.kind, value.type, value.id).second;
                        }), frame.combined.values.end());
                }
                else
                {
                    const auto less = [](const Value& firstItem, const Value& secondItem) {
                            const auto& first = ScopeSubject(firstItem);
                            const auto& second = ScopeSubject(secondItem);
                            if (first.kind != second.kind) return first.kind < second.kind;
                            if (first.type != second.type) return first.type < second.type;
                            return first.id < second.id;
                        };
                    if constexpr (std::is_same_v<Value, ScopeValue>)
                        std::sort(frame.combined.values.begin(), frame.combined.values.end(), less);
                    else
                        std::stable_sort(frame.combined.values.begin(), frame.combined.values.end(), less);
                    frame.combined.values.erase(std::unique(frame.combined.values.begin(),
                        frame.combined.values.end(), [](const Value& firstItem, const Value& secondItem) {
                            const auto& first = ScopeSubject(firstItem);
                            const auto& second = ScopeSubject(secondItem);
                            return first.kind == second.kind && first.type == second.type && first.id == second.id;
                        }), frame.combined.values.end());
                }
            }
            frame.combined.status = frame.combined.values.empty()
                ? SemanticStatus::Empty : SemanticStatus::Ok;
            completed = std::move(frame.combined);
            work.pop_back();
        }
        return std::move(*completed);
    }

    template<typename Value>
    SemanticScopeStatus ScopeChainStatus(const ScopeChainResult<Value>& result) const
    {
        if (budgetExceeded_)
            return SemanticScopeStatus::BudgetExceeded;
        if (result.status == SemanticStatus::Ok)
            return SemanticScopeStatus::Ok;
        if (result.status == SemanticStatus::Empty
            || result.status == SemanticStatus::Missing)
            return SemanticScopeStatus::Empty;
        return result.unavailable
            ? SemanticScopeStatus::Unavailable : SemanticScopeStatus::Fault;
    }

    SemanticScopeResult EvaluateScopesStandalone(
        const std::vector<kernel::AlgorithmSemanticScope>& scopes)
    {
        auto result = EvaluateScopeChain<ScopeValue>(scopes,
            [](ScopeValue value) { return value; });
        return {ScopeChainStatus(result), std::move(result.values), std::move(result.message)};
    }

    SemanticExpressionResult EvaluateBoundExpression(
        const kernel::AlgorithmSemanticExpression& expression)
    {
        SemanticExpressionResult output;
        if (expression.root < expression.nodes.size())
            currentSpan_ = expression.nodes[expression.root].sourceSpan;
        auto result = EvaluateExpression(expression);
        output.message = std::move(result.message);
        if (result.status == SemanticStatus::Ok && result.value)
        {
            output.status = SemanticExpressionStatus::Ok;
            output.value = std::move(*result.value);
        }
        else if (result.status == SemanticStatus::Missing) output.status = SemanticExpressionStatus::Missing;
        else if (result.status == SemanticStatus::Empty) output.status = SemanticExpressionStatus::Empty;
        output.budgetExceeded = budgetExceeded_;
        output.sourceSpan = currentSpan_;
        return output;
    }

    SemanticProjectionResult EvaluateProjectionStandalone(
        const std::vector<kernel::AlgorithmSemanticScope>& scopes,
        const kernel::AlgorithmSemanticQueryExpression& expression)
    {
        SemanticProjectionResult output;
        if (!expression.resolved)
        {
            output.status = SemanticScopeStatus::Fault;
            output.message = "Query expression is unresolved";
            return output;
        }
        if (!ValidateInputs(expression.inputs, output.message))
        {
            output.status = budgetExceeded_
                ? SemanticScopeStatus::BudgetExceeded : SemanticScopeStatus::Fault;
            return output;
        }
        auto result = EvaluateScopeChain<SemanticProjectionItem>(scopes,
            [this, &scopes, &expression](ScopeValue value) {
                frames_[scopes.back().contextSlot.value] = value;
                return SemanticProjectionItem{std::move(value), EvaluateBoundExpression(expression.expression)};
            });
        return {ScopeChainStatus(result), std::move(result.values), std::move(result.message)};
    }

    SemanticExpressionResult EvaluateExpressionStandalone(const kernel::AlgorithmSemanticQueryExpression& expression)
    {
        SemanticExpressionResult output;
        if (expression.expression.root < expression.expression.nodes.size())
            currentSpan_ = expression.expression.nodes[expression.expression.root].sourceSpan;
        output.sourceSpan = currentSpan_;
        if (!ValidateInputs(expression.inputs, output.message))
        {
            output.budgetExceeded = budgetExceeded_;
            return output;
        }
        if (!expression.resolved || expression.subject.contextSlot.value >= frames_.size())
        {
            output.message = "Query expression is unresolved";
            return output;
        }
        const auto selected = EvaluateScope(expression.subject);
        if (selected.status != SemanticStatus::Ok || selected.values.size() != 1)
        {
            output.status = selected.status == SemanticStatus::Missing ? SemanticExpressionStatus::Missing
                : selected.status == SemanticStatus::Empty ? SemanticExpressionStatus::Empty : SemanticExpressionStatus::Fault;
            output.message = selected.message;
        }
        else
        {
            frames_[expression.subject.contextSlot.value] = selected.values.front();
            return EvaluateBoundExpression(expression.expression);
        }
        output.budgetExceeded = budgetExceeded_;
        output.sourceSpan = currentSpan_;
        return output;
    }

    BytecodeTransactionOutcome Execute(kernel::AlgorithmEntryPoint entryPoint)
    {
        if (!program_.resolved)
        {
            return ExecutionFailure(
                "Semantic IR was not resolved before execution"
            );
        }
        const auto stage = program_.stages.find(entryPoint);
        if (stage == program_.stages.end())
        {
            return ExecutionFailure("Semantic IR stage is missing");
        }
        BytecodeTransactionOutcome output;
        for (const kernel::AlgorithmSemanticStatement& statement
            : stage->second)
        {
            currentSpan_ = statement.sourceSpan;
            if (statement.kind
                != kernel::AlgorithmSemanticStatementKind::Effect)
            {
                return ExecutionFailure(
                    "declarative Semantic IR contains a control statement"
                );
            }
            BytecodeTransactionOutcome next = ExecuteBlock(
                statement.effectBlock
            );
            if (!next) return next;
            output.commands.insert(
                output.commands.end(),
                std::make_move_iterator(next.commands.begin()),
                std::make_move_iterator(next.commands.end())
            );
        }
        return output;
    }

    SemanticTask<SemanticPredicateResult> EvaluatePredicateStandaloneAsync(
        const kernel::AlgorithmSemanticQueryPredicate& query,
        bool admitted = false
    )
    {
        SemanticPredicateResult output;
        output.sourceSpan = query.predicate.sourceSpan;
        if (!ValidateInputs(query.inputs, output.message))
        {
            output.budgetExceeded = budgetExceeded_;
            co_return output;
        }
        if (!query.resolved
            || query.subject.contextSlot.value >= frames_.size())
        {
            output.message = "Query predicate was not resolved before evaluation";
            co_return output;
        }
        if (!query_.subject)
        {
            output.outcome = AlgorithmSemanticPredicateOutcome::Missing;
            output.message = "Query predicate requires an explicit subject";
            co_return output;
        }
        const ScopeValue& subject = *query_.subject;
        if (subject.kind != query.subject.subjectKind
            || (query.subject.type.referenceType
                && subject.type != *query.subject.type.referenceType))
        {
            output.message = "Query subject does not match the declared type";
            co_return output;
        }
        const auto actualType = SubjectType(subject);
        if (!actualType)
        {
            output.outcome = AlgorithmSemanticPredicateOutcome::Missing;
            output.message = "Query subject no longer exists";
            co_return output;
        }
        if (*actualType != subject.type)
        {
            output.message = "Query subject identity has a different type";
            co_return output;
        }
        ScopeResult selected = co_await EvaluateScopeAsync(query.subject);
        if (selected.status != SemanticStatus::Ok
            || selected.values.size() != 1)
        {
            output.message = selected.message.empty()
                ? "Query predicate did not resolve one subject"
                : std::move(selected.message);
            output.budgetExceeded = budgetExceeded_;
            co_return output;
        }
        frames_[query.subject.contextSlot.value] = selected.values.front();
        if (admitted)
        {
            for (const auto& role : query_.roles)
            {
                if (!role) continue;
                for (const auto& reference : *role)
                {
                    if (!ConsumeWork())
                    {
                        output.message = "pending role verification exceeded the instruction budget";
                        output.budgetExceeded = true;
                        co_return output;
                    }
                    const auto kind = reference.kind == kernel::MechanismReferenceKind::Entity
                        ? kernel::AlgorithmSemanticScopeSubjectKind::Entity
                        : reference.kind == kernel::MechanismReferenceKind::Relation
                            ? kernel::AlgorithmSemanticScopeSubjectKind::Relation
                            : reference.kind == kernel::MechanismReferenceKind::StaticDefinition
                                ? kernel::AlgorithmSemanticScopeSubjectKind::StaticDefinition
                                : kernel::AlgorithmSemanticScopeSubjectKind::MechanismInstance;
                    const auto actual = SubjectType({kind, reference.type, reference.value, MechanismValue(reference)});
                    if (!actual || *actual != reference.type)
                    {
                        output.outcome = AlgorithmSemanticPredicateOutcome::Missing;
                        output.message = "pending context role no longer exists";
                        co_return output;
                    }
                }
            }
            output.outcome = AlgorithmSemanticPredicateOutcome::Match;
            co_return output;
        }
        PredicateResult result = co_await EvaluatePredicateAsync(query.predicate);
        output.outcome = result.outcome;
        output.message = std::move(result.message);
        output.sourceSpan = predicateSpan_;
        output.budgetExceeded = budgetExceeded_;
        co_return output;
    }

    SemanticPredicateResult EvaluatePredicateStandalone(const kernel::AlgorithmSemanticQueryPredicate& query,
        bool admitted = false)
    {
        return SyncSemanticTask(EvaluatePredicateStandaloneAsync(query, admitted));
    }

    BytecodeTransactionOutcome Execute(
        const kernel::AlgorithmSemanticEffectBlock& block
    )
    {
        return ExecuteBlock(block);
    }

    SemanticTask<BytecodeTransactionOutcome> LowerContextEffectsAsync(
        const kernel::AlgorithmSemanticContextEffects& effects,
        ContextEffectPhase phase = ContextEffectPhase::All
    )
    {
        kernel::AlgorithmSemanticQueryPredicate guard;
        guard.resolved = effects.resolved;
        guard.inputs = effects.subject.inputs;
        guard.contextSlotCount = effects.contextSlotCount;
        guard.subject.root = kernel::AlgorithmSemanticScopeRootKind::Subject;
        guard.subject.contextSlot = kernel::AlgorithmContextSlotId{0};
        guard.subject.subjectKind = effects.subject.kind;
        guard.subject.type.referenceType = effects.subject.referenceType;
        guard.predicate.kind = kernel::AlgorithmSemanticPredicateKind::Literal;
        guard.predicate.sourceSpan = effects.block.sourceSpan;
        const auto subject = co_await EvaluatePredicateStandaloneAsync(guard);
        currentSpan_ = effects.block.sourceSpan;
        if (subject.outcome != AlgorithmSemanticPredicateOutcome::Match)
            co_return ExecutionFailure(subject.message.empty()
                ? "contextual Effect requires a valid explicit subject" : subject.message);
        co_return co_await ExecuteBlocksIterativeAsync(effects.block, nullptr, phase);
    }

    BytecodeTransactionOutcome LowerContextEffects(const kernel::AlgorithmSemanticContextEffects& effects,
        ContextEffectPhase phase)
    {
        return SyncSemanticTask(LowerContextEffectsAsync(effects, phase));
    }

private:
    bool ValidateInputs(const std::vector<kernel::MechanismFieldSchema>& schemas, std::string& message)
    {
        if (schemas.size() != (query_.inputs ? query_.inputs->size() : 0))
        {
            message = "context inputs do not match the declared parameter set";
            return false;
        }
        for (const auto& schema : schemas)
        {
            if (!ConsumeWork(1))
            {
                message = "context input validation exceeded the instruction budget";
                return false;
            }
            const auto found = query_.inputs->find(schema.name);
            if (found == query_.inputs->end() || found->second.Kind() != schema.kind)
            {
                message = "missing or invalid context input: " + schema.name;
                return false;
            }
            if (schema.kind == kernel::MechanismValueKind::List && schema.listElementKind
                && !ConsumeWork(std::get<MechanismValue::List>(found->second.data).size()))
            {
                message = "context input validation exceeded the instruction budget";
                return false;
            }
            if (!kernel::MechanismValueMatchesSchema(schema, found->second))
            {
                message = "missing or invalid context input: " + schema.name;
                return false;
            }
        }
        return true;
    }

    const SharedMechanismValue* ReadContextComponent(
        kernel::EntityId owner,
        kernel::ComponentTypeId component,
        kernel::ComponentFieldSlotId field
    ) const
    {
        if (staging_) return staging_->ComponentField(owner, component, field);
        return query_.query.Components().FindFieldHandle(owner, component, field);
    }

    const MechanismValue* ReadContextMechanism(
        kernel::MechanismInstanceId instance,
        kernel::MechanismFieldSlotId field
    ) const
    {
        if (query_.instance && instance == query_.instance->id
            && field.value < selfValues_.size())
        {
            kernel::NoteWorldRead(kernel::WorldAccessKind::Mechanism, instance.value);
            return &selfValues_[field.value];
        }
        return query_.snapshot.FindField(instance, field);
    }

    std::optional<std::uint64_t> SubjectType(const ScopeValue& subject) const
    {
        switch (subject.kind)
        {
        case kernel::AlgorithmSemanticScopeSubjectKind::Entity:
            if (const auto* entity = query_.query.Entities().Find(
                    kernel::EntityId{subject.id})) return entity->type.value;
            break;
        case kernel::AlgorithmSemanticScopeSubjectKind::Relation:
            if (const auto* relation = query_.query.Relations().Find(
                    kernel::RelationId{subject.id})) return relation->type.value;
            break;
        case kernel::AlgorithmSemanticScopeSubjectKind::MechanismInstance:
            if (const auto* instance = query_.snapshot.Find(
                    kernel::MechanismInstanceId{subject.id}))
                return instance->type.value;
            break;
        case kernel::AlgorithmSemanticScopeSubjectKind::StaticDefinition:
            if (const auto* definition = query_.catalog.FindStaticDefinition(
                    kernel::StaticDefinitionId{subject.id}))
                return definition->type.value;
            break;
        case kernel::AlgorithmSemanticScopeSubjectKind::Value:
            break;
        }
        return std::nullopt;
    }

    const kernel::DeterministicRngStream* FindRng(kernel::RngStreamId stream) const
    {
        if (!staging_)
        {
            const auto changed = rngChanges_.find(stream);
            if (changed != rngChanges_.end()) return &changed->second;
        }
        return query_.rng ? query_.rng->Find(stream) : nullptr;
    }

    std::uint64_t PreviewRng(kernel::RngStreamId stream, std::uint64_t offset) const
    {
        const auto* state = FindRng(stream);
        if (!state || offset > std::numeric_limits<std::uint64_t>::max() - state->drawCount) return 0;
        return kernel::DeterministicRngValue(state->seed, state->drawCount + offset);
    }

    ScopeResult EvaluateContextRole(const kernel::AlgorithmSemanticScope& scope)
    {
        const auto& contract = *scope.contextRole;
        const auto missing = [&]()
        {
            if (contract.missing == kernel::AlgorithmSemanticRoleMissingPolicy::Fault)
                return ScopeFault("explicit context role is missing: " + contract.schema.name);
            ScopeResult result;
            result.status = contract.missing == kernel::AlgorithmSemanticRoleMissingPolicy::Empty
                ? SemanticStatus::Empty : SemanticStatus::Missing;
            return result;
        };
        if (scope.roleSlot.value >= query_.roles.size()
            || !query_.roles[scope.roleSlot.value]) return missing();
        const auto& values = *query_.roles[scope.roleSlot.value];
        if (values.size() < contract.schema.minimumCount
            || (contract.schema.maximumCount
                && values.size() > *contract.schema.maximumCount))
            return ScopeFault("explicit context role cardinality mismatch: " + contract.schema.name);
        ScopeResult output;
        for (const auto& reference : values)
        {
            if (!ConsumeWork()) return ScopeFault("explicit context role exceeded its budget");
            if (reference.kind != contract.schema.referenceKind
                || (contract.schema.referenceType
                    && reference.type != *contract.schema.referenceType))
                return ScopeFault("explicit context role type mismatch: " + contract.schema.name);
            const auto kind = reference.kind == kernel::MechanismReferenceKind::Entity
                ? kernel::AlgorithmSemanticScopeSubjectKind::Entity
                : reference.kind == kernel::MechanismReferenceKind::Relation
                    ? kernel::AlgorithmSemanticScopeSubjectKind::Relation
                    : reference.kind == kernel::MechanismReferenceKind::StaticDefinition
                        ? kernel::AlgorithmSemanticScopeSubjectKind::StaticDefinition
                        : kernel::AlgorithmSemanticScopeSubjectKind::MechanismInstance;
            ScopeValue value{kind, reference.type, reference.value, MechanismValue(reference)};
            const auto actualType = SubjectType(value);
            if (!actualType) return missing();
            if (*actualType != reference.type)
                return ScopeFault("explicit context role identity has a different type");
            output.values.push_back(std::move(value));
        }
        return output;
    }

    bool ConsumeWork(std::size_t amount = 1)
    {
        if (amount > std::numeric_limits<std::uint32_t>::max()
            || !query_.budget.Consume(static_cast<std::uint32_t>(amount))
            || (cancel_ && (cancel_->load(std::memory_order_relaxed)
                || (staleCheck_ && (++staleTick_ & 255U) == 0 && (*staleCheck_)()))))
        {
            budgetExceeded_ = true;
            return false;
        }
        return true;
    }

    bool ProjectDefinitionValue(
        const MechanismValue& source,
        kernel::AlgorithmSemanticDefinitionNumeric numeric,
        MechanismValue& output,
        std::size_t depth,
        std::string& message
    )
    {
        if (!ConsumeWork())
        {
            message = "definition_fields exceeded its instruction budget";
            return false;
        }
        if (depth > 64)
        {
            message = "definition_fields exceeds its value depth limit";
            return false;
        }
        if (const auto* members = std::get_if<MechanismValue::Object>(&source.data))
        {
            MechanismValue::Object projected;
            for (const auto& member : *members)
            {
                if (!ConsumeWork(member.first.size()))
                {
                    message = "definition_fields Object keys exceeded its instruction budget";
                    return false;
                }
                MechanismValue value;
                if (!ProjectDefinitionValue(member.second, numeric, value, depth + 1, message))
                    return false;
                projected.emplace(member.first, std::move(value));
            }
            output = MechanismValue(std::move(projected));
        }
        else if (const auto* listMembers = std::get_if<MechanismValue::List>(&source.data))
        {
            MechanismValue::List projected;
            for (const auto& member : *listMembers)
            {
                MechanismValue value;
                if (!ProjectDefinitionValue(member, numeric, value, depth + 1, message))
                    return false;
                projected.push_back(std::move(value));
            }
            output = MechanismValue(std::move(projected));
        }
        else
        {
            if (const auto* text = std::get_if<std::string>(&source.data))
            {
                if (!ConsumeWork(text->size()))
                {
                    message = "definition_fields String exceeded its instruction budget";
                    return false;
                }
            }
            if (numeric == kernel::AlgorithmSemanticDefinitionNumeric::Decimal)
            {
                if (const auto* integer = std::get_if<std::int64_t>(&source.data))
                {
                    const auto scaled = kernel::IntegerToInternal(*integer);
                    double decimal = 0.0;
                    if (!scaled || !kernel::InternalToStorage(scaled.scaled, decimal))
                    {
                        message = "definition_fields Integer exceeds the fixed-point range";
                        return false;
                    }
                    const auto restored = kernel::DecimalToInternal(decimal);
                    if (!restored || restored.scaled != scaled.scaled)
                    {
                        message = "definition_fields Integer cannot be represented exactly as Decimal";
                        return false;
                    }
                    output = MechanismValue(decimal);
                    return true;
                }
                if (const auto* decimal = std::get_if<double>(&source.data))
                {
                    const auto scaled = kernel::DecimalToInternal(*decimal);
                    if (!scaled || static_cast<double>(scaled.scaled)
                            / static_cast<double>(kernel::kDecimalInternalScale) != *decimal)
                    {
                        message = "definition_fields Decimal exceeds the fixed-point range or precision";
                        return false;
                    }
                }
            }
            output = source;
        }
        return true;
    }

    bool SaveQueryFrame(std::size_t slot)
    {
        if (frameCheckpoint_ && frameCheckpoint_->saved.find(slot) == frameCheckpoint_->saved.end())
        {
            if (!ConsumeWork()) return false;
            frameCheckpoint_->saved.emplace(slot, frames_[slot]);
        }
        return true;
    }

    bool BindQueryFrame(std::size_t slot, const ScopeValue& value)
    {
        if (!SaveQueryFrame(slot)) return false;
        frames_[slot] = value;
        return true;
    }

    BytecodeTransactionOutcome ExecutionFailure(std::string message) const
    {
        BytecodeTransactionOutcome outcome = budgetExceeded_
            ? RejectBudget(std::move(message))
            : Reject(std::move(message));
        // Stamped here for the same reason EmitBytecodeTransaction stamps at
        // its exit: one place to be right, rather than one per return.
        outcome.sourceSpan = currentSpan_;
        return outcome;
    }

    const ScopeValue* Frame(kernel::AlgorithmContextSlotId slot) const
    {
        if (!slot || slot.value >= frames_.size() || !frames_[slot.value])
        {
            return nullptr;
        }
        return &*frames_[slot.value];
    }

    ExpressionResult PendingContexts(const kernel::AlgorithmSemanticExpressionNode& node)
    {
        const auto& view = staging_ ? staging_->Query() : query_.query;
        const auto prefix = std::string(kernel::SymbolDomain(kernel::ContextProgramId{})) + node.contextNamespace + "::";
        const auto tick = staging_ ? staging_->Tick() : view.Tick();
        const auto maximum = static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
        MechanismValue::List rows;
        for (const auto& event : view.ScheduledEvents().Pending())
        {
            if (!ConsumeWork()) return ExpressionFault("Pending contexts exceeded their budget");
            if (event.type != kernel::ContextCallEventType() || event.dueTick > tick) continue;
            kernel::ContextCallPayload call;
            if (!kernel::DecodeContextCall(event.payload, call))
                return ExpressionFault("Pending context was not encoded correctly");
            const auto* subject = std::get_if<kernel::MechanismReference>(&call.subject.data);
            if (!subject || subject->kind != kernel::MechanismReferenceKind::Entity
                || node.memberReferenceType != subject->type) continue;
            const auto symbol = query_.catalog.Describe(call.program);
            if (!symbol.starts_with(prefix)) continue;
            const auto* program = query_.catalog.FindContextProgram(call.program);
            if (!program || program->subject.roles.size() != call.roles.size()
                || event.sequence > maximum || event.dueTick > maximum || tick - event.dueTick > maximum)
                return ExpressionFault("Pending context does not match the catalog or tick range");
            if (!ConsumeWork(call.roles.size()) || !ConsumeWork(symbol.size()))
                return ExpressionFault("Pending context frames exceeded their budget");
            MechanismValue::Object roles;
            for (std::size_t index = 0; index < call.roles.size(); ++index)
                if (call.roles[index].Kind() != MechanismValueKind::Null)
                    roles.emplace(program->subject.roles[index].schema.name, std::move(call.roles[index]));
            MechanismValue::Object row;
            row.emplace("identity", symbol.substr(prefix.size()));
            row.emplace("sequence", static_cast<std::int64_t>(event.sequence));
            row.emplace("due_tick", static_cast<std::int64_t>(event.dueTick));
            row.emplace("age", static_cast<std::int64_t>(tick - event.dueTick));
            row.emplace("subject", std::move(call.subject));
            row.emplace("roles", std::move(roles));
            rows.emplace_back(std::move(row));
        }
        ExpressionResult result;
        result.value.emplace(std::move(rows));
        return result;
    }

    SemanticTask<BytecodeTransactionOutcome> InvokeContextAsync(
        const kernel::AlgorithmSemanticEffect& effect,
        const ScopeValue& requested,
        const MechanismValue& identity)
    {
        const auto* name = std::get_if<std::string>(&identity.data);
        if (!staging_ || !query_.catalog.IsFrozen())
            co_return ExecutionFailure("invoke_context requires a staged transaction and frozen Catalog");
        if (contextInvocationDepth_ >= 32)
            co_return ExecutionFailure("invoke_context exceeds its nested call depth limit (32)");
        if (!name || name->empty() || name->find("::") != std::string::npos)
            co_return ExecutionFailure("invoke_context identity must be an unqualified nonempty String");
        if (!ConsumeWork(name->size()) || !ConsumeWork(effect.contextNamespace.size())
            || !ConsumeWork(effect.invocationEntry.size())) co_return ExecutionFailure("invoke_context lookup exceeded budget");
        if (!staging_->FlushStaged()) co_return ExecutionFailure("invoke_context staged writes were rejected");
        const auto canonicalName = effect.contextNamespace + "::" + *name;
        const auto programId = kernel::StableContextProgramId(canonicalName);
        std::optional<ExecutionProfileSpan> callProfile;
        if (executionProfileSink) callProfile.emplace("invoke_context", programId.value);
        const auto* compiled = query_.catalog.FindContextProgram(programId);
        if (!compiled) co_return ExecutionFailure("invoke_context program is not frozen: " + canonicalName);
        using Purpose = kernel::AlgorithmSemanticEffect::InvocationArgument::Purpose;
        std::string entryName = effect.invocationEntry;
        std::uint64_t pending = 0;
        MechanismValue::Object inputs;
        for (const auto& [key, expression, purpose] : effect.invocationArguments)
        {
            const auto value = co_await EvaluateExpressionAsync(expression);
            if (value.status != SemanticStatus::Ok || !value.value)
                co_return ExecutionFailure("invoke_context input " + key + ": " + value.message);
            const auto& item = *value.value;
            if (purpose == Purpose::Pending)
            {
                const auto* sequence = std::get_if<std::int64_t>(&item.data);
                if (!sequence || *sequence <= 0) co_return ExecutionFailure("invoke_context invalid pending sequence");
                pending = static_cast<std::uint64_t>(*sequence);
            }
            else if (purpose == Purpose::Entry)
            {
                const auto* selected = std::get_if<std::string>(&item.data);
                if (!selected || selected->empty() || selected->find("::") != std::string::npos
                    || !ConsumeWork(selected->size())) co_return ExecutionFailure("invoke_context invalid dynamic entry");
                entryName = *selected;
            }
            else if (!inputs.emplace(key, item).second)
                co_return ExecutionFailure("invoke_context duplicate input: " + key);
        }
        const auto entryId = entryName.empty() ? kernel::ContextEntryId{}
            : kernel::StableContextEntryId(programId, entryName);
        const auto entry = effect.deferInvocation ? compiled->entries.begin()
            : std::find_if(compiled->entries.begin(), compiled->entries.end(),
                [&](const auto& candidate) { return candidate.id == entryId; });
        if (entry == compiled->entries.end()) co_return ExecutionFailure("invoke_context entry is not declared: " + canonicalName);
        const auto& transaction = entry->transaction;
        if (!transaction.resolved) co_return ExecutionFailure("invoke_context transaction is unresolved: " + canonicalName);
        const auto& contracts = compiled->subject.roles;
        if (!ConsumeWork(contracts.size()) || !ConsumeWork(transaction.Precondition().contextSlotCount)
            || !ConsumeWork(transaction.effects.contextSlotCount)) co_return ExecutionFailure("invoke_context frames exceeded budget");
        SemanticQueryContext context{staging_->Query(), staging_->Query().Mechanisms(), query_.catalog, query_.budget};
        context.rng = &staging_->Rng();
        context.subject = requested;
        context.roles.resize(contracts.size());
        bool admitted = false;
        if (pending)
        {
            const auto& events = staging_->Query().ScheduledEvents().Pending();
            kernel::ContextCallPayload call;
            if (!ConsumeWork(events.size())) co_return ExecutionFailure("invoke_context pending search exceeded budget");
            const auto found = std::find_if(events.begin(), events.end(),
                [&](const auto& candidate) { return candidate.sequence == pending; });
            if (found == events.end() || found->dueTick > staging_->Tick()
                || !kernel::ValidateContextCall(*found, query_.catalog)
                || !kernel::DecodeContextCall(found->payload, call) || call.program != programId)
                co_return ExecutionFailure("invoke_context pending subject or program is not due: " + canonicalName);
            const auto* reference = std::get_if<kernel::MechanismReference>(&call.subject.data);
            if (!reference || reference->kind != kernel::MechanismReferenceKind::Entity)
                co_return ExecutionFailure("invoke_context pending subject must be an entity");
            context.subject = ScopeValue{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
                reference->type, reference->value, call.subject};
            admitted = call.admitted;
            inputs = std::move(call.inputs);
            for (std::size_t index = 0; index < call.roles.size(); ++index)
            {
                if (call.roles[index].Kind() == MechanismValueKind::Null) continue;
                auto& members = context.roles[index].emplace();
                for (const auto& member : std::get<MechanismValue::List>(call.roles[index].data))
                    members.push_back(std::get<kernel::MechanismReference>(member.data));
            }
        }
        if (inputs.size() != compiled->subject.inputs.size())
            co_return ExecutionFailure("invoke_context input count mismatch: " + canonicalName);
        if (!inputs.empty()) context.inputs = &inputs;
        for (const auto& role : effect.invocationRoles)
        {
            const auto contract = std::find_if(contracts.begin(), contracts.end(),
                [&](const auto& value) { return value.schema.name == role.first; });
            if (contract == contracts.end()) co_return ExecutionFailure("invoke_context unknown role: " + role.first);
            const auto evaluated = co_await EvaluateExpressionAsync(role.second);
            if (evaluated.status == SemanticStatus::Fault) co_return ExecutionFailure(evaluated.message);
            if (evaluated.status == SemanticStatus::Missing) continue;
            auto& values = context.roles[static_cast<std::size_t>(contract - contracts.begin())];
            values.emplace();
            if (evaluated.status == SemanticStatus::Empty) continue;
            if (!evaluated.value) co_return ExecutionFailure("invoke_context role is not one reference or List");
            const auto append = [&](const MechanismValue& value) {
                if (!ConsumeWork()) return false;
                const auto* reference = std::get_if<kernel::MechanismReference>(&value.data);
                if (!reference) return false;
                values->push_back(*reference);
                return true;
            };
            if (const auto* members = std::get_if<MechanismValue::List>(&evaluated.value->data))
            {
                for (const auto& member : *members)
                    if (!append(member)) co_return ExecutionFailure("invoke_context role List is invalid or exceeds budget");
            }
            else if (!append(*evaluated.value)) co_return ExecutionFailure("invoke_context role is not a reference");
        }
        for (std::size_t index = 0; index < contracts.size(); ++index)
        {
            const auto& contract = contracts[index];
            const auto& values = context.roles[index];
            if (!values)
            {
                if (contract.missing == kernel::AlgorithmSemanticRoleMissingPolicy::Fault)
                    co_return ExecutionFailure("invoke_context required role is missing: " + contract.schema.name);
                continue;
            }
            if (values->size() < contract.schema.minimumCount
                || (contract.schema.maximumCount && values->size() > *contract.schema.maximumCount))
                co_return ExecutionFailure("invoke_context role cardinality mismatch: " + contract.schema.name);
            for (const auto& value : *values)
            {
                if (!ConsumeWork()) co_return ExecutionFailure("invoke_context role validation exceeded budget");
                if (value.kind != contract.schema.referenceKind
                    || (contract.schema.referenceType && value.type != *contract.schema.referenceType))
                    co_return ExecutionFailure("invoke_context role type mismatch: " + contract.schema.name);
                const auto kind = value.kind == kernel::MechanismReferenceKind::Entity ? kernel::AlgorithmSemanticScopeSubjectKind::Entity
                    : value.kind == kernel::MechanismReferenceKind::Relation ? kernel::AlgorithmSemanticScopeSubjectKind::Relation
                    : value.kind == kernel::MechanismReferenceKind::StaticDefinition ? kernel::AlgorithmSemanticScopeSubjectKind::StaticDefinition
                    : kernel::AlgorithmSemanticScopeSubjectKind::MechanismInstance;
                const auto actual = SubjectType({kind, value.type, value.value, MechanismValue(value)});
                if (!actual || *actual != value.type) co_return ExecutionFailure("invoke_context role is dangling: " + contract.schema.name);
            }
        }
        kernel::AlgorithmSemanticProgram predicateProgram;
        predicateProgram.resolved = true;
        predicateProgram.contextSlotCount = transaction.Precondition().contextSlotCount;
        std::vector<MechanismValue> values;
        kernel::MechanismLifecycleState lifecycle{};
        SemanticExecutor predicate(predicateProgram, context, values, lifecycle, staging_);
        predicate.contextConditionDepth_ = contextConditionDepth_;
        predicate.cancel_ = cancel_;
        predicate.staleCheck_ = staleCheck_;
        const auto eligible = co_await predicate.EvaluatePredicateStandaloneAsync(transaction.Precondition(), admitted);
        budgetExceeded_ = budgetExceeded_ || eligible.budgetExceeded;
        const bool skip = effect.callIfEligible && eligible.outcome == AlgorithmSemanticPredicateOutcome::NoMatch;
        if (pending && (skip || eligible.outcome == AlgorithmSemanticPredicateOutcome::Match))
        {
            std::vector<kernel::WorldCommand> commands;
            commands.push_back(kernel::WorldCommand::CancelEvent(pending));
            if (!staging_->Apply(std::move(commands), effect.sourceSpan))
                co_return ExecutionFailure("invoke_context could not consume the pending sequence");
        }
        if (skip) co_return BytecodeTransactionOutcome{};
        if (eligible.outcome != AlgorithmSemanticPredicateOutcome::Match)
        {
            currentSpan_ = eligible.sourceSpan;
            co_return ExecutionFailure("invoke_context precondition rejected: " + canonicalName + ": " + eligible.message);
        }
        if (effect.deferInvocation)
        {
            if (requested.kind != kernel::AlgorithmSemanticScopeSubjectKind::Entity)
                co_return ExecutionFailure("Deferred invocation requires an entity subject");
            kernel::ContextCallPayload call;
            call.program = programId;
            call.admitted = compiled->admitOnSchedule;
            call.subject = MechanismValue(kernel::MechanismReference{kernel::MechanismReferenceKind::Entity,
                requested.type, requested.id});
            call.inputs = inputs;
            for (const auto& role : context.roles)
            {
                if (!role) { call.roles.emplace_back(); continue; }
                MechanismValue::List members;
                for (const auto& reference : *role) members.emplace_back(reference);
                call.roles.emplace_back(std::move(members));
            }
            std::vector<kernel::WorldCommand> commands;
            commands.push_back(kernel::WorldCommand::ScheduleEvent(kernel::ContextCallEventType(), {},
                staging_->Tick(), 0, kernel::EncodeContextCall(call)));
            if (!staging_->Apply(std::move(commands), effect.sourceSpan))
                co_return ExecutionFailure("invoke_context could not queue the deferred call");
            if (!call.admitted) co_return BytecodeTransactionOutcome{};
        }
        const auto phase = effect.deferInvocation ? ContextEffectPhase::Admission
            : admitted ? ContextEffectPhase::Response : ContextEffectPhase::All;
        co_return co_await RunContextBodyAsync(transaction.effects, context, phase);
    }

    SemanticTask<BytecodeTransactionOutcome> RunContextBodyAsync(const kernel::AlgorithmSemanticContextEffects& effects,
        SemanticQueryContext& context, ContextEffectPhase phase)
    {
        std::vector<MechanismValue> values;
        kernel::MechanismLifecycleState lifecycle{};
        kernel::AlgorithmSemanticProgram effectsProgram;
        effectsProgram.resolved = true;
        effectsProgram.contextSlotCount = effects.contextSlotCount;
        SemanticExecutor nested(effectsProgram, context, values, lifecycle, staging_);
        nested.contextInvocationDepth_ = contextInvocationDepth_ + 1;
        nested.contextConditionDepth_ = contextConditionDepth_;
        nested.workers_ = workers_;
        nested.speculative_ = speculative_;
        nested.cancel_ = cancel_;
        nested.staleCheck_ = staleCheck_;
        auto result = co_await nested.LowerContextEffectsAsync(effects, phase);
        budgetExceeded_ = budgetExceeded_ || nested.budgetExceeded_;
        co_return result;
    }

    SemanticTask<ExpressionResult> EvaluateContextConditionAsync(
        const kernel::AlgorithmSemanticExpressionNode& node,
        const ExpressionResult& identity,
        const ExpressionResult& subject,
        const std::vector<ExpressionResult>& arguments,
        const std::string& predicateName
    )
    {
        currentSpan_ = node.sourceSpan;
        predicateSpan_ = node.sourceSpan;
        if (contextConditionDepth_ >= 32)
            co_return ExpressionFault("context_condition exceeds its nested call depth limit (32)");
        if (!query_.catalog.IsFrozen()) co_return ExpressionFault("context_condition requires a frozen Catalog");
        const auto* name = identity.status == SemanticStatus::Ok && identity.value
            ? std::get_if<std::string>(&identity.value->data) : nullptr;
        const auto* reference = subject.status == SemanticStatus::Ok && subject.value
            ? std::get_if<kernel::MechanismReference>(&subject.value->data) : nullptr;
        if (!name || name->empty() || name->find("::") != std::string::npos)
            co_return ExpressionFault("context_condition requires one nonempty unqualified String identity");
        if (!ConsumeWork(name->size()) || !ConsumeWork(node.contextNamespace.size())
            || !ConsumeWork(predicateName.size()))
            co_return ExpressionFault("context_condition lookup exceeded its instruction budget");
        const std::string canonicalName = node.contextNamespace + "::" + *name;
        const auto programId = kernel::StableContextProgramId(canonicalName);
        std::optional<ExecutionProfileSpan> conditionProfile;
        if (executionProfileSink)
        {
            conditionProfile.emplace("context_condition", programId.value);
            conditionProfile->PhaseResult(node.sourceSpan.begin, 0, 0, 0, 0, 0);
        }
        const auto* compiled = query_.catalog.FindContextProgram(programId);
        if (!compiled) co_return ExpressionFault("context_condition program is not frozen: " + canonicalName);
        if (!reference || reference->kind != kernel::MechanismReferenceKind::Entity
            || compiled->subject.kind != kernel::AlgorithmSemanticScopeSubjectKind::Entity
            || compiled->subject.referenceKind != kernel::MechanismReferenceKind::Entity
            || (compiled->subject.referenceType && reference->type != *compiled->subject.referenceType))
            co_return ExpressionFault("context_condition subject type mismatch: " + canonicalName);
        ScopeValue selected{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            reference->type, reference->value, MechanismValue(*reference)};
        const auto actualType = SubjectType(selected);
        if (!actualType || *actualType != reference->type)
            co_return ExpressionFault("context_condition subject is dangling or has a different type: " + canonicalName);
        const auto* predicate = &compiled->Precondition();
        if (!predicateName.empty())
        {
            const auto found = compiled->predicates.find(
                kernel::StableContextPredicateId(programId, predicateName));
            if (found == compiled->predicates.end())
                co_return ExpressionFault("context_condition predicate is not declared: "
                    + canonicalName + "::" + predicateName);
            predicate = &found->second;
        }
        SemanticQueryContext context{query_.query, query_.snapshot, query_.catalog, query_.budget};
        context.subject = selected;
        const auto& contracts = compiled->subject.roles;
        if (!ConsumeWork(contracts.size()) || !ConsumeWork(predicate->contextSlotCount))
            co_return ExpressionFault("context_condition frames exceeded its instruction budget");
        context.roles.resize(contracts.size());
        if (arguments.size() < node.objectKeys.size() || arguments.size() > node.objectKeys.size() + 1)
            co_return ExpressionFault("context_condition argument frame is invalid");
        if (arguments.size() > node.objectKeys.size())
        {
            const auto& frame = arguments.back();
            if (frame.status != SemanticStatus::Ok) co_return frame;
            if (!frame.value
                || !(context.inputs = std::get_if<MechanismValue::Object>(&frame.value->data)))
                co_return ExpressionFault("context_condition requires a single Object input frame");
        }
        for (std::size_t index = 0; index < node.objectKeys.size(); ++index)
        {
            const auto& roleName = node.objectKeys[index];
            if (!ConsumeWork(roleName.size()) || !ConsumeWork(contracts.size()))
                co_return ExpressionFault("context_condition roles exceeded its instruction budget");
            const auto contract = std::find_if(contracts.begin(), contracts.end(),
                [&](const auto& role) { return role.schema.name == roleName; });
            if (contract == contracts.end())
                co_return ExpressionFault("context_condition role is not declared: " + roleName);
            const auto& argument = arguments[index];
            if (argument.status == SemanticStatus::Fault) co_return argument;
            if (argument.status == SemanticStatus::Missing) continue;
            auto& values = context.roles[static_cast<std::size_t>(contract - contracts.begin())];
            values.emplace();
            if (argument.status == SemanticStatus::Empty) continue;
            if (!argument.value)
                co_return ExpressionFault("context_condition role requires one reference or List: " + roleName);
            const auto append = [&](const MechanismValue& value) -> bool {
                if (!ConsumeWork()) return false;
                const auto* member = std::get_if<kernel::MechanismReference>(&value.data);
                if (!member || member->kind != kernel::MechanismReferenceKind::Entity) return false;
                values->push_back(*member);
                return true;
            };
            if (const auto* members = std::get_if<MechanismValue::List>(&argument.value->data))
            {
                for (const auto& member : *members)
                    if (!append(member)) co_return ExpressionFault("context_condition role List is invalid or exceeds budget: " + roleName);
            }
            else if (!append(*argument.value))
                co_return ExpressionFault("context_condition role is invalid or exceeds budget: " + roleName);
        }
        for (std::size_t index = 0; index < contracts.size(); ++index)
        {
            const auto& contract = contracts[index];
            const auto& values = context.roles[index];
            if (!values)
            {
                if (contract.missing == kernel::AlgorithmSemanticRoleMissingPolicy::Fault)
                    co_return ExpressionFault("context_condition required role is missing: " + contract.schema.name);
                continue;
            }
            if (values->size() < contract.schema.minimumCount
                || (contract.schema.maximumCount && values->size() > *contract.schema.maximumCount))
                co_return ExpressionFault("context_condition role cardinality mismatch: " + contract.schema.name);
            for (const auto& value : *values)
            {
                if (!ConsumeWork()) co_return ExpressionFault("context_condition role validation exceeded its budget");
                if (value.kind != contract.schema.referenceKind
                    || (contract.schema.referenceType && value.type != *contract.schema.referenceType))
                    co_return ExpressionFault("context_condition role type mismatch: " + contract.schema.name);
                const auto type = SubjectType({kernel::AlgorithmSemanticScopeSubjectKind::Entity,
                    value.type, value.value, MechanismValue(value)});
                if (!type || *type != value.type)
                    co_return ExpressionFault("context_condition role is dangling or has a different type: " + contract.schema.name);
            }
        }
        kernel::AlgorithmSemanticProgram program;
        program.resolved = true;
        program.contextSlotCount = predicate->contextSlotCount;
        std::vector<MechanismValue> values;
        kernel::MechanismLifecycleState lifecycle{};
        SemanticExecutor nested(program, context, values, lifecycle, staging_);
        nested.contextConditionDepth_ = contextConditionDepth_ + 1;
        nested.cancel_ = cancel_;
        nested.staleCheck_ = staleCheck_;
        const auto evaluated = co_await nested.EvaluatePredicateStandaloneAsync(*predicate);
        budgetExceeded_ = budgetExceeded_ || evaluated.budgetExceeded;
        ExpressionResult result;
        switch (evaluated.outcome)
        {
        case AlgorithmSemanticPredicateOutcome::Match:
        case AlgorithmSemanticPredicateOutcome::NoMatch:
            result.value.emplace(evaluated.outcome == AlgorithmSemanticPredicateOutcome::Match);
            break;
        case AlgorithmSemanticPredicateOutcome::Missing:
            result.status = SemanticStatus::Missing;
            break;
        case AlgorithmSemanticPredicateOutcome::Empty:
            result.status = SemanticStatus::Empty;
            break;
        case AlgorithmSemanticPredicateOutcome::Fault:
            result.status = SemanticStatus::Fault;
            break;
        }
        if (result.status != SemanticStatus::Ok)
        {
            result.message = "context_condition " + canonicalName + ": " + evaluated.message;
            if (evaluated.sourceSpan.begin.source != 0)
            {
                currentSpan_ = evaluated.sourceSpan;
                predicateSpan_ = evaluated.sourceSpan;
            }
        }
        co_return result;
    }

    ExpressionResult ReadFieldTarget(const kernel::AlgorithmSemanticExpressionNode& node,
        const ExpressionResult& target) const
    {
        if (target.status != SemanticStatus::Ok) return target;
        if (!target.value) return {SemanticStatus::Empty, {}, {}};
        const auto* reference = std::get_if<kernel::MechanismReference>(&target.value->data);
        if (!reference) return ExpressionFault("field expression target is not a reference");
        const MechanismValue* value = nullptr;
        const SharedMechanismValue* sharedValue = nullptr;
        if (node.fieldKind == kernel::AlgorithmSemanticFieldKind::Mechanism)
        {
            if (reference->kind != kernel::MechanismReferenceKind::MechanismInstance)
                return ExpressionFault("Mechanism field target has the wrong kind");
            value = ReadContextMechanism(kernel::MechanismInstanceId{reference->value}, node.mechanismField);
        }
        else if (node.fieldKind == kernel::AlgorithmSemanticFieldKind::Component)
        {
            if (reference->kind != kernel::MechanismReferenceKind::Entity)
                return ExpressionFault("Component field target has the wrong kind");
            sharedValue = ReadContextComponent(kernel::EntityId{reference->value}, node.component, node.componentField);
            value = sharedValue ? &sharedValue->Read() : nullptr;
        }
        else
        {
            if (reference->kind != kernel::MechanismReferenceKind::StaticDefinition)
                return ExpressionFault("Static Definition field target has the wrong kind");
            value = query_.catalog.FindStaticDefinitionValue(
                kernel::StaticDefinitionId{reference->value}, node.staticDefinitionField);
        }
        if (!value || (value->Kind() == MechanismValueKind::Null && node.type.valueKind != MechanismValueKind::Null))
            return {SemanticStatus::Missing, {}, {}};
        return {SemanticStatus::Ok, *value, {}};
    }

    ExpressionResult ReadScope(const kernel::AlgorithmSemanticExpressionNode& node) const
    {
        ExpressionResult result;
        if (const auto* value = Frame(node.contextSlot)) result.value.emplace(ScopeAsValue(*value));
        else result.status = SemanticStatus::Missing;
        return result;
    }

    SemanticTask<ExpressionResult> EvaluateExpressionAsync(
        const kernel::AlgorithmSemanticExpression& expression
    )
    {
        if (expressionDepth_ >= 64) co_return ExpressionFault("Nested expression exceeds depth limit");
        struct DepthGuard { std::size_t& depth; ~DepthGuard() { --depth; } } guard{expressionDepth_};
        ++expressionDepth_;
        if (expression.root >= expression.nodes.size()) co_return ExpressionFault("expression node is out of range");
        if (!ConsumeWork()) co_return ExpressionFault("Semantic expression exceeded the instruction budget");
        using NodeId = kernel::AlgorithmSemanticExpressionNodeId;
        using Kind = kernel::AlgorithmSemanticExpressionKind;
        const auto& root = expression.nodes[expression.root];
        if (!semanticProfileSession)
        {
            if (root.kind == Kind::Constant)
            {
                ExpressionResult result;
                result.value.emplace(root.constant);
                co_return result;
            }
            if (root.kind == Kind::ScopeValue) co_return ReadScope(root);
            if (root.kind == Kind::Field && root.target < expression.nodes.size()
                && expression.nodes[root.target].kind == Kind::ScopeValue)
            {
                if (!ConsumeWork()) co_return ExpressionFault("Semantic expression exceeded the instruction budget");
                co_return ReadFieldTarget(root, ReadScope(expression.nodes[root.target]));
            }
        }
        struct WorkFrame
        {
            NodeId id;
            std::size_t next = 0;
            bool objectSetWorkCharged = false;
            std::unique_ptr<SemanticProfileSpan> measured;
        };
        constexpr std::size_t inlineNodes = 12;
        using CacheEntry = std::optional<ExpressionResult>;
        alignas(std::max_align_t) std::byte scratch[inlineNodes * (sizeof(CacheEntry) + sizeof(WorkFrame) + 1)];
        std::pmr::monotonic_buffer_resource local(scratch, sizeof(scratch));
        auto* storage = expression.nodes.size() <= inlineNodes ? &local : std::pmr::new_delete_resource();
        std::pmr::vector<CacheEntry> cache(expression.nodes.size(), storage);
        std::pmr::vector<WorkFrame> work(storage);
        work.reserve(std::min(expression.nodes.size(), inlineNodes));
        std::pmr::vector<std::uint8_t> inPath(expression.nodes.size(), 0, storage);

        const auto nextDependency = [&](WorkFrame& frame) -> std::optional<NodeId>
        {
            const auto& node = expression.nodes[frame.id];
            // Expressions with multiple arguments evaluate them in declaration
            // order. If an earlier argument fails, later ones are not visited.
            const auto successful = [&](NodeId child, bool scalar = false) -> bool
            {
                if (child >= cache.size() || !cache[child]) return false;
                const auto& value = *cache[child];
                return value.status == SemanticStatus::Ok
                    && (!scalar || value.value);
            };
            const auto completed = [&](NodeId child) -> bool
            {
                return child < cache.size() && cache[child].has_value();
            };
            const auto nextElements = [&](bool stopOnNotOk, bool scalar) -> std::optional<NodeId>
            {
                if (frame.next > 0 && stopOnNotOk &&
                    !successful(node.elements[frame.next - 1], scalar))
                    return std::nullopt;
                if (frame.next < node.elements.size())
                    return node.elements[frame.next++];
                return std::nullopt;
            };
            switch (node.kind)
            {
            case Kind::Calendar:
            case Kind::CalendarDate:
            case Kind::List:
            case Kind::Object:
                return nextElements(true, true);

            case Kind::ContextCondition:
                if (frame.next == 0) { ++frame.next; return node.left; }
                if (frame.next == 1)
                {
                    if (completed(node.left) && cache[node.left]->status == SemanticStatus::Fault)
                        return std::nullopt;
                    ++frame.next;
                    return node.target;
                }
                if (completed(node.target) && cache[node.target]->status == SemanticStatus::Fault)
                    return std::nullopt;
                if (frame.next > 2 && frame.next - 3 < node.elements.size() &&
                    completed(node.elements[frame.next - 3]) &&
                    cache[node.elements[frame.next - 3]]->status == SemanticStatus::Fault)
                    return std::nullopt;
                if (frame.next - 2 < node.elements.size())
                    return node.elements[frame.next++ - 2];
                if (frame.next - 2 == node.elements.size() && node.right != kernel::kInvalidAlgorithmSemanticExpressionNode)
                {
                    ++frame.next;
                    return node.right;
                }
                return std::nullopt;

            case Kind::DefinitionFields:
                if (frame.next == 0) { ++frame.next; return node.target; }
                if (frame.next == 1 &&
                    node.left != kernel::kInvalidAlgorithmSemanticExpressionNode &&
                    successful(node.target, true))
                {
                    // The original implementation validates the target and
                    // definition layout BEFORE asking for a dynamic key.
                    // Do not evaluate that key when the target is invalid.
                    const auto* reference = std::get_if<kernel::MechanismReference>(
                        &cache[node.target]->value->data);
                    const auto& type = expression.nodes[node.target].type;
                    if (!reference || reference->kind != kernel::MechanismReferenceKind::StaticDefinition
                        || !type.referenceType || reference->type != *type.referenceType)
                        return std::nullopt;
                    const auto* definition = query_.catalog.FindStaticDefinition(
                        kernel::StaticDefinitionId{reference->value});
                    if (!definition || definition->type.value != reference->type)
                        return std::nullopt;
                    const auto* layout = query_.catalog.FindStaticDefinitionLayout(
                        definition->type, definition->schemaVersion);
                    if (!layout || layout->fields.size() != definition->values.size()
                        || (node.definitionNumeric != kernel::AlgorithmSemanticDefinitionNumeric::Preserve
                            && node.definitionNumeric != kernel::AlgorithmSemanticDefinitionNumeric::Decimal))
                        return std::nullopt;
                    ++frame.next;
                    return node.left;
                }
                return std::nullopt;

            case Kind::Field:
                if (frame.next++ == 0) return node.target;
                return std::nullopt;

            case Kind::Binary:
            case Kind::ObjectFilter:
            case Kind::ObjectContains:
            case Kind::ObjectErase:
                if (frame.next == 0) { ++frame.next; return node.kind == Kind::Binary ? node.left : node.target; }
                if (frame.next == 1) { ++frame.next; return node.kind == Kind::Binary ? node.right : node.left; }
                return std::nullopt;

            case Kind::FifoPartitionFold:
            case Kind::DecimalMember:
            case Kind::IntegerQuotient:
            case Kind::IntegerRange:
            case Kind::ListAppend:
                if (frame.next == 0) { ++frame.next; return node.left; }
                if (frame.next++ == 1 && successful(node.left)) return node.right;
                return std::nullopt;

            case Kind::Floor:
            case Kind::SquareRoot:
            case Kind::ReferenceKey:
            case Kind::ContextData:
            case Kind::ScriptCall:
            case Kind::ScriptMap:
                if (frame.next++ == 0) return node.left;
                return std::nullopt;

            case Kind::SeededStepRounded:
            case Kind::SeededStepTruncated:
                if (frame.next == 0) { ++frame.next; return node.target; }
                if (frame.next == 1 && successful(node.target, true)) { ++frame.next; return node.left; }
                if (frame.next == 2 && successful(node.left, true)) { ++frame.next; return node.right; }
                return std::nullopt;
            case Kind::ObjectSet:
            case Kind::ObjectGet:
                if (frame.next == 0) { ++frame.next; return node.target; }
                if (frame.next == 1) { ++frame.next; return node.left; }
                if (frame.next++ != 2 || !successful(node.target, true)
                    || !successful(node.left, true)) return std::nullopt;
                {
                    const auto* members = std::get_if<MechanismValue::Object>(
                        &cache[node.target]->value->data);
                    const auto* name = std::get_if<std::string>(
                        &cache[node.left]->value->data);
                    if (!members || !name || name->empty()) return std::nullopt;
                    if (node.kind == Kind::ObjectGet)
                    {
                        if (members->find(*name) == members->end() &&
                            node.right != kernel::kInvalidAlgorithmSemanticExpressionNode)
                            return node.right;
                    }
                    else
                    {
                        // Original ObjectSet charges copy-on-write cost BEFORE
                        // evaluating its right operand. Charge it here once.
                        if (!ConsumeWork(members->size()))
                            return std::nullopt;
                        frame.objectSetWorkCharged = true;
                        return node.right;
                    }
                }
                return std::nullopt;

            default:
                return std::nullopt;
            }
        };

        // The work-list resolves each dependency before computeNode accesses it.
        const auto ready = [&](NodeId child) -> const ExpressionResult&
        {
            if (child >= cache.size() || !cache[child])
            {
                static const auto badDependency = ExpressionFault("expression dependency is out of range or unresolved");
                return badDependency;
            }
            return *cache[child];
        };

        const auto computeNode = [&](NodeId id, bool objectSetWorkCharged) -> SemanticTask<ExpressionResult>
        {
            const kernel::AlgorithmSemanticExpressionNode& node =
                expression.nodes[id];
            ExpressionResult result;
            switch (node.kind)
            {
            case kernel::AlgorithmSemanticExpressionKind::TemplateParameter:
                if (!templateParameters_ || node.templateParameter >= templateParameters_->size())
                {
                    if (node.sourceSpan.IsKnown()) currentSpan_ = node.sourceSpan;
                    co_return ExpressionFault("template parameter is missing or out of range");
                }
                if ((*templateParameters_)[node.templateParameter].Kind() != node.type.valueKind)
                {
                    if (node.sourceSpan.IsKnown()) currentSpan_ = node.sourceSpan;
                    co_return ExpressionFault("template parameter does not match its resolved type");
                }
                result.value.emplace((*templateParameters_)[node.templateParameter]);
                break;
            case kernel::AlgorithmSemanticExpressionKind::InputParameter:
            {
                if (!query_.inputs)
                    co_return ExpressionFault("context input is unavailable: " + node.fieldName);
                const auto found = query_.inputs->find(node.fieldName);
                if (found == query_.inputs->end() || found->second.Kind() != node.type.valueKind)
                    co_return ExpressionFault("missing or invalid context input: " + node.fieldName);
                result.value.emplace(found->second);
                break;
            }
            case kernel::AlgorithmSemanticExpressionKind::Calendar:
            case kernel::AlgorithmSemanticExpressionKind::CalendarDate:
            {
                std::vector<MechanismValue> operands;
                for (const auto element : node.elements)
                {
                    auto value = ready(element);
                    if (value.status != SemanticStatus::Ok) co_return value;
                    if (!value.value) co_return ExpressionFault("calendar operands must be single values");
                    operands.push_back(std::move(*value.value));
                }
                kernel::FixedCalendar calendar;
                const auto integer = [&](std::size_t index, std::uint64_t& output) {
                    const auto* value = std::get_if<std::int64_t>(&operands[index].data);
                    if (!value || *value < 0) return false;
                    output = static_cast<std::uint64_t>(*value);
                    return true;
                };
                if (!integer(0, calendar.unitsPerDay) || !integer(1, calendar.unitsPerTick))
                    co_return ExpressionFault("calendar units must be nonnegative integers");
                const auto* lengths = std::get_if<MechanismValue::List>(&operands[2].data);
                if (!lengths) co_return ExpressionFault("calendar month lengths require a list");
                for (const auto& member : *lengths)
                {
                    if (!ConsumeWork()) co_return ExpressionFault("calendar exceeds its instruction budget");
                    const auto* length = std::get_if<std::int64_t>(&member.data);
                    if (!length || *length <= 0) co_return ExpressionFault("calendar month lengths must be positive integers");
                    calendar.monthLengths.push_back(static_cast<std::uint64_t>(*length));
                }
                kernel::CalendarDate date;
                std::uint64_t units = 0;
                std::string message;
                if (node.kind == kernel::AlgorithmSemanticExpressionKind::Calendar)
                {
                    if (operands.size() == 4)
                    {
                        if (!integer(3, units) || !calendar.Decode(units, date, message))
                            co_return ExpressionFault("calendar value is invalid: " + message);
                    }
                    else
                    {
                        const auto* initialized = std::get_if<bool>(&operands[3].data);
                        std::uint64_t originUnits = 0, originTick = 0;
                        if (!initialized || !*initialized) co_return ExpressionFault("calendar anchor is not initialized");
                        if (!integer(4, originUnits) || !integer(5, originTick)
                            || !calendar.AtTick(originUnits, originTick, query_.query.Tick(), units, date, message))
                            co_return ExpressionFault("calendar anchor is invalid: " + message);
                    }
                    if (node.calendarPart == "year") units = date.year;
                    else if (node.calendarPart == "month") units = date.month;
                    else if (node.calendarPart == "day") units = date.day;
                    else if (node.calendarPart == "unit") units = date.unit;
                    else if (node.calendarPart == "days_in_month") units = calendar.monthLengths.at(date.month - 1);
                }
                else
                {
                    const auto* text = std::get_if<std::string>(&operands[3].data);
                    if (!text) co_return ExpressionFault("calendar date requires a year.month.day string");
                    std::size_t position = 0;
                    for (auto* part : {&date.year, &date.month, &date.day})
                    {
                        const auto end = text->find('.', position);
                        const auto limit = end == std::string::npos ? text->size() : end;
                        const auto parsed = std::from_chars(text->data() + position, text->data() + limit, *part);
                        if (position >= limit || parsed.ec != std::errc{} || parsed.ptr != text->data() + limit
                            || ((part == &date.day) != (end == std::string::npos)))
                            co_return ExpressionFault("calendar date requires exactly year.month.day");
                        position = limit + 1;
                    }
                    if (!calendar.Encode(date, units, message)) co_return ExpressionFault(message);
                }
                if (units > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))
                    co_return ExpressionFault("calendar value exceeds Integer range");
                result.value.emplace(static_cast<std::int64_t>(units));
                break;
            }
            case kernel::AlgorithmSemanticExpressionKind::EventPayload:
                if (query_.scheduledEvent == nullptr)
                {
                    result.status = SemanticStatus::Missing;
                }
                else
                {
                    result.value.emplace(query_.scheduledEvent->payload);
                }
                break;
            case kernel::AlgorithmSemanticExpressionKind::ReadPath:
            {
                if (!node.compiledReadPath || !invocation_)
                    co_return ExpressionFault("ReadPath requires a resolved invocation program");
                if (staging_ && !staging_->FlushStaged()) co_return ExpressionFault("staged component writes were rejected");
                auto current = *invocation_;
                AlgorithmInvocationContext stagedContext{current.stage, current.tick, current.instance,
                    query_.query, query_.snapshot, *query_.rng, current.catalog, current.capabilities,
                    current.event, current.scheduledEvent, current.command, query_.budget, current.subject};
                const ReadPathResult read = EvaluateReadPath(
                    *node.compiledReadPath,
                    staging_ ? stagedContext : *invocation_,
                    selfValues_
                );
                if (!read)
                {
                    if (read.status == ReadPathStatus::BudgetExceeded)
                    {
                        budgetExceeded_ = true;
                    }
                    result.status = read.status == ReadPathStatus::TargetMissing
                        ? SemanticStatus::Missing
                        : read.status == ReadPathStatus::Empty
                            ? SemanticStatus::Empty
                            : SemanticStatus::Fault;
                    result.message = read.message;
                }
                else
                {
                    result.value.emplace(read.value);
                }
                break;
            }
            case kernel::AlgorithmSemanticExpressionKind::GraphDistance:
            {
                const ScopeValue* value = Frame(node.contextSlot);
                MechanismValue distance;
                if (!value || !value->graphDistance)
                    result = ExpressionFault("graph_distance requires a Graph result context");
                else if (!NumericValue(*value->graphDistance, MechanismValueKind::Decimal, distance))
                    result = ExpressionFault("Graph distance cannot be represented as Decimal");
                else result.value.emplace(std::move(distance));
                break;
            }
            case kernel::AlgorithmSemanticExpressionKind::ContextCondition:
            {
                const auto& identity = ready(node.left);
                if (identity.status == SemanticStatus::Fault) co_return identity;
                const auto& subject = ready(node.target);
                if (subject.status == SemanticStatus::Fault) co_return subject;
                std::vector<ExpressionResult> arguments;
                for (const auto role : node.elements)
                {
                    auto argument = ready(role);
                    if (argument.status == SemanticStatus::Fault) co_return argument;
                    arguments.push_back(std::move(argument));
                }
                ExpressionResult predicateValue;
                const auto* predicateName = &node.contextPredicate;
                if (node.right != kernel::kInvalidAlgorithmSemanticExpressionNode)
                {
                    predicateValue = ready(node.right);
                    if (predicateValue.status == SemanticStatus::Fault) co_return predicateValue;
                    predicateName = predicateValue.status == SemanticStatus::Ok && predicateValue.value
                        ? std::get_if<std::string>(&predicateValue.value->data) : nullptr;
                    if (!predicateName || predicateName->empty() || predicateName->find("::") != std::string::npos)
                        co_return ExpressionFault("context_condition requires an unqualified predicate name");
                }
                result = co_await EvaluateContextConditionAsync(node, identity, subject, arguments, *predicateName);
                break;
            }
            case kernel::AlgorithmSemanticExpressionKind::DefinitionFields:
            {
                const auto& target = ready(node.target);
                if (target.status != SemanticStatus::Ok)
                {
                    if (target.status == SemanticStatus::Empty)
                        co_return ExpressionResult{SemanticStatus::Missing, {}, target.message};
                    co_return target;
                }
                if (!target.value)
                    co_return ExpressionFault("definition_fields requires one target");
                const auto* reference = std::get_if<kernel::MechanismReference>(&target.value->data);
                const auto& targetType = expression.nodes[node.target].type;
                if (!reference || reference->kind != kernel::MechanismReferenceKind::StaticDefinition
                    || !targetType.referenceType || reference->type != *targetType.referenceType)
                    co_return ExpressionFault("definition_fields target has the wrong reference kind or type");
                const auto* definition = query_.catalog.FindStaticDefinition(
                    kernel::StaticDefinitionId{reference->value});
                if (!definition || definition->type.value != reference->type)
                    co_return ExpressionFault("definition_fields target is dangling or has a different type");
                const auto* layout = query_.catalog.FindStaticDefinitionLayout(
                    definition->type, definition->schemaVersion);
                if (!layout || layout->fields.size() != definition->values.size())
                    co_return ExpressionFault("definition_fields target layout is inconsistent");
                if (node.definitionNumeric != kernel::AlgorithmSemanticDefinitionNumeric::Preserve
                    && node.definitionNumeric != kernel::AlgorithmSemanticDefinitionNumeric::Decimal)
                    co_return ExpressionFault("definition_fields has an invalid numeric mode");
                MechanismValue::Object projected;
                std::string message;
                const auto projectField = [&](std::size_t index) -> bool
                {
                    if (!ConsumeWork())
                    {
                        message = "definition_fields field traversal exceeded its instruction budget";
                        return false;
                    }
                    if (index >= layout->fields.size())
                    {
                        message = "definition_fields field slot is out of range";
                        return false;
                    }
                    const auto& source = definition->values[index];
                    if (!source) return true;
                    const auto& name = layout->fields[index].name;
                    if (!ConsumeWork(name.size()))
                    {
                        message = "definition_fields field names exceeded its instruction budget";
                        return false;
                    }
                    MechanismValue value;
                    if (!ProjectDefinitionValue(*source, node.definitionNumeric, value, 1, message))
                        return false;
                    projected.emplace(name, std::move(value));
                    return true;
                };
                if (node.left != kernel::kInvalidAlgorithmSemanticExpressionNode)
                {
                    const auto& key = ready(node.left);
                    if (key.status != SemanticStatus::Ok) co_return key;
                    const auto* name = key.value
                        ? std::get_if<std::string>(&key.value->data) : nullptr;
                    if (!name) co_return ExpressionFault("definition_fields key requires one String");
                    if (!ConsumeWork() || !ConsumeWork(name->size()))
                        co_return ExpressionFault("definition_fields key lookup exceeded its instruction budget");
                    const auto slot = layout->fieldSlotsByName.find(*name);
                    if (slot != layout->fieldSlotsByName.end() && !projectField(slot->second.value))
                        co_return ExpressionFault(std::move(message));
                }
                else
                {
                    for (std::size_t index = 0; index < layout->fields.size(); ++index)
                        if (!projectField(index)) co_return ExpressionFault(std::move(message));
                }
                result.value.emplace(std::move(projected));
                co_return result;
            }
            case kernel::AlgorithmSemanticExpressionKind::Binary:
            {
                const auto& left = ready(node.left);
                const auto& right = ready(node.right);
                if (left.status != SemanticStatus::Ok)
                {
                    result = std::move(left);
                    break;
                }
                if (right.status != SemanticStatus::Ok)
                {
                    result = std::move(right);
                    break;
                }
                if (!left.value || !right.value)
                {
                    result = ExpressionFault(
                        "binary expression requires scalar operands"
                    );
                    break;
                }
                const auto* leftInteger = std::get_if<std::int64_t>(&left.value->data);
                const auto* rightInteger = std::get_if<std::int64_t>(&right.value->data);
                if (leftInteger && rightInteger && node.binaryOperator != kernel::AlgorithmBinaryOperator::Divide)
                {
                    const auto computed = IntegerBinary(node.binaryOperator, *leftInteger, *rightInteger);
                    if (!computed) result = ExpressionFault("integer binary expression overflowed");
                    else result.value.emplace(computed.scaled);
                    break;
                }
                std::int64_t leftScaled = 0;
                std::int64_t rightScaled = 0;
                MechanismValueKind leftKind = MechanismValueKind::Null;
                MechanismValueKind rightKind = MechanismValueKind::Null;
                if (!ToScaled(*left.value, leftScaled, leftKind)
                    || !ToScaled(*right.value, rightScaled, rightKind))
                {
                    result = ExpressionFault(
                        "binary expression requires numeric operands"
                    );
                    break;
                }
                kernel::FixedPointValue computed;
                switch (node.binaryOperator)
                {
                case kernel::AlgorithmBinaryOperator::Add:
                    computed = kernel::FixedAdd(leftScaled, rightScaled); break;
                case kernel::AlgorithmBinaryOperator::Subtract:
                    computed = kernel::FixedSubtract(leftScaled, rightScaled); break;
                case kernel::AlgorithmBinaryOperator::Multiply:
                    computed = kernel::FixedMultiply(leftScaled, rightScaled); break;
                case kernel::AlgorithmBinaryOperator::Divide:
                    computed = kernel::FixedDivide(leftScaled, rightScaled); break;
                case kernel::AlgorithmBinaryOperator::Minimum:
                    computed.scaled = std::min(leftScaled, rightScaled); break;
                case kernel::AlgorithmBinaryOperator::Maximum:
                    computed.scaled = std::max(leftScaled, rightScaled); break;
                }
                MechanismValue value;
                const MechanismValueKind kind =
                    leftKind == MechanismValueKind::Decimal
                            || rightKind == MechanismValueKind::Decimal
                        ? MechanismValueKind::Decimal
                        : MechanismValueKind::Integer;
                if (!computed || !NumericValue(computed.scaled, kind, value))
                {
                    result = ExpressionFault(
                        "binary expression arithmetic was rejected: operator="
                        + std::to_string(static_cast<unsigned>(node.binaryOperator))
                        + " left_scaled=" + std::to_string(leftScaled)
                        + " right_scaled=" + std::to_string(rightScaled)
                        + " status=" + std::to_string(static_cast<unsigned>(computed.status))
                        + " source=" + std::to_string(node.sourceSpan.begin.source)
                        + ":" + std::to_string(node.sourceSpan.begin.line)
                        + ":" + std::to_string(node.sourceSpan.begin.column)
                    );
                    break;
                }
                result.value.emplace(std::move(value));
                break;
            }
            case kernel::AlgorithmSemanticExpressionKind::SeededStepRounded:
            case kernel::AlgorithmSemanticExpressionKind::SeededStepTruncated:
            {
                const auto& seedValue = ready(node.target);
                if (seedValue.status != SemanticStatus::Ok) co_return seedValue;
                const auto& indexValue = ready(node.left);
                if (indexValue.status != SemanticStatus::Ok) co_return indexValue;
                const auto& spreadValue = ready(node.right);
                if (spreadValue.status != SemanticStatus::Ok) co_return spreadValue;
                if (!seedValue.value || !indexValue.value || !spreadValue.value)
                    co_return ExpressionFault("Seeded step requires single values");
                const auto* seed = std::get_if<std::int64_t>(&seedValue.value->data);
                const auto* index = std::get_if<std::int64_t>(&indexValue.value->data);
                const auto* spread = std::get_if<double>(&spreadValue.value->data);
                const auto* scale = std::get_if<std::int64_t>(&node.constant.data);
                if (!seed || !index || !spread || !scale || *index < 0
                    || *index >= std::numeric_limits<std::uint32_t>::max() || !ConsumeWork(625 + static_cast<std::size_t>(*index)))
                    co_return ExpressionFault("Invalid seed, index, spread or work budget");
                auto step = SeededStep(static_cast<std::uint32_t>(*seed), static_cast<std::uint32_t>(*index), *spread,
                    *scale, node.kind == kernel::AlgorithmSemanticExpressionKind::SeededStepRounded);
                if (!step) co_return ExpressionFault("Seeded step is not representable");
                result.value.emplace(*step);
                break;
            }
            case kernel::AlgorithmSemanticExpressionKind::FifoPartitionFold:
            case kernel::AlgorithmSemanticExpressionKind::DecimalMember:
            case kernel::AlgorithmSemanticExpressionKind::IntegerQuotient:
            {
                const auto& first = ready(node.left);
                if (first.status != SemanticStatus::Ok) co_return first;
                const auto& second = ready(node.right);
                if (second.status != SemanticStatus::Ok) co_return second;
                if (!first.value || !second.value)
                    co_return ExpressionFault("Value operation requires two scalar operands");
                if (node.kind == kernel::AlgorithmSemanticExpressionKind::IntegerQuotient)
                {
                    const auto* dividend = std::get_if<std::int64_t>(&first.value->data);
                    const auto* divisor = std::get_if<std::int64_t>(&second.value->data);
                    if (!dividend || !divisor || !*divisor
                        || (*divisor == -1 && *dividend == std::numeric_limits<std::int64_t>::min()))
                        co_return ExpressionFault("Integer quotient is not representable");
                    result.value.emplace(*dividend / *divisor);
                    break;
                }
                if (node.kind == kernel::AlgorithmSemanticExpressionKind::FifoPartitionFold)
                {
                    bool incomplete = false;
                    auto folded = FifoPartitionFold(*first.value, *second.value,
                        [this](std::size_t count) { return ConsumeWork(count); }, incomplete);
                    if (incomplete) { result.status = SemanticStatus::Missing; break; }
                    if (!folded) co_return ExpressionFault("Invalid ordered graph, partition, arithmetic or work budget");
                    result.value.emplace(std::move(*folded));
                    break;
                }
                const auto* members = std::get_if<MechanismValue::Object>(&first.value->data);
                const auto* key = std::get_if<std::string>(&second.value->data);
                if (!members || !key) co_return ExpressionFault("Decimal member requires an Object and a String");
                const auto found = members->find(*key);
                if (found == members->end()) { result.status = SemanticStatus::Missing; break; }
                if (const auto* real = std::get_if<double>(&found->second.data))
                    result.value.emplace(*real);
                else if (const auto* integer = std::get_if<std::int64_t>(&found->second.data);
                         integer && *integer >= -9007199254740991LL && *integer <= 9007199254740991LL)
                    result.value.emplace(static_cast<double>(*integer));
                else co_return ExpressionFault("Decimal member is not an exactly representable number");
                break;
            }
            case kernel::AlgorithmSemanticExpressionKind::IntegerRange:
            {
                const auto& begin = ready(node.left);
                if (begin.status != SemanticStatus::Ok) co_return begin;
                const auto& end = ready(node.right);
                if (end.status != SemanticStatus::Ok) co_return end;
                const auto* first = begin.value ? std::get_if<std::int64_t>(&begin.value->data) : nullptr;
                const auto* last = end.value ? std::get_if<std::int64_t>(&end.value->data) : nullptr;
                if (!first || !last || *last < *first) co_return ExpressionFault("Integer range requires begin <= exclusive end");
                const auto count = static_cast<std::uint64_t>(*last) - static_cast<std::uint64_t>(*first);
                if (count > std::numeric_limits<std::size_t>::max() || !ConsumeWork(static_cast<std::size_t>(count)))
                    co_return ExpressionFault("Integer range exceeded the instruction budget before allocation");
                MechanismValue::List members;
                if (count > members.max_size()) co_return ExpressionFault("Integer range exceeds List capacity");
                members.reserve(static_cast<std::size_t>(count));
                for (auto value = *first; value < *last; ++value) members.emplace_back(value);
                result.value.emplace(std::move(members));
                break;
            }
            case kernel::AlgorithmSemanticExpressionKind::ListAppend:
            {
                auto list = ready(node.left);
                if (list.status != SemanticStatus::Ok) co_return list;
                auto value = ready(node.right);
                if (value.status != SemanticStatus::Ok) co_return value;
                const auto* members = list.value ? std::get_if<MechanismValue::List>(&list.value->data) : nullptr;
                if (!members || !value.value) co_return ExpressionFault("List append requires one List and one value");
                if (!ConsumeWork(members->size() + 1)) co_return ExpressionFault("List append exceeded the instruction budget");
                MechanismValue updated = std::move(*list.value);
                std::get<MechanismValue::List>(updated.data).push_back(std::move(*value.value));
                result.value.emplace(std::move(updated));
                break;
            }
            case kernel::AlgorithmSemanticExpressionKind::PendingContexts:
                result = PendingContexts(node);
                break;
            case kernel::AlgorithmSemanticExpressionKind::ContextData:
            {
                const auto& identity = ready(node.left);
                if (identity.status != SemanticStatus::Ok) co_return identity;
                const auto* name = identity.value
                    ? std::get_if<std::string>(&identity.value->data) : nullptr;
                if (!name || name->empty() || name->find("::") != std::string::npos)
                    co_return ExpressionFault("context_data requires one unqualified String identity");
                if (!ConsumeWork(node.contextNamespace.size()) || !ConsumeWork(name->size()))
                    co_return ExpressionFault("context_data lookup exceeded its instruction budget");
                const auto canonical = node.contextNamespace + "::" + *name;
                const auto* program = query_.catalog.FindContextProgram(kernel::StableContextProgramId(canonical));
                if (!program) co_return ExpressionFault("context_data program is not frozen: " + canonical);
                result.value.emplace(program->metadata);
                break;
            }
            case kernel::AlgorithmSemanticExpressionKind::ContextIdentities:
            {
                const auto* items = query_.catalog.ContextIdentities(node.contextNamespace);
                if (!items) co_return ExpressionFault("Namespace was not selected: " + node.contextNamespace);
                result.value.emplace(*items);
                break;
            }
            case kernel::AlgorithmSemanticExpressionKind::ScriptCall:
            case kernel::AlgorithmSemanticExpressionKind::ScriptMap:
            {
                const auto& input = ready(node.left);
                if (input.status != SemanticStatus::Ok) co_return input;
                if (!input.value) co_return ExpressionFault("script_call expects exactly one input");
                const auto* scripts = query_.catalog.Scripts();
                if (!scripts) co_return ExpressionFault("No initialized script exports for " + node.fieldName);
                MechanismValue output;
                std::string message;
                const auto& argument = *input.value;
                const auto charge = [this](std::size_t work) { return ConsumeWork(work); };
                if (node.kind == kernel::AlgorithmSemanticExpressionKind::ScriptMap)
                {
                    const auto* frames = std::get_if<MechanismValue::Object>(&argument.data);
                    if (!frames) co_return ExpressionFault("mapped script_call expected an indexed object");
                    if (!scripts->InvokeIndexed(node.fieldName, *frames, node.memberKind, workers_,
                        query_.budget.Remaining(), charge, output, message))
                        co_return ExpressionFault("mapped script_call " + node.fieldName + ": " + message);
                }
                else if (!scripts->Invoke(node.fieldName, argument, node.memberKind, charge, output, message))
                    co_return ExpressionFault("script_call " + node.fieldName + ": " + message);
                result.value.emplace(std::move(output));
                break;
            }
            case kernel::AlgorithmSemanticExpressionKind::ReferenceKey:
            {
                const auto& value = ready(node.left);
                if (value.status != SemanticStatus::Ok) co_return value;
                const auto* reference = value.value
                    ? std::get_if<kernel::MechanismReference>(&value.value->data) : nullptr;
                if (!reference) co_return ExpressionFault("reference_key requires one Reference");
                result.value.emplace(std::to_string(static_cast<unsigned>(reference->kind)) + ":"
                    + std::to_string(reference->type) + ":" + std::to_string(reference->value));
                break;
            }
            case kernel::AlgorithmSemanticExpressionKind::Floor:
            {
                const auto& value = ready(node.left);
                if (value.status != SemanticStatus::Ok) co_return value;
                if (!value.value) co_return ExpressionFault("Floor requires one numeric value");
                if (std::holds_alternative<std::int64_t>(value.value->data)) result = value;
                else
                {
                    const auto* decimal = std::get_if<double>(&value.value->data);
                    const double minimum = static_cast<double>(std::numeric_limits<std::int64_t>::min());
                    if (!decimal || !std::isfinite(*decimal) || *decimal < minimum || *decimal >= -minimum)
                        co_return ExpressionFault("Floor operand exceeds the Integer range");
                    result.value.emplace(static_cast<std::int64_t>(std::floor(*decimal)));
                }
                break;
            }
            case kernel::AlgorithmSemanticExpressionKind::Aggregate:
            {
                if (!node.aggregate || !ConsumeWork()) co_return ExpressionFault("Aggregate is unavailable or exceeded budget");
                FrameCheckpoint checkpoint(*this);
                const auto& aggregate = *node.aggregate;
                if (aggregate.reducer == kernel::AlgorithmReduce::Count
                    && aggregate.scope.root == kernel::AlgorithmSemanticScopeRootKind::Collection
                    && aggregate.scope.collection && aggregate.scope.steps.empty()
                    && aggregate.scope.filters.empty() && aggregate.scope.predicates.empty()
                    && !aggregate.scope.requiredEntityType)
                {
                    SemanticProfileSpan collectionProfile(SemanticProfileStage::Scope,
                        aggregate.scope.sourceSpan.IsKnown() ? aggregate.scope.sourceSpan : currentSpan_,
                        static_cast<std::uint32_t>(aggregate.scope.root));
                    if (!ConsumeWork()) co_return ExpressionFault("Semantic Scope exceeded the instruction budget");
                    auto collection = co_await EvaluateExpressionAsync(*aggregate.scope.collection);
                    if (collection.status == SemanticStatus::Empty)
                    {
                        if (aggregate.scope.contextSlot.value >= frames_.size())
                            co_return ExpressionFault("Aggregate scope slot is out of range");
                        result.value.emplace(std::int64_t{0});
                        break;
                    }
                    if (collection.status != SemanticStatus::Ok) co_return collection;
                    if (!collection.value) co_return ExpressionFault("Collection Scope requires one collection");
                    const auto& value = *collection.value;
                    const auto* list = std::get_if<MechanismValue::List>(&value.data);
                    const auto* object = std::get_if<MechanismValue::Object>(&value.data);
                    if (!list && !object) co_return ExpressionFault("Collection Scope requires a List or Object");
                    const std::size_t count = list ? list->size() : object->size();
                    if (!ConsumeWork(count)) co_return ExpressionFault("Collection Scope exceeded the instruction budget");
                    if (count > 1 && !ConsumeWork(count - 1))
                        co_return ExpressionFault("Semantic Scope expansion exceeded the instruction budget");
                    if ((aggregate.scope.type.cardinality == kernel::AlgorithmSemanticCardinality::ExactlyOne && count != 1)
                        || (aggregate.scope.type.cardinality == kernel::AlgorithmSemanticCardinality::ZeroOrOne && count > 1))
                        co_return ExpressionFault("Scope runtime cardinality differs from its static contract");
                    if (aggregate.scope.contextSlot.value >= frames_.size())
                        co_return ExpressionFault("Aggregate scope slot is out of range");
                    collectionProfile.Observe(count);
                    result.value.emplace(static_cast<std::int64_t>(count));
                    break;
                }
                if (aggregate.reducer == kernel::AlgorithmReduce::Count)
                {
                    const auto& scope = aggregate.scope;
                    if (const auto count = OneHopSize(scope))
                    {
                        if (!ConsumeWork(*count + 2))
                            co_return ExpressionFault("Semantic Scope traversal exceeded the instruction budget");
                        result.value.emplace(static_cast<std::int64_t>(*count));
                        break;
                    }
                    if (const auto count = IndexedCount(scope))
                    {
                        SemanticProfileSpan scopeProfile(SemanticProfileStage::Scope,
                            scope.sourceSpan.IsKnown() ? scope.sourceSpan : currentSpan_,
                            static_cast<std::uint32_t>(scope.root));
                        if (!ConsumeWork()) co_return ExpressionFault("Semantic Scope exceeded the instruction budget");
                        if (*count > 1 && !ConsumeWork(*count - 1))
                            co_return ExpressionFault("Semantic Scope expansion exceeded the instruction budget");
                        if ((scope.type.cardinality == kernel::AlgorithmSemanticCardinality::ExactlyOne && *count != 1)
                            || (scope.type.cardinality == kernel::AlgorithmSemanticCardinality::ZeroOrOne && *count > 1))
                            co_return ExpressionFault("Scope runtime cardinality differs from its static contract");
                        if (scope.contextSlot.value >= frames_.size())
                            co_return ExpressionFault("Aggregate scope slot is out of range");
                        scopeProfile.Observe(*count);
                        result.value.emplace(static_cast<std::int64_t>(*count));
                        break;
                    }
                }
                const bool firstOnly = aggregate.reducer == kernel::AlgorithmReduce::CollectFirst;
                const bool collect = firstOnly || aggregate.reducer == kernel::AlgorithmReduce::Collect;
                const auto selected = co_await EvaluateScopeAsync(aggregate.scope, firstOnly);
                if (selected.status == SemanticStatus::Fault || selected.status == SemanticStatus::Missing)
                    co_return {selected.status, {}, selected.message};
                if (aggregate.scope.contextSlot.value >= frames_.size()) co_return ExpressionFault("Aggregate scope slot is out of range");
                if (aggregate.reducer == kernel::AlgorithmReduce::Count)
                {
                    result.value.emplace(static_cast<std::int64_t>(selected.values.size()));
                    break;
                }
                std::int64_t accumulated = 0;
                std::size_t accepted = 0;
                std::string stringExtremum;
                MechanismValue::List collected;
                MechanismValue::Object indexed;
                for (const auto& member : selected.values)
                {
                    if (!ConsumeWork()) co_return ExpressionFault("Aggregate exceeded instruction budget");
                    if (!BindQueryFrame(aggregate.scope.contextSlot.value, member))
                        co_return ExpressionFault("Aggregate context exceeded instruction budget");
                    auto value = co_await EvaluateExpressionAsync(aggregate.value);
                    if (value.status == SemanticStatus::Missing || value.status == SemanticStatus::Empty)
                    {
                        if (aggregate.skipMissing) continue;
                        co_return ExpressionFault("Aggregate value is missing; declare missing=skip to omit it");
                    }
                    if (value.status != SemanticStatus::Ok) co_return value;
                    if (!value.value) co_return ExpressionFault("Aggregate value is not single-valued");
                    if (collect)
                    {
                        collected.push_back(std::move(*value.value));
                        continue;
                    }
                    if (aggregate.reducer == kernel::AlgorithmReduce::Index)
                    {
                        const auto* row = std::get_if<MechanismValue::Object>(&value.value->data);
                        if (!row || row->size() != 2 || !row->contains("key") || !row->contains("value"))
                            co_return ExpressionFault("Aggregate index expects exactly key and value");
                        const auto* name = std::get_if<std::string>(&row->at("key").data);
                        if (!name || name->empty())
                            co_return ExpressionFault("Aggregate index requires a nonempty String key");
                        if (!ConsumeWork(name->size()))
                            co_return ExpressionFault("Aggregate index key exceeded its instruction budget");
                        if (!indexed.emplace(*name, row->at("value")).second)
                            co_return ExpressionFault("Aggregate index selected a duplicate key");
                        continue;
                    }
                    if (aggregate.reducer == kernel::AlgorithmReduce::RequireOne)
                    {
                        if (accepted++) co_return ExpressionFault("Aggregate require_one selected multiple values");
                        result = std::move(value);
                        continue;
                    }
                    if (node.type.valueKind == MechanismValueKind::String)
                    {
                        if (aggregate.reducer != kernel::AlgorithmReduce::Minimum
                            && aggregate.reducer != kernel::AlgorithmReduce::Maximum)
                            co_return ExpressionFault("String aggregate requires min or max");
                        const auto* text = std::get_if<std::string>(&value.value->data);
                        if (!text) co_return ExpressionFault("String aggregate requires String values");
                        const auto less = [](const std::string& left, const std::string& right) {
                            return std::lexicographical_compare(left.begin(), left.end(), right.begin(), right.end(),
                                [](unsigned char first, unsigned char second) { return first < second; });
                        };
                        if (accepted == 0 || (aggregate.reducer == kernel::AlgorithmReduce::Minimum
                            ? less(*text, stringExtremum) : less(stringExtremum, *text))) stringExtremum = *text;
                        ++accepted;
                        continue;
                    }
                    std::int64_t scaled = 0;
                    MechanismValueKind kind;
                    if (node.type.valueKind == MechanismValueKind::Integer)
                    {
                        const auto* integer = std::get_if<std::int64_t>(&value.value->data);
                        if (!integer) co_return ExpressionFault("Integer aggregate requires integer values");
                        scaled = *integer;
                    }
                    else if (!ToScaled(*value.value, scaled, kind)) co_return ExpressionFault("Aggregate value is outside the numeric range");
                    if (aggregate.reducer == kernel::AlgorithmReduce::Sum)
                    {
                        const auto sum = kernel::FixedAdd(accumulated, scaled);
                        if (!sum) co_return ExpressionFault("Aggregate sum overflowed");
                        accumulated = sum.scaled;
                    }
                    else if (aggregate.reducer == kernel::AlgorithmReduce::Minimum)
                        accumulated = accepted == 0 ? scaled : std::min(accumulated, scaled);
                    else if (aggregate.reducer == kernel::AlgorithmReduce::Maximum)
                        accumulated = accepted == 0 ? scaled : std::max(accumulated, scaled);
                    else co_return ExpressionFault("Unknown aggregate reducer");
                    ++accepted;
                }
                if (collect)
                    result.value.emplace(std::move(collected));
                else if (aggregate.reducer == kernel::AlgorithmReduce::Index)
                    result.value.emplace(std::move(indexed));
                else if (accepted == 0 && aggregate.reducer != kernel::AlgorithmReduce::Sum)
                    result = {SemanticStatus::Empty, {}, "Aggregate selected no values"};
                else if (node.type.valueKind == MechanismValueKind::String
                    && aggregate.reducer != kernel::AlgorithmReduce::RequireOne)
                    result.value.emplace(std::move(stringExtremum));
                else if (aggregate.reducer != kernel::AlgorithmReduce::RequireOne)
                {
                    MechanismValue value;
                    if (node.type.valueKind == MechanismValueKind::Integer) value = MechanismValue(accumulated);
                    else if (!NumericValue(accumulated, node.type.valueKind, value)) co_return ExpressionFault("Aggregate result overflowed");
                    result.value.emplace(std::move(value));
                }
                break;
            }
            case kernel::AlgorithmSemanticExpressionKind::SquareRoot:
            {
                const auto& value = ready(node.left);
                if (value.status != SemanticStatus::Ok) co_return value;
                if (!value.value) co_return ExpressionFault("Square root requires one numeric value");
                std::int64_t scaled = 0;
                MechanismValueKind kind;
                if (!ToScaled(*value.value, scaled, kind) || scaled < 0)
                    co_return ExpressionFault("Square root requires a finite nonnegative value");
                const auto root = kernel::FixedSquareRoot(scaled);
                MechanismValue computed;
                if (!root || !NumericValue(root.scaled, MechanismValueKind::Decimal, computed))
                    co_return ExpressionFault("Square root exceeded the deterministic arithmetic range");
                result.value.emplace(std::move(computed));
                break;
            }
            case kernel::AlgorithmSemanticExpressionKind::ObjectFilter:
            {
                const auto& object = ready(node.target);
                const auto& value = ready(node.left);
                if (object.status != SemanticStatus::Ok) co_return object;
                if (value.status != SemanticStatus::Ok) co_return value;
                if (!object.value || !value.value) co_return ExpressionFault("Object filter requires single operands");
                const auto* members = std::get_if<MechanismValue::Object>(&object.value->data);
                if (!members) co_return ExpressionFault("Object filter requires an Object");
                MechanismValue::Object retained;
                for (const auto& member : *members)
                {
                    if (!ConsumeWork()) co_return ExpressionFault("Object filter exceeded its instruction budget");
                    const auto* record = std::get_if<MechanismValue::Object>(&member.second.data);
                    bool keep = false;
                    if (!record || !record->count(node.fieldName)
                        || !CompareValues(node.comparisonOperator, record->at(node.fieldName), *value.value, keep))
                        co_return ExpressionFault("Object filter member field is missing or not comparable");
                    if (keep) retained.emplace(member);
                }
                result.value.emplace(std::move(retained));
                break;
            }
            case kernel::AlgorithmSemanticExpressionKind::ObjectContains:
            case kernel::AlgorithmSemanticExpressionKind::ObjectSet:
            case kernel::AlgorithmSemanticExpressionKind::ObjectErase:
            case kernel::AlgorithmSemanticExpressionKind::ObjectGet:
            {
                ExpressionResult object = ready(node.target);
                const auto& key = ready(node.left);
                if (object.status != SemanticStatus::Ok || key.status != SemanticStatus::Ok)
                {
                    result = object.status != SemanticStatus::Ok ? std::move(object) : std::move(key);
                    break;
                }
                const auto* members = object.value
                    ? std::get_if<MechanismValue::Object>(&object.value->data) : nullptr;
                const auto* name = key.value
                    ? std::get_if<std::string>(&key.value->data) : nullptr;
                if (!members || !name || name->empty())
                {
                    result = ExpressionFault("Object member operation requires an Object and a nonempty String key");
                    break;
                }
                if (node.kind == kernel::AlgorithmSemanticExpressionKind::ObjectContains)
                {
                    result.value.emplace(members->find(*name) != members->end());
                    break;
                }
                if (node.kind == kernel::AlgorithmSemanticExpressionKind::ObjectGet)
                {
                    const auto memberFault = [&](const char* error) {
                        std::string message = std::string(error) + name->substr(0, 128);
                        const auto& span = node.sourceSpan.IsKnown() ? node.sourceSpan : currentSpan_;
                        if (span.IsKnown()) message += " (source " + std::to_string(span.begin.source)
                            + ":" + std::to_string(span.begin.line) + ":" + std::to_string(span.begin.column) + ")";
                        return ExpressionFault(std::move(message));
                    };
                    const auto member = members->find(*name);
                    if (member == members->end())
                    {
                        if (node.right == kernel::kInvalidAlgorithmSemanticExpressionNode)
                            result.status = SemanticStatus::Missing;
                        else
                        {
                            result = ready(node.right);
                            if (result.status == SemanticStatus::Ok
                                && (!result.value || result.value->Kind() != node.memberKind))
                                result = memberFault("Object member default does not satisfy its declared value kind: ");
                        }
                    }
                    else if (member->second.Kind() != node.memberKind)
                        result = memberFault("Object member does not satisfy its declared value kind: ");
                    else result.value.emplace(member->second);
                    if (node.memberKind == MechanismValueKind::Reference && result.status == SemanticStatus::Ok)
                    {
                        const auto* reference = result.value
                            ? std::get_if<kernel::MechanismReference>(&result.value->data) : nullptr;
                        if (!reference || reference->kind != node.memberReferenceKind || reference->type != node.memberReferenceType)
                            result = ExpressionFault("Object Reference does not satisfy its declared reference kind and type");
                    }
                    break;
                }
                if (!objectSetWorkCharged && !ConsumeWork(members->size()))
                {
                    result = ExpressionFault("Object member update exceeded the instruction budget");
                    break;
                }
                MechanismValue updatedObject = std::move(*object.value);
                auto& updatedMembers = std::get<MechanismValue::Object>(updatedObject.data);
                if (node.kind == kernel::AlgorithmSemanticExpressionKind::ObjectSet)
                {
                    ExpressionResult value = ready(node.right);
                    if (value.status != SemanticStatus::Ok || !value.value)
                    {
                        result = value.status != SemanticStatus::Ok ? std::move(value)
                            : ExpressionFault("Object member update requires one value");
                        break;
                    }
                    updatedMembers.insert_or_assign(*name, std::move(*value.value));
                }
                else updatedMembers.erase(*name);
                result.value.emplace(std::move(updatedObject));
                break;
            }
            case kernel::AlgorithmSemanticExpressionKind::List:
            case kernel::AlgorithmSemanticExpressionKind::Object:
            {
                MechanismValue::List list;
                MechanismValue::Object object;
                for (std::size_t index = 0;
                    index < node.elements.size();
                    ++index)
                {
                    ExpressionResult child = ready(node.elements[index]);
                    if (child.status != SemanticStatus::Ok
                        || !child.value)
                    {
                        result = child.status == SemanticStatus::Ok
                            ? ExpressionFault(
                                "structured value child is not scalar"
                            )
                            : std::move(child);
                        break;
                    }
                    if (node.kind
                        == kernel::AlgorithmSemanticExpressionKind::List)
                    {
                        list.push_back(std::move(*child.value));
                    }
                    else
                    {
                        object.emplace(
                            node.objectKeys[index],
                            std::move(*child.value)
                        );
                    }
                }
                if (result.status == SemanticStatus::Ok)
                {
                    result.value.emplace(node.kind
                            == kernel::AlgorithmSemanticExpressionKind::List
                        ? MechanismValue(std::move(list))
                        : MechanismValue(std::move(object)));
                }
                break;
            }
            }
            co_return result;
        };
        // Each frame is a suspended expression node, not a C++ call frame.
        work.push_back({expression.root});
        while (!work.empty())
        {
            WorkFrame& frame = work.back();
            const NodeId id = frame.id;
            if (id >= expression.nodes.size())
                co_return ExpressionFault("expression node is out of range");
            if (cache[id]) { work.pop_back(); continue; }
            if (inPath[id] == 0)
            {
                inPath[id] = 1;
                // The old entry consumed one unit for the root and one for
                // every newly visited child. Shared cache hits cost nothing.
                if (id != expression.root && !ConsumeWork())
                    co_return ExpressionFault("Semantic expression exceeded the instruction budget");
                const auto& node = expression.nodes[id];
                if (semanticProfileSession)
                    frame.measured = std::make_unique<SemanticProfileSpan>(
                        SemanticProfileStage::Expression,
                        node.sourceSpan.IsKnown() ? node.sourceSpan : currentSpan_,
                        static_cast<std::uint32_t>(node.kind));
            }
            const auto child = nextDependency(frame);
            if (child)
            {
                if (*child >= expression.nodes.size())
                    co_return ExpressionFault("expression node is out of range");
                if (!cache[*child])
                {
                    if (inPath[*child] != 0)
                        co_return ExpressionFault("expression graph contains a cycle");
                    work.push_back({*child});
                }
                continue;
            }
            const auto& node = expression.nodes[id];
            ExpressionResult result;
            if (node.kind == Kind::Constant) result.value.emplace(node.constant);
            else if (node.kind == Kind::ScopeValue) result = ReadScope(node);
            else if (node.kind == Kind::Field) result = ReadFieldTarget(node, ready(node.target));
            else result = co_await computeNode(id, frame.objectSetWorkCharged);
            std::size_t items = result.value ? 1 : 0;
            if (semanticProfileSession && result.value)
            {
                const auto& value = *result.value;
                if (const auto* list = std::get_if<MechanismValue::List>(&value.data)) items = list->size();
                else if (const auto* object = std::get_if<MechanismValue::Object>(&value.data)) items = object->size();
            }
            if (frame.measured) frame.measured->Observe(items);
            cache[id] = std::move(result);
            inPath[id] = 0;
            work.pop_back();
        }
        co_return std::move(*cache[expression.root]);
    }

    ExpressionResult EvaluateExpression(const kernel::AlgorithmSemanticExpression& expression)
    {
        return SyncSemanticTask(EvaluateExpressionAsync(expression));
    }

    struct StaticFilterWalk
    {
        const kernel::AlgorithmSemanticScope& scope;
        const std::vector<std::size_t>& candidates;
        kernel::StaticFieldEquality equality;
        const kernel::AlgorithmSemanticExpression* pending;
        kernel::StaticFieldMatches first;
        kernel::StaticFieldMatches second;
        std::uint64_t firstWork = 0;
        std::uint64_t secondWork = 0;
        ScopeValue current;

        StaticFilterWalk(const kernel::AlgorithmSemanticScope& source,
            const std::vector<std::size_t>& indexes, kernel::StaticFieldEquality field)
            : scope(source), candidates(indexes), equality(field),
              pending(source.filters.empty() ? &source.predicates.front().left : &source.filters.front().left)
        {
        }

        const ScopeValue& Candidate(const kernel::FrozenRuntimeCatalog& catalog, std::size_t ordinal)
        {
            const auto& definition = catalog.StaticDefinitions()[candidates[ordinal]];
            current = ScopeValue{kernel::AlgorithmSemanticScopeSubjectKind::StaticDefinition,
                definition.type.value, definition.id.value, {}};
            return current;
        }

        void Observe(const kernel::FrozenRuntimeCatalog& catalog, const ExpressionResult& left,
            const ExpressionResult& right, std::uint64_t work)
        {
            pending = nullptr;
            const auto& other = equality.fieldOnLeft ? right : left;
            if (other.status != SemanticStatus::Ok || !other.value) return;
            const auto matches = catalog.FindStaticFieldMatches(scope.staticDefinitionType,
                equality.slot, *other.value, first.positions ? &first : nullptr);
            if (!matches) return;
            if (!first.positions)
            {
                first = *matches;
                firstWork = work + (scope.filters.empty() ? 1 : 0);
                equality = kernel::StaticFilterEquality(scope, 1);
                if (equality.slot && equality.slot != first.slot) pending = &scope.filters[1].left;
            }
            else
            {
                second = *matches;
                secondWork = work;
            }
        }

        std::size_t Next(std::size_t ordinal, std::uint64_t& work)
        {
            if (!first.positions) return ordinal + 1;
            if (first.begin != first.end && (*first.positions)[first.begin] == ordinal)
            {
                if (second.begin != second.end && (*second.positions)[second.begin] == first.begin)
                    ++second.begin;
                ++first.begin;
            }
            if (second.positions)
            {
                const auto rank = second.begin == second.end ? first.end : (*second.positions)[second.begin];
                work = (rank - first.begin) * secondWork;
                first.begin = rank;
            }
            const auto next = first.begin == first.end ? candidates.size() : (*first.positions)[first.begin];
            work += (next - ordinal - 1) * firstWork;
            return next;
        }
    };

    static PredicateResult CompareScalars(
        kernel::AlgorithmCompareOperator operation,
        const MechanismValue& left,
        const MechanismValue& right)
    {
        bool matches = false;
        if (!CompareValues(operation, left, right, matches))
            return {AlgorithmSemanticPredicateOutcome::Fault, "comparison is not defined for these value kinds"};
        return {matches ? AlgorithmSemanticPredicateOutcome::Match : AlgorithmSemanticPredicateOutcome::NoMatch, {}};
    }

    std::optional<PredicateResult> CompareComponentConstant(
        const kernel::AlgorithmSemanticExpression& left,
        const kernel::AlgorithmSemanticExpression& right,
        kernel::AlgorithmCompareOperator operation,
        const StaticFilterWalk* probe,
        const kernel::AlgorithmSemanticPredicate* uncharged = nullptr)
    {
        using Kind = kernel::AlgorithmSemanticExpressionKind;
        using Outcome = AlgorithmSemanticPredicateOutcome;
        if (probe || semanticProfileSession || expressionDepth_ >= 64
            || left.root >= left.nodes.size() || right.root >= right.nodes.size()
            || query_.budget.Remaining() < (uncharged ? 4u : 3u)) return std::nullopt;
        const auto& field = left.nodes[left.root];
        const auto& key = right.nodes[right.root];
        if (field.kind != Kind::Field || field.fieldKind != kernel::AlgorithmSemanticFieldKind::Component
            || field.target >= left.nodes.size() || left.nodes[field.target].kind != Kind::ScopeValue)
            return std::nullopt;
        const auto* target = Frame(left.nodes[field.target].contextSlot);
        if (!target || target->kind != kernel::AlgorithmSemanticScopeSubjectKind::Entity)
            return std::nullopt;
        const MechanismValue* constant = nullptr;
        if (key.kind == Kind::Constant) constant = &key.constant;
        else if (key.kind == Kind::Object && key.elements.empty())
        {
            static const MechanismValue emptyObject(MechanismValue::Object{});
            constant = &emptyObject;
        }
        else if (key.kind == Kind::List && key.elements.empty())
        {
            static const MechanismValue emptyList(MechanismValue::List{});
            constant = &emptyList;
        }
        else return std::nullopt;
        if (uncharged)
        {
            predicateSpan_ = uncharged->sourceSpan;
            if (!ConsumeWork()) return PredicateResult{Outcome::Fault, "Semantic Trigger exceeded the instruction budget"};
        }
        if (!ConsumeWork() || !ConsumeWork())
            return PredicateResult{Outcome::Fault, "Semantic expression exceeded the instruction budget"};
        const auto* value = ReadContextComponent(kernel::EntityId{target->id}, field.component, field.componentField);
        if (!ConsumeWork()) return PredicateResult{Outcome::Fault, "Semantic expression exceeded the instruction budget"};
        if (!value || (value->Read().Kind() == MechanismValueKind::Null && field.type.valueKind != MechanismValueKind::Null))
            return PredicateResult{Outcome::Missing, {}};
        return CompareScalars(operation, value->Read(), *constant);
    }

    SemanticTask<PredicateResult> ComparePredicateAsync(
        const kernel::AlgorithmSemanticExpression& leftExpression,
        const kernel::AlgorithmSemanticExpression& rightExpression,
        kernel::AlgorithmCompareOperator operation,
        StaticFilterWalk* probe = nullptr
    )
    {
        const auto before = probe ? query_.budget.Consumed() : 0;
        ExpressionResult left = co_await EvaluateExpressionAsync(leftExpression);
        ExpressionResult right = co_await EvaluateExpressionAsync(rightExpression);
        if (left.status == SemanticStatus::Fault)
        {
            co_return {AlgorithmSemanticPredicateOutcome::Fault, left.message};
        }
        if (right.status == SemanticStatus::Fault)
        {
            co_return {AlgorithmSemanticPredicateOutcome::Fault, right.message};
        }
        if (probe)
            probe->Observe(query_.catalog, left, right, query_.budget.Consumed() - before);
        if (left.status == SemanticStatus::Missing
            || right.status == SemanticStatus::Missing)
        {
            co_return {AlgorithmSemanticPredicateOutcome::Missing, {}};
        }
        if (left.status == SemanticStatus::Empty
            || right.status == SemanticStatus::Empty)
        {
            co_return {AlgorithmSemanticPredicateOutcome::Empty, {}};
        }
        if (!left.value || !right.value)
        {
            co_return {
                AlgorithmSemanticPredicateOutcome::Fault,
                "comparison requires scalar expressions"
            };
        }
        co_return CompareScalars(operation, *left.value, *right.value);
    }

    SemanticTask<ScopeResult> EvaluateGraphAsync(const kernel::AlgorithmSemanticScope& scope)
    {
        FrameCheckpoint checkpoint(*this);
        const auto search = [&]() -> SemanticTask<ScopeResult>
        {
            if (!scope.graphStart || scope.graphNeighbors.size() != 1 || scope.graphNodeLimit == 0
                || !scope.graphFromSlot || scope.graphFromSlot.value >= frames_.size()
                || !scope.graphNeighbors.front().contextSlot
                || scope.graphNeighbors.front().contextSlot.value >= frames_.size()
                || (scope.graphOrder != kernel::AlgorithmSemanticGraphOrder::Default
                    && scope.graphOrder != kernel::AlgorithmSemanticGraphOrder::DistanceAscending
                    && scope.graphOrder != kernel::AlgorithmSemanticGraphOrder::DistanceDescending))
                co_return ScopeFault("Graph Scope is not resolved");
            const auto start = co_await EvaluateExpressionAsync(*scope.graphStart);
            if (start.status != SemanticStatus::Ok || !start.value)
                co_return ScopeFault("Graph start is unavailable");
            const auto* startReference = std::get_if<kernel::MechanismReference>(&start.value->data);
            if (!startReference || startReference->kind != kernel::MechanismReferenceKind::Entity)
                co_return ScopeFault("Graph start is not an Entity");
            const auto* startEntity = query_.query.Entities().Find(kernel::EntityId{startReference->value});
            if (!startEntity || startReference->type != startEntity->type.value)
                co_return ScopeFault("Graph start Entity does not exist or has a different type");
            std::optional<std::uint64_t> goal;
            if (scope.graphGoal)
            {
                const auto destination = co_await EvaluateExpressionAsync(*scope.graphGoal);
                if (destination.status != SemanticStatus::Ok || !destination.value)
                    co_return ScopeFault("Graph goal is unavailable");
                const auto* reference = std::get_if<kernel::MechanismReference>(&destination.value->data);
                const auto* entity = reference && reference->kind == kernel::MechanismReferenceKind::Entity
                    ? query_.query.Entities().Find(kernel::EntityId{reference->value}) : nullptr;
                if (!entity || reference->type != entity->type.value || entity->type != startEntity->type)
                    co_return ScopeFault("Graph goal Entity does not exist or has a different type");
                goal = entity->id.value;
            }
            const bool prioritized = goal && scope.graphCost
                && scope.graphCost->nodes[scope.graphCost->root].kind == kernel::AlgorithmSemanticExpressionKind::Object;
            const auto nonnegative = [](const MechanismValue& value, std::int64_t& result) {
                MechanismValueKind kind;
                const auto* decimal = std::get_if<double>(&value.data);
                return (!decimal || *decimal >= 0.0) && ToScaled(value, result, kind) && result >= 0;
            };
            using Candidate = std::tuple<std::int64_t, std::uint64_t, std::uint64_t, std::int64_t>;
            std::priority_queue<Candidate, std::vector<Candidate>, std::greater<Candidate>> pending;
            std::map<std::uint64_t, std::int64_t> distances{{startEntity->id.value, 0}};
            const auto makeSubject = [&](std::uint64_t identity)
            {
                return ScopeValue{kernel::AlgorithmSemanticScopeSubjectKind::Entity, startEntity->type.value,
                    identity, {}, distances.at(identity)};
            };
            std::map<std::uint64_t, std::uint64_t> parents;
            std::set<std::uint64_t> settled;
            pending.emplace(0, 0, startEntity->id.value, 0);
            ScopeResult result;
            while (!pending.empty())
            {
                if (!ConsumeWork()) co_return ScopeFault("Graph search exceeded the instruction budget");
                const auto [priority, sequence, identity, distance] = pending.top();
                pending.pop();
                if (distance != distances.at(identity) || !settled.insert(identity).second) continue;
                if (goal && identity == *goal)
                {
                    auto cursor = identity;
                    while (cursor != startEntity->id.value)
                    {
                        if (!ConsumeWork()) co_return ScopeFault("Graph path exceeded the instruction budget");
                        result.values.push_back(makeSubject(cursor));
                        cursor = parents.at(cursor);
                    }
                    if (scope.graphIncludeStart) result.values.push_back(makeSubject(cursor));
                    std::reverse(result.values.begin(), result.values.end());
                    co_return result;
                }
                if (!goal && (scope.graphIncludeStart || identity != startEntity->id.value))
                    result.values.push_back(makeSubject(identity));
                if (!BindQueryFrame(scope.graphFromSlot.value, makeSubject(identity)))
                    co_return ScopeFault("Graph context exceeded the instruction budget");
                const auto& neighborScope = scope.graphNeighbors.front();
                auto neighbors = co_await EvaluateScopeAsync(neighborScope);
                if (neighbors.status != SemanticStatus::Ok && neighbors.status != SemanticStatus::Empty)
                    co_return ScopeFault("Graph neighbor query failed: " + neighbors.message);
                for (const auto& neighbor : neighbors.values)
                {
                    if (!ConsumeWork()) co_return ScopeFault("Graph edges exceeded the instruction budget");
                    if (neighbor.kind != kernel::AlgorithmSemanticScopeSubjectKind::Entity
                        || neighbor.type != startEntity->type.value
                        || !query_.query.Entities().Find(kernel::EntityId{neighbor.id}))
                        co_return ScopeFault("Graph neighbor is not a live Entity of the start type");
                    if (prioritized && distances.contains(neighbor.id)) continue;
                    std::int64_t cost = kernel::IntegerToInternal(1).scaled;
                    std::int64_t estimate = 0;
                    if (scope.graphCost)
                    {
                        if (!BindQueryFrame(neighborScope.contextSlot.value, neighbor))
                            co_return ScopeFault("Graph cost context exceeded the instruction budget");
                        const auto evaluated = co_await EvaluateExpressionAsync(*scope.graphCost);
                        if (evaluated.status != SemanticStatus::Ok || !evaluated.value)
                            co_return ScopeFault("Graph edge cost is missing");
                        if (prioritized)
                        {
                            const auto* fields = std::get_if<MechanismValue::Object>(&evaluated.value->data);
                            if (!fields || !fields->contains("step") || !fields->contains("first_visit_estimate")
                                || !nonnegative(fields->at("step"), cost)
                                || !nonnegative(fields->at("first_visit_estimate"), estimate))
                                co_return ScopeFault("Graph step and first-visit estimate must be finite and nonnegative");
                        }
                        else if (!nonnegative(*evaluated.value, cost))
                            co_return ScopeFault("Graph edge cost must be present, finite and nonnegative");
                    }
                    if (cost > std::numeric_limits<std::int64_t>::max() - distance)
                        co_return ScopeFault("Graph path cost overflows");
                    const auto nextDistance = distance + cost;
                    auto found = distances.find(neighbor.id);
                    if (found != distances.end() && nextDistance >= found->second) continue;
                    if (found == distances.end())
                    {
                        if (distances.size() >= scope.graphNodeLimit)
                            co_return ScopeFault("Graph node limit exceeded; partial results are not returned");
                        distances.emplace(neighbor.id, nextDistance);
                    }
                    else found->second = nextDistance;
                    parents.insert_or_assign(neighbor.id, identity);
                    if (estimate > std::numeric_limits<std::int64_t>::max() - nextDistance)
                        co_return ScopeFault("Graph priority overflows");
                    const auto tie = prioritized
                        ? std::numeric_limits<std::uint64_t>::max() - distances.size() : neighbor.id;
                    pending.emplace(nextDistance + estimate, tie, neighbor.id, nextDistance);
                }
            }
            if (goal) result.values.clear();
            co_return result;
        };
        auto result = co_await search();
        if (result.status != SemanticStatus::Ok) co_return result;
        result.ordered = scope.graphGoal.has_value()
            || scope.graphOrder != kernel::AlgorithmSemanticGraphOrder::Default;
        if (scope.graphOrder != kernel::AlgorithmSemanticGraphOrder::Default)
        {
            for (auto width = result.values.size(); width > 1; width = width / 2 + width % 2)
                if (!ConsumeWork(result.values.size()))
                    co_return ScopeFault("Graph ordering exceeded the instruction budget");
            std::sort(result.values.begin(), result.values.end(),
                [&scope](const ScopeValue& first, const ScopeValue& second) {
                    if (first.graphDistance != second.graphDistance)
                        return scope.graphOrder == kernel::AlgorithmSemanticGraphOrder::DistanceAscending
                            ? first.graphDistance < second.graphDistance : first.graphDistance > second.graphDistance;
                    return first.id < second.id;
                });
        }
        co_return result;
    }


    using ScopeCacheKey = std::tuple<std::uint64_t, std::uint64_t, std::uint32_t,
        kernel::AlgorithmSemanticCardinality, std::string>;

    struct CachedFieldScope
    {
        std::pair<std::uint64_t, std::uint64_t> generation;
        ScopeResult result;
        std::optional<ScopeValue> lastCandidate;
        std::uint64_t work = 0;
    };

    std::optional<std::size_t> OneHopSize(const kernel::AlgorithmSemanticScope& scope) const
    {
        if (scope.steps.size() != 1 || !scope.filters.empty() || !scope.predicates.empty()
            || scope.requiredEntityType || scope.type.cardinality != kernel::AlgorithmSemanticCardinality::Many
            || !scope.contextSlot || scope.contextSlot.value >= frames_.size()) return std::nullopt;
        const auto& step = scope.steps.front();
        if (step.kind != kernel::AlgorithmSemanticScopeStepKind::Relation
            || step.bidirectional || !step.additionalRelations.empty()) return std::nullopt;
        using Root = kernel::AlgorithmSemanticScopeRootKind;
        const ScopeValue* source = nullptr;
        if (scope.root == Root::Subject && query_.subject) source = &*query_.subject;
        else if (scope.root == Root::Named || scope.root == Root::Current) source = Frame(scope.sourceContextSlot);
        if (!source || source->kind != kernel::AlgorithmSemanticScopeSubjectKind::Entity
            || (staging_ && !SubjectType(*source))) return std::nullopt;
        const auto& relations = query_.query.Relations();
        const kernel::EntityId endpoint{source->id};
        const auto count = step.direction == kernel::AlgorithmRelationDirection::Outgoing
            ? relations.Outgoing(step.relationType, endpoint).size()
            : relations.Incoming(step.relationType, endpoint).size();
        if (count > std::numeric_limits<std::uint32_t>::max() - 2
            || count + 2 > query_.budget.Remaining()) return std::nullopt;
        return count;
    }

    std::optional<std::size_t> IndexedCount(const kernel::AlgorithmSemanticScope& scope) const
    {
        if (!scope.steps.empty() || !scope.filters.empty() || !scope.predicates.empty()
            || scope.requiredEntityType) return std::nullopt;
        using Root = kernel::AlgorithmSemanticScopeRootKind;
        switch (scope.root)
        {
        case Root::StaticDefinitionType:
            return query_.catalog.StaticDefinitionIndexesOfType(scope.staticDefinitionType).size();
        case Root::EntityType:
            return query_.query.Entities().FindByType({scope.queryType}).size();
        case Root::ComponentOwners:
            return query_.query.Components().FindOwners({scope.queryType}).size();
        case Root::RelationType:
            return query_.query.Relations().FindByType({scope.queryType}).size();
        case Root::MechanismType:
            return query_.snapshot.FindByType({scope.queryType}).size();
        default:
            return std::nullopt;
        }
    }

    std::optional<ScopeResult> IndexedEquality(const kernel::AlgorithmSemanticScope& scope, bool saveFrame)
    {
        using Root = kernel::AlgorithmSemanticScopeRootKind;
        using Kind = kernel::AlgorithmSemanticExpressionKind;
        using Cardinality = kernel::AlgorithmSemanticCardinality;
        if (!staging_ || semanticProfileSession || expressionDepth_ >= 64
            || (scope.root != Root::EntityType && scope.root != Root::ComponentOwners)
            || !scope.steps.empty() || !scope.predicates.empty() || scope.filters.size() != 1
            || scope.requiredEntityType || !scope.contextSlot || scope.contextSlot.value >= frames_.size())
            return std::nullopt;
        const auto& filter = scope.filters.front();
        if (filter.compare != kernel::AlgorithmCompareOperator::Equal
            || filter.left.root >= filter.left.nodes.size() || filter.right.root >= filter.right.nodes.size())
            return std::nullopt;
        const auto& field = filter.left.nodes[filter.left.root];
        const auto& key = filter.right.nodes[filter.right.root];
        if (field.kind != Kind::Field || field.fieldKind != kernel::AlgorithmSemanticFieldKind::Component
            || field.target >= filter.left.nodes.size()) return std::nullopt;
        const auto& target = filter.left.nodes[field.target];
        if (target.kind != Kind::ScopeValue || target.contextSlot != scope.contextSlot) return std::nullopt;
        const MechanismValue* needle = nullptr;
        if (key.kind == Kind::Constant) needle = &key.constant;
        else if (key.kind == Kind::TemplateParameter && templateParameters_
            && key.templateParameter < templateParameters_->size())
            needle = &(*templateParameters_)[key.templateParameter];
        if (!needle || (needle->Kind() != MechanismValueKind::Integer && needle->Kind() != MechanismValueKind::String)
            || field.type.valueKind != needle->Kind() || key.type.valueKind != needle->Kind()) return std::nullopt;
        const auto& candidates = scope.root == Root::EntityType
            ? query_.query.Entities().FindByType(kernel::EntityTypeId{scope.queryType})
            : query_.query.Components().FindOwners(kernel::ComponentTypeId{scope.queryType});
        if (candidates.size() < 32 || candidates.size() > 131072) return std::nullopt;
        const auto charged = static_cast<std::uint32_t>(4 * candidates.size() - 1);
        auto available = query_.budget;
        if (!available.Consume(charged + (saveFrame ? 1u : 0u))) return std::nullopt;
        kernel::EntityId last{};
        const auto* matches = staging_->Lookup(scope, field, *needle, candidates, last);
        if (!matches) return std::nullopt;
        const auto makeSubject = [&](kernel::EntityId owner) {
            const auto* entity = scope.root == Root::ComponentOwners ? query_.query.Entities().Find(owner) : nullptr;
            return ScopeValue{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
                scope.root == Root::EntityType ? scope.queryType : (entity ? entity->type.value : 0), owner.value, {}};
        };
        if (!ConsumeWork(charged) || !BindQueryFrame(scope.contextSlot.value, makeSubject(last)))
            return ScopeFault("Semantic Scope exceeded the instruction budget");
        if ((scope.type.cardinality == Cardinality::ExactlyOne && matches->size() != 1)
            || (scope.type.cardinality == Cardinality::ZeroOrOne && matches->size() > 1))
            return ScopeFault("Scope runtime cardinality differs from its static contract");
        ScopeResult output;
        output.values.reserve(matches->size());
        for (const auto owner : *matches) output.values.push_back(makeSubject(owner));
        if (matches->empty()) output.status = SemanticStatus::Empty;
        return output;
    }

    std::optional<ScopeCacheKey> FieldScopeKey(const kernel::AlgorithmSemanticScope& scope) const
    {
        if (scope.root != kernel::AlgorithmSemanticScopeRootKind::EntityType
            || !scope.steps.empty() || !scope.predicates.empty() || scope.filters.size() != 1
            || scope.requiredEntityType || !scope.contextSlot || scope.contextSlot.value >= frames_.size()) return std::nullopt;
        const auto& filter = scope.filters.front();
        if (filter.compare != kernel::AlgorithmCompareOperator::Equal
            || filter.left.root >= filter.left.nodes.size() || filter.right.root >= filter.right.nodes.size()) return std::nullopt;
        const auto& field = filter.left.nodes[filter.left.root];
        const auto& constant = filter.right.nodes[filter.right.root];
        if (field.kind != kernel::AlgorithmSemanticExpressionKind::Field
            || field.fieldKind != kernel::AlgorithmSemanticFieldKind::Component
            || field.type.valueKind != MechanismValueKind::String
            || field.target >= filter.left.nodes.size()
            || constant.kind != kernel::AlgorithmSemanticExpressionKind::Constant) return std::nullopt;
        const auto& target = filter.left.nodes[field.target];
        const auto* text = std::get_if<std::string>(&constant.constant.data);
        if (!text || text->size() > 1024 || target.kind != kernel::AlgorithmSemanticExpressionKind::ScopeValue
            || target.contextSlot != scope.contextSlot) return std::nullopt;
        return ScopeCacheKey{scope.queryType, field.component.value, field.componentField.value, scope.type.cardinality, *text};
    }

    // The one-member answer a literal walk computes the long way.
    //
    // A typed root can only reach one particular Entity or Static Definition
    // by walking every candidate and keeping the one equal to some value:
    // `filters = { compare = { left = { scope_value = <self> } op = eq
    // right = <value> } }`, or the same compare under `where`. Evaluated
    // literally that costs candidates x comparison for at most one result.
    // The shape is recognised from the IR alone -- no Entity type, Component
    // or field is special -- and answered by looking the value up. The
    // outcome, the instructions the walk would charge and the frame it leaves
    // behind are all reproduced; whenever any of them could differ (a value
    // that is not a reference, a type guard, a budget the walk would run
    // out of) the literal walk runs instead.
    struct IdentityShape
    {
        const kernel::AlgorithmSemanticExpression* other = nullptr;
        const kernel::AlgorithmSemanticPredicate* predicate = nullptr;
        bool selfOnLeft = true;
    };

    struct IdentityCandidates
    {
        bool known = false;
        std::uint64_t epoch = 0;
        std::size_t count = 0;
        // Where the walk leaves the Scope's frame: its last candidate.
        std::optional<ScopeValue> last;
    };

    static bool IsSelfReference(const kernel::AlgorithmSemanticExpression& expression,
        kernel::AlgorithmContextSlotId slot)
    {
        if (expression.root >= expression.nodes.size()) return false;
        const auto& node = expression.nodes[expression.root];
        return node.kind == kernel::AlgorithmSemanticExpressionKind::ScopeValue
            && node.contextSlot == slot
            && node.left == kernel::kInvalidAlgorithmSemanticExpressionNode
            && node.right == kernel::kInvalidAlgorithmSemanticExpressionNode
            && node.target == kernel::kInvalidAlgorithmSemanticExpressionNode
            && node.elements.empty();
    }

    std::optional<IdentityShape> IdentityLookupShape(const kernel::AlgorithmSemanticScope& scope) const
    {
        if ((scope.root != kernel::AlgorithmSemanticScopeRootKind::EntityType
                && scope.root != kernel::AlgorithmSemanticScopeRootKind::ComponentOwners
                && scope.root != kernel::AlgorithmSemanticScopeRootKind::StaticDefinitionType)
            || !scope.steps.empty() || scope.requiredEntityType
            || !scope.contextSlot || scope.contextSlot.value >= frames_.size()) return std::nullopt;
        IdentityShape shape;
        const kernel::AlgorithmSemanticExpression* left = nullptr;
        const kernel::AlgorithmSemanticExpression* right = nullptr;
        if (scope.filters.size() == 1 && scope.predicates.empty())
        {
            const auto& filter = scope.filters.front();
            if (filter.compare != kernel::AlgorithmCompareOperator::Equal) return std::nullopt;
            left = &filter.left;
            right = &filter.right;
        }
        else if (scope.filters.empty() && scope.predicates.size() == 1
            && scope.predicates.front().kind == kernel::AlgorithmSemanticPredicateKind::Compare)
        {
            const auto& predicate = scope.predicates.front();
            if (predicate.compare != kernel::AlgorithmCompareOperator::Equal) return std::nullopt;
            left = &predicate.left;
            right = &predicate.right;
            shape.predicate = &predicate;
        }
        else return std::nullopt;
        if (IsSelfReference(*left, scope.contextSlot) && kernel::IsCandidateIndependent(*right, scope.contextSlot))
        {
            shape.other = right;
            return shape;
        }
        if (IsSelfReference(*right, scope.contextSlot) && kernel::IsCandidateIndependent(*left, scope.contextSlot))
        {
            shape.other = left;
            shape.selfOnLeft = false;
            return shape;
        }
        return std::nullopt;
    }

    // How many candidates the walk would visit and which one it ends on. The
    // walk sorts by (kind, type, id); only Component owners can mix Entity
    // types, so only they need a pass, cached until the staged topology moves.
    const IdentityCandidates& IdentityCandidatesFor(const kernel::AlgorithmSemanticScope& scope)
    {
        const std::uint64_t epoch = staging_ ? staging_->TopologyEpoch() : 0;
        const std::uint64_t type = scope.root == kernel::AlgorithmSemanticScopeRootKind::StaticDefinitionType
            ? scope.staticDefinitionType.value : scope.queryType;
        auto& entry = identityCandidates_[{static_cast<std::uint32_t>(scope.root), type}];
        if (entry.known && entry.epoch == epoch) return entry;
        entry = IdentityCandidates{};
        entry.known = true;
        entry.epoch = epoch;
        switch (scope.root)
        {
        case kernel::AlgorithmSemanticScopeRootKind::EntityType:
        {
            const auto& ids = query_.query.Entities().FindByType(kernel::EntityTypeId{scope.queryType});
            entry.count = ids.size();
            if (!ids.empty())
                entry.last = ScopeValue{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
                    scope.queryType, ids.back().value, {}};
            break;
        }
        case kernel::AlgorithmSemanticScopeRootKind::ComponentOwners:
        {
            const auto& ids = query_.query.Components().FindOwners(kernel::ComponentTypeId{scope.queryType});
            entry.count = ids.size();
            for (const kernel::EntityId id : ids)
            {
                const auto* entity = query_.query.Entities().Find(id);
                const std::uint64_t entityType = entity == nullptr ? 0 : entity->type.value;
                if (!entry.last || entityType > entry.last->type
                    || (entityType == entry.last->type && id.value > entry.last->id))
                    entry.last = ScopeValue{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
                        entityType, id.value, {}};
            }
            break;
        }
        case kernel::AlgorithmSemanticScopeRootKind::StaticDefinitionType:
        {
            const auto& indexes = query_.catalog.StaticDefinitionIndexesOfType(scope.staticDefinitionType);
            entry.count = indexes.size();
            if (!indexes.empty())
            {
                const auto& definition = query_.catalog.StaticDefinitions()[indexes.back()];
                entry.last = ScopeValue{kernel::AlgorithmSemanticScopeSubjectKind::StaticDefinition,
                    definition.type.value, definition.id.value, {}};
            }
            break;
        }
        default:
            break;
        }
        return entry;
    }

    // The candidate the walk would produce for this id, if it visits one.
    std::optional<ScopeValue> IdentityCandidate(const kernel::AlgorithmSemanticScope& scope, std::uint64_t id) const
    {
        const auto contains = [id](const std::vector<kernel::EntityId>& ids) {
            const auto found = std::lower_bound(ids.begin(), ids.end(), id,
                [](kernel::EntityId candidate, std::uint64_t value) { return candidate.value < value; });
            return found != ids.end() && found->value == id;
        };
        switch (scope.root)
        {
        case kernel::AlgorithmSemanticScopeRootKind::EntityType:
            if (contains(query_.query.Entities().FindByType(kernel::EntityTypeId{scope.queryType})))
                return ScopeValue{kernel::AlgorithmSemanticScopeSubjectKind::Entity, scope.queryType, id, {}};
            break;
        case kernel::AlgorithmSemanticScopeRootKind::ComponentOwners:
            if (contains(query_.query.Components().FindOwners(kernel::ComponentTypeId{scope.queryType})))
            {
                const auto* entity = query_.query.Entities().Find(kernel::EntityId{id});
                return ScopeValue{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
                    entity == nullptr ? 0 : entity->type.value, id, {}};
            }
            break;
        case kernel::AlgorithmSemanticScopeRootKind::StaticDefinitionType:
            if (const auto* definition = query_.catalog.FindStaticDefinition(kernel::StaticDefinitionId{id});
                definition && definition->type == scope.staticDefinitionType)
                return ScopeValue{kernel::AlgorithmSemanticScopeSubjectKind::StaticDefinition,
                    definition->type.value, definition->id.value, {}};
            break;
        default:
            break;
        }
        return std::nullopt;
    }

    std::optional<ScopeResult> EvaluateIdentityLookup(const kernel::AlgorithmSemanticScope& scope, bool saveFrame)
    {
        const auto shape = IdentityLookupShape(scope);
        if (!shape) return std::nullopt;
        const IdentityCandidates& candidates = IdentityCandidatesFor(scope);
        // Two candidates or fewer cost the walk almost nothing.
        if (candidates.count < 3 || !candidates.last) return std::nullopt;
        const ScopeValue last = *candidates.last;
        const std::uint64_t count = candidates.count;
        // One evaluation, measured and then refunded: the value cannot see the
        // candidate, so each step of the walk would get this value at this cost.
        const AlgorithmExecutionBudget budgetBefore = query_.budget;
        const bool exceededBefore = budgetExceeded_;
        const auto spanBefore = currentSpan_;
        const ExpressionResult other = EvaluateExpression(*shape->other);
        const std::uint64_t otherWork = query_.budget.Consumed()
            - budgetBefore.Consumed();
        const bool usable = !budgetExceeded_ && other.status == SemanticStatus::Ok && other.value
            && std::holds_alternative<kernel::MechanismReference>(other.value->data);
        query_.budget = budgetBefore;
        budgetExceeded_ = exceededBefore;
        currentSpan_ = spanBefore;
        if (!usable) return std::nullopt;
        const MechanismValue& otherValue = *other.value;
        const auto match = IdentityCandidate(scope, std::get<kernel::MechanismReference>(otherValue.data).value);
        // Equality decided exactly as each step of the walk decides it,
        // operand order included; an undefined comparison would fault there.
        bool matched = false;
        const MechanismValue candidateValue = ScopeAsValue(match ? *match : last);
        if (!(shape->selfOnLeft
                ? CompareValues(kernel::AlgorithmCompareOperator::Equal, candidateValue, otherValue, matched)
                : CompareValues(kernel::AlgorithmCompareOperator::Equal, otherValue, candidateValue, matched)))
            return std::nullopt;
        if (!match) matched = false;
        // What the walk charges after the Scope's own instruction: expansion
        // beyond the first candidate, then per candidate the self reference
        // (one), the other side and, under `where`, the predicate itself; the
        // frame checkpoint charges one more on the first bind.
        const std::uint64_t perCandidate = 1 + otherWork + (shape->predicate ? 1 : 0);
        const std::uint64_t bind = saveFrame ? 1 : 0;
        constexpr std::uint64_t limit = std::numeric_limits<std::uint32_t>::max();
        if (perCandidate > limit || count > limit / (perCandidate + 1)) return std::nullopt;
        const std::uint64_t charged = (count - 1) + count * perCandidate;
        if (charged + bind > limit) return std::nullopt;
        auto available = query_.budget;
        if (!available.Consume(static_cast<std::uint32_t>(charged + bind))) return std::nullopt;
        if (!ConsumeWork(static_cast<std::size_t>(charged)) || !BindQueryFrame(scope.contextSlot.value, last))
            return ScopeFault("Semantic Scope exceeded the instruction budget");
        if (shape->predicate) predicateSpan_ = shape->predicate->sourceSpan;
        ScopeResult output;
        if (matched) output.values.push_back(*match);
        if (scope.type.cardinality == kernel::AlgorithmSemanticCardinality::ExactlyOne && output.values.size() != 1)
            return ScopeFault("Scope runtime cardinality differs from its static contract");
        if (output.values.empty()) output.status = SemanticStatus::Empty;
        return output;
    }

    static ScopeValue CollectionRow(std::uint64_t ordinal, MechanismValue key, const MechanismValue& value)
    {
        MechanismValue::Object entry;
        entry.emplace("key", std::move(key));
        entry.emplace("value", value);
        return {kernel::AlgorithmSemanticScopeSubjectKind::Value, 0, ordinal, MechanismValue(std::move(entry))};
    }

    SemanticTask<ScopeResult> EvaluateScopeAsync(const kernel::AlgorithmSemanticScope& scope, bool firstOnly = false)
    {
        SemanticProfileSpan measured(SemanticProfileStage::Scope,
            scope.sourceSpan.IsKnown() ? scope.sourceSpan : currentSpan_, static_cast<std::uint32_t>(scope.root));
        ScopeResult output;
        if (!ConsumeWork())
        {
            co_return ScopeFault(
                "Semantic Scope exceeded the instruction budget"
            );
        }
        const bool saveFrame = frameCheckpoint_ && frameCheckpoint_->saved.count(scope.contextSlot.value) == 0;
        if (auto indexed = IndexedEquality(scope, saveFrame))
            co_return std::move(*indexed);
        const auto cacheKey = FieldScopeKey(scope);
        const auto cacheGeneration = cacheKey && staging_
            ? staging_->WatchComponentField(kernel::ComponentTypeId{std::get<1>(*cacheKey)},
                kernel::ComponentFieldSlotId{std::get<2>(*cacheKey)})
            : std::pair<std::uint64_t, std::uint64_t>{};
        const auto workBefore = query_.budget.Consumed();
        if (cacheKey)
        {
            const auto cached = fieldScopes_.find(*cacheKey);
            if (cached != fieldScopes_.end() && cached->second.generation == cacheGeneration)
            {
                const auto& entry = cached->second;
                const auto needed = entry.work + (saveFrame && entry.lastCandidate ? 1 : 0);
                auto available = query_.budget;
                if (needed <= std::numeric_limits<std::uint32_t>::max()
                    && available.Consume(static_cast<std::uint32_t>(needed)))
                {
                    if (!ConsumeWork(entry.work)
                        || (entry.lastCandidate && !BindQueryFrame(scope.contextSlot.value, *entry.lastCandidate)))
                        co_return ScopeFault("Scope filter context exceeded the instruction budget");
                    measured.CacheHit();
                    measured.Observe(entry.result.values.size());
                    co_return entry.result;
                }
            }
        }
        else if (auto identity = EvaluateIdentityLookup(scope, saveFrame))
        {
            measured.CacheHit();
            measured.Observe(identity->values.size());
            co_return std::move(*identity);
        }
        std::unique_ptr<StaticFilterWalk> staticWalk;
        std::optional<MechanismValue::List> listWalk;
        const bool directCollection = scope.root == kernel::AlgorithmSemanticScopeRootKind::Collection
            && scope.steps.empty() && !scope.requiredEntityType;
        if (firstOnly && !directCollection)
            co_return ScopeFault("collect_first requires a direct collection");
        const auto pushReference = [&](
            kernel::AlgorithmSemanticScopeSubjectKind kind,
            std::uint64_t type,
            std::uint64_t id)
        {
            output.values.push_back({kind, type, id, {}});
        };
        switch (scope.root)
        {
        case kernel::AlgorithmSemanticScopeRootKind::Graph:
            output = co_await EvaluateGraphAsync(scope);
            if (output.status != SemanticStatus::Ok) co_return output;
            break;
        case kernel::AlgorithmSemanticScopeRootKind::Invocation:
            if (query_.instance == nullptr)
            {
                co_return ScopeUnavailable(
                    "Scope root 'invocation' names the Mechanism running the "
                    "Algorithm, and this context has none"
                );
            }
            pushReference(
                kernel::AlgorithmSemanticScopeSubjectKind::MechanismInstance,
                query_.instance->type.value,
                query_.instance->id.value
            );
            break;
        case kernel::AlgorithmSemanticScopeRootKind::Subject:
            if (!query_.subject)
            {
                co_return ScopeUnavailable(
                    "Scope root 'subject' names what a Query Binding was "
                    "asked about, and this context has none"
                );
            }
            if (staging_ && !SubjectType(*query_.subject))
            {
                output.status = SemanticStatus::Missing;
                co_return output;
            }
            output.values.push_back(*query_.subject);
            break;
        case kernel::AlgorithmSemanticScopeRootKind::Current:
        case kernel::AlgorithmSemanticScopeRootKind::Named:
        {
            const ScopeValue* value = Frame(scope.sourceContextSlot);
            if (value == nullptr || (staging_ && value->kind != kernel::AlgorithmSemanticScopeSubjectKind::Value && !SubjectType(*value)))
            {
                output.status = SemanticStatus::Missing;
                co_return output;
            }
            output.values.push_back(*value);
            break;
        }
        case kernel::AlgorithmSemanticScopeRootKind::Role:
        {
            if (scope.contextRole)
            {
                output = EvaluateContextRole(scope);
                if (output.status != SemanticStatus::Ok) co_return output;
                break;
            }
            if (query_.instance == nullptr)
            {
                co_return ScopeUnavailable(
                    "Scope root 'role' reads a role off the Mechanism running "
                    "the Algorithm, and this context has none"
                );
            }
            const std::vector<kernel::MechanismReference>* role =
                query_.snapshot.FindRole(
                    query_.instance->id,
                    scope.roleSlot
                );
            if (role == nullptr)
            {
                output.status = SemanticStatus::Missing;
                co_return output;
            }
            for (const kernel::MechanismReference& reference : *role)
            {
                const auto kind = reference.kind
                        == kernel::MechanismReferenceKind::Entity
                    ? kernel::AlgorithmSemanticScopeSubjectKind::Entity
                    : reference.kind
                            == kernel::MechanismReferenceKind::MechanismInstance
                        ? kernel::AlgorithmSemanticScopeSubjectKind::MechanismInstance
                        : kernel::AlgorithmSemanticScopeSubjectKind::Value;
                output.values.push_back({
                    kind,
                    reference.type,
                    reference.value,
                    MechanismValue(reference)
                });
            }
            break;
        }
        case kernel::AlgorithmSemanticScopeRootKind::EntityType:
            for (const kernel::EntityId id
                : query_.query.Entities().FindByType(
                    kernel::EntityTypeId{scope.queryType}))
            {
                pushReference(
                    kernel::AlgorithmSemanticScopeSubjectKind::Entity,
                    scope.queryType,
                    id.value
                );
            }
            break;
        case kernel::AlgorithmSemanticScopeRootKind::ComponentOwners:
            for (const kernel::EntityId id
                : query_.query.Components().FindOwners(
                    kernel::ComponentTypeId{scope.queryType}))
            {
                const world::EntityRecord* entity =
                    query_.query.Entities().Find(id);
                pushReference(
                    kernel::AlgorithmSemanticScopeSubjectKind::Entity,
                    entity == nullptr ? 0 : entity->type.value,
                    id.value
                );
            }
            break;
        case kernel::AlgorithmSemanticScopeRootKind::RelationType:
            for (const kernel::RelationId id
                : query_.query.Relations().FindByType(
                    kernel::RelationTypeId{scope.queryType}))
            {
                pushReference(
                    kernel::AlgorithmSemanticScopeSubjectKind::Relation,
                    scope.queryType,
                    id.value
                );
            }
            break;
        case kernel::AlgorithmSemanticScopeRootKind::MechanismType:
            for (const kernel::MechanismInstanceId id
                : query_.snapshot.FindByType(
                    kernel::MechanismTypeId{scope.queryType}))
            {
                pushReference(
                    kernel::AlgorithmSemanticScopeSubjectKind::MechanismInstance,
                    scope.queryType,
                    id.value
                );
            }
            break;
        case kernel::AlgorithmSemanticScopeRootKind::StaticDefinition:
        {
            const kernel::CompiledStaticDefinition* definition =
                query_.catalog.FindStaticDefinition(scope.staticDefinition);
            if (definition == nullptr)
            {
                output.status = SemanticStatus::Missing;
                co_return output;
            }
            pushReference(
                kernel::AlgorithmSemanticScopeSubjectKind::StaticDefinition,
                definition->type.value,
                definition->id.value
            );
            break;
        }
        case kernel::AlgorithmSemanticScopeRootKind::StaticDefinitionType:
        {
            // The Catalog's Definitions are sorted by id at freeze time and
            // its per-type index lists their positions in ascending order, so
            // this yields the stable order every Scope iteration is required
            // to have without walking the Definitions of every other type.
            const auto& indexes = query_.catalog.StaticDefinitionIndexesOfType(scope.staticDefinitionType);
            if (indexes.size() >= 3 && scope.contextSlot.value < frames_.size())
            {
                const auto equality = kernel::StaticFilterEquality(scope, 0);
                if (equality.slot)
                {
                    staticWalk = std::make_unique<StaticFilterWalk>(scope, indexes, equality);
                    break;
                }
            }
            const auto& definitions = query_.catalog.StaticDefinitions();
            for (const std::size_t index : indexes)
            {
                const kernel::CompiledStaticDefinition& definition =
                    definitions[index];
                pushReference(
                    kernel::AlgorithmSemanticScopeSubjectKind
                        ::StaticDefinition,
                    definition.type.value,
                    definition.id.value
                );
            }
            break;
        }
        case kernel::AlgorithmSemanticScopeRootKind::Collection:
        {
            if (!scope.collection) co_return ScopeFault("Collection Scope has no expression");
            auto collection = co_await EvaluateExpressionAsync(*scope.collection);
            if (collection.status != SemanticStatus::Ok)
            {
                output.status = collection.status;
                output.message = collection.message;
                co_return output;
            }
            if (!collection.value) co_return ScopeFault("Collection Scope requires one collection");
            if (const auto* list = std::get_if<MechanismValue::List>(&collection.value->data))
            {
                if (!ConsumeWork(list->size())) co_return ScopeFault("Collection Scope exceeded the instruction budget");
                if (directCollection && (!scope.filters.empty() || !scope.predicates.empty()))
                    listWalk.emplace(*list);
                else
                {
                    const auto count = firstOnly && !list->empty() ? std::size_t{1} : list->size();
                    output.values.reserve(count);
                    for (std::size_t index = 0; index < count; ++index)
                        output.values.push_back(CollectionRow(index, MechanismValue(static_cast<std::int64_t>(index)), (*list)[index]));
                }
            }
            else if (const auto* object = std::get_if<MechanismValue::Object>(&collection.value->data))
            {
                if (!ConsumeWork(object->size())) co_return ScopeFault("Collection Scope exceeded the instruction budget");
                output.values.reserve(object->size());
                for (const auto& entry : *object)
                    output.values.push_back(CollectionRow(output.values.size(), MechanismValue(entry.first), entry.second));
            }
            else co_return ScopeFault("Collection Scope requires a List or Object");
            break;
        }
        }
        const auto expansion = staticWalk ? staticWalk->candidates.size() : listWalk ? listWalk->size() : output.values.size();
        std::unique_ptr<ExecutionProfileSpan> scan;
        if (executionProfileSink && expansion >= 32 && !staticWalk)
            scan = std::make_unique<ExecutionProfileSpan>("scope_scan", expansion);
        if (expansion > 1 && !ConsumeWork(expansion - 1))
        {
            co_return ScopeFault(
                "Semantic Scope expansion exceeded the instruction budget"
            );
        }
        for (const kernel::AlgorithmSemanticScopeStep& step : scope.steps)
        {
            std::vector<ScopeValue> reached;
            const bool uniqueEdges = output.values.size() == 1
                && !step.bidirectional && step.additionalRelations.empty();
            using Identity = std::tuple<kernel::AlgorithmSemanticScopeSubjectKind, std::uint64_t, std::uint64_t>;
            std::set<Identity> expanded;
            std::set<Identity> reachedIdentities;
            const auto appendReached = [&](ScopeValue value) {
                if (uniqueEdges || reachedIdentities.emplace(value.kind, value.type, value.id).second)
                    reached.push_back(std::move(value));
            };
            for (const ScopeValue& value : output.values)
            {
                if (!ConsumeWork())
                    co_return ScopeFault("Semantic Scope frontier exceeded the instruction budget");
                if (output.values.size() > 1 && !expanded.emplace(value.kind, value.type, value.id).second) continue;
                if (step.kind
                    == kernel::AlgorithmSemanticScopeStepKind
                        ::RelationEndpoint)
                {
                    if (!ConsumeWork())
                        co_return ScopeFault("Semantic Scope traversal exceeded the instruction budget");
                    if (value.kind
                        != kernel::AlgorithmSemanticScopeSubjectKind::Relation)
                    {
                        co_return ScopeFault(
                            "Relation endpoint projection received a "
                            "non-Relation value"
                        );
                    }
                    const world::RelationRecord* relation =
                        query_.query.Relations().Find(
                            kernel::RelationId{value.id});
                    if (relation == nullptr
                        || relation->type.value != value.type)
                    {
                        co_return ScopeFault(
                            "Relation endpoint projection received an absent "
                            "or mistyped Relation"
                        );
                    }
                    const kernel::EntityId endpoint = step.endpoint
                            == kernel::AlgorithmSemanticRelationEndpoint::Source
                        ? relation->source
                        : relation->target;
                    const world::EntityRecord* entity =
                        query_.query.Entities().Find(endpoint);
                    if (entity == nullptr)
                    {
                        co_return ScopeFault(
                            "Relation endpoint projection reached an absent "
                            "Entity"
                        );
                    }
                    appendReached({
                        kernel::AlgorithmSemanticScopeSubjectKind::Entity,
                        entity->type.value,
                        endpoint.value,
                        {}
                    });
                    continue;
                }
                if (value.kind
                    != kernel::AlgorithmSemanticScopeSubjectKind::Entity)
                {
                    co_return ScopeFault(
                        "Relation traversal received a non-Entity value"
                    );
                }
                if (!step.additionalRelations.empty() && !ConsumeWork(step.additionalRelations.size()))
                    co_return ScopeFault("Semantic relation alternatives exceeded the instruction budget");
                for (std::size_t alternative = 0; alternative <= step.additionalRelations.size(); ++alternative)
                {
                    const auto relationType = alternative == 0 ? step.relationType : step.additionalRelations[alternative - 1];
                    for (unsigned pass = 0; pass < (step.bidirectional ? 2u : 1u); ++pass)
                    {
                        const auto direction = step.bidirectional
                            ? (pass == 0 ? kernel::AlgorithmRelationDirection::Outgoing : kernel::AlgorithmRelationDirection::Incoming)
                            : step.direction;
                        const auto& edges = direction == kernel::AlgorithmRelationDirection::Outgoing
                            ? query_.query.Relations().Outgoing(relationType, kernel::EntityId{value.id})
                            : query_.query.Relations().Incoming(relationType, kernel::EntityId{value.id});
                        if (uniqueEdges && edges.size() <= query_.budget.Remaining()) reached.reserve(edges.size());
                        for (const kernel::RelationId edge : edges)
                        {
                            if (!ConsumeWork())
                                co_return ScopeFault("Semantic Scope traversal exceeded the instruction budget");
                            const auto* relation = query_.query.Relations().Find(edge);
                            if (relation == nullptr) continue;
                            const auto other = direction == kernel::AlgorithmRelationDirection::Outgoing
                                ? relation->target : relation->source;
                            const auto* entity = query_.query.Entities().Find(other);
                            appendReached({kernel::AlgorithmSemanticScopeSubjectKind::Entity,
                                entity == nullptr ? 0 : entity->type.value, other.value, {}});
                        }
                    }
                }
            }
            output.values = std::move(reached);
        }
        if (!directCollection && !output.ordered) std::sort(
            output.values.begin(),
            output.values.end(),
            [](const ScopeValue& first, const ScopeValue& second)
            {
                if (first.kind != second.kind) return first.kind < second.kind;
                if (first.type != second.type) return first.type < second.type;
                return first.id < second.id;
            }
        );
        if (!directCollection) output.values.erase(
            std::unique(
                output.values.begin(),
                output.values.end(),
                [](const ScopeValue& first, const ScopeValue& second)
                {
                    return first.kind == second.kind
                        && first.type == second.type
                        && first.id == second.id;
                }
            ),
            output.values.end()
        );
        if (scope.requiredEntityType)
        {
            for (const ScopeValue& value : output.values)
            {
                if (!ConsumeWork())
                    co_return ScopeFault("Scope type validation exceeded the instruction budget");
                if (value.kind != kernel::AlgorithmSemanticScopeSubjectKind::Entity
                    || value.type != scope.requiredEntityType.value
                    || SubjectType(value) != std::optional<std::uint64_t>(scope.requiredEntityType.value))
                    co_return ScopeFault("Scope does not satisfy its required Entity type");
            }
        }
        if (!scope.filters.empty() || !scope.predicates.empty())
        {
            std::vector<ScopeValue> filtered;
            const auto candidates = staticWalk ? staticWalk->candidates.size() : listWalk ? listWalk->size() : output.values.size();
            bool skipped = false;
            ScopeValue currentRow;
            for (std::size_t ordinal = 0; ordinal < candidates; ++ordinal)
            {
                if (listWalk)
                    currentRow = CollectionRow(ordinal, MechanismValue(static_cast<std::int64_t>(ordinal)), std::as_const(*listWalk)[ordinal]);
                const ScopeValue& value = staticWalk
                    ? staticWalk->Candidate(query_.catalog, ordinal) : listWalk ? currentRow : output.values[ordinal];
                if (!BindQueryFrame(scope.contextSlot.value, value))
                    co_return ScopeFault("Scope filter context exceeded the instruction budget");
                bool keep = true;
                for (const kernel::AlgorithmSemanticScopeFilter& filter
                    : scope.filters)
                {
                    auto* probe = staticWalk && staticWalk->pending == &filter.left ? staticWalk.get() : nullptr;
                    auto direct = CompareComponentConstant(filter.left, filter.right, filter.compare, probe);
                    PredicateResult match = direct ? std::move(*direct)
                        : co_await ComparePredicateAsync(filter.left, filter.right, filter.compare, probe);
                    if (match.outcome
                        == AlgorithmSemanticPredicateOutcome::Fault)
                    {
                        co_return ScopeFault(match.message);
                    }
                    if (match.outcome
                        != AlgorithmSemanticPredicateOutcome::Match)
                    {
                        keep = false;
                        break;
                    }
                }
                if (keep)
                {
                    for (const auto& predicate : scope.predicates)
                    {
                        if (!BindQueryFrame(scope.contextSlot.value, value))
                            co_return ScopeFault("Scope predicate context exceeded the instruction budget");
                        auto* probe = staticWalk && staticWalk->pending == &predicate.left ? staticWalk.get() : nullptr;
                        std::optional<PredicateResult> direct;
                        if (predicate.kind == kernel::AlgorithmSemanticPredicateKind::Compare)
                            direct = CompareComponentConstant(predicate.left, predicate.right, predicate.compare, probe, &predicate);
                        const auto match = direct ? std::move(*direct) : co_await EvaluatePredicateAsync(predicate, probe);
                        if (match.outcome == AlgorithmSemanticPredicateOutcome::Fault)
                            co_return ScopeFault(match.message);
                        if (match.outcome != AlgorithmSemanticPredicateOutcome::Match)
                        {
                            keep = false;
                            break;
                        }
                    }
                }
                if (keep)
                {
                    filtered.push_back(value);
                    if (firstOnly) break;
                }
                if (staticWalk && staticWalk->first.positions)
                {
                    std::uint64_t work = 0;
                    const auto next = staticWalk->Next(ordinal, work);
                    if (next == ordinal + 1) continue;
                    auto available = query_.budget;
                    if (work > std::numeric_limits<std::uint32_t>::max()
                        || !available.Consume(static_cast<std::uint32_t>(work)))
                    {
                        staticWalk->first = {};
                        staticWalk->pending = nullptr;
                        continue;
                    }
                    if (!ConsumeWork(static_cast<std::size_t>(work)))
                        co_return ScopeFault("Semantic expression exceeded the instruction budget");
                    ordinal = next - 1;
                    if (!BindQueryFrame(scope.contextSlot.value, staticWalk->Candidate(query_.catalog, ordinal)))
                        co_return ScopeFault("Scope filter context exceeded the instruction budget");
                    if (scope.filters.empty()) predicateSpan_ = scope.predicates.front().sourceSpan;
                    if (!skipped) measured.CacheHit();
                    skipped = true;
                }
            }
            output.values = std::move(filtered);
        }
        else if (firstOnly && output.values.size() > 1) output.values.resize(1);
        const std::size_t count = output.values.size();
        if ((scope.type.cardinality
                == kernel::AlgorithmSemanticCardinality::ExactlyOne
                && count != 1)
            || (scope.type.cardinality
                == kernel::AlgorithmSemanticCardinality::ZeroOrOne
                && count > 1))
        {
            co_return ScopeFault(
                "Scope runtime cardinality differs from its static contract"
            );
        }
        if (count == 0) output.status = SemanticStatus::Empty;
        measured.Observe(count);
        if (scan)
            scan->PhaseResult((scope.sourceSpan.IsKnown() ? scope.sourceSpan : currentSpan_).begin,
                query_.budget.Consumed() - workBefore, count, 0, 0, 0);
        if (cacheKey && count <= 65536)
        {
            const auto existing = fieldScopes_.find(*cacheKey);
            if (existing != fieldScopes_.end())
            {
                fieldScopeItems_ -= existing->second.result.values.size();
                fieldScopes_.erase(existing);
            }
            if (fieldScopes_.size() < 128 && count <= 65536 - fieldScopeItems_)
            {
                const auto& candidates = query_.query.Entities().FindByType(kernel::EntityTypeId{scope.queryType});
                std::optional<ScopeValue> last;
                if (!candidates.empty()) last = ScopeValue{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
                    scope.queryType, candidates.back().value, {}};
                const auto work = query_.budget.Consumed() - workBefore - (saveFrame && last ? 1 : 0);
                fieldScopes_.emplace(*cacheKey, CachedFieldScope{cacheGeneration, output, std::move(last), work});
                fieldScopeItems_ += count;
            }
        }
        co_return output;
    }

    ScopeResult EvaluateScope(const kernel::AlgorithmSemanticScope& scope)
    {
        return SyncSemanticTask(EvaluateScopeAsync(scope));
    }

    // C1: every logical/quantified predicate uses a continuation frame;
    // only the leaf operations still call the existing Expression and Scope APIs.
    SemanticTask<PredicateResult> EvaluatePredicateLeafAsync(
        const kernel::AlgorithmSemanticPredicate& predicate, StaticFilterWalk* probe)
    {
        switch (predicate.kind)
        {
        case kernel::AlgorithmSemanticPredicateKind::Literal:
            co_return {predicate.literal
                ? AlgorithmSemanticPredicateOutcome::Match
                : AlgorithmSemanticPredicateOutcome::NoMatch, {}};
        case kernel::AlgorithmSemanticPredicateKind::QueryCountAtLeast:
        {
            std::size_t count = 0;
            switch (predicate.queryKind)
            {
            case kernel::AlgorithmQueryKind::EntityType:
                count = query_.query.Entities().FindByType(
                    kernel::EntityTypeId{predicate.queryType}).size(); break;
            case kernel::AlgorithmQueryKind::ComponentType:
                count = query_.query.Components().FindOwners(
                    kernel::ComponentTypeId{predicate.queryType}).size(); break;
            case kernel::AlgorithmQueryKind::RelationType:
                count = query_.query.Relations().FindByType(
                    kernel::RelationTypeId{predicate.queryType}).size(); break;
            case kernel::AlgorithmQueryKind::MechanismType:
                count = query_.snapshot.FindByType(
                    kernel::MechanismTypeId{predicate.queryType}).size(); break;
            }
            co_return {
                count >= predicate.minimumCount
                    ? AlgorithmSemanticPredicateOutcome::Match
                    : AlgorithmSemanticPredicateOutcome::NoMatch,
                {}
            };
        }
        case kernel::AlgorithmSemanticPredicateKind::ScheduledEventTypeEquals:
            co_return {
                query_.scheduledEvent != nullptr
                        && query_.scheduledEvent->type == predicate.eventType
                    ? AlgorithmSemanticPredicateOutcome::Match
                    : AlgorithmSemanticPredicateOutcome::NoMatch,
                {}
            };
        case kernel::AlgorithmSemanticPredicateKind::RngModuloEquals:
            if (query_.rng == nullptr)
            {
                // Not a NoMatch. A Query with no RNG that silently answered
                // "no" would make a Predicate mean something different
                // depending on who evaluated it, which is exactly the drift
                // sharing this evaluator is meant to prevent.
                co_return {
                    AlgorithmSemanticPredicateOutcome::Fault,
                    "predicate reads the deterministic RNG, and this context "
                    "has none"
                };
            }
            co_return {
                FindRng(predicate.rngStream) != nullptr
                        && PreviewRng(
                            predicate.rngStream,
                            predicate.rngOffset) % predicate.rngModulo
                            == predicate.rngEquals
                    ? AlgorithmSemanticPredicateOutcome::Match
                    : AlgorithmSemanticPredicateOutcome::NoMatch,
                {}
            };
        default:
            break;
        }
        co_return {AlgorithmSemanticPredicateOutcome::Fault, "unknown predicate"};
    }

    SemanticTask<PredicateResult> EvaluatePredicateAsync(
        const kernel::AlgorithmSemanticPredicate& predicate, StaticFilterWalk* probe = nullptr)
    {
        using Kind = kernel::AlgorithmSemanticPredicateKind;
        struct WorkFrame
        {
            const kernel::AlgorithmSemanticPredicate* node;
            bool entered = false;
            bool waiting = false;
            std::size_t next = 0;
            ScopeResult scope;
            std::uint64_t matches = 0;
            AlgorithmSemanticPredicateOutcome unresolved =
                AlgorithmSemanticPredicateOutcome::NoMatch;
        };
        alignas(WorkFrame) std::byte scratch[4 * sizeof(WorkFrame)];
        std::pmr::monotonic_buffer_resource local(scratch, sizeof(scratch));
        std::pmr::vector<WorkFrame> work(&local);
        work.reserve(4);
        work.push_back({&predicate});
        std::optional<PredicateResult> completed;
        while (!work.empty())
        {
            WorkFrame& frame = work.back();
            const auto& node = *frame.node;
            if (!frame.entered)
            {
                predicateSpan_ = node.sourceSpan;
                if (!ConsumeWork())
                {
                    completed = PredicateResult{
                        AlgorithmSemanticPredicateOutcome::Fault,
                        "Semantic Trigger exceeded the instruction budget"};
                    work.pop_back();
                    continue;
                }
                switch (node.kind)
                {
                case Kind::Compare:
                    completed = CompareComponentConstant(node.left, node.right, node.compare, probe);
                    if (!completed) completed = co_await ComparePredicateAsync(node.left, node.right, node.compare, probe);
                    work.pop_back();
                    continue;
                case Kind::Literal:
                case Kind::QueryCountAtLeast:
                case Kind::ScheduledEventTypeEquals:
                case Kind::RngModuloEquals:
                    completed = co_await EvaluatePredicateLeafAsync(node, probe);
                    work.pop_back();
                    continue;
                case Kind::And:
                    frame.unresolved = AlgorithmSemanticPredicateOutcome::Match;
                    break;
                case Kind::Or:
                    frame.unresolved = AlgorithmSemanticPredicateOutcome::NoMatch;
                    break;
                case Kind::Not:
                    if (node.children.empty())
                    {
                        completed = PredicateResult{AlgorithmSemanticPredicateOutcome::Fault,
                            "not predicate has no child"};
                        work.pop_back();
                        continue;
                    }
                    break;
                case Kind::Exists:
                case Kind::All:
                case Kind::Count:
                    if (!node.scope)
                    {
                        completed = PredicateResult{AlgorithmSemanticPredicateOutcome::Fault,
                            "quantified predicate has no Scope"};
                        work.pop_back();
                        continue;
                    }
                    if (node.children.empty())
                    {
                        if (const auto count = OneHopSize(*node.scope))
                        {
                            using Outcome = AlgorithmSemanticPredicateOutcome;
                            if (!ConsumeWork(*count + 2))
                                completed = PredicateResult{Outcome::Fault, "Semantic Scope traversal exceeded the instruction budget"};
                            else if (*count && !SaveQueryFrame(node.scope->contextSlot.value))
                                completed = PredicateResult{Outcome::Fault, "Predicate context exceeded the instruction budget"};
                            else
                            {
                                const bool match = node.kind == Kind::All || (node.kind == Kind::Exists
                                    ? *count != 0 : *count >= node.minimumCount
                                        && (!node.maximumCount || *count <= *node.maximumCount));
                                completed = PredicateResult{match ? Outcome::Match : Outcome::NoMatch, {}};
                            }
                            work.pop_back();
                            continue;
                        }
                    }
                    frame.scope = co_await EvaluateScopeAsync(*node.scope);
                    if (frame.scope.status == SemanticStatus::Fault)
                    {
                        completed = PredicateResult{AlgorithmSemanticPredicateOutcome::Fault,
                            frame.scope.message};
                        work.pop_back();
                        continue;
                    }
                    if (frame.scope.status == SemanticStatus::Missing)
                    {
                        completed = PredicateResult{AlgorithmSemanticPredicateOutcome::Missing, {}};
                        work.pop_back();
                        continue;
                    }
                    frame.unresolved = AlgorithmSemanticPredicateOutcome::NoMatch;
                    break;
                default:
                    completed = PredicateResult{AlgorithmSemanticPredicateOutcome::Fault,
                        "unknown predicate"};
                    work.pop_back();
                    continue;
                }
                frame.entered = true;
                continue;
            }
            // A child has returned. Apply the same short-circuit rules as the
            // original recursive implementation, before scheduling siblings.
            if (frame.waiting)
            {
                PredicateResult child = std::move(*completed);
                completed.reset();
                frame.waiting = false;
                if (node.kind == Kind::Not)
                {
                    if (child.outcome == AlgorithmSemanticPredicateOutcome::Match)
                        child.outcome = AlgorithmSemanticPredicateOutcome::NoMatch;
                    else if (child.outcome == AlgorithmSemanticPredicateOutcome::NoMatch)
                        child.outcome = AlgorithmSemanticPredicateOutcome::Match;
                    completed = std::move(child);
                    work.pop_back();
                    continue;
                }
                if (node.kind == Kind::And)
                {
                    if (child.outcome == AlgorithmSemanticPredicateOutcome::Fault
                        || child.outcome == AlgorithmSemanticPredicateOutcome::NoMatch)
                    {
                        completed = std::move(child);
                        work.pop_back();
                        continue;
                    }
                    if (child.outcome != AlgorithmSemanticPredicateOutcome::Match)
                        frame.unresolved = MergeIndeterminate(frame.unresolved, child.outcome);
                }
                else if (node.kind == Kind::Or)
                {
                    if (child.outcome == AlgorithmSemanticPredicateOutcome::Fault
                        || child.outcome == AlgorithmSemanticPredicateOutcome::Match)
                    {
                        completed = std::move(child);
                        work.pop_back();
                        continue;
                    }
                    if (child.outcome != AlgorithmSemanticPredicateOutcome::NoMatch)
                        frame.unresolved = MergeIndeterminate(frame.unresolved, child.outcome);
                }
                else // Exists, All, Count
                {
                    if (child.outcome == AlgorithmSemanticPredicateOutcome::Fault)
                    {
                        completed = std::move(child);
                        work.pop_back();
                        continue;
                    }
                    if (child.outcome == AlgorithmSemanticPredicateOutcome::Match)
                    {
                        ++frame.matches;
                        if (node.kind == Kind::Exists)
                        {
                            completed = std::move(child);
                            work.pop_back();
                            continue;
                        }
                    }
                    else if (child.outcome != AlgorithmSemanticPredicateOutcome::NoMatch)
                        frame.unresolved = MergeIndeterminate(frame.unresolved, child.outcome);
                    if (node.kind == Kind::All
                        && child.outcome == AlgorithmSemanticPredicateOutcome::NoMatch)
                    {
                        completed = std::move(child);
                        work.pop_back();
                        continue;
                    }
                }
            }
            const bool quantified = node.kind == Kind::Exists
                || node.kind == Kind::All || node.kind == Kind::Count;
            if (quantified)
            {
                if (frame.next == frame.scope.values.size())
                {
                    AlgorithmSemanticPredicateOutcome answer = frame.unresolved;
                    if (answer == AlgorithmSemanticPredicateOutcome::NoMatch)
                    {
                        if (node.kind == Kind::All)
                            answer = AlgorithmSemanticPredicateOutcome::Match;
                        else if (node.kind == Kind::Count)
                            answer = frame.matches >= node.minimumCount
                                && (!node.maximumCount || frame.matches <= *node.maximumCount)
                                ? AlgorithmSemanticPredicateOutcome::Match
                                : AlgorithmSemanticPredicateOutcome::NoMatch;
                    }
                    completed = PredicateResult{answer, {}};
                    work.pop_back();
                    continue;
                }
                const ScopeValue& value = frame.scope.values[frame.next++];
                if (!BindQueryFrame(node.scope->contextSlot.value, value))
                {
                    completed = PredicateResult{AlgorithmSemanticPredicateOutcome::Fault,
                        "Predicate context exceeded the instruction budget"};
                    work.pop_back();
                    continue;
                }
                frame.waiting = true;
                if (node.children.empty())
                {
                    completed = PredicateResult{AlgorithmSemanticPredicateOutcome::Match, {}};
                    continue;
                }
                work.push_back({&node.children.front()});
                continue;
            }
            if (frame.next == node.children.size())
            {
                completed = PredicateResult{frame.unresolved, {}};
                work.pop_back();
                continue;
            }
            frame.waiting = true;
            work.push_back({&node.children[frame.next++]});
        }
        co_return std::move(*completed);
    }

    PredicateResult EvaluatePredicate(const kernel::AlgorithmSemanticPredicate& predicate)
    {
        return SyncSemanticTask(EvaluatePredicateAsync(predicate));
    }

    std::string SampleRng(kernel::RngStreamId identity, std::uint64_t upper,
        std::uint64_t& selected, std::uint64_t& consumed)
    {
        if (upper == 0) return "integer sampling requires a positive upper bound";
        const auto* stream = FindRng(identity);
        if (!stream) return "integer sampling references a missing RNG stream";
        const auto threshold = (std::uint64_t{0} - upper) % upper;
        consumed = 0;
        for (;;)
        {
            if (!ConsumeWork()) return "integer sampling exceeded the instruction budget";
            if (consumed == std::numeric_limits<std::uint64_t>::max() - stream->drawCount)
                return "integer sampling RNG draw count overflows";
            const auto draw = kernel::DeterministicRngValue(stream->seed, stream->drawCount + consumed);
            ++consumed;
            if (draw >= threshold)
            {
                selected = draw % upper;
                return {};
            }
        }
    }

    SemanticTask<BytecodeTransactionOutcome> ExecuteEffectAsync(
        const kernel::AlgorithmSemanticEffect& effect
    )
    {
        currentSpan_ = effect.sourceSpan;
        if (invocation_ == nullptr && !staging_)
        {
            co_return ExecutionFailure(
                "Semantic Effects need an Algorithm invocation, and this "
                "context is a Query"
            );
        }
        if (staging_ && effect.kind == kernel::AlgorithmSemanticEffectKind::CompatibilityInstruction)
            co_return ExecutionFailure("legacy bytecode requires an Algorithm invocation");
        if (!ConsumeWork())
        {
            co_return ExecutionFailure(
                "Semantic Effect exceeded the instruction budget"
            );
        }
        const ScopeValue* target = effect.broadcastTarget
            ? nullptr
            : Frame(effect.targetContextSlot);
        if (!effect.broadcastTarget && target == nullptr)
        {
            co_return ExecutionFailure(
                "Semantic Effect target context is missing"
            );
        }
        BytecodeTransactionOutcome output;
        const std::uint64_t tick = staging_ ? staging_->Tick() : invocation_->tick;
        if (effect.kind
            == kernel::AlgorithmSemanticEffectKind::CompatibilityInstruction)
        {
            if (!effect.compiledOperation)
                co_return ExecutionFailure("Semantic compatibility Effect has no compiled operation");
            co_return EmitBytecodeTransaction(
                *effect.compiledOperation,
                *invocation_,
                invocation_->instance,
                selfValues_,
                lifecycle_
            );
        }
        SharedMechanismValue operand;
        if (effect.operand)
        {
            ExpressionResult evaluated = co_await EvaluateExpressionAsync(*effect.operand);
            if (evaluated.status != SemanticStatus::Ok
                || !evaluated.value)
            {
                co_return ExecutionFailure(evaluated.message.empty()
                    ? "Semantic Effect operand is not a scalar value"
                    : evaluated.message);
            }
            operand = std::move(*evaluated.value);
        }
        switch (effect.kind)
        {
        case kernel::AlgorithmSemanticEffectKind::SetMechanismField:
        {
            const kernel::MechanismInstanceId instance{target->id};
            output.commands.push_back(kernel::WorldCommand::Mechanism(
                kernel::MechanismCommand::SetField(
                    instance,
                    effect.mechanismField,
                    operand
                )
            ));
            if (invocation_ && instance == invocation_->instance.id
                && effect.mechanismField.value < selfValues_.size())
            {
                selfTouched_ = true;
                selfValues_[effect.mechanismField.value] = operand.Take();
            }
            break;
        }
        case kernel::AlgorithmSemanticEffectKind::AddMechanismField:
        {
            const kernel::MechanismInstanceId instance{target->id};
            output.commands.push_back(kernel::WorldCommand::Mechanism(
                kernel::MechanismCommand::AddField(
                    instance,
                    effect.mechanismField,
                    operand
                )
            ));
            if (invocation_ && instance == invocation_->instance.id
                && effect.mechanismField.value < selfValues_.size())
            {
                selfTouched_ = true;
                MechanismValue next;
                if (!AddValues(
                        selfValues_[effect.mechanismField.value],
                        operand,
                        next))
                {
                    co_return ExecutionFailure(
                        "add Mechanism field Effect overflowed"
                    );
                }
                selfValues_[effect.mechanismField.value] = std::move(next);
            }
            break;
        }
        case kernel::AlgorithmSemanticEffectKind::SetComponentField:
            output.commands.push_back(kernel::WorldCommand::SetComponentField(
                kernel::EntityId{target->id},
                effect.component,
                effect.componentField,
                std::move(operand)
            ));
            break;
        case kernel::AlgorithmSemanticEffectKind::TransitionLifecycle:
        {
            const kernel::MechanismInstanceId instance{target->id};
            if (invocation_ && instance == invocation_->instance.id
                && !kernel::CanTransitionMechanismLifecycle(
                    lifecycle_, effect.lifecycle))
            {
                co_return ExecutionFailure(
                    "Semantic lifecycle transition is not permitted"
                );
            }
            output.commands.push_back(kernel::WorldCommand::Mechanism(
                kernel::MechanismCommand::TransitionLifecycle(
                    instance,
                    effect.lifecycle
                )
            ));
            if (invocation_ && instance == invocation_->instance.id)
            {
                selfTouched_ = true;
                lifecycle_ = effect.lifecycle;
            }
            break;
        }
        case kernel::AlgorithmSemanticEffectKind::CreateEntity:
            output.commands.push_back(kernel::WorldCommand::CreateEntity(
                effect.entityDefinition
            ));
            break;
        case kernel::AlgorithmSemanticEffectKind::InstantiateEntity:
        {
            const auto* ordinal = std::get_if<std::int64_t>(&operand.Read().data);
            if (!staging_ || !ordinal || *ordinal <= 0 || effect.resultContextSlot.value >= frames_.size())
                co_return ExecutionFailure("instantiate Entity requires staged execution and a positive Integer ordinal");
            output.commands.push_back(kernel::WorldCommand::InstantiateEntity(effect.entityDefinition,
                static_cast<std::uint64_t>(*ordinal)));
            break;
        }
        case kernel::AlgorithmSemanticEffectKind::AddRelation:
        {
            const ScopeValue* source = Frame(effect.sourceContextSlot);
            if (source == nullptr)
            {
                co_return ExecutionFailure(
                    "add Relation Effect source context is missing"
                );
            }
            output.commands.push_back(kernel::WorldCommand::AddRelation(
                effect.relationType,
                kernel::EntityId{source->id},
                kernel::EntityId{target->id}
            ));
            break;
        }
        case kernel::AlgorithmSemanticEffectKind::RemoveRelation:
        {
            kernel::RelationId relation{target->id};
            if (effect.relationType)
            {
                const ScopeValue* source = Frame(effect.sourceContextSlot);
                if (!source) co_return ExecutionFailure("remove Relation Effect source context is missing");
                relation = kernel::StableRelationId(effect.relationType,
                    kernel::EntityId{source->id}, kernel::EntityId{target->id});
            }
            output.commands.push_back(kernel::WorldCommand::RemoveRelation(
                relation
            ));
            break;
        }
        case kernel::AlgorithmSemanticEffectKind::SpawnMechanism:
            output.commands.push_back(kernel::WorldCommand::SpawnMechanism(
                effect.spawn
            ));
            break;
        case kernel::AlgorithmSemanticEffectKind::InvokeContext:
            co_return co_await InvokeContextAsync(effect, *target, operand);
        case kernel::AlgorithmSemanticEffectKind::CallContext:
        {
            if ((effect.callIfDefined || effect.callIfSubjectMatches) && !effect.contextProgram.value) break;
            if (staging_ && !staging_->FlushStaged()) co_return ExecutionFailure("staged component writes were rejected");
            if (tick > std::numeric_limits<std::uint64_t>::max() - effect.dueTickOffset)
                co_return ExecutionFailure("context call due tick overflowed");
            kernel::ContextCallPayload call;
            call.program = effect.contextProgram;
            if (target->kind == kernel::AlgorithmSemanticScopeSubjectKind::Value)
                call.subject = MechanismValue(MechanismValue::Object{{"value", target->value}});
            else
            {
                const auto kind = target->kind == kernel::AlgorithmSemanticScopeSubjectKind::Entity
                    ? kernel::MechanismReferenceKind::Entity
                    : target->kind == kernel::AlgorithmSemanticScopeSubjectKind::Relation
                        ? kernel::MechanismReferenceKind::Relation
                        : target->kind == kernel::AlgorithmSemanticScopeSubjectKind::StaticDefinition
                            ? kernel::MechanismReferenceKind::StaticDefinition : kernel::MechanismReferenceKind::MechanismInstance;
                call.subject = MechanismValue(kernel::MechanismReference{kind, target->type, target->id});
            }
            for (const auto& binding : effect.callRoleSlots)
            {
                using RoleSource = kernel::AlgorithmSemanticEffect::CallRole::Source;
                if (binding.source == RoleSource::Subject || binding.source == RoleSource::Target)
                {
                    const auto* value = binding.source == RoleSource::Subject ? (query_.subject ? &*query_.subject : nullptr) : target;
                    if (!value) co_return ExecutionFailure("context call explicit subject is missing");
                    const auto kind = value->kind == kernel::AlgorithmSemanticScopeSubjectKind::Entity ? kernel::MechanismReferenceKind::Entity
                        : value->kind == kernel::AlgorithmSemanticScopeSubjectKind::Relation ? kernel::MechanismReferenceKind::Relation
                        : value->kind == kernel::AlgorithmSemanticScopeSubjectKind::StaticDefinition ? kernel::MechanismReferenceKind::StaticDefinition
                        : kernel::MechanismReferenceKind::MechanismInstance;
                    call.roles.emplace_back(MechanismValue::List{MechanismValue(kernel::MechanismReference{kind, value->type, value->id})});
                }
                else if (binding.source == RoleSource::Missing || binding.slot.value >= query_.roles.size() || !query_.roles[binding.slot.value]) call.roles.emplace_back();
                else
                {
                    MechanismValue::List members;
                    for (const auto& reference : *query_.roles[binding.slot.value])
                    {
                        if (!ConsumeWork()) co_return ExecutionFailure("context call roles exceeded their budget");
                        members.emplace_back(reference);
                    }
                    call.roles.emplace_back(std::move(members));
                }
            }
            if (effect.callIfEligible)
            {
                auto context = query_;
                context.subject = *target;
                context.roles.clear();
                context.inputs = &call.inputs;
                for (const auto& role : call.roles)
                {
                    if (role.Kind() == MechanismValueKind::Null) context.roles.push_back(std::nullopt);
                    else
                    {
                        std::vector<kernel::MechanismReference> references;
                        for (const auto& member : std::get<MechanismValue::List>(role.data)) references.push_back(std::get<kernel::MechanismReference>(member.data));
                        context.roles.push_back(std::move(references));
                    }
                }
                const auto eligibility = EvaluateContextProgramPrecondition(call.program, context);
                if (eligibility.outcome == AlgorithmSemanticPredicateOutcome::NoMatch) break;
                if (eligibility.outcome != AlgorithmSemanticPredicateOutcome::Match)
                    co_return ExecutionFailure("context call eligibility is indeterminate: " + eligibility.message);
                const auto* compiled = query_.catalog.FindContextProgram(call.program);
                if (!effect.dueTickOffset && compiled && compiled->admitOnSchedule)
                {
                    if (!staging_ || compiled->entries.empty() || contextInvocationDepth_ >= 32)
                        co_return ExecutionFailure("admission requires a staged context within the call depth limit");
                    const auto& effects = compiled->entries.front().transaction.effects;
                    if (!ConsumeWork(effects.contextSlotCount))
                        co_return ExecutionFailure("admission exceeds the context frame budget");
                    call.admitted = true;
                    std::vector<kernel::WorldCommand> commands;
                    commands.push_back(kernel::WorldCommand::ScheduleEvent(kernel::ContextCallEventType(), {},
                        tick, 0, kernel::EncodeContextCall(call)));
                    if (!staging_->Apply(std::move(commands), effect.sourceSpan))
                        co_return ExecutionFailure("admission could not enqueue the context call");
                    context.rng = &staging_->Rng();
                    co_return co_await RunContextBodyAsync(effects, context, ContextEffectPhase::Admission);
                }
            }
            output.commands.push_back(kernel::WorldCommand::ScheduleEvent(kernel::ContextCallEventType(), {},
                tick + effect.dueTickOffset, 0, kernel::EncodeContextCall(call)));
            break;
        }
        case kernel::AlgorithmSemanticEffectKind::ScheduleEvent:
            if (tick
                > std::numeric_limits<std::uint64_t>::max()
                    - effect.dueTickOffset)
            {
                co_return ExecutionFailure(
                    "scheduled Event due tick overflowed"
                );
            }
            output.commands.push_back(kernel::WorldCommand::ScheduleEvent(
                effect.eventType,
                kernel::MechanismInstanceId{target->id},
                tick + effect.dueTickOffset,
                effect.priority,
                operand.Take()
            ));
            break;
        case kernel::AlgorithmSemanticEffectKind::CancelEventsByType:
        {
            std::uint32_t matched = 0;
            for (const kernel::ScheduledAlgorithmEvent& event
                : query_.query.ScheduledEvents().Pending())
            {
                if (event.target != kernel::MechanismInstanceId{target->id}
                    || event.type != effect.eventType)
                {
                    continue;
                }
                output.commands.push_back(
                    kernel::WorldCommand::CancelEvent(event.sequence));
                ++matched;
            }
            if (matched > 1 && !ConsumeWork(matched - 1))
            {
                co_return ExecutionFailure(
                    "cancel Events Effect exceeded the instruction budget"
                );
            }
            break;
        }
        case kernel::AlgorithmSemanticEffectKind::SampleInteger:
        {
            const auto* upper = std::get_if<std::int64_t>(&operand.Read().data);
            if (!upper || *upper <= 0 || effect.resultContextSlot.value >= frames_.size())
                co_return ExecutionFailure("integer sampling requires a positive Integer upper bound and bound result slot");
            std::uint64_t selected = 0, consumed = 0;
            const auto error = SampleRng(effect.rngStream, static_cast<std::uint64_t>(*upper), selected, consumed);
            if (!error.empty()) co_return ExecutionFailure(error);
            auto advance = effect;
            advance.kind = kernel::AlgorithmSemanticEffectKind::AdvanceRngStream;
            advance.operand.reset();
            advance.rngCount = consumed;
            auto result = ExecuteEffect(advance);
            if (!result) co_return result;
            frames_[effect.resultContextSlot.value] = ScopeValue{
                kernel::AlgorithmSemanticScopeSubjectKind::Value, 0, 0, MechanismValue(static_cast<std::int64_t>(selected))};
            co_return result;
        }
        case kernel::AlgorithmSemanticEffectKind::CreateRngStream:
            if (!staging_)
            {
                if (FindRng(effect.rngStream)) co_return ExecutionFailure("create RNG Effect references an existing stream");
                rngChanges_.emplace(effect.rngStream, kernel::DeterministicRngStream{effect.rngStream, effect.rngSeed, 0});
            }
            output.commands.push_back(kernel::WorldCommand::CreateRngStream(
                effect.rngStream,
                effect.rngSeed
            ));
            break;
        case kernel::AlgorithmSemanticEffectKind::AdvanceRngStream:
        {
            const kernel::DeterministicRngStream* stream =
                FindRng(effect.rngStream);
            if (stream == nullptr)
            {
                co_return ExecutionFailure(
                    "advance RNG Effect references a missing stream"
                );
            }
            if (effect.rngCount > std::numeric_limits<std::uint64_t>::max() - stream->drawCount)
                co_return ExecutionFailure("advance RNG Effect draw count overflows");
            output.commands.push_back(kernel::WorldCommand::AdvanceRngStream(
                effect.rngStream,
                stream->drawCount,
                effect.rngCount
            ));
            if (!staging_)
            {
                auto changed = *stream;
                changed.drawCount += effect.rngCount;
                rngChanges_.insert_or_assign(effect.rngStream, changed);
            }
            break;
        }
        case kernel::AlgorithmSemanticEffectKind::InvokeCapability:
            if (tick
                > std::numeric_limits<std::uint64_t>::max()
                    - effect.dueTickOffset)
            {
                co_return ExecutionFailure(
                    "Capability invocation due tick overflowed"
                );
            }
            output.commands.push_back(kernel::WorldCommand::InvokeCapability(
                effect.capability,
                effect.capabilityDeliveryType,
                tick + effect.dueTickOffset,
                effect.priority,
                operand.Take(),
                effect.broadcastTarget
                    ? kernel::MechanismInstanceId{}
                    : kernel::MechanismInstanceId{target->id},
                effect.capabilityVersion
            ));
            break;
        case kernel::AlgorithmSemanticEffectKind::DestroyMechanism:
            output.commands.push_back(kernel::WorldCommand::Mechanism(
                kernel::MechanismCommand::Destroy(
                    kernel::MechanismInstanceId{target->id}
                )
            ));
            break;
        case kernel::AlgorithmSemanticEffectKind::DestroyEntity:
            output.commands.push_back(kernel::WorldCommand::DestroyEntity(
                kernel::EntityId{target->id}
            ));
            break;
        case kernel::AlgorithmSemanticEffectKind::CompatibilityInstruction:
            break;
        }
        if (staging_ && !output.commands.empty())
        {
            const auto applied = staging_->Apply(std::move(output.commands), effect.sourceSpan);
            if (!applied)
                co_return ExecutionFailure("staged world rejected Effect (status "
                    + std::to_string(static_cast<int>(applied.status)) + ", command "
                    + std::to_string(applied.commandIndex) + ")");
        }
        if (effect.kind == kernel::AlgorithmSemanticEffectKind::InstantiateEntity)
        {
            const auto identity = kernel::StableEntityId(effect.entityDefinition,
                static_cast<std::uint64_t>(std::get<std::int64_t>(operand.Read().data)));
            const auto* entity = staging_->Query().Entities().Find(identity);
            if (!entity) co_return ExecutionFailure("instantiated Entity is absent from the staged world");
            frames_[effect.resultContextSlot.value] = ScopeValue{
                kernel::AlgorithmSemanticScopeSubjectKind::Entity, entity->type.value, identity.value, {}};
        }
        co_return output;
    }

    BytecodeTransactionOutcome ExecuteEffect(const kernel::AlgorithmSemanticEffect& effect)
    {
        return SyncSemanticTask(ExecuteEffectAsync(effect));
    }

    // C2/C3: no C++ recursion for EffectBlock, weighted branches or templates.
    // Each suspended block owns its Scope result and its next instruction.
    struct TemplateExecutionFrame
    {
        const kernel::AlgorithmSemanticTemplateCall* call = nullptr;
        kernel::AlgorithmSourceSpan callSpan{};
        Frames callerFrames;
        const std::vector<MechanismValue>* callerParameters = nullptr;
        FrameCheckpoint* callerCheckpoint = nullptr;
        std::size_t callerVisible = 0;
        std::vector<MechanismValue> parameters;
    };

    void RestoreTemplateFrame(TemplateExecutionFrame& frame) noexcept
    {
        frames_ = std::move(frame.callerFrames);
        templateParameters_ = frame.callerParameters;
        frameCheckpoint_ = frame.callerCheckpoint;
        legacyVisible_ = frame.callerVisible;
        activeTemplates_.pop_back();
    }

    void AppendTemplateFailure(BytecodeTransactionOutcome& result,
        const TemplateExecutionFrame& frame) const
    {
        const auto& call = *frame.call;
        if (!result.sourceSpan.IsKnown())
            result.sourceSpan = call.definition->body.sourceSpan.IsKnown()
                ? call.definition->body.sourceSpan : frame.callSpan;
        const auto location = [](const kernel::AlgorithmSourceSpan& span) {
            return std::to_string(span.begin.source) + ":" + std::to_string(span.begin.line)
                + ":" + std::to_string(span.begin.column) + "@" + std::to_string(span.begin.offset);
        };
        result.message += " [template '" + call.definition->identity + "' called at "
            + location(frame.callSpan) + ", defined at "
            + location(call.definition->body.sourceSpan) + "]";
    }

    bool PrepareTemplateFrame(const kernel::AlgorithmSemanticTemplateCall& call,
        kernel::AlgorithmSourceSpan callSpan, TemplateExecutionFrame& saved,
        BytecodeTransactionOutcome& failure)
    {
        currentSpan_ = callSpan;
        const auto reject = [&](std::string message) {
            failure = ExecutionFailure(std::move(message));
            return false;
        };
        if (!call.definition || !call.program
            || call.arguments.size() != call.definition->parameterTypes.size()
            || call.program->contextSlotCount == 0
            || call.captures.size() >= call.program->contextSlotCount)
            return reject("template call is unresolved or has invalid parameters or captures");
        std::size_t callDepth = call.definition->CallDepthCost();
        for (const auto* active : activeTemplates_) callDepth += active->CallDepthCost();
        if (callDepth > 32
            || std::find(activeTemplates_.begin(), activeTemplates_.end(), call.definition.get())
                != activeTemplates_.end())
            return reject("template call contains a cycle or exceeds depth limit (32)");
        const std::size_t visible = legacyVisible_ + call.legacyLocalCount;
        if (!ConsumeWork()
            || !ConsumeWork(visible + (call.program->contextSlotCount - call.captures.size())))
            return reject("template call frames exceeded the instruction budget");
        saved.parameters.reserve(call.arguments.size());
        for (std::size_t index = 0; index < call.arguments.size(); ++index)
        {
            auto argument = EvaluateExpression(call.arguments[index]);
            currentSpan_ = callSpan;
            if (argument.status != SemanticStatus::Ok || !argument.value)
                return reject(argument.message.empty()
                    ? "template argument is missing or is not exactly one value" : argument.message);
            const auto expected = call.definition->parameterTypes[index];
            if ((expected != MechanismValueKind::Integer && expected != MechanismValueKind::Decimal
                    && expected != MechanismValueKind::String && expected != MechanismValueKind::Boolean)
                || argument.value->Kind() != expected)
                return reject("template argument does not exactly match its parameter type");
            saved.parameters.push_back(std::move(*argument.value));
        }
        const auto* target = Frame(call.targetContextSlot);
        if (!target) return reject("template target context is missing");
        Frames localFrames(call.program->contextSlotCount);
        localFrames[0] = *target;
        for (std::size_t index = 0; index < call.captures.size(); ++index)
        {
            const auto slot = call.captures[index];
            if (!slot || slot.value >= frames_.size())
                return reject("template capture slot is outside the caller frame");
            localFrames[index + 1] = frames_[slot.value];
        }
        saved.call = &call;
        saved.callSpan = callSpan;
        // Reserve before transferring ownership, so publishing the active
        // template cannot allocate after caller Frames have moved.
        activeTemplates_.reserve(activeTemplates_.size() + 1);
        saved.callerFrames = std::move(frames_);
        saved.callerParameters = templateParameters_;
        saved.callerCheckpoint = frameCheckpoint_;
        saved.callerVisible = legacyVisible_;
        frames_ = std::move(localFrames);
        templateParameters_ = &saved.parameters;
        frameCheckpoint_ = nullptr;
        legacyVisible_ = visible;
        activeTemplates_.push_back(call.definition.get());
        return true;
    }

    bool SelectWeightedBranch(const kernel::AlgorithmSemanticEffectBlock& block,
        std::size_t& branch, BytecodeTransactionOutcome& output)
    {
        currentSpan_ = block.sourceSpan;
        const auto reject = [&](std::string message) {
            output = ExecutionFailure(std::move(message));
            return false;
        };
        if (!block.selectionStream || block.weights.empty()
            || block.weights.size() != block.blocks.size()
            || !block.effects.empty() || !block.sequence.empty())
            return reject("weighted selection has an invalid stream or branch layout");
        std::uint64_t total = 0;
        for (const auto weight : block.weights)
        {
            if (!ConsumeWork()) return reject("weighted selection exceeded the instruction budget");
            if (weight > std::numeric_limits<std::uint64_t>::max() - total)
                return reject("weighted selection total overflows");
            total += weight;
        }
        if (total == 0) return reject("weighted selection requires a positive total weight");
        std::uint64_t consumed = 0;
        std::uint64_t selected = 0;
        const auto error = SampleRng(block.selectionStream, total, selected, consumed);
        if (!error.empty()) return reject(error);
        branch = 0;
        for (; branch < block.weights.size(); ++branch)
        {
            if (!ConsumeWork()) return reject("weighted selection exceeded the instruction budget");
            if (selected < block.weights[branch]) break;
            selected -= block.weights[branch];
        }
        if (branch == block.blocks.size()) return reject("weighted selection found no branch");
        kernel::AlgorithmSemanticEffect advance;
        advance.kind = kernel::AlgorithmSemanticEffectKind::AdvanceRngStream;
        advance.rngStream = block.selectionStream;
        advance.rngCount = consumed;
        advance.targetContextSlot = block.scope.contextSlot;
        advance.sourceSpan = block.sourceSpan;
        advance.resolved = true;
        output = ExecuteEffect(advance);
        return static_cast<bool>(output);
    }

    BytecodeTransactionOutcome ExecuteBlock(const kernel::AlgorithmSemanticEffectBlock& root)
    {
        return ExecuteBlocksIterative(root, nullptr);
    }

    BytecodeTransactionOutcome RunIteration(const kernel::AlgorithmSemanticEffectBlock& block,
        const ScopeValue& value)
    {
        return ExecuteBlocksIterative(block, &value);
    }

    BytecodeTransactionOutcome RunSerialIterations(
        const kernel::AlgorithmSemanticEffectBlock& block,
        const std::vector<ScopeValue>& values)
    {
        BytecodeTransactionOutcome output;
        for (const ScopeValue& value : values)
        {
            auto next = RunIteration(block, value);
            if (!next) return next;
            output.commands.insert(output.commands.end(),
                std::make_move_iterator(next.commands.begin()),
                std::make_move_iterator(next.commands.end()));
        }
        return output;
    }

    SemanticTask<BytecodeTransactionOutcome> ExecuteBlocksIterativeAsync(
        const kernel::AlgorithmSemanticEffectBlock& root,
        const ScopeValue* initial,
        ContextEffectPhase effectPhase = ContextEffectPhase::All)
    {
        using Block = kernel::AlgorithmSemanticEffectBlock;
        using Step = Block::Step;
        using StepKind = Block::StepKind;
        struct BlockTiming
        {
            SemanticExecutor& owner;
            ExecutionProfileSpan span;
            source::SourceLocation location;
            std::uint64_t instructions;
            std::size_t commands, replays, conflicts, matches{};

            BlockTiming(SemanticExecutor& executor, source::SourceLocation origin, std::size_t depth)
                : owner(executor), span("effect_phase", depth), location(origin),
                  instructions(owner.query_.budget.Consumed()),
                  commands(owner.staging_->CommandCount()), replays(owner.profileReplays_), conflicts(owner.profileConflicts_) {}

            ~BlockTiming()
            {
                span.PhaseResult(location, owner.query_.budget.Consumed() - instructions,
                    matches, owner.staging_->CommandCount() - commands, owner.profileReplays_ - replays,
                    owner.profileConflicts_ - conflicts);
            }
        };
        struct WorkFrame
        {
            enum class Phase : std::uint8_t { Enter, NextIteration, Steps } phase = Phase::Enter;
            const Block* block = nullptr;
            std::vector<ScopeValue> values;
            std::size_t nextIteration = 0;
            std::size_t nextStep = 0;
            // Stable allocation is required: profile parent tracks this object's address.
            std::unique_ptr<SemanticProfileSpan> measured;
            // Stable allocation: templateParameters_ points into saved->parameters.
            std::unique_ptr<TemplateExecutionFrame> saved;
            std::unique_ptr<BlockTiming> timing;

            explicit WorkFrame(const Block& target, const ScopeValue* bound = nullptr)
                : block(&target)
            {
                if (bound)
                {
                    phase = Phase::NextIteration;
                    values.push_back(*bound);
                }
            }
        };

        std::vector<std::unique_ptr<WorkFrame>> work;
        work.push_back(std::make_unique<WorkFrame>(root, initial));
        BytecodeTransactionOutcome result;
        const auto append = [&](BytecodeTransactionOutcome next) {
            if (!next)
            {
                result = std::move(next);
                return false;
            }
            result.commands.insert(result.commands.end(),
                std::make_move_iterator(next.commands.begin()),
                std::make_move_iterator(next.commands.end()));
            return true;
        };
        const auto unwind = [&](bool failed) {
            while (!work.empty())
            {
                WorkFrame& frame = *work.back();
                // The old ExecuteBlock profile span ended before its template guard.
                frame.measured.reset();
                if (frame.saved)
                {
                    if (failed) AppendTemplateFailure(result, *frame.saved);
                    RestoreTemplateFrame(*frame.saved);
                    if (!failed) currentSpan_ = frame.saved->callSpan;
                }
                work.pop_back();
            }
        };
        const auto fail = [&](BytecodeTransactionOutcome failure) {
            result = std::move(failure);
            unwind(true);
            return std::move(result);
        };
        struct ExceptionUnwind
        {
            std::vector<std::unique_ptr<WorkFrame>>& work;
            decltype(unwind)& cleanup;
            ~ExceptionUnwind() noexcept
            {
                // Restore template Frames even if an allocation throws.
                if (!work.empty()) cleanup(false);
            }
        } exceptionUnwind{work, unwind};

        while (!work.empty())
        {
            WorkFrame& frame = *work.back();
            const Block& block = *frame.block;
            if (frame.phase == WorkFrame::Phase::Enter)
            {
                if (executionProfileSink && invocation_ && staging_ && !initial && !parallelDepth_ && work.size() <= 4)
                    frame.timing = std::make_unique<BlockTiming>(*this, block.sourceSpan.begin, work.size());
                if (semanticProfileSession)
                    frame.measured = std::make_unique<SemanticProfileSpan>(
                        SemanticProfileStage::Block, block.sourceSpan);
                currentSpan_ = block.sourceSpan;
                if (invocation_ == nullptr && !staging_)
                    co_return fail(ExecutionFailure("Semantic Effect blocks need an Algorithm invocation, and this context is a Query"));
                if (block.effects.size() == 1
                    && block.effects.front().kind == kernel::AlgorithmSemanticEffectKind::CompatibilityInstruction
                    && block.blocks.empty() && !block.templateCall)
                {
                    if (staging_) co_return fail(ExecutionFailure("legacy bytecode requires an Algorithm invocation"));
                    if (!ConsumeWork()) co_return fail(ExecutionFailure("Semantic compatibility Effect exceeded the instruction budget"));
                    if (!block.effects.front().compiledOperation)
                        co_return fail(ExecutionFailure("Semantic compatibility Effect has no compiled operation"));
                    const auto& instruction = *block.effects.front().compiledOperation;
                    BytecodeTransactionOutcome next;
                    if (EvaluateBytecodeConditions(instruction, *invocation_, selfValues_))
                        next = EmitBytecodeTransaction(instruction, *invocation_,
                            invocation_->instance, selfValues_, lifecycle_);
                    if (!append(std::move(next))) co_return fail(std::move(result));
                    frame.measured.reset();
                    if (frame.saved)
                    {
                        RestoreTemplateFrame(*frame.saved);
                        currentSpan_ = frame.saved->callSpan;
                    }
                    work.pop_back();
                    continue;
                }
                ScopeResult scope = co_await EvaluateScopeAsync(block.scope);
                if (frame.measured) frame.measured->Observe(scope.values.size());
                if (frame.timing) frame.timing->matches = scope.values.size();
                if (scope.status == SemanticStatus::Fault)
                    co_return fail(ExecutionFailure(scope.message));
                if (scope.values.size() < block.minimumMatches
                    || (block.maximumMatches && scope.values.size() > *block.maximumMatches))
                    co_return fail(ExecutionFailure("Effect Scope does not satisfy its declared match count"));
                if (scope.status == SemanticStatus::Missing || scope.status == SemanticStatus::Empty)
                {
                    if (staging_ && scope.status == SemanticStatus::Missing)
                        co_return fail(ExecutionFailure("contextual Effect target is missing"));
                    frame.measured.reset();
                    if (frame.saved)
                    {
                        RestoreTemplateFrame(*frame.saved);
                        currentSpan_ = frame.saved->callSpan;
                    }
                    work.pop_back();
                    continue;
                }
                if (!block.scope.contextSlot || block.scope.contextSlot.value >= frames_.size())
                    co_return fail(ExecutionFailure("Effect Scope context slot is outside the program frame"));
                if (ShouldRunIterationsInParallel(scope.values.size()) && BlockHistory().ShouldTry(&block))
                {
                    if (!append(ExecuteParallelIterations(block, scope.values)))
                        co_return fail(std::move(result));
                    frame.measured.reset();
                    if (frame.saved)
                    {
                        RestoreTemplateFrame(*frame.saved);
                        currentSpan_ = frame.saved->callSpan;
                    }
                    work.pop_back();
                    continue;
                }
                frame.values = std::move(scope.values);
                frame.phase = WorkFrame::Phase::NextIteration;
                continue;
            }
            if (frame.phase == WorkFrame::Phase::NextIteration)
            {
                if (frame.nextIteration == frame.values.size())
                {
                    frame.measured.reset();
                    if (frame.saved)
                    {
                        RestoreTemplateFrame(*frame.saved);
                        currentSpan_ = frame.saved->callSpan;
                    }
                    work.pop_back();
                    continue;
                }
                frames_[block.scope.contextSlot.value] = frame.values[frame.nextIteration++];
                currentSpan_ = block.sourceSpan;
                if (block.trigger)
                {
                    PredicateResult trigger = co_await EvaluatePredicateAsync(*block.trigger);
                    if (trigger.outcome == AlgorithmSemanticPredicateOutcome::Fault)
                        co_return fail(ExecutionFailure(trigger.message));
                    if (trigger.outcome != AlgorithmSemanticPredicateOutcome::Match)
                    {
                        if (block.requireTrigger)
                            co_return fail(ExecutionFailure("Effect required Trigger is not satisfied"));
                        if (staging_ && trigger.outcome != AlgorithmSemanticPredicateOutcome::NoMatch)
                            co_return fail(ExecutionFailure("contextual Effect trigger is indeterminate"));
                        continue;
                    }
                }
                if (block.templateCall)
                {
                    // All allocations must happen before switching the
                    // template context: a throw must not strand caller Frames.
                    work.reserve(work.size() + 1);
                    auto saved = std::make_unique<TemplateExecutionFrame>();
                    auto child = std::make_unique<WorkFrame>(block.templateCall->program->body);
                    BytecodeTransactionOutcome failure;
                    if (!PrepareTemplateFrame(*block.templateCall, block.sourceSpan, *saved, failure))
                        co_return fail(std::move(failure));
                    child->saved = std::move(saved);
                    work.push_back(std::move(child));
                    continue;
                }
                if (block.selectionStream || !block.weights.empty())
                {
                    std::size_t branch = 0;
                    BytecodeTransactionOutcome advance;
                    if (!SelectWeightedBranch(block, branch, advance))
                        co_return fail(std::move(advance));
                    if (!append(std::move(advance))) co_return fail(std::move(result));
                    work.push_back(std::make_unique<WorkFrame>(block.blocks[branch]));
                    continue;
                }
                frame.nextStep = 0;
                frame.phase = WorkFrame::Phase::Steps;
                continue;
            }
            Step step;
            if (!block.sequence.empty())
            {
                if (frame.nextStep == block.sequence.size())
                {
                    frame.phase = WorkFrame::Phase::NextIteration;
                    continue;
                }
                step = block.sequence[frame.nextStep++];
            }
            else if (frame.nextStep < block.effects.size())
            {
                step = {StepKind::Effect, frame.nextStep++};
            }
            else if (frame.nextStep < block.effects.size() + block.blocks.size())
            {
                step = {StepKind::Block, frame.nextStep++ - block.effects.size()};
            }
            else
            {
                frame.phase = WorkFrame::Phase::NextIteration;
                continue;
            }
            if (effectPhase != ContextEffectPhase::All && &block == &root)
            {
                const auto* invocation = step.kind == StepKind::Block ? block.blocks[step.index].templateCall.get() : nullptr;
                const bool common = invocation && invocation->definition && invocation->definition->contextProgramBody;
                if (common != (effectPhase == ContextEffectPhase::Admission)) continue;
            }
            if (step.kind == StepKind::Effect)
            {
                if (!append(co_await ExecuteEffectAsync(block.effects[step.index])))
                    co_return fail(std::move(result));
            }
            else
            {
                work.push_back(std::make_unique<WorkFrame>(block.blocks[step.index]));
            }
        }
        co_return result;
    }

    BytecodeTransactionOutcome ExecuteBlocksIterative(const kernel::AlgorithmSemanticEffectBlock& root,
        const ScopeValue* initial)
    {
        return SyncSemanticTask(ExecuteBlocksIterativeAsync(root, initial));
    }

    // Below this many iterations the private copies cost more than they save.
    static constexpr std::size_t kMinimumParallelIterations = 8;

    bool ShouldRunIterationsInParallel(std::size_t count) const noexcept
    {
        return staging_ != nullptr && workers_ != nullptr && workers_->Threads() > 1
            && parallelDepth_ == 0 && !speculative_ && count >= kMinimumParallelIterations
            && frameCheckpoint_ == nullptr && !budgetExceeded_
            && !kernel::WorkerPool::InsideTask();
    }

    // Iterations evaluated on worker threads in chunks of consecutive ones,
    // each chunk on a private copy of the staged world, while this thread
    // takes the chunks in order as they become ready. A chunk's result is
    // used only if nothing it observed has been written by a chunk taken
    // after its copy was made, and its work can be replayed as it ran. A
    // stale chunk runs again in place. Repeated conflicts stop speculation
    // for the remaining iterations. Commands, budget, faults and every later read are
    // therefore those of serial execution whatever the thread count -- the
    // threads only decide how much is computed twice.
    BytecodeTransactionOutcome ExecuteParallelIterations(
        const kernel::AlgorithmSemanticEffectBlock& block,
        const std::vector<ScopeValue>& values
    )
    {
        // A serial retry of one parallel chunk can itself encounter a nested
        // parallel-capable block. Keep those nested blocks serial so parallel
        // scheduling cannot recursively re-enter this C++ function. The outer
        // speculation/replay algorithm and all result semantics are retained.
        struct ParallelNestingGuard
        {
            std::size_t& depth;
            const kernel::WorkerPool*& nestedWorkers;
            const kernel::WorkerPool* pool;
            ParallelNestingGuard(std::size_t& value, const kernel::WorkerPool*& workers) noexcept
                : depth(value), nestedWorkers(workers), pool(std::exchange(workers, nullptr)) { ++depth; }
            ~ParallelNestingGuard() { nestedWorkers = pool; --depth; }
        } parallelGuard(parallelDepth_, workers_);
        // A state speculation starts from, taken here between chunks.
        // Immutable once published, and released only on this thread, so a
        // worker never drops the last reference to world state the staging
        // still shares and could then change in place.
        struct Source
        {
            std::size_t taken = 0;
            StagedSemanticWorld::ForkState state;
            AlgorithmExecutionBudget budget;
            std::vector<MechanismValue> selfValues;
            kernel::MechanismLifecycleState lifecycle;
        };
        // One evaluation of a chunk on a copy: made on a worker, judged and
        // released here.
        struct Speculation
        {
            std::shared_ptr<const Source> from;
            std::unique_ptr<StagedSemanticWorld> staging;
            // What it read, sorted and without repeats.
            std::vector<std::uint64_t> reads;
            bool readsEverything = false;
            // What it wrote whose order between chunks matters.
            std::vector<std::uint64_t> orderedWrites;
            bool writesEverything = false;
            bool usable = false;
            // The iteration that failed, if one did.
            std::optional<BytecodeTransactionOutcome> failure;
            // Given up part way: a chunk taken meanwhile wrote what it read.
            bool abandoned = false;
            std::uint64_t work = 0;
            kernel::AlgorithmSourceSpan currentSpan;
            kernel::AlgorithmSourceSpan predicateSpan;
        };
        struct Slot
        {
            std::size_t first = 0;
            std::size_t last = 0;
            // The rest is guarded by `mutex`.
            std::unique_ptr<Speculation> done;
            bool queued = false;
            bool running = false;
            // Set once the running evaluation's result is no longer wanted.
            std::atomic<bool> cancel{false};
        };
        struct WriteLogGuard
        {
            StagedSemanticWorld& staging;
            ~WriteLogGuard() { staging.LogWrites(nullptr); }
        };
        using Clock = std::chrono::steady_clock;
        using Micros = std::chrono::duration<double, std::micro>;
        const auto runPlain = [&](std::size_t first, std::size_t end) -> BytecodeTransactionOutcome {
            for (; first < end; ++first)
                if (auto result = RunIteration(block, values[first]); !result) return result;
            return {};
        };
        const std::size_t prefix = std::min(kMinimumParallelIterations, values.size() / 4);
        const std::size_t warm = prefix / 2;
        if (auto result = runPlain(0, warm); !result) return result;
        std::optional<ExecutionProfileSpan> sample;
        if (executionProfileSink) sample.emplace("parallel_serial_sample", prefix - warm);
        const auto sampleStarted = Clock::now();
        if (auto result = runPlain(warm, prefix); !result) return result;
        const double serialMicrosPerItem = Micros(Clock::now() - sampleStarted).count() / (prefix - warm);
        sample.reset();
        const std::size_t remaining = values.size() - prefix;
        const std::size_t threads = parallelGuard.pool->Threads();
        std::size_t window = std::min<std::size_t>(4, threads);
        constexpr std::size_t trialGrain = kMinimumParallelIterations / 2;
        const std::size_t trialItems = std::min(remaining, window * trialGrain);
        if (!ParallelBlockHistory::WorthStarting(serialMicrosPerItem, remaining, trialItems))
        {
            ExecutionProfileSpan skipped("parallel_admission_skip", remaining);
            return runPlain(prefix, values.size());
        }
        std::optional<ExecutionProfileSpan> batchProfile;
        if (executionProfileSink) batchProfile.emplace("parallel_batch", trialItems);
        auto batchStarted = Clock::now();
        const std::size_t chunkSize = std::max({trialGrain, remaining / threads / 8,
            static_cast<std::size_t>(std::ceil(ParallelBlockHistory::MinimumTrialMicros / serialMicrosPerItem))});
        const std::size_t trialChunks = 1 + (trialItems - 1) / trialGrain;
        const std::size_t bulkItems = remaining - trialItems;
        const std::size_t chunkCount = trialChunks + (bulkItems ? 1 + (bulkItems - 1) / chunkSize : 0);
        std::size_t admitted = 0;
        std::unique_ptr<Slot[]> slots(new Slot[chunkCount]);
        std::size_t cursor = prefix;
        for (std::size_t index = 0; index < chunkCount; ++index)
        {
            slots[index].first = cursor;
            cursor += std::min(values.size() - cursor, index < trialChunks ? trialGrain : chunkSize);
            slots[index].last = cursor;
        }
        const ForkFrame frame = CaptureForkFrame();

        // Shared with the workers.
        std::mutex mutex;
        std::condition_variable workReady;
        std::condition_variable resultReady;
        std::set<std::size_t> queue;
        std::shared_ptr<const Source> source;
        bool stop = false;
        // What each chunk taken so far wrote, in order, for evaluations
        // under way to notice that they have gone stale. `committed` counts
        // the entries, published after they are appended.
        std::vector<std::vector<std::uint64_t>> commitLog;
        std::vector<bool> commitEverything;
        std::atomic<std::size_t> committed{0};

        // This thread's own.
        std::size_t next = 0;
        std::size_t taken = 0;
        std::size_t serialChunks = 0;
        std::size_t publishedAt = std::numeric_limits<std::size_t>::max();
        std::size_t replayedChunks = 0;
        std::size_t conflictChunks = 0;
        std::size_t lastWriteAt = 0;
        bool conflictBackoff = false;
        bool throughputBackoff = false;
        // For every key written so far, how many chunks had been taken once
        // its last writer was. An Everything write is a write of all.
        std::unordered_map<std::uint64_t, std::size_t> lastWriter;
        std::size_t everythingAt = 0;
        const auto record = [&](const std::vector<kernel::WorldAccess>& writes) {
            ++taken;
            if (!writes.empty()) lastWriteAt = taken;
            bool everything = false;
            std::vector<std::uint64_t> digests;
            digests.reserve(writes.size());
            std::unordered_set<std::uint64_t> columns;
            for (const auto& access : writes)
            {
                if (access.kind == kernel::WorldAccessKind::Everything)
                {
                    everythingAt = taken;
                    everything = true;
                }
                else
                {
                    digests.push_back(kernel::DigestWorldAccess(access));
                    lastWriter[digests.back()] = taken;
                    if (access.kind == kernel::WorldAccessKind::ComponentField)
                    {
                        const auto column = kernel::DigestWorldAccess(kernel::WorldAccessKind::ComponentColumn, access.b, 0, access.c);
                        if (columns.insert(column).second)
                        {
                            digests.push_back(column);
                            lastWriter[column] = taken;
                        }
                    }
                }
            }
            std::lock_guard<std::mutex> lock(mutex);
            commitLog.push_back(std::move(digests));
            commitEverything.push_back(everything);
            committed.store(commitLog.size(), std::memory_order_release);
        };
        const auto writtenSince = [&](std::uint64_t digest, std::size_t snapshot) {
            const auto found = lastWriter.find(digest);
            return found != lastWriter.end() && found->second > snapshot;
        };
        // Still what serial execution computes, given what has been taken
        // since its copy was made. Component field writes need no check:
        // replay applies them in order.
        const auto stale = [&](const Speculation& result) {
            const std::size_t snapshot = result.from->taken;
            if (result.abandoned || everythingAt > snapshot) return true;
            if (taken == snapshot) return false;
            if (result.readsEverything) return true;
            if (lastWriteAt <= snapshot) return false;
            for (const auto digest : result.reads)
                if (writtenSince(digest, snapshot)) return true;
            for (const auto digest : result.orderedWrites)
                if (writtenSince(digest, snapshot)) return true;
            return false;
        };
        // A chunk on a copy of its source. Runs on a worker, and touches
        // nothing of this executor: what it needs is in `frame` and the source.
        const auto speculate = [&](const Slot& slot, Speculation& result) {
            try
            {
                const Source& from = *result.from;
                result.staging = std::make_unique<StagedSemanticWorld>(from.state);
                std::vector<kernel::WorldAccess> writes;
                kernel::WorldReadLog reads;
                {
                    result.staging->LogWrites(&writes);
                    const WriteLogGuard guard{*result.staging};
                    AlgorithmExecutionBudget budget = from.budget;
                    const std::uint64_t before = budget.Consumed();
                    std::vector<MechanismValue> selfValues = from.selfValues;
                    kernel::MechanismLifecycleState lifecycle = from.lifecycle;
                    SemanticExecutor speculative(frame, *result.staging, budget, selfValues, lifecycle, slot.cancel);
                    // Whether a chunk taken since the source was made wrote
                    // something this evaluation has read, or something it
                    // wrote whose order matters: then its result cannot be
                    // used and it stops early. Nothing is kept while no chunk
                    // has been taken since the source; after that each read
                    // and each such write is matched once, whichever comes
                    // second. Only time depends on this -- what is accepted
                    // is decided in full when the chunk's turn comes.
                    std::size_t seenCommits = from.taken;
                    std::size_t checkedReads = 0;
                    std::unordered_set<std::uint64_t> readSoFar;
                    std::unordered_set<std::uint64_t> overwritten;
                    const auto ordered = [](kernel::WorldAccessKind kind) {
                        return kind == kernel::WorldAccessKind::RelationRecord
                            || kind == kernel::WorldAccessKind::Mechanism
                            || kind == kernel::WorldAccessKind::RngStream;
                    };
                    const std::function<bool()> check = [&]() -> bool {
                        const std::size_t now = committed.load(std::memory_order_acquire);
                        if (now == seenCommits && overwritten.empty()) return false;
                        if (now != seenCommits)
                        {
                            std::lock_guard<std::mutex> lock(mutex);
                            for (; seenCommits < now; ++seenCommits)
                            {
                                if (commitEverything[seenCommits]) return result.abandoned = true;
                                for (const auto digest : commitLog[seenCommits])
                                {
                                    if (readSoFar.count(digest) != 0) return result.abandoned = true;
                                    overwritten.insert(digest);
                                }
                            }
                            for (const auto& access : writes)
                                if (ordered(access.kind) && overwritten.count(kernel::DigestWorldAccess(access)) != 0)
                                    return result.abandoned = true;
                        }
                        for (; checkedReads < reads.reads.size(); ++checkedReads)
                        {
                            const auto digest = reads.reads[checkedReads];
                            if (overwritten.count(digest) != 0) return result.abandoned = true;
                            readSoFar.insert(digest);
                        }
                        return false;
                    };
                    speculative.staleCheck_ = &check;
                    {
                        const kernel::WorldReadScope observe(&reads);
                        for (std::size_t index = slot.first; index < slot.last; ++index)
                        {
                            BytecodeTransactionOutcome outcome = speculative.RunIteration(block, values[index]);
                            if (!outcome)
                            {
                                result.failure = std::move(outcome);
                                break;
                            }
                        }
                    }
                    result.work = budget.Consumed() - before;
                    result.currentSpan = speculative.currentSpan_;
                    result.predicateSpan = speculative.predicateSpan_;
                    result.usable = !speculative.selfTouched_ && !speculative.budgetExceeded_
                        && !reads.overflowed;
                }
                if (result.abandoned || slot.cancel.load(std::memory_order_relaxed)) return;
                result.readsEverything = reads.everything;
                std::sort(reads.reads.begin(), reads.reads.end());
                reads.reads.erase(std::unique(reads.reads.begin(), reads.reads.end()), reads.reads.end());
                result.reads = std::move(reads.reads);
                for (const auto& access : writes)
                {
                    switch (access.kind)
                    {
                    case kernel::WorldAccessKind::Everything:
                        result.writesEverything = true;
                        break;
                    case kernel::WorldAccessKind::RelationRecord:
                    case kernel::WorldAccessKind::Mechanism:
                    case kernel::WorldAccessKind::RngStream:
                        result.orderedWrites.push_back(kernel::DigestWorldAccess(access));
                        break;
                    default:
                        break;
                    }
                }
                std::sort(result.orderedWrites.begin(), result.orderedWrites.end());
                result.orderedWrites.erase(std::unique(result.orderedWrites.begin(), result.orderedWrites.end()),
                    result.orderedWrites.end());
            }
            catch (...)
            {
                result.usable = false;
            }
        };
        // A worker: evaluates queued chunks, lowest first, from the newest
        // source, until told to stop. Every result goes back to this thread.
        const auto helper = [&](std::size_t) {
            for (;;)
            {
                std::unique_ptr<Speculation> result;
                Slot* slot = nullptr;
                std::size_t index = 0;
                {
                    std::unique_lock<std::mutex> lock(mutex);
                    workReady.wait(lock, [&] { return stop || !queue.empty(); });
                    if (stop) return;
                    index = *queue.begin();
                    queue.erase(queue.begin());
                    slot = &slots[index];
                    slot->queued = false;
                    slot->running = true;
                    slot->cancel.store(false, std::memory_order_relaxed);
                    try
                    {
                        result = std::make_unique<Speculation>();
                        result->from = source;
                    }
                    catch (const std::bad_alloc&) {}
                }
                if (result) speculate(*slot, *result);
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    slot->running = false;
                    slot->done = std::move(result);
                }
                resultReady.notify_one();
            }
        };
        // The staging as it is now, for the evaluations that start from here
        // on. False when its pending writes would be rejected: then nothing
        // more is speculated, and the rejection surfaces where serial
        // execution meets it.
        const auto publish = [&]() -> bool {
            if (publishedAt == taken) return true;
            {
                ExecutionProfileSpan flush("parallel_flush_pending");
                if (!staging_->TryFlushPending()) return false;
            }
            ExecutionProfileSpan fork("parallel_fork_source");
            auto state = staging_->Fork();
            if (!state) return false;
            auto fresh = std::make_shared<const Source>(
                Source{taken, std::move(*state), query_.budget, selfValues_, lifecycle_});
            std::shared_ptr<const Source> previous;
            {
                std::lock_guard<std::mutex> lock(mutex);
                previous = std::exchange(source, std::move(fresh));
            }
            publishedAt = taken;
            return true;
        };
        const auto runInPlace = [&]() -> std::optional<BytecodeTransactionOutcome> {
            std::vector<kernel::WorldAccess> writes;
            {
                staging_->LogWrites(&writes, true);
                const WriteLogGuard guard{*staging_};
                for (std::size_t index = slots[next].first; index < slots[next].last; ++index)
                {
                    BytecodeTransactionOutcome serial = RunIteration(block, values[index]);
                    if (!serial) return serial;
                }
                staging_->DropUnchanged(writes);
            }
            record(writes);
            return std::nullopt;
        };
        // Takes chunk `next`: its evaluation if one is ready and still holds,
        // after waiting for one under way; otherwise it runs in place.
        const auto commitNext = [&]() -> std::optional<BytecodeTransactionOutcome> {
            std::unique_ptr<Speculation> result;
            {
                std::unique_lock<std::mutex> lock(mutex);
                Slot& slot = slots[next];
                resultReady.wait(lock, [&] { return !slot.queued && !slot.running; });
                result = std::move(slot.done);
            }
            if (result)
            {
                const bool outdated = stale(*result);
                if (outdated && lastWriteAt > result->from->taken)
                {
                    ++conflictChunks;
                    conflictBackoff = true;
                    return std::nullopt;
                }
                if (!outdated && result->usable && !result->writesEverything)
                {
                    // The chunk ran with the budget its source had; serial
                    // execution would have had what is left now.
                    auto available = query_.budget;
                    if (result->work <= std::numeric_limits<std::uint32_t>::max()
                        && available.Consume(static_cast<std::uint32_t>(result->work)))
                    {
                        if (result->failure)
                        {
                            if (!ConsumeWork(result->work))
                                return ExecutionFailure("parallel Effect iteration exceeded the instruction budget");
                            currentSpan_ = result->currentSpan;
                            predicateSpan_ = result->predicateSpan;
                            return std::move(*result->failure);
                        }
                        // A replay that only writes Component fields cannot be
                        // rejected. Anything else can be undone if, against
                        // every expectation, it is.
                        std::optional<StagedSemanticWorld::Checkpoint> saved;
                        if (!result->staging->JournalOnlyFields()) saved.emplace(staging_->Save());
                        // The writes as replayed here, against the state serial
                        // execution would have had, so fields left unchanged
                        // drop out.
                        std::vector<kernel::WorldAccess> writes;
                        bool replayed = false;
                        {
                            staging_->LogWrites(&writes, true);
                            const WriteLogGuard guard{*staging_};
                            replayed = static_cast<bool>(staging_->Replay(*result->staging));
                            if (replayed) staging_->DropUnchanged(writes);
                        }
                        if (replayed)
                        {
                            if (!ConsumeWork(result->work))
                                return ExecutionFailure("parallel Effect iteration exceeded the instruction budget");
                            currentSpan_ = result->currentSpan;
                            predicateSpan_ = result->predicateSpan;
                            result.reset();
                            ++replayedChunks;
                            record(writes);
                            return std::nullopt;
                        }
                        if (!saved)
                            return ExecutionFailure("parallel Effect iteration was rejected when replayed in order");
                        staging_->Restore(std::move(*saved));
                    }
                }
            }
            result.reset();
            ++serialChunks;
            return runInPlace();
        };
        std::optional<BytecodeTransactionOutcome> failed;
        parallelGuard.pool->RunAlongside(helper, [&] {
            // However this ends, the workers stop: queued chunks are left
            // and running evaluations are told to give up.
            struct StopHelpers
            {
                std::mutex& mutex;
                std::condition_variable& workReady;
                bool& stop;
                Slot* slots;
                std::size_t count;
                ~StopHelpers()
                {
                    {
                        std::lock_guard<std::mutex> lock(mutex);
                        stop = true;
                        for (std::size_t index = 0; index < count; ++index)
                            if (slots[index].running) slots[index].cancel.store(true, std::memory_order_relaxed);
                    }
                    workReady.notify_all();
                }
            };
            {
                const StopHelpers stopHelpers{mutex, workReady, stop, slots.get(), chunkCount};
                while (next < chunkCount && !conflictBackoff && !throughputBackoff)
                {
                    const std::size_t first = next;
                    const std::size_t priorReplays = replayedChunks;
                    admitted = first + std::min(window, chunkCount - first);
                    const std::size_t items = slots[admitted - 1].last - slots[first].first;
                    if (first != 0)
                    {
                        if (executionProfileSink) batchProfile.emplace("parallel_batch", items);
                        batchStarted = Clock::now();
                    }
                    if (!publish()) { batchProfile.reset(); break; }
                    {
                        std::lock_guard<std::mutex> lock(mutex);
                        for (std::size_t index = first + 1; index < admitted; ++index)
                        {
                            slots[index].queued = true;
                            queue.insert(index);
                        }
                    }
                    workReady.notify_all();
                    for (; next < admitted && !conflictBackoff; next = taken)
                    {
                        if (auto failure = next == first ? runInPlace() : commitNext())
                        {
                            failed = std::move(failure);
                            batchProfile.reset();
                            return;
                        }
                    }
                    const double batchMicros = Micros(Clock::now() - batchStarted).count();
                    batchProfile.reset();
                    if (!conflictBackoff)
                        throughputBackoff = !ParallelBlockHistory::WorthContinuing(serialMicrosPerItem, items, batchMicros);
                    if (replayedChunks - priorReplays == admitted - first - 1)
                        window += std::min(window, threads - window);
                }
            }
            if (taken == chunkCount) return;
            {
                std::unique_lock<std::mutex> lock(mutex);
                resultReady.wait(lock, [&] {
                    for (std::size_t index = taken; index < admitted; ++index)
                        if (slots[index].running) return false;
                    return true;
                });
            }
            const std::size_t first = slots[taken].first;
            slots.reset();
            source.reset();
            std::optional<ExecutionProfileSpan> backoff;
            if (executionProfileSink && (conflictBackoff || throughputBackoff))
                backoff.emplace(conflictBackoff ? "parallel_conflict_backoff" : "parallel_throughput_backoff",
                    values.size() - first);
            if (auto result = runPlain(first, values.size()); !result) failed = std::move(result);
        });
        if (!failed)
            BlockHistory().Record(&block, taken < chunkCount || throughputBackoff || serialChunks > chunkCount / 4);
        profileReplays_ += replayedChunks;
        profileConflicts_ += conflictChunks;
        if (executionProfileSink && conflictChunks)
            ExecutionProfileSpan{"parallel_chunks_conflicted", conflictChunks};
        if (executionProfileSink && replayedChunks)
            ExecutionProfileSpan{"parallel_chunks_replayed", replayedChunks};
        // Whatever the workers left is released here, on this thread, now
        // that none of them runs.
        return failed ? std::move(*failed) : BytecodeTransactionOutcome{};
    }

    const kernel::AlgorithmSemanticProgram& program_;
    // What Scope, Expression and Predicate read. Always present.
    SemanticQueryContext query_;
    const AlgorithmInvocationContext* invocation_ = nullptr;
    std::size_t profileReplays_ = 0, profileConflicts_ = 0;
    std::vector<MechanismValue>& selfValues_;
    kernel::MechanismLifecycleState& lifecycle_;
    Frames frames_;
    const std::vector<MechanismValue>* templateParameters_ = nullptr;
    std::vector<const kernel::AlgorithmSemanticEffectTemplate*> activeTemplates_;
    FrameCheckpoint* frameCheckpoint_ = nullptr;
    // Inside a template: how many caller contexts a full capture would have
    // made visible to it. Zero in a program's own frames.
    std::size_t legacyVisible_ = 0;
    std::size_t expressionDepth_ = 0;
    std::size_t contextConditionDepth_ = 0;
    std::size_t contextInvocationDepth_ = 0;
    std::map<ScopeCacheKey, CachedFieldScope> fieldScopes_;
    std::size_t fieldScopeItems_ = 0;
    std::map<std::pair<std::uint32_t, std::uint64_t>, IdentityCandidates> identityCandidates_;
    StagedSemanticWorld* staging_ = nullptr;
    std::map<kernel::RngStreamId, kernel::DeterministicRngStream> rngChanges_;
    bool budgetExceeded_ = false;
    // The span of the authored construct currently executing.
    //
    // Updated on entry to a statement, a block and an effect -- the three
    // places that correspond to something a person wrote -- and read by
    // ExecutionFailure. Expression and predicate faults therefore name the
    // effect that contains them rather than the sub-expression, which is the
    // granularity the Semantic IR actually preserves through lowering.
    //
    // Carried as state rather than passed down because ExecutionFailure is
    // reached from roughly twenty call sites, several of them inside
    // evaluators that have no reason to know about provenance; threading a
    // span through all of them would mean each new fault path has to
    // remember, and the one that forgets reports no location at all.
    kernel::AlgorithmSourceSpan currentSpan_;
    kernel::AlgorithmSourceSpan predicateSpan_;
    // Threads Effect Block iterations may run on; null runs them in place.
    const kernel::WorkerPool* workers_ = nullptr;
    std::size_t parallelDepth_ = 0;
    // This executor runs one speculative iteration: nothing below it fans
    // out again, and touching the invoking instance makes the result unusable.
    bool speculative_ = false;
    bool selfTouched_ = false;
    // Speculative only: set once the result is no longer wanted.
    const std::atomic<bool>* cancel_ = nullptr;
    // Speculative only: true once something read has been overwritten by a
    // chunk taken since, so the result can no longer be used. Asked now and
    // then rather than at every instruction.
    const std::function<bool()>* staleCheck_ = nullptr;
    std::uint32_t staleTick_ = 0;
};

}

BytecodeTransactionOutcome ExecuteSemanticAlgorithmStage(
    const kernel::AlgorithmSemanticProgram& program,
    kernel::AlgorithmEntryPoint entryPoint,
    const AlgorithmInvocationContext& context,
    std::vector<kernel::MechanismValue>& selfValues,
    kernel::MechanismLifecycleState& lifecycle
)
{
    if (program.readOwnWrites)
    {
        StagedSemanticWorld staging(context);
        return staging.Complete(SemanticExecutor(program, context, selfValues, lifecycle, &staging).Execute(entryPoint));
    }
    return SemanticExecutor(
        program,
        context,
        selfValues,
        lifecycle
    ).Execute(entryPoint);
}

BytecodeTransactionOutcome ExecuteSemanticEffectBlock(
    const kernel::AlgorithmSemanticEffectBlock& block,
    std::uint32_t contextSlotCount,
    const AlgorithmInvocationContext& context,
    std::vector<kernel::MechanismValue>& selfValues,
    kernel::MechanismLifecycleState& lifecycle
)
{
    kernel::AlgorithmSemanticProgram program;
    program.resolved = true;
    program.contextSlotCount = contextSlotCount;
    return SemanticExecutor(
        program,
        context,
        selfValues,
        lifecycle
    ).Execute(block);
}

SemanticScopeResult EvaluateSemanticScope(
    const kernel::AlgorithmSemanticScope& scope,
    std::uint32_t contextSlotCount,
    const SemanticQueryContext& context
)
{
    kernel::AlgorithmSemanticProgram program;
    program.resolved = true;
    program.contextSlotCount = contextSlotCount;
    std::vector<kernel::MechanismValue> selfValues;
    kernel::MechanismLifecycleState lifecycle =
        kernel::MechanismLifecycleState::Active;
    return SemanticExecutor(
        program,
        context,
        selfValues,
        lifecycle
    ).EvaluateScopeStandalone(scope);
}

SemanticPredicateResult EvaluateSemanticPredicate(
    const kernel::AlgorithmSemanticQueryPredicate& predicate,
    const SemanticQueryContext& context,
    bool admitted
)
{
    kernel::AlgorithmSemanticProgram program;
    program.resolved = predicate.resolved;
    program.contextSlotCount = predicate.contextSlotCount;
    std::vector<kernel::MechanismValue> selfValues;
    kernel::MechanismLifecycleState lifecycle =
        kernel::MechanismLifecycleState::Active;
    return SemanticExecutor(program, context, selfValues, lifecycle)
        .EvaluatePredicateStandalone(predicate, admitted);
}

BytecodeTransactionOutcome LowerSemanticContextEffects(
    const kernel::AlgorithmSemanticContextEffects& effects,
    const SemanticEffectContext& context
)
{
    if (!effects.resolved || !context.catalog.IsFrozen()
        || context.tick < context.world.Tick())
    {
        auto rejected = Reject("contextual Effect requires resolved IR, a frozen Catalog and a non-regressing tick");
        rejected.sourceSpan = effects.block.sourceSpan;
        return rejected;
    }
    StagedSemanticWorld staging(context);
    SemanticQueryContext query{
        staging.Query(), staging.Query().Mechanisms(), context.catalog, context.budget
    };
    query.rng = &staging.Rng();
    query.subject = context.subject;
    query.roles = context.roles;
    query.inputs = context.inputs;
    kernel::AlgorithmSemanticProgram program;
    program.resolved = effects.resolved;
    program.contextSlotCount = effects.contextSlotCount;
    std::vector<kernel::MechanismValue> selfValues;
    kernel::MechanismLifecycleState lifecycle = kernel::MechanismLifecycleState::Active;
    SemanticExecutor executor(program, query, selfValues, lifecycle, &staging);
    executor.SetWorkers(context.workers);
    return staging.Complete(executor.LowerContextEffects(effects, context.phase));
}

SemanticPredicateResult EvaluateContextProgramPrecondition(
    kernel::ContextProgramId program,
    const SemanticQueryContext& context
)
{
    const auto* compiled = context.catalog.FindContextProgram(program);
    if (!compiled)
    {
        SemanticPredicateResult result;
        result.message = "context program is not selected in the frozen Catalog";
        return result;
    }
    return EvaluateSemanticPredicate(compiled->Precondition(), context);
}

SemanticPredicateResult EvaluateContextProgramPredicate(
    kernel::ContextProgramId program,
    kernel::ContextPredicateId predicate,
    const SemanticQueryContext& context
)
{
    const auto* compiled = context.catalog.FindContextProgram(program);
    if (!compiled)
    {
        SemanticPredicateResult result;
        result.message = "context program is not selected in the frozen Catalog";
        return result;
    }
    const auto found = compiled->predicates.find(predicate);
    if (found == compiled->predicates.end())
    {
        SemanticPredicateResult result;
        result.message = "predicate is not registered under this context program";
        result.sourceSpan = compiled->sourceSpan;
        return result;
    }
    return EvaluateSemanticPredicate(found->second, context);
}

SemanticExpressionResult EvaluateSemanticExpression(
    const kernel::AlgorithmSemanticQueryExpression& expression,
    const SemanticQueryContext& context)
{
    kernel::AlgorithmSemanticProgram program;
    program.resolved = true;
    program.contextSlotCount = expression.contextSlotCount;
    std::vector<kernel::MechanismValue> selfValues;
    kernel::MechanismLifecycleState lifecycle = kernel::MechanismLifecycleState::Active;
    return SemanticExecutor(program, context, selfValues, lifecycle).EvaluateExpressionStandalone(expression);
}

SemanticProjectionResult EvaluateSemanticScopeProjection(
    const std::vector<kernel::AlgorithmSemanticScope>& scopes,
    const kernel::AlgorithmSemanticQueryExpression& expression,
    const SemanticQueryContext& context)
{
    kernel::AlgorithmSemanticProgram program;
    program.resolved = true;
    program.contextSlotCount = expression.contextSlotCount;
    std::vector<kernel::MechanismValue> selfValues;
    kernel::MechanismLifecycleState lifecycle = kernel::MechanismLifecycleState::Active;
    return SemanticExecutor(program, context, selfValues, lifecycle)
        .EvaluateProjectionStandalone(scopes, expression);
}

SemanticScopeResult EvaluateSemanticScopes(
    const std::vector<kernel::AlgorithmSemanticScope>& scopes,
    std::uint32_t contextSlotCount,
    const SemanticQueryContext& context
)
{
    kernel::AlgorithmSemanticProgram program;
    program.resolved = true;
    program.contextSlotCount = contextSlotCount;
    std::vector<kernel::MechanismValue> selfValues;
    kernel::MechanismLifecycleState lifecycle =
        kernel::MechanismLifecycleState::Active;
    return SemanticExecutor(
        program,
        context,
        selfValues,
        lifecycle
    ).EvaluateScopesStandalone(scopes);
}

}
