#include "semantic_algorithm_executor.hpp"

#include <algorithm>
#include <charconv>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <queue>
#include <set>
#include <string>
#include <tuple>
#include <utility>

#include "algorithm_runtime.hpp"
#include "context_call.hpp"
#include "fixed_point.hpp"
#include "fixed_calendar.hpp"
#include "read_path.hpp"
#include "world_transaction_executor.hpp"
#include "execution_profile.hpp"
#include "shared_mechanism_value.hpp"

namespace dillen::runtime {

namespace {

using kernel::AlgorithmSemanticPredicateOutcome;
using kernel::MechanismValue;
using kernel::MechanismValueKind;
using kernel::SharedMechanismValue;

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
    std::vector<SharedMechanismValue> values;
    std::string message;
};

struct ScopeResult
{
    SemanticStatus status = SemanticStatus::Ok;
    std::vector<ScopeValue> values;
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
    const bool leftNumeric = ToScaled(left, leftScaled, leftKind);
    const bool rightNumeric = ToScaled(right, rightScaled, rightKind);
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

class StagedSemanticWorld
{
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

    const WorldQuerySnapshot& Query() const { return query_; }
    const kernel::DeterministicRngSnapshot& Rng() const { return rng_; }
    std::uint64_t Tick() const { return world_.Tick(); }

    std::pair<std::uint64_t, std::uint64_t> WatchComponentField(
        kernel::ComponentTypeId component, kernel::ComponentFieldSlotId field)
    {
        return {topologyEpoch_, fieldEpochs_.try_emplace({component.value, field.value}, 0).first->second};
    }

    // Advances whenever a staged command could change which Entities exist,
    // their types or the Components they own. Field writes never do.
    std::uint64_t TopologyEpoch() const noexcept { return topologyEpoch_; }

    const SharedMechanismValue* ComponentField(kernel::EntityId owner,
        kernel::ComponentTypeId component, kernel::ComponentFieldSlotId field) const
    {
        const auto found = fields_.find({owner.value, component.value, field.value});
        if (found != fields_.end())
            return &std::get<kernel::ComponentSetFieldCommand>(commands_[found->second].payload).value;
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
    void Publish()
    {
        query_ = *service_.Publish(world_);
        rng_.Publish(world_.RngStreams(), world_.Tick(), world_.Revision());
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
};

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
          staging_(staging)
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

    SemanticScopeResult EvaluateScopesStandalone(
        const std::vector<kernel::AlgorithmSemanticScope>& scopes
    )
    {
        SemanticScopeResult output;
        if (scopes.empty())
        {
            output.status = SemanticScopeStatus::Fault;
            output.message = "Query Scope chain is empty";
            return output;
        }
        const auto evaluate = [this, &scopes](
            const auto& self,
            std::size_t index
        ) -> ScopeResult
        {
            const kernel::AlgorithmSemanticScope& scope = scopes[index];
            if (scope.contextSlot.value >= frames_.size())
            {
                return ScopeFault(
                    "Scope binds a context slot outside the program's frame");
            }
            ScopeResult selected = EvaluateScope(scope);
            if (selected.status != SemanticStatus::Ok
                || index + 1 == scopes.size())
            {
                return selected;
            }
            ScopeResult combined;
            combined.ordered = selected.ordered;
            for (const ScopeValue& value : selected.values)
            {
                frames_[scope.contextSlot.value] = value;
                ScopeResult nested = self(self, index + 1);
                if (nested.status == SemanticStatus::Fault)
                {
                    return nested;
                }
                combined.ordered = combined.ordered || nested.ordered;
                if (!ConsumeWork(nested.values.size()))
                    return ScopeFault("Query Scope chain exceeded the instruction budget");
                combined.values.insert(
                    combined.values.end(),
                    nested.values.begin(),
                    nested.values.end());
            }
            if (std::none_of(combined.values.begin(), combined.values.end(), [](const auto& value) {
                    return value.kind == kernel::AlgorithmSemanticScopeSubjectKind::Value;
                }))
            {
                if (combined.ordered)
                {
                    if (!ConsumeWork(combined.values.size()))
                        return ScopeFault("Ordered Query deduplication exceeded the instruction budget");
                    std::set<std::tuple<kernel::AlgorithmSemanticScopeSubjectKind, std::uint64_t, std::uint64_t>> seen;
                    combined.values.erase(std::remove_if(combined.values.begin(), combined.values.end(),
                        [&seen](const ScopeValue& value) {
                            return !seen.emplace(value.kind, value.type, value.id).second;
                        }), combined.values.end());
                }
                else
                {
                    std::sort(
                        combined.values.begin(),
                        combined.values.end(),
                        [](const ScopeValue& first, const ScopeValue& second)
                        {
                            if (first.kind != second.kind) return first.kind < second.kind;
                            if (first.type != second.type) return first.type < second.type;
                            return first.id < second.id;
                        });
                    combined.values.erase(
                        std::unique(combined.values.begin(), combined.values.end(),
                            [](const ScopeValue& first, const ScopeValue& second)
                            {
                                return first.kind == second.kind && first.type == second.type && first.id == second.id;
                            }),
                        combined.values.end());
                }
            }
            combined.status = combined.values.empty()
                ? SemanticStatus::Empty
                : SemanticStatus::Ok;
            return combined;
        };
        ScopeResult result = evaluate(evaluate, 0);
        output.message = std::move(result.message);
        output.values = std::move(result.values);
        if (budgetExceeded_)
        {
            output.status = SemanticScopeStatus::BudgetExceeded;
        }
        else if (result.status == SemanticStatus::Ok)
        {
            output.status = SemanticScopeStatus::Ok;
        }
        else if (result.status == SemanticStatus::Empty
            || result.status == SemanticStatus::Missing)
        {
            output.status = SemanticScopeStatus::Empty;
        }
        else
        {
            output.status = result.unavailable
                ? SemanticScopeStatus::Unavailable
                : SemanticScopeStatus::Fault;
        }
        return output;
    }

    SemanticExpressionResult EvaluateExpressionStandalone(const kernel::AlgorithmSemanticQueryExpression& expression)
    {
        SemanticExpressionResult output;
        if (expression.expression.root < expression.expression.nodes.size())
            currentSpan_ = expression.expression.nodes[expression.expression.root].sourceSpan;
        output.sourceSpan = currentSpan_;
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
            auto result = EvaluateExpression(expression.expression);
            output.message = result.message;
            if (result.status == SemanticStatus::Ok && result.values.size() == 1)
            {
                output.status = SemanticExpressionStatus::Ok;
                output.value = result.values.front().Take();
            }
            else if (result.status == SemanticStatus::Missing) output.status = SemanticExpressionStatus::Missing;
            else if (result.status == SemanticStatus::Empty) output.status = SemanticExpressionStatus::Empty;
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

    SemanticPredicateResult EvaluatePredicateStandalone(
        const kernel::AlgorithmSemanticQueryPredicate& query
    )
    {
        SemanticPredicateResult output;
        output.sourceSpan = query.predicate.sourceSpan;
        if (!query.resolved
            || query.subject.contextSlot.value >= frames_.size())
        {
            output.message = "Query predicate was not resolved before evaluation";
            return output;
        }
        if (!query_.subject)
        {
            output.outcome = AlgorithmSemanticPredicateOutcome::Missing;
            output.message = "Query predicate requires an explicit subject";
            return output;
        }
        const ScopeValue& subject = *query_.subject;
        if (subject.kind != query.subject.subjectKind
            || (query.subject.type.referenceType
                && subject.type != *query.subject.type.referenceType))
        {
            output.message = "Query subject does not match the declared type";
            return output;
        }
        const auto actualType = SubjectType(subject);
        if (!actualType)
        {
            output.outcome = AlgorithmSemanticPredicateOutcome::Missing;
            output.message = "Query subject no longer exists";
            return output;
        }
        if (*actualType != subject.type)
        {
            output.message = "Query subject identity has a different type";
            return output;
        }
        ScopeResult selected = EvaluateScope(query.subject);
        if (selected.status != SemanticStatus::Ok
            || selected.values.size() != 1)
        {
            output.message = selected.message.empty()
                ? "Query predicate did not resolve one subject"
                : std::move(selected.message);
            output.budgetExceeded = budgetExceeded_;
            return output;
        }
        frames_[query.subject.contextSlot.value] = selected.values.front();
        PredicateResult result = EvaluatePredicate(query.predicate);
        output.outcome = result.outcome;
        output.message = std::move(result.message);
        output.sourceSpan = predicateSpan_;
        output.budgetExceeded = budgetExceeded_;
        return output;
    }

    BytecodeTransactionOutcome Execute(
        const kernel::AlgorithmSemanticEffectBlock& block
    )
    {
        return ExecuteBlock(block);
    }

    BytecodeTransactionOutcome LowerContextEffects(
        const kernel::AlgorithmSemanticContextEffects& effects
    )
    {
        kernel::AlgorithmSemanticQueryPredicate guard;
        guard.resolved = effects.resolved;
        guard.contextSlotCount = effects.contextSlotCount;
        guard.subject.root = kernel::AlgorithmSemanticScopeRootKind::Subject;
        guard.subject.contextSlot = kernel::AlgorithmContextSlotId{0};
        guard.subject.subjectKind = effects.subject.kind;
        guard.subject.type.referenceType = effects.subject.referenceType;
        guard.predicate.kind = kernel::AlgorithmSemanticPredicateKind::Literal;
        guard.predicate.sourceSpan = effects.block.sourceSpan;
        const auto subject = EvaluatePredicateStandalone(guard);
        currentSpan_ = effects.block.sourceSpan;
        if (subject.outcome != AlgorithmSemanticPredicateOutcome::Match)
            return ExecutionFailure(subject.message.empty()
                ? "contextual Effect requires a valid explicit subject" : subject.message);
        return ExecuteBlock(effects.block);
    }

private:
    const SharedMechanismValue* ReadContextComponent(
        kernel::EntityId owner,
        kernel::ComponentTypeId component,
        kernel::ComponentFieldSlotId field
    ) const
    {
        if (staging_) return staging_->ComponentField(owner, component, field);
        const auto* record = query_.query.Components().Find(owner, component);
        return record && field.value < record->values.size() ? &record->values.Handle(field.value) : nullptr;
    }

    const MechanismValue* ReadContextMechanism(
        kernel::MechanismInstanceId instance,
        kernel::MechanismFieldSlotId field
    ) const
    {
        if (query_.instance && instance == query_.instance->id
            && field.value < selfValues_.size()) return &selfValues_[field.value];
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
            || !query_.budget.Consume(static_cast<std::uint32_t>(amount)))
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

    bool BindQueryFrame(std::size_t slot, const ScopeValue& value)
    {
        if (frameCheckpoint_ && frameCheckpoint_->saved.find(slot) == frameCheckpoint_->saved.end())
        {
            if (!ConsumeWork()) return false;
            frameCheckpoint_->saved.emplace(slot, frames_[slot]);
        }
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

    BytecodeTransactionOutcome InvokeContext(
        const kernel::AlgorithmSemanticEffect& effect,
        const ScopeValue& target,
        const MechanismValue& identity)
    {
        const auto* name = std::get_if<std::string>(&identity.data);
        if (!staging_ || !query_.catalog.IsFrozen())
            return ExecutionFailure("invoke_context requires a staged transaction and frozen Catalog");
        if (contextInvocationDepth_ >= 32)
            return ExecutionFailure("invoke_context exceeds its nested call depth limit (32)");
        if (!name || name->empty() || name->find("::") != std::string::npos)
            return ExecutionFailure("invoke_context identity must be an unqualified nonempty String");
        if (!ConsumeWork(name->size()) || !ConsumeWork(effect.contextNamespace.size())
            || !ConsumeWork(effect.invocationEntry.size())) return ExecutionFailure("invoke_context lookup exceeded budget");
        if (!staging_->Flush()) return ExecutionFailure("invoke_context staged writes were rejected");
        const auto canonicalName = effect.contextNamespace + "::" + *name;
        const auto programId = kernel::StableContextProgramId(canonicalName);
        const auto* compiled = query_.catalog.FindContextProgram(programId);
        if (!compiled) return ExecutionFailure("invoke_context program is not frozen: " + canonicalName);
        const auto entryId = effect.invocationEntry.empty() ? kernel::ContextEntryId{}
            : kernel::StableContextEntryId(programId, effect.invocationEntry);
        const auto entry = std::find_if(compiled->entries.begin(), compiled->entries.end(),
            [&](const auto& candidate) { return candidate.id == entryId; });
        if (entry == compiled->entries.end()) return ExecutionFailure("invoke_context entry is not declared: " + canonicalName);
        const auto& transaction = entry->transaction;
        if (!transaction.resolved) return ExecutionFailure("invoke_context transaction is unresolved: " + canonicalName);
        const auto& contracts = compiled->subject.roles;
        if (!ConsumeWork(contracts.size()) || !ConsumeWork(transaction.Precondition().contextSlotCount)
            || !ConsumeWork(transaction.effects.contextSlotCount)) return ExecutionFailure("invoke_context frames exceeded budget");
        SemanticQueryContext context{staging_->Query(), staging_->Query().Mechanisms(), query_.catalog, query_.budget};
        context.rng = &staging_->Rng();
        context.subject = target;
        context.roles.resize(contracts.size());
        for (const auto& role : effect.invocationRoles)
        {
            const auto contract = std::find_if(contracts.begin(), contracts.end(),
                [&](const auto& value) { return value.schema.name == role.first; });
            if (contract == contracts.end()) return ExecutionFailure("invoke_context unknown role: " + role.first);
            const auto evaluated = EvaluateExpression(role.second);
            if (evaluated.status == SemanticStatus::Fault) return ExecutionFailure(evaluated.message);
            if (evaluated.status == SemanticStatus::Missing) continue;
            auto& values = context.roles[static_cast<std::size_t>(contract - contracts.begin())];
            values.emplace();
            if (evaluated.status == SemanticStatus::Empty) continue;
            if (evaluated.values.size() != 1) return ExecutionFailure("invoke_context role is not one reference or List");
            const auto append = [&](const MechanismValue& value) {
                if (!ConsumeWork()) return false;
                const auto* reference = std::get_if<kernel::MechanismReference>(&value.data);
                if (!reference) return false;
                values->push_back(*reference);
                return true;
            };
            if (const auto* members = std::get_if<MechanismValue::List>(&evaluated.values.front().Read().data))
            {
                for (const auto& member : *members)
                    if (!append(member)) return ExecutionFailure("invoke_context role List is invalid or exceeds budget");
            }
            else if (!append(evaluated.values.front())) return ExecutionFailure("invoke_context role is not a reference");
        }
        for (std::size_t index = 0; index < contracts.size(); ++index)
        {
            const auto& contract = contracts[index];
            const auto& values = context.roles[index];
            if (!values)
            {
                if (contract.missing == kernel::AlgorithmSemanticRoleMissingPolicy::Fault)
                    return ExecutionFailure("invoke_context required role is missing: " + contract.schema.name);
                continue;
            }
            if (values->size() < contract.schema.minimumCount
                || (contract.schema.maximumCount && values->size() > *contract.schema.maximumCount))
                return ExecutionFailure("invoke_context role cardinality mismatch: " + contract.schema.name);
            for (const auto& value : *values)
            {
                if (!ConsumeWork()) return ExecutionFailure("invoke_context role validation exceeded budget");
                if (value.kind != contract.schema.referenceKind
                    || (contract.schema.referenceType && value.type != *contract.schema.referenceType))
                    return ExecutionFailure("invoke_context role type mismatch: " + contract.schema.name);
                const auto kind = value.kind == kernel::MechanismReferenceKind::Entity ? kernel::AlgorithmSemanticScopeSubjectKind::Entity
                    : value.kind == kernel::MechanismReferenceKind::Relation ? kernel::AlgorithmSemanticScopeSubjectKind::Relation
                    : value.kind == kernel::MechanismReferenceKind::StaticDefinition ? kernel::AlgorithmSemanticScopeSubjectKind::StaticDefinition
                    : kernel::AlgorithmSemanticScopeSubjectKind::MechanismInstance;
                const auto actual = SubjectType({kind, value.type, value.value, MechanismValue(value)});
                if (!actual || *actual != value.type) return ExecutionFailure("invoke_context role is dangling: " + contract.schema.name);
            }
        }
        kernel::AlgorithmSemanticProgram predicateProgram;
        predicateProgram.resolved = true;
        predicateProgram.contextSlotCount = transaction.Precondition().contextSlotCount;
        std::vector<MechanismValue> values;
        kernel::MechanismLifecycleState lifecycle{};
        SemanticExecutor predicate(predicateProgram, context, values, lifecycle, staging_);
        predicate.contextConditionDepth_ = contextConditionDepth_;
        const auto eligible = predicate.EvaluatePredicateStandalone(transaction.Precondition());
        budgetExceeded_ = budgetExceeded_ || eligible.budgetExceeded;
        if (eligible.outcome != AlgorithmSemanticPredicateOutcome::Match)
        {
            currentSpan_ = eligible.sourceSpan;
            return ExecutionFailure("invoke_context precondition rejected: " + canonicalName + ": " + eligible.message);
        }
        kernel::AlgorithmSemanticProgram effectsProgram;
        effectsProgram.resolved = true;
        effectsProgram.contextSlotCount = transaction.effects.contextSlotCount;
        SemanticExecutor nested(effectsProgram, context, values, lifecycle, staging_);
        nested.contextInvocationDepth_ = contextInvocationDepth_ + 1;
        nested.contextConditionDepth_ = contextConditionDepth_;
        auto result = nested.LowerContextEffects(transaction.effects);
        budgetExceeded_ = budgetExceeded_ || nested.budgetExceeded_;
        return result;
    }

    ExpressionResult EvaluateContextCondition(
        const kernel::AlgorithmSemanticExpressionNode& node,
        const ExpressionResult& identity,
        const ExpressionResult& subject,
        const std::vector<ExpressionResult>& arguments
    )
    {
        currentSpan_ = node.sourceSpan;
        predicateSpan_ = node.sourceSpan;
        if (contextConditionDepth_ >= 32)
            return ExpressionFault("context_condition exceeds its nested call depth limit (32)");
        if (!query_.catalog.IsFrozen()) return ExpressionFault("context_condition requires a frozen Catalog");
        const auto* name = identity.status == SemanticStatus::Ok && identity.values.size() == 1
            ? std::get_if<std::string>(&identity.values.front().Read().data) : nullptr;
        const auto* reference = subject.status == SemanticStatus::Ok && subject.values.size() == 1
            ? std::get_if<kernel::MechanismReference>(&subject.values.front().Read().data) : nullptr;
        if (!name || name->empty() || name->find("::") != std::string::npos)
            return ExpressionFault("context_condition requires one nonempty unqualified String identity");
        if (!ConsumeWork(name->size()) || !ConsumeWork(node.contextNamespace.size())
            || !ConsumeWork(node.contextPredicate.size()))
            return ExpressionFault("context_condition lookup exceeded its instruction budget");
        const std::string canonicalName = node.contextNamespace + "::" + *name;
        const auto programId = kernel::StableContextProgramId(canonicalName);
        const auto* compiled = query_.catalog.FindContextProgram(programId);
        if (!compiled) return ExpressionFault("context_condition program is not frozen: " + canonicalName);
        if (!reference || reference->kind != kernel::MechanismReferenceKind::Entity
            || compiled->subject.kind != kernel::AlgorithmSemanticScopeSubjectKind::Entity
            || compiled->subject.referenceKind != kernel::MechanismReferenceKind::Entity
            || (compiled->subject.referenceType && reference->type != *compiled->subject.referenceType))
            return ExpressionFault("context_condition subject type mismatch: " + canonicalName);
        ScopeValue selected{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            reference->type, reference->value, MechanismValue(*reference)};
        const auto actualType = SubjectType(selected);
        if (!actualType || *actualType != reference->type)
            return ExpressionFault("context_condition subject is dangling or has a different type: " + canonicalName);
        const auto* predicate = &compiled->Precondition();
        if (!node.contextPredicate.empty())
        {
            const auto found = compiled->predicates.find(
                kernel::StableContextPredicateId(programId, node.contextPredicate));
            if (found == compiled->predicates.end())
                return ExpressionFault("context_condition predicate is not declared: "
                    + canonicalName + "::" + node.contextPredicate);
            predicate = &found->second;
        }
        SemanticQueryContext context{query_.query, query_.snapshot, query_.catalog, query_.budget};
        context.subject = selected;
        const auto& contracts = compiled->subject.roles;
        if (!ConsumeWork(contracts.size()) || !ConsumeWork(predicate->contextSlotCount))
            return ExpressionFault("context_condition frames exceeded its instruction budget");
        context.roles.resize(contracts.size());
        for (std::size_t index = 0; index < arguments.size(); ++index)
        {
            const auto& roleName = node.objectKeys[index];
            if (!ConsumeWork(roleName.size()) || !ConsumeWork(contracts.size()))
                return ExpressionFault("context_condition roles exceeded its instruction budget");
            const auto contract = std::find_if(contracts.begin(), contracts.end(),
                [&](const auto& role) { return role.schema.name == roleName; });
            if (contract == contracts.end())
                return ExpressionFault("context_condition role is not declared: " + roleName);
            const auto& argument = arguments[index];
            if (argument.status == SemanticStatus::Fault) return argument;
            if (argument.status == SemanticStatus::Missing) continue;
            auto& values = context.roles[static_cast<std::size_t>(contract - contracts.begin())];
            values.emplace();
            if (argument.status == SemanticStatus::Empty) continue;
            if (argument.values.size() != 1)
                return ExpressionFault("context_condition role requires one reference or List: " + roleName);
            const auto append = [&](const MechanismValue& value) -> bool {
                if (!ConsumeWork()) return false;
                const auto* member = std::get_if<kernel::MechanismReference>(&value.data);
                if (!member || member->kind != kernel::MechanismReferenceKind::Entity) return false;
                values->push_back(*member);
                return true;
            };
            if (const auto* members = std::get_if<MechanismValue::List>(&argument.values.front().Read().data))
            {
                for (const auto& member : *members)
                    if (!append(member)) return ExpressionFault("context_condition role List is invalid or exceeds budget: " + roleName);
            }
            else if (!append(argument.values.front()))
                return ExpressionFault("context_condition role is invalid or exceeds budget: " + roleName);
        }
        for (std::size_t index = 0; index < contracts.size(); ++index)
        {
            const auto& contract = contracts[index];
            const auto& values = context.roles[index];
            if (!values)
            {
                if (contract.missing == kernel::AlgorithmSemanticRoleMissingPolicy::Fault)
                    return ExpressionFault("context_condition required role is missing: " + contract.schema.name);
                continue;
            }
            if (values->size() < contract.schema.minimumCount
                || (contract.schema.maximumCount && values->size() > *contract.schema.maximumCount))
                return ExpressionFault("context_condition role cardinality mismatch: " + contract.schema.name);
            for (const auto& value : *values)
            {
                if (!ConsumeWork()) return ExpressionFault("context_condition role validation exceeded its budget");
                if (value.kind != contract.schema.referenceKind
                    || (contract.schema.referenceType && value.type != *contract.schema.referenceType))
                    return ExpressionFault("context_condition role type mismatch: " + contract.schema.name);
                const auto type = SubjectType({kernel::AlgorithmSemanticScopeSubjectKind::Entity,
                    value.type, value.value, MechanismValue(value)});
                if (!type || *type != value.type)
                    return ExpressionFault("context_condition role is dangling or has a different type: " + contract.schema.name);
            }
        }
        kernel::AlgorithmSemanticProgram program;
        program.resolved = true;
        program.contextSlotCount = predicate->contextSlotCount;
        std::vector<MechanismValue> values;
        kernel::MechanismLifecycleState lifecycle{};
        SemanticExecutor nested(program, context, values, lifecycle, staging_);
        nested.contextConditionDepth_ = contextConditionDepth_ + 1;
        const auto evaluated = nested.EvaluatePredicateStandalone(*predicate);
        budgetExceeded_ = budgetExceeded_ || evaluated.budgetExceeded;
        ExpressionResult result;
        switch (evaluated.outcome)
        {
        case AlgorithmSemanticPredicateOutcome::Match:
        case AlgorithmSemanticPredicateOutcome::NoMatch:
            result.values.emplace_back(evaluated.outcome == AlgorithmSemanticPredicateOutcome::Match);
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
        return result;
    }

    ExpressionResult EvaluateExpression(
        const kernel::AlgorithmSemanticExpression& expression
    )
    {
        if (expressionDepth_ >= 64) return ExpressionFault("Nested expression exceeds depth limit");
        struct DepthGuard { std::size_t& depth; ~DepthGuard() { --depth; } } guard{expressionDepth_};
        ++expressionDepth_;
        if (expression.root >= expression.nodes.size()) return ExpressionFault("expression node is out of range");
        if (!ConsumeWork()) return ExpressionFault("Semantic expression exceeded the instruction budget");
        bool prepaid = true;
        std::vector<std::optional<ExpressionResult>> cache(
            expression.nodes.size()
        );
        auto plan = expressionShares_.find(&expression);
        if (plan == expressionShares_.end())
        {
            std::vector<unsigned char> references(expression.nodes.size());
            const auto reference = [&](auto id) {
                if (id < references.size() && references[id] < 2) ++references[id];
            };
            reference(expression.root);
            for (const auto& node : expression.nodes)
            {
                reference(node.left);
                reference(node.right);
                reference(node.target);
                for (const auto child : node.elements) reference(child);
            }
            std::vector<bool> shared(expression.nodes.size());
            for (std::size_t index = 0; index < references.size(); ++index) shared[index] = references[index] > 1;
            plan = expressionShares_.emplace(&expression, std::move(shared)).first;
        }
        const auto& shared = plan->second;
        const auto evaluate = [&](const auto& self,
                                  kernel::AlgorithmSemanticExpressionNodeId id)
            -> ExpressionResult
        {
            if (id >= expression.nodes.size())
            {
                return ExpressionFault("expression node is out of range");
            }
            if (cache[id]) return *cache[id];
            const auto& measuredNode = expression.nodes[id];
            SemanticProfileSpan measured(SemanticProfileStage::Expression,
                measuredNode.sourceSpan.IsKnown() ? measuredNode.sourceSpan : currentSpan_,
                static_cast<std::uint32_t>(measuredNode.kind));
            const auto compute = [&]() -> ExpressionResult {
            const bool budgetAvailable = prepaid || ConsumeWork();
            prepaid = false;
            if (!budgetAvailable)
            {
                return ExpressionFault(
                    "Semantic expression exceeded the instruction budget"
                );
            }
            const kernel::AlgorithmSemanticExpressionNode& node =
                expression.nodes[id];
            ExpressionResult result;
            switch (node.kind)
            {
            case kernel::AlgorithmSemanticExpressionKind::Constant:
                result.values.push_back(node.constant);
                break;
            case kernel::AlgorithmSemanticExpressionKind::TemplateParameter:
                if (!templateParameters_ || node.templateParameter >= templateParameters_->size())
                {
                    if (node.sourceSpan.IsKnown()) currentSpan_ = node.sourceSpan;
                    return ExpressionFault("template parameter is missing or out of range");
                }
                if ((*templateParameters_)[node.templateParameter].Kind() != node.type.valueKind)
                {
                    if (node.sourceSpan.IsKnown()) currentSpan_ = node.sourceSpan;
                    return ExpressionFault("template parameter does not match its resolved type");
                }
                result.values.push_back((*templateParameters_)[node.templateParameter]);
                break;
            case kernel::AlgorithmSemanticExpressionKind::Calendar:
            case kernel::AlgorithmSemanticExpressionKind::CalendarDate:
            {
                std::vector<MechanismValue> operands;
                for (const auto element : node.elements)
                {
                    auto value = self(self, element);
                    if (value.status != SemanticStatus::Ok) return value;
                    if (value.values.size() != 1) return ExpressionFault("calendar operands must be single values");
                    operands.push_back(value.values.front().Take());
                }
                kernel::FixedCalendar calendar;
                const auto integer = [&](std::size_t index, std::uint64_t& output) {
                    const auto* value = std::get_if<std::int64_t>(&operands[index].data);
                    if (!value || *value < 0) return false;
                    output = static_cast<std::uint64_t>(*value);
                    return true;
                };
                if (!integer(0, calendar.unitsPerDay) || !integer(1, calendar.unitsPerTick))
                    return ExpressionFault("calendar units must be nonnegative integers");
                const auto* lengths = std::get_if<MechanismValue::List>(&operands[2].data);
                if (!lengths) return ExpressionFault("calendar month lengths require a list");
                for (const auto& member : *lengths)
                {
                    if (!ConsumeWork()) return ExpressionFault("calendar exceeds its instruction budget");
                    const auto* length = std::get_if<std::int64_t>(&member.data);
                    if (!length || *length <= 0) return ExpressionFault("calendar month lengths must be positive integers");
                    calendar.monthLengths.push_back(static_cast<std::uint64_t>(*length));
                }
                kernel::CalendarDate date;
                std::uint64_t units = 0;
                std::string message;
                if (node.kind == kernel::AlgorithmSemanticExpressionKind::Calendar)
                {
                    const auto* initialized = std::get_if<bool>(&operands[3].data);
                    std::uint64_t originUnits = 0, originTick = 0;
                    if (!initialized || !*initialized) return ExpressionFault("calendar anchor is not initialized");
                    if (!integer(4, originUnits) || !integer(5, originTick)
                        || !calendar.AtTick(originUnits, originTick, query_.query.Tick(), units, date, message))
                        return ExpressionFault("calendar anchor is invalid: " + message);
                    if (node.calendarPart == "year") units = date.year;
                    else if (node.calendarPart == "month") units = date.month;
                    else if (node.calendarPart == "day") units = date.day;
                    else if (node.calendarPart == "unit") units = date.unit;
                    else if (node.calendarPart == "days_in_month") units = calendar.monthLengths.at(date.month - 1);
                }
                else
                {
                    const auto* text = std::get_if<std::string>(&operands[3].data);
                    if (!text) return ExpressionFault("calendar date requires a year.month.day string");
                    std::size_t position = 0;
                    for (auto* part : {&date.year, &date.month, &date.day})
                    {
                        const auto end = text->find('.', position);
                        const auto limit = end == std::string::npos ? text->size() : end;
                        const auto parsed = std::from_chars(text->data() + position, text->data() + limit, *part);
                        if (position >= limit || parsed.ec != std::errc{} || parsed.ptr != text->data() + limit
                            || ((part == &date.day) != (end == std::string::npos)))
                            return ExpressionFault("calendar date requires exactly year.month.day");
                        position = limit + 1;
                    }
                    if (!calendar.Encode(date, units, message)) return ExpressionFault(message);
                }
                if (units > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))
                    return ExpressionFault("calendar value exceeds Integer range");
                result.values.emplace_back(static_cast<std::int64_t>(units));
                break;
            }
            case kernel::AlgorithmSemanticExpressionKind::EventPayload:
                if (query_.scheduledEvent == nullptr)
                {
                    result.status = SemanticStatus::Missing;
                }
                else
                {
                    result.values.push_back(query_.scheduledEvent->payload);
                }
                break;
            case kernel::AlgorithmSemanticExpressionKind::ReadPath:
            {
                if (!node.compiledReadPath || !invocation_)
                    return ExpressionFault("ReadPath requires a resolved invocation program");
                if (staging_ && !staging_->Flush()) return ExpressionFault("staged component writes were rejected");
                auto current = *invocation_;
                AlgorithmInvocationContext stagedContext{current.stage, current.tick, current.instance,
                    query_.query, query_.snapshot, *query_.rng, current.catalog, current.capabilities,
                    current.event, current.scheduledEvent, current.command, current.budget, current.subject};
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
                    result.values.push_back(read.value);
                }
                break;
            }
            case kernel::AlgorithmSemanticExpressionKind::ScopeValue:
            {
                const ScopeValue* value = Frame(node.contextSlot);
                if (value == nullptr)
                {
                    result.status = SemanticStatus::Missing;
                }
                else
                {
                    result.values.push_back(ScopeAsValue(*value));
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
                else result.values.push_back(std::move(distance));
                break;
            }
            case kernel::AlgorithmSemanticExpressionKind::ContextCondition:
            {
                const auto identity = self(self, node.left);
                if (identity.status == SemanticStatus::Fault) return identity;
                const auto subject = self(self, node.target);
                if (subject.status == SemanticStatus::Fault) return subject;
                std::vector<ExpressionResult> arguments;
                for (const auto role : node.elements)
                {
                    auto argument = self(self, role);
                    if (argument.status == SemanticStatus::Fault) return argument;
                    arguments.push_back(std::move(argument));
                }
                result = EvaluateContextCondition(node, identity, subject, arguments);
                break;
            }
            case kernel::AlgorithmSemanticExpressionKind::DefinitionFields:
            {
                ExpressionResult target = self(self, node.target);
                if (target.status != SemanticStatus::Ok)
                {
                    if (target.status == SemanticStatus::Empty)
                        target.status = SemanticStatus::Missing;
                    return target;
                }
                if (target.values.size() != 1)
                    return ExpressionFault("definition_fields requires one target");
                const auto* reference = std::get_if<kernel::MechanismReference>(&target.values.front().Read().data);
                const auto& targetType = expression.nodes[node.target].type;
                if (!reference || reference->kind != kernel::MechanismReferenceKind::StaticDefinition
                    || !targetType.referenceType || reference->type != *targetType.referenceType)
                    return ExpressionFault("definition_fields target has the wrong reference kind or type");
                const auto* definition = query_.catalog.FindStaticDefinition(
                    kernel::StaticDefinitionId{reference->value});
                if (!definition || definition->type.value != reference->type)
                    return ExpressionFault("definition_fields target is dangling or has a different type");
                const auto* layout = query_.catalog.FindStaticDefinitionLayout(
                    definition->type, definition->schemaVersion);
                if (!layout || layout->fields.size() != definition->values.size())
                    return ExpressionFault("definition_fields target layout is inconsistent");
                if (node.definitionNumeric != kernel::AlgorithmSemanticDefinitionNumeric::Preserve
                    && node.definitionNumeric != kernel::AlgorithmSemanticDefinitionNumeric::Decimal)
                    return ExpressionFault("definition_fields has an invalid numeric mode");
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
                    ExpressionResult key = self(self, node.left);
                    if (key.status != SemanticStatus::Ok) return key;
                    const auto* name = key.values.size() == 1
                        ? std::get_if<std::string>(&key.values.front().Read().data) : nullptr;
                    if (!name) return ExpressionFault("definition_fields key requires one String");
                    if (!ConsumeWork() || !ConsumeWork(name->size()))
                        return ExpressionFault("definition_fields key lookup exceeded its instruction budget");
                    const auto slot = layout->fieldSlotsByName.find(*name);
                    if (slot != layout->fieldSlotsByName.end() && !projectField(slot->second.value))
                        return ExpressionFault(std::move(message));
                }
                else
                {
                    for (std::size_t index = 0; index < layout->fields.size(); ++index)
                        if (!projectField(index)) return ExpressionFault(std::move(message));
                }
                result.values.emplace_back(std::move(projected));
                return result;
            }
            case kernel::AlgorithmSemanticExpressionKind::Field:
            {
                ExpressionResult targets = self(self, node.target);
                if (targets.status != SemanticStatus::Ok)
                {
                    result = std::move(targets);
                    break;
                }
                for (const MechanismValue& target : targets.values)
                {
                    const auto* reference =
                        std::get_if<kernel::MechanismReference>(&target.data);
                    if (reference == nullptr)
                    {
                        result = ExpressionFault(
                            "field expression target is not a reference"
                        );
                        break;
                    }
                    const MechanismValue* value = nullptr;
                    const SharedMechanismValue* sharedValue = nullptr;
                    if (node.fieldKind
                        == kernel::AlgorithmSemanticFieldKind::Mechanism)
                    {
                        if (reference->kind
                            != kernel::MechanismReferenceKind::MechanismInstance)
                        {
                            result = ExpressionFault(
                                "Mechanism field target has the wrong kind"
                            );
                            break;
                        }
                        const kernel::MechanismInstanceId instance{
                            reference->value
                        };
                        value = ReadContextMechanism(instance, node.mechanismField);
                    }
                    else if (node.fieldKind
                        == kernel::AlgorithmSemanticFieldKind::Component)
                    {
                        if (reference->kind
                            != kernel::MechanismReferenceKind::Entity)
                        {
                            result = ExpressionFault(
                                "Component field target has the wrong kind"
                            );
                            break;
                        }
                        sharedValue = ReadContextComponent(
                            kernel::EntityId{reference->value},
                            node.component,
                            node.componentField
                        );
                        value = sharedValue ? &sharedValue->Read() : nullptr;
                    }
                    else
                    {
                        if (reference->kind
                            != kernel::MechanismReferenceKind::StaticDefinition)
                        {
                            result = ExpressionFault(
                                "Static Definition field target has the wrong kind"
                            );
                            break;
                        }
                        value = query_.catalog.FindStaticDefinitionValue(
                            kernel::StaticDefinitionId{reference->value},
                            node.staticDefinitionField
                        );
                    }
                    if (value == nullptr || (value->Kind() == MechanismValueKind::Null && node.type.valueKind != MechanismValueKind::Null))
                    {
                        result.status = SemanticStatus::Missing;
                        result.values.clear();
                        break;
                    }
                    result.values.push_back(sharedValue ? *sharedValue : SharedMechanismValue(*value));
                }
                if (result.status == SemanticStatus::Ok
                    && result.values.empty())
                {
                    result.status = SemanticStatus::Empty;
                }
                break;
            }
            case kernel::AlgorithmSemanticExpressionKind::Binary:
            {
                ExpressionResult left = self(self, node.left);
                ExpressionResult right = self(self, node.right);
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
                if (left.values.size() != 1 || right.values.size() != 1)
                {
                    result = ExpressionFault(
                        "binary expression requires scalar operands"
                    );
                    break;
                }
                std::int64_t leftScaled = 0;
                std::int64_t rightScaled = 0;
                MechanismValueKind leftKind = MechanismValueKind::Null;
                MechanismValueKind rightKind = MechanismValueKind::Null;
                if (!ToScaled(left.values.front(), leftScaled, leftKind)
                    || !ToScaled(right.values.front(), rightScaled, rightKind))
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
                result.values.push_back(std::move(value));
                break;
            }
            case kernel::AlgorithmSemanticExpressionKind::IntegerRange:
            {
                auto begin = self(self, node.left);
                if (begin.status != SemanticStatus::Ok) return begin;
                auto end = self(self, node.right);
                if (end.status != SemanticStatus::Ok) return end;
                const auto* first = begin.values.size() == 1 ? std::get_if<std::int64_t>(&begin.values.front().Read().data) : nullptr;
                const auto* last = end.values.size() == 1 ? std::get_if<std::int64_t>(&end.values.front().Read().data) : nullptr;
                if (!first || !last || *last < *first) return ExpressionFault("Integer range requires begin <= exclusive end");
                const auto count = static_cast<std::uint64_t>(*last) - static_cast<std::uint64_t>(*first);
                if (count > std::numeric_limits<std::size_t>::max() || !ConsumeWork(static_cast<std::size_t>(count)))
                    return ExpressionFault("Integer range exceeded the instruction budget before allocation");
                MechanismValue::List members;
                if (count > members.max_size()) return ExpressionFault("Integer range exceeds List capacity");
                members.reserve(static_cast<std::size_t>(count));
                for (auto value = *first; value < *last; ++value) members.emplace_back(value);
                result.values.emplace_back(std::move(members));
                break;
            }
            case kernel::AlgorithmSemanticExpressionKind::ListAppend:
            {
                auto list = self(self, node.left);
                if (list.status != SemanticStatus::Ok) return list;
                auto value = self(self, node.right);
                if (value.status != SemanticStatus::Ok) return value;
                auto* members = list.values.size() == 1 ? std::get_if<MechanismValue::List>(&list.values.front().Read().data) : nullptr;
                if (!members || value.values.size() != 1) return ExpressionFault("List append requires one List and one value");
                if (!ConsumeWork(members->size() + 1)) return ExpressionFault("List append exceeded the instruction budget");
                MechanismValue updated = list.values.front().Take();
                std::get<MechanismValue::List>(updated.data).push_back(value.values.front().Take());
                result.values.emplace_back(std::move(updated));
                break;
            }
            case kernel::AlgorithmSemanticExpressionKind::Floor:
            {
                auto value = self(self, node.left);
                if (value.status != SemanticStatus::Ok) return value;
                if (value.values.size() != 1) return ExpressionFault("Floor requires one numeric value");
                if (std::holds_alternative<std::int64_t>(value.values.front().Read().data)) result = std::move(value);
                else
                {
                    const auto* decimal = std::get_if<double>(&value.values.front().Read().data);
                    const double minimum = static_cast<double>(std::numeric_limits<std::int64_t>::min());
                    if (!decimal || !std::isfinite(*decimal) || *decimal < minimum || *decimal >= -minimum)
                        return ExpressionFault("Floor operand exceeds the Integer range");
                    result.values.emplace_back(static_cast<std::int64_t>(std::floor(*decimal)));
                }
                break;
            }
            case kernel::AlgorithmSemanticExpressionKind::Aggregate:
            {
                if (!node.aggregate || !ConsumeWork()) return ExpressionFault("Aggregate is unavailable or exceeded budget");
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
                    if (!ConsumeWork()) return ExpressionFault("Semantic Scope exceeded the instruction budget");
                    auto collection = EvaluateExpression(*aggregate.scope.collection);
                    if (collection.status == SemanticStatus::Empty)
                    {
                        if (aggregate.scope.contextSlot.value >= frames_.size())
                            return ExpressionFault("Aggregate scope slot is out of range");
                        result.values.emplace_back(std::int64_t{0});
                        break;
                    }
                    if (collection.status != SemanticStatus::Ok) return collection;
                    if (collection.values.size() != 1) return ExpressionFault("Collection Scope requires one collection");
                    const auto& value = collection.values.front().Read();
                    const auto* list = std::get_if<MechanismValue::List>(&value.data);
                    const auto* object = std::get_if<MechanismValue::Object>(&value.data);
                    if (!list && !object) return ExpressionFault("Collection Scope requires a List or Object");
                    const std::size_t count = list ? list->size() : object->size();
                    if (!ConsumeWork(count)) return ExpressionFault("Collection Scope exceeded the instruction budget");
                    if (count > 1 && !ConsumeWork(count - 1))
                        return ExpressionFault("Semantic Scope expansion exceeded the instruction budget");
                    if ((aggregate.scope.type.cardinality == kernel::AlgorithmSemanticCardinality::ExactlyOne && count != 1)
                        || (aggregate.scope.type.cardinality == kernel::AlgorithmSemanticCardinality::ZeroOrOne && count > 1))
                        return ExpressionFault("Scope runtime cardinality differs from its static contract");
                    if (aggregate.scope.contextSlot.value >= frames_.size())
                        return ExpressionFault("Aggregate scope slot is out of range");
                    collectionProfile.Observe(count);
                    result.values.emplace_back(static_cast<std::int64_t>(count));
                    break;
                }
                const auto selected = EvaluateScope(aggregate.scope);
                if (selected.status == SemanticStatus::Fault || selected.status == SemanticStatus::Missing)
                    return {selected.status, {}, selected.message};
                if (aggregate.scope.contextSlot.value >= frames_.size()) return ExpressionFault("Aggregate scope slot is out of range");
                if (aggregate.reducer == kernel::AlgorithmReduce::Count)
                {
                    result.values.emplace_back(static_cast<std::int64_t>(selected.values.size()));
                    break;
                }
                std::int64_t accumulated = 0;
                std::size_t accepted = 0;
                MechanismValue::List collected;
                for (const auto& member : selected.values)
                {
                    if (!ConsumeWork()) return ExpressionFault("Aggregate exceeded instruction budget");
                    if (!BindQueryFrame(aggregate.scope.contextSlot.value, member))
                        return ExpressionFault("Aggregate context exceeded instruction budget");
                    auto value = EvaluateExpression(aggregate.value);
                    if (value.status == SemanticStatus::Missing || value.status == SemanticStatus::Empty)
                    {
                        if (aggregate.skipMissing) continue;
                        return ExpressionFault("Aggregate value is missing; declare missing=skip to omit it");
                    }
                    if (value.status != SemanticStatus::Ok) return value;
                    if (value.values.size() != 1) return ExpressionFault("Aggregate value is not single-valued");
                    if (aggregate.reducer == kernel::AlgorithmReduce::Collect)
                    {
                        collected.push_back(value.values.front().Take());
                        continue;
                    }
                    if (aggregate.reducer == kernel::AlgorithmReduce::RequireOne)
                    {
                        if (accepted++) return ExpressionFault("Aggregate require_one selected multiple values");
                        result = std::move(value);
                        continue;
                    }
                    std::int64_t scaled = 0;
                    MechanismValueKind kind;
                    if (!ToScaled(value.values.front(), scaled, kind)) return ExpressionFault("Aggregate value is outside the numeric range");
                    if (aggregate.reducer == kernel::AlgorithmReduce::Sum)
                    {
                        const auto sum = kernel::FixedAdd(accumulated, scaled);
                        if (!sum) return ExpressionFault("Aggregate sum overflowed");
                        accumulated = sum.scaled;
                    }
                    else if (aggregate.reducer == kernel::AlgorithmReduce::Minimum)
                        accumulated = accepted == 0 ? scaled : std::min(accumulated, scaled);
                    else if (aggregate.reducer == kernel::AlgorithmReduce::Maximum)
                        accumulated = accepted == 0 ? scaled : std::max(accumulated, scaled);
                    else return ExpressionFault("Unknown aggregate reducer");
                    ++accepted;
                }
                if (aggregate.reducer == kernel::AlgorithmReduce::Collect)
                    result.values.emplace_back(std::move(collected));
                else if (accepted == 0 && aggregate.reducer != kernel::AlgorithmReduce::Sum)
                    result = {SemanticStatus::Empty, {}, "Aggregate selected no values"};
                else if (aggregate.reducer != kernel::AlgorithmReduce::RequireOne)
                {
                    MechanismValue value;
                    if (!NumericValue(accumulated, node.type.valueKind, value)) return ExpressionFault("Aggregate result overflowed");
                    result.values.push_back(std::move(value));
                }
                break;
            }
            case kernel::AlgorithmSemanticExpressionKind::SquareRoot:
            {
                auto value = self(self, node.left);
                if (value.status != SemanticStatus::Ok) return value;
                if (value.values.size() != 1) return ExpressionFault("Square root requires one numeric value");
                std::int64_t scaled = 0;
                MechanismValueKind kind;
                if (!ToScaled(value.values.front(), scaled, kind) || scaled < 0)
                    return ExpressionFault("Square root requires a finite nonnegative value");
                const auto root = kernel::FixedSquareRoot(scaled);
                MechanismValue computed;
                if (!root || !NumericValue(root.scaled, MechanismValueKind::Decimal, computed))
                    return ExpressionFault("Square root exceeded the deterministic arithmetic range");
                result.values.push_back(std::move(computed));
                break;
            }
            case kernel::AlgorithmSemanticExpressionKind::ObjectFilter:
            {
                auto object = self(self, node.target);
                auto value = self(self, node.left);
                if (object.status != SemanticStatus::Ok) return object;
                if (value.status != SemanticStatus::Ok) return value;
                if (object.values.size() != 1 || value.values.size() != 1) return ExpressionFault("Object filter requires single operands");
                const auto* members = std::get_if<MechanismValue::Object>(&object.values.front().Read().data);
                if (!members) return ExpressionFault("Object filter requires an Object");
                MechanismValue::Object retained;
                for (const auto& member : *members)
                {
                    if (!ConsumeWork()) return ExpressionFault("Object filter exceeded its instruction budget");
                    const auto* record = std::get_if<MechanismValue::Object>(&member.second.data);
                    bool keep = false;
                    if (!record || !record->count(node.fieldName)
                        || !CompareValues(node.comparisonOperator, record->at(node.fieldName), value.values.front(), keep))
                        return ExpressionFault("Object filter member field is missing or not comparable");
                    if (keep) retained.emplace(member);
                }
                result.values.emplace_back(std::move(retained));
                break;
            }
            case kernel::AlgorithmSemanticExpressionKind::ObjectContains:
            case kernel::AlgorithmSemanticExpressionKind::ObjectSet:
            case kernel::AlgorithmSemanticExpressionKind::ObjectErase:
            case kernel::AlgorithmSemanticExpressionKind::ObjectGet:
            {
                ExpressionResult object = self(self, node.target);
                ExpressionResult key = self(self, node.left);
                if (object.status != SemanticStatus::Ok || key.status != SemanticStatus::Ok)
                {
                    result = object.status != SemanticStatus::Ok ? std::move(object) : std::move(key);
                    break;
                }
                auto* members = object.values.size() == 1
                    ? std::get_if<MechanismValue::Object>(&object.values.front().Read().data) : nullptr;
                const auto* name = key.values.size() == 1
                    ? std::get_if<std::string>(&key.values.front().Read().data) : nullptr;
                if (!members || !name || name->empty())
                {
                    result = ExpressionFault("Object member operation requires an Object and a nonempty String key");
                    break;
                }
                if (node.kind == kernel::AlgorithmSemanticExpressionKind::ObjectContains)
                {
                    result.values.emplace_back(members->find(*name) != members->end());
                    break;
                }
                if (node.kind == kernel::AlgorithmSemanticExpressionKind::ObjectGet)
                {
                    const auto member = members->find(*name);
                    if (member == members->end())
                    {
                        if (node.right == kernel::kInvalidAlgorithmSemanticExpressionNode)
                            result.status = SemanticStatus::Missing;
                        else
                        {
                            result = self(self, node.right);
                            if (result.status == SemanticStatus::Ok
                                && (result.values.size() != 1 || result.values.front().Kind() != node.memberKind))
                                result = ExpressionFault("Object member default does not satisfy its declared value kind");
                        }
                    }
                    else if (member->second.Kind() != node.memberKind)
                        result = ExpressionFault("Object member does not satisfy its declared value kind");
                    else result.values.push_back(SharedMechanismValue::Alias(object.values.front(), member->second));
                    if (node.memberKind == MechanismValueKind::Reference && result.status == SemanticStatus::Ok)
                    {
                        const auto* reference = result.values.size() == 1
                            ? std::get_if<kernel::MechanismReference>(&result.values.front().Read().data) : nullptr;
                        if (!reference || reference->kind != node.memberReferenceKind || reference->type != node.memberReferenceType)
                            result = ExpressionFault("Object Reference does not satisfy its declared reference kind and type");
                    }
                    break;
                }
                if (!ConsumeWork(members->size()))
                {
                    result = ExpressionFault("Object member update exceeded the instruction budget");
                    break;
                }
                MechanismValue updatedObject = object.values.front().Take();
                auto& updatedMembers = std::get<MechanismValue::Object>(updatedObject.data);
                if (node.kind == kernel::AlgorithmSemanticExpressionKind::ObjectSet)
                {
                    ExpressionResult value = self(self, node.right);
                    if (value.status != SemanticStatus::Ok || value.values.size() != 1)
                    {
                        result = value.status != SemanticStatus::Ok ? std::move(value)
                            : ExpressionFault("Object member update requires one value");
                        break;
                    }
                    updatedMembers.insert_or_assign(*name, value.values.front().Take());
                }
                else updatedMembers.erase(*name);
                result.values.push_back(std::move(updatedObject));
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
                    ExpressionResult child = self(self, node.elements[index]);
                    if (child.status != SemanticStatus::Ok
                        || child.values.size() != 1)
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
                        list.push_back(child.values.front().Take());
                    }
                    else
                    {
                        object.emplace(
                            node.objectKeys[index],
                            child.values.front().Take()
                        );
                    }
                }
                if (result.status == SemanticStatus::Ok)
                {
                    result.values.push_back(node.kind
                            == kernel::AlgorithmSemanticExpressionKind::List
                        ? MechanismValue(std::move(list))
                        : MechanismValue(std::move(object)));
                }
                break;
            }
            }
            return result;
            };
            ExpressionResult result = compute();
            std::size_t measuredItems = result.values.size();
            if (semanticProfileSession && result.values.size() == 1)
            {
                const auto& value = result.values.front().Read();
                if (const auto* list = std::get_if<MechanismValue::List>(&value.data)) measuredItems = list->size();
                else if (const auto* object = std::get_if<MechanismValue::Object>(&value.data)) measuredItems = object->size();
            }
            measured.Observe(measuredItems);
            if (!shared[id]) return result;
            cache[id] = std::move(result);
            return *cache[id];
        };
        return evaluate(evaluate, expression.root);
    }

    PredicateResult ComparePredicate(
        const kernel::AlgorithmSemanticExpression& leftExpression,
        const kernel::AlgorithmSemanticExpression& rightExpression,
        kernel::AlgorithmCompareOperator operation
    )
    {
        ExpressionResult left = EvaluateExpression(leftExpression);
        ExpressionResult right = EvaluateExpression(rightExpression);
        if (left.status == SemanticStatus::Fault)
        {
            return {AlgorithmSemanticPredicateOutcome::Fault, left.message};
        }
        if (right.status == SemanticStatus::Fault)
        {
            return {AlgorithmSemanticPredicateOutcome::Fault, right.message};
        }
        if (left.status == SemanticStatus::Missing
            || right.status == SemanticStatus::Missing)
        {
            return {AlgorithmSemanticPredicateOutcome::Missing, {}};
        }
        if (left.status == SemanticStatus::Empty
            || right.status == SemanticStatus::Empty)
        {
            return {AlgorithmSemanticPredicateOutcome::Empty, {}};
        }
        if (left.values.size() != 1 || right.values.size() != 1)
        {
            return {
                AlgorithmSemanticPredicateOutcome::Fault,
                "comparison requires scalar expressions"
            };
        }
        bool matches = false;
        if (!CompareValues(
                operation,
                left.values.front(),
                right.values.front(),
                matches))
        {
            return {
                AlgorithmSemanticPredicateOutcome::Fault,
                "comparison is not defined for these value kinds"
            };
        }
        return {
            matches
                ? AlgorithmSemanticPredicateOutcome::Match
                : AlgorithmSemanticPredicateOutcome::NoMatch,
            {}
        };
    }

    ScopeResult EvaluateGraph(const kernel::AlgorithmSemanticScope& scope)
    {
        FrameCheckpoint checkpoint(*this);
        const auto search = [&]() -> ScopeResult
        {
            if (!scope.graphStart || scope.graphNeighbors.size() != 1 || scope.graphNodeLimit == 0
                || !scope.graphFromSlot || scope.graphFromSlot.value >= frames_.size()
                || !scope.graphNeighbors.front().contextSlot
                || scope.graphNeighbors.front().contextSlot.value >= frames_.size()
                || (scope.graphOrder != kernel::AlgorithmSemanticGraphOrder::Default
                    && scope.graphOrder != kernel::AlgorithmSemanticGraphOrder::DistanceAscending
                    && scope.graphOrder != kernel::AlgorithmSemanticGraphOrder::DistanceDescending))
                return ScopeFault("Graph Scope is not resolved");
            const auto start = EvaluateExpression(*scope.graphStart);
            if (start.status != SemanticStatus::Ok || start.values.size() != 1)
                return ScopeFault("Graph start is unavailable");
            const auto* startReference = std::get_if<kernel::MechanismReference>(&start.values.front().Read().data);
            if (!startReference || startReference->kind != kernel::MechanismReferenceKind::Entity)
                return ScopeFault("Graph start is not an Entity");
            const auto* startEntity = query_.query.Entities().Find(kernel::EntityId{startReference->value});
            if (!startEntity || startReference->type != startEntity->type.value)
                return ScopeFault("Graph start Entity does not exist or has a different type");
            std::optional<std::uint64_t> goal;
            if (scope.graphGoal)
            {
                const auto destination = EvaluateExpression(*scope.graphGoal);
                if (destination.status != SemanticStatus::Ok || destination.values.size() != 1)
                    return ScopeFault("Graph goal is unavailable");
                const auto* reference = std::get_if<kernel::MechanismReference>(&destination.values.front().Read().data);
                const auto* entity = reference && reference->kind == kernel::MechanismReferenceKind::Entity
                    ? query_.query.Entities().Find(kernel::EntityId{reference->value}) : nullptr;
                if (!entity || reference->type != entity->type.value || entity->type != startEntity->type)
                    return ScopeFault("Graph goal Entity does not exist or has a different type");
                goal = entity->id.value;
            }
            using Candidate = std::pair<std::int64_t, std::uint64_t>;
            std::priority_queue<Candidate, std::vector<Candidate>, std::greater<Candidate>> pending;
            std::map<std::uint64_t, std::int64_t> distances{{startEntity->id.value, 0}};
            const auto makeSubject = [&](std::uint64_t identity)
            {
                return ScopeValue{kernel::AlgorithmSemanticScopeSubjectKind::Entity, startEntity->type.value,
                    identity, {}, distances.at(identity)};
            };
            std::map<std::uint64_t, std::uint64_t> parents;
            std::set<std::uint64_t> settled;
            pending.emplace(0, startEntity->id.value);
            ScopeResult result;
            while (!pending.empty())
            {
                if (!ConsumeWork()) return ScopeFault("Graph search exceeded the instruction budget");
                const auto [distance, identity] = pending.top();
                pending.pop();
                if (distance != distances.at(identity) || !settled.insert(identity).second) continue;
                if (goal && identity == *goal)
                {
                    auto cursor = identity;
                    while (cursor != startEntity->id.value)
                    {
                        if (!ConsumeWork()) return ScopeFault("Graph path exceeded the instruction budget");
                        result.values.push_back(makeSubject(cursor));
                        cursor = parents.at(cursor);
                    }
                    if (scope.graphIncludeStart) result.values.push_back(makeSubject(cursor));
                    std::reverse(result.values.begin(), result.values.end());
                    return result;
                }
                if (!goal && (scope.graphIncludeStart || identity != startEntity->id.value))
                    result.values.push_back(makeSubject(identity));
                if (!BindQueryFrame(scope.graphFromSlot.value, makeSubject(identity)))
                    return ScopeFault("Graph context exceeded the instruction budget");
                const auto& neighborScope = scope.graphNeighbors.front();
                auto neighbors = EvaluateScope(neighborScope);
                if (neighbors.status != SemanticStatus::Ok && neighbors.status != SemanticStatus::Empty)
                    return ScopeFault("Graph neighbor query failed: " + neighbors.message);
                for (const auto& neighbor : neighbors.values)
                {
                    if (!ConsumeWork()) return ScopeFault("Graph edges exceeded the instruction budget");
                    if (neighbor.kind != kernel::AlgorithmSemanticScopeSubjectKind::Entity
                        || neighbor.type != startEntity->type.value
                        || !query_.query.Entities().Find(kernel::EntityId{neighbor.id}))
                        return ScopeFault("Graph neighbor is not a live Entity of the start type");
                    std::int64_t cost = kernel::IntegerToInternal(1).scaled;
                    if (scope.graphCost)
                    {
                        if (!BindQueryFrame(neighborScope.contextSlot.value, neighbor))
                            return ScopeFault("Graph cost context exceeded the instruction budget");
                        const auto evaluated = EvaluateExpression(*scope.graphCost);
                        MechanismValueKind kind;
                        if (evaluated.status != SemanticStatus::Ok || evaluated.values.size() != 1
                            || !ToScaled(evaluated.values.front(), cost, kind) || cost < 0)
                            return ScopeFault("Graph edge cost must be present, finite and nonnegative");
                        if (const auto* decimal = std::get_if<double>(&evaluated.values.front().Read().data);
                            decimal && *decimal < 0.0)
                            return ScopeFault("Graph edge cost must be nonnegative before quantization");
                    }
                    if (cost > std::numeric_limits<std::int64_t>::max() - distance)
                        return ScopeFault("Graph path cost overflows");
                    const auto nextDistance = distance + cost;
                    auto found = distances.find(neighbor.id);
                    if (found != distances.end() && nextDistance >= found->second) continue;
                    if (found == distances.end())
                    {
                        if (distances.size() >= scope.graphNodeLimit)
                            return ScopeFault("Graph node limit exceeded; partial results are not returned");
                        distances.emplace(neighbor.id, nextDistance);
                    }
                    else found->second = nextDistance;
                    parents.insert_or_assign(neighbor.id, identity);
                    pending.emplace(nextDistance, neighbor.id);
                }
            }
            if (goal) result.values.clear();
            return result;
        };
        auto result = search();
        if (result.status != SemanticStatus::Ok) return result;
        result.ordered = scope.graphGoal.has_value()
            || scope.graphOrder != kernel::AlgorithmSemanticGraphOrder::Default;
        if (scope.graphOrder != kernel::AlgorithmSemanticGraphOrder::Default)
        {
            for (auto width = result.values.size(); width > 1; width = width / 2 + width % 2)
                if (!ConsumeWork(result.values.size()))
                    return ScopeFault("Graph ordering exceeded the instruction budget");
            std::sort(result.values.begin(), result.values.end(),
                [&scope](const ScopeValue& first, const ScopeValue& second) {
                    if (first.graphDistance != second.graphDistance)
                        return scope.graphOrder == kernel::AlgorithmSemanticGraphOrder::DistanceAscending
                            ? first.graphDistance < second.graphDistance : first.graphDistance > second.graphDistance;
                    return first.id < second.id;
                });
        }
        return result;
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

    // Pure reads that cannot observe the candidate being walked, so one
    // evaluation yields the value -- and the cost -- every candidate sees.
    static bool IsCandidateIndependent(const kernel::AlgorithmSemanticExpression& expression,
        kernel::AlgorithmContextSlotId slot)
    {
        if (expression.root >= expression.nodes.size()) return false;
        for (const auto& node : expression.nodes)
        {
            switch (node.kind)
            {
            case kernel::AlgorithmSemanticExpressionKind::Constant:
            case kernel::AlgorithmSemanticExpressionKind::TemplateParameter:
            case kernel::AlgorithmSemanticExpressionKind::ScopeValue:
            case kernel::AlgorithmSemanticExpressionKind::Field:
            case kernel::AlgorithmSemanticExpressionKind::ObjectGet:
            case kernel::AlgorithmSemanticExpressionKind::ObjectContains:
                break;
            default:
                return false;
            }
            if (node.contextSlot == slot || node.aggregate || node.readPath || node.compiledReadPath)
                return false;
        }
        return true;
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
        if (IsSelfReference(*left, scope.contextSlot) && IsCandidateIndependent(*right, scope.contextSlot))
        {
            shape.other = right;
            return shape;
        }
        if (IsSelfReference(*right, scope.contextSlot) && IsCandidateIndependent(*left, scope.contextSlot))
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
        const std::uint64_t otherWork = query_.budget.Report().instructionsConsumed
            - budgetBefore.Report().instructionsConsumed;
        const bool usable = !budgetExceeded_ && other.status == SemanticStatus::Ok && other.values.size() == 1
            && std::holds_alternative<kernel::MechanismReference>(other.values.front().Read().data);
        query_.budget = budgetBefore;
        budgetExceeded_ = exceededBefore;
        currentSpan_ = spanBefore;
        if (!usable) return std::nullopt;
        const MechanismValue& otherValue = other.values.front().Read();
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

    ScopeResult EvaluateScope(const kernel::AlgorithmSemanticScope& scope)
    {
        SemanticProfileSpan measured(SemanticProfileStage::Scope,
            scope.sourceSpan.IsKnown() ? scope.sourceSpan : currentSpan_, static_cast<std::uint32_t>(scope.root));
        ScopeResult output;
        if (!ConsumeWork())
        {
            return ScopeFault(
                "Semantic Scope exceeded the instruction budget"
            );
        }
        const auto cacheKey = FieldScopeKey(scope);
        const auto cacheGeneration = cacheKey && staging_
            ? staging_->WatchComponentField(kernel::ComponentTypeId{std::get<1>(*cacheKey)},
                kernel::ComponentFieldSlotId{std::get<2>(*cacheKey)})
            : std::pair<std::uint64_t, std::uint64_t>{};
        const auto workBefore = query_.budget.Report().instructionsConsumed;
        const bool saveFrame = frameCheckpoint_ && frameCheckpoint_->saved.count(scope.contextSlot.value) == 0;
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
                        return ScopeFault("Scope filter context exceeded the instruction budget");
                    measured.CacheHit();
                    measured.Observe(entry.result.values.size());
                    return entry.result;
                }
            }
        }
        else if (auto identity = EvaluateIdentityLookup(scope, saveFrame))
        {
            measured.CacheHit();
            measured.Observe(identity->values.size());
            return std::move(*identity);
        }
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
            output = EvaluateGraph(scope);
            if (output.status != SemanticStatus::Ok) return output;
            break;
        case kernel::AlgorithmSemanticScopeRootKind::Invocation:
            if (query_.instance == nullptr)
            {
                return ScopeUnavailable(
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
                return ScopeUnavailable(
                    "Scope root 'subject' names what a Query Binding was "
                    "asked about, and this context has none"
                );
            }
            if (staging_ && !SubjectType(*query_.subject))
            {
                output.status = SemanticStatus::Missing;
                return output;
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
                return output;
            }
            output.values.push_back(*value);
            break;
        }
        case kernel::AlgorithmSemanticScopeRootKind::Role:
        {
            if (scope.contextRole)
            {
                output = EvaluateContextRole(scope);
                if (output.status != SemanticStatus::Ok) return output;
                break;
            }
            if (query_.instance == nullptr)
            {
                return ScopeUnavailable(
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
                return output;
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
                return output;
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
            const auto& definitions = query_.catalog.StaticDefinitions();
            for (const std::size_t index
                : query_.catalog.StaticDefinitionIndexesOfType(
                    scope.staticDefinitionType))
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
            if (!scope.collection) return ScopeFault("Collection Scope has no expression");
            auto collection = EvaluateExpression(*scope.collection);
            if (collection.status != SemanticStatus::Ok)
            {
                output.status = collection.status;
                output.message = collection.message;
                return output;
            }
            if (collection.values.size() != 1) return ScopeFault("Collection Scope requires one collection");
            // Each element is wrapped once; the value is a structurally
            // shared copy, so no element subtree is duplicated.
            const auto append = [&](MechanismValue key, const MechanismValue& value) {
                const auto ordinal = static_cast<std::uint64_t>(output.values.size());
                MechanismValue::Object entry;
                entry.emplace("key", std::move(key));
                entry.emplace("value", value);
                output.values.push_back({kernel::AlgorithmSemanticScopeSubjectKind::Value, 0, ordinal,
                    MechanismValue(std::move(entry))});
            };
            if (const auto* list = std::get_if<MechanismValue::List>(&collection.values.front().Read().data))
            {
                if (!ConsumeWork(list->size())) return ScopeFault("Collection Scope exceeded the instruction budget");
                output.values.reserve(list->size());
                for (std::size_t index = 0; index < list->size(); ++index)
                    append(MechanismValue(static_cast<std::int64_t>(index)), (*list)[index]);
            }
            else if (const auto* object = std::get_if<MechanismValue::Object>(&collection.values.front().Read().data))
            {
                if (!ConsumeWork(object->size())) return ScopeFault("Collection Scope exceeded the instruction budget");
                output.values.reserve(object->size());
                for (const auto& entry : *object) append(MechanismValue(entry.first), entry.second);
            }
            else return ScopeFault("Collection Scope requires a List or Object");
            break;
        }
        }
        if (output.values.size() > 1
            && !ConsumeWork(output.values.size() - 1))
        {
            return ScopeFault(
                "Semantic Scope expansion exceeded the instruction budget"
            );
        }
        for (const kernel::AlgorithmSemanticScopeStep& step : scope.steps)
        {
            std::vector<ScopeValue> reached;
            using Identity = std::tuple<kernel::AlgorithmSemanticScopeSubjectKind, std::uint64_t, std::uint64_t>;
            std::set<Identity> expanded;
            std::set<Identity> reachedIdentities;
            const auto appendReached = [&](ScopeValue value) {
                if (reachedIdentities.emplace(value.kind, value.type, value.id).second)
                    reached.push_back(std::move(value));
            };
            for (const ScopeValue& value : output.values)
            {
                if (!ConsumeWork())
                    return ScopeFault("Semantic Scope frontier exceeded the instruction budget");
                if (!expanded.emplace(value.kind, value.type, value.id).second) continue;
                if (step.kind
                    == kernel::AlgorithmSemanticScopeStepKind
                        ::RelationEndpoint)
                {
                    if (!ConsumeWork())
                        return ScopeFault("Semantic Scope traversal exceeded the instruction budget");
                    if (value.kind
                        != kernel::AlgorithmSemanticScopeSubjectKind::Relation)
                    {
                        return ScopeFault(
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
                        return ScopeFault(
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
                        return ScopeFault(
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
                    return ScopeFault(
                        "Relation traversal received a non-Entity value"
                    );
                }
                if (!step.additionalRelations.empty() && !ConsumeWork(step.additionalRelations.size()))
                    return ScopeFault("Semantic relation alternatives exceeded the instruction budget");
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
                        for (const kernel::RelationId edge : edges)
                        {
                            if (!ConsumeWork())
                                return ScopeFault("Semantic Scope traversal exceeded the instruction budget");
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
        if (!output.ordered) std::sort(
            output.values.begin(),
            output.values.end(),
            [](const ScopeValue& first, const ScopeValue& second)
            {
                if (first.kind != second.kind) return first.kind < second.kind;
                if (first.type != second.type) return first.type < second.type;
                return first.id < second.id;
            }
        );
        output.values.erase(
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
                    return ScopeFault("Scope type validation exceeded the instruction budget");
                if (value.kind != kernel::AlgorithmSemanticScopeSubjectKind::Entity
                    || value.type != scope.requiredEntityType.value
                    || SubjectType(value) != std::optional<std::uint64_t>(scope.requiredEntityType.value))
                    return ScopeFault("Scope does not satisfy its required Entity type");
            }
        }
        if (!scope.filters.empty() || !scope.predicates.empty())
        {
            std::vector<ScopeValue> filtered;
            for (const ScopeValue& value : output.values)
            {
                if (!BindQueryFrame(scope.contextSlot.value, value))
                    return ScopeFault("Scope filter context exceeded the instruction budget");
                bool keep = true;
                for (const kernel::AlgorithmSemanticScopeFilter& filter
                    : scope.filters)
                {
                    PredicateResult match = ComparePredicate(
                        filter.left,
                        filter.right,
                        filter.compare
                    );
                    if (match.outcome
                        == AlgorithmSemanticPredicateOutcome::Fault)
                    {
                        return ScopeFault(match.message);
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
                            return ScopeFault("Scope predicate context exceeded the instruction budget");
                        const auto match = EvaluatePredicate(predicate);
                        if (match.outcome == AlgorithmSemanticPredicateOutcome::Fault)
                            return ScopeFault(match.message);
                        if (match.outcome != AlgorithmSemanticPredicateOutcome::Match)
                        {
                            keep = false;
                            break;
                        }
                    }
                }
                if (keep) filtered.push_back(value);
            }
            output.values = std::move(filtered);
        }
        const std::size_t count = output.values.size();
        if ((scope.type.cardinality
                == kernel::AlgorithmSemanticCardinality::ExactlyOne
                && count != 1)
            || (scope.type.cardinality
                == kernel::AlgorithmSemanticCardinality::ZeroOrOne
                && count > 1))
        {
            return ScopeFault(
                "Scope runtime cardinality differs from its static contract"
            );
        }
        if (count == 0) output.status = SemanticStatus::Empty;
        measured.Observe(count);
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
                const auto work = query_.budget.Report().instructionsConsumed - workBefore - (saveFrame && last ? 1 : 0);
                fieldScopes_.emplace(*cacheKey, CachedFieldScope{cacheGeneration, output, std::move(last), work});
                fieldScopeItems_ += count;
            }
        }
        return output;
    }

    PredicateResult EvaluatePredicate(
        const kernel::AlgorithmSemanticPredicate& predicate
    )
    {
        predicateSpan_ = predicate.sourceSpan;
        if (!ConsumeWork())
        {
            return {
                AlgorithmSemanticPredicateOutcome::Fault,
                "Semantic Trigger exceeded the instruction budget"
            };
        }
        switch (predicate.kind)
        {
        case kernel::AlgorithmSemanticPredicateKind::Literal:
            return {
                predicate.literal
                    ? AlgorithmSemanticPredicateOutcome::Match
                    : AlgorithmSemanticPredicateOutcome::NoMatch,
                {}
            };
        case kernel::AlgorithmSemanticPredicateKind::Compare:
            return ComparePredicate(
                predicate.left,
                predicate.right,
                predicate.compare
            );
        case kernel::AlgorithmSemanticPredicateKind::And:
        {
            AlgorithmSemanticPredicateOutcome unresolved =
                AlgorithmSemanticPredicateOutcome::Match;
            for (const auto& child : predicate.children)
            {
                PredicateResult result = EvaluatePredicate(child);
                if (result.outcome == AlgorithmSemanticPredicateOutcome::Fault
                    || result.outcome
                        == AlgorithmSemanticPredicateOutcome::NoMatch)
                {
                    return result;
                }
                if (result.outcome
                    != AlgorithmSemanticPredicateOutcome::Match)
                {
                    unresolved = MergeIndeterminate(
                        unresolved,
                        result.outcome
                    );
                }
            }
            return {unresolved, {}};
        }
        case kernel::AlgorithmSemanticPredicateKind::Or:
        {
            AlgorithmSemanticPredicateOutcome unresolved =
                AlgorithmSemanticPredicateOutcome::NoMatch;
            for (const auto& child : predicate.children)
            {
                PredicateResult result = EvaluatePredicate(child);
                if (result.outcome == AlgorithmSemanticPredicateOutcome::Fault
                    || result.outcome == AlgorithmSemanticPredicateOutcome::Match)
                {
                    return result;
                }
                if (result.outcome
                    != AlgorithmSemanticPredicateOutcome::NoMatch)
                {
                    unresolved = MergeIndeterminate(
                        unresolved,
                        result.outcome
                    );
                }
            }
            return {unresolved, {}};
        }
        case kernel::AlgorithmSemanticPredicateKind::Not:
        {
            PredicateResult result = EvaluatePredicate(
                predicate.children.front()
            );
            if (result.outcome == AlgorithmSemanticPredicateOutcome::Match)
                result.outcome = AlgorithmSemanticPredicateOutcome::NoMatch;
            else if (result.outcome
                == AlgorithmSemanticPredicateOutcome::NoMatch)
                result.outcome = AlgorithmSemanticPredicateOutcome::Match;
            return result;
        }
        case kernel::AlgorithmSemanticPredicateKind::Exists:
        case kernel::AlgorithmSemanticPredicateKind::All:
        case kernel::AlgorithmSemanticPredicateKind::Count:
        {
            ScopeResult scope = EvaluateScope(*predicate.scope);
            if (scope.status == SemanticStatus::Fault)
            {
                return {AlgorithmSemanticPredicateOutcome::Fault, scope.message};
            }
            if (scope.status == SemanticStatus::Missing)
            {
                return {AlgorithmSemanticPredicateOutcome::Missing, {}};
            }
            std::uint64_t matches = 0;
            AlgorithmSemanticPredicateOutcome unresolved =
                AlgorithmSemanticPredicateOutcome::NoMatch;
            for (const ScopeValue& value : scope.values)
            {
                if (!BindQueryFrame(predicate.scope->contextSlot.value, value))
                    return {AlgorithmSemanticPredicateOutcome::Fault, "Predicate context exceeded the instruction budget"};
                PredicateResult child = predicate.children.empty()
                    ? PredicateResult{
                        AlgorithmSemanticPredicateOutcome::Match, {}}
                    : EvaluatePredicate(predicate.children.front());
                if (child.outcome == AlgorithmSemanticPredicateOutcome::Fault)
                {
                    return child;
                }
                if (child.outcome == AlgorithmSemanticPredicateOutcome::Match)
                {
                    ++matches;
                    if (predicate.kind
                        == kernel::AlgorithmSemanticPredicateKind::Exists)
                    {
                        return child;
                    }
                }
                else if (child.outcome
                    != AlgorithmSemanticPredicateOutcome::NoMatch)
                {
                    unresolved = MergeIndeterminate(
                        unresolved,
                        child.outcome
                    );
                }
                if (predicate.kind
                        == kernel::AlgorithmSemanticPredicateKind::All
                    && child.outcome
                        == AlgorithmSemanticPredicateOutcome::NoMatch)
                {
                    return child;
                }
            }
            if (predicate.kind
                == kernel::AlgorithmSemanticPredicateKind::Exists)
            {
                return {
                    unresolved != AlgorithmSemanticPredicateOutcome::NoMatch
                        ? unresolved
                        : AlgorithmSemanticPredicateOutcome::NoMatch,
                    {}
                };
            }
            if (predicate.kind == kernel::AlgorithmSemanticPredicateKind::All)
            {
                return {
                    unresolved != AlgorithmSemanticPredicateOutcome::NoMatch
                        ? unresolved
                        : AlgorithmSemanticPredicateOutcome::Match,
                    {}
                };
            }
            if (unresolved != AlgorithmSemanticPredicateOutcome::NoMatch)
            {
                return {unresolved, {}};
            }
            const bool atLeast = matches >= predicate.minimumCount;
            const bool atMost = !predicate.maximumCount
                || matches <= *predicate.maximumCount;
            return {
                atLeast && atMost
                    ? AlgorithmSemanticPredicateOutcome::Match
                    : AlgorithmSemanticPredicateOutcome::NoMatch,
                {}
            };
        }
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
            return {
                count >= predicate.minimumCount
                    ? AlgorithmSemanticPredicateOutcome::Match
                    : AlgorithmSemanticPredicateOutcome::NoMatch,
                {}
            };
        }
        case kernel::AlgorithmSemanticPredicateKind::ScheduledEventTypeEquals:
            return {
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
                return {
                    AlgorithmSemanticPredicateOutcome::Fault,
                    "predicate reads the deterministic RNG, and this context "
                    "has none"
                };
            }
            return {
                FindRng(predicate.rngStream) != nullptr
                        && PreviewRng(
                            predicate.rngStream,
                            predicate.rngOffset) % predicate.rngModulo
                            == predicate.rngEquals
                    ? AlgorithmSemanticPredicateOutcome::Match
                    : AlgorithmSemanticPredicateOutcome::NoMatch,
                {}
            };
        }
        return {AlgorithmSemanticPredicateOutcome::Fault, "unknown predicate"};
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

    BytecodeTransactionOutcome ExecuteEffect(
        const kernel::AlgorithmSemanticEffect& effect
    )
    {
        currentSpan_ = effect.sourceSpan;
        if (invocation_ == nullptr && !staging_)
        {
            return ExecutionFailure(
                "Semantic Effects need an Algorithm invocation, and this "
                "context is a Query"
            );
        }
        if (staging_ && effect.kind == kernel::AlgorithmSemanticEffectKind::CompatibilityInstruction)
            return ExecutionFailure("legacy bytecode requires an Algorithm invocation");
        if (!ConsumeWork())
        {
            return ExecutionFailure(
                "Semantic Effect exceeded the instruction budget"
            );
        }
        const ScopeValue* target = effect.broadcastTarget
            ? nullptr
            : Frame(effect.targetContextSlot);
        if (!effect.broadcastTarget && target == nullptr)
        {
            return ExecutionFailure(
                "Semantic Effect target context is missing"
            );
        }
        BytecodeTransactionOutcome output;
        const std::uint64_t tick = staging_ ? staging_->Tick() : invocation_->tick;
        if (effect.kind
            == kernel::AlgorithmSemanticEffectKind::CompatibilityInstruction)
        {
            if (!effect.compiledOperation)
                return ExecutionFailure("Semantic compatibility Effect has no compiled operation");
            return EmitBytecodeTransaction(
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
            ExpressionResult evaluated = EvaluateExpression(*effect.operand);
            if (evaluated.status != SemanticStatus::Ok
                || evaluated.values.size() != 1)
            {
                return ExecutionFailure(evaluated.message.empty()
                    ? "Semantic Effect operand is not a scalar value"
                    : evaluated.message);
            }
            operand = std::move(evaluated.values.front());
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
                MechanismValue next;
                if (!AddValues(
                        selfValues_[effect.mechanismField.value],
                        operand,
                        next))
                {
                    return ExecutionFailure(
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
                return ExecutionFailure(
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
                return ExecutionFailure("instantiate Entity requires staged execution and a positive Integer ordinal");
            output.commands.push_back(kernel::WorldCommand::InstantiateEntity(effect.entityDefinition,
                static_cast<std::uint64_t>(*ordinal)));
            break;
        }
        case kernel::AlgorithmSemanticEffectKind::AddRelation:
        {
            const ScopeValue* source = Frame(effect.sourceContextSlot);
            if (source == nullptr)
            {
                return ExecutionFailure(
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
                if (!source) return ExecutionFailure("remove Relation Effect source context is missing");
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
            return InvokeContext(effect, *target, operand);
        case kernel::AlgorithmSemanticEffectKind::CallContext:
        {
            if (staging_ && !staging_->Flush()) return ExecutionFailure("staged component writes were rejected");
            if (tick > std::numeric_limits<std::uint64_t>::max() - effect.dueTickOffset)
                return ExecutionFailure("context call due tick overflowed");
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
                    if (!value) return ExecutionFailure("context call explicit subject is missing");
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
                        if (!ConsumeWork()) return ExecutionFailure("context call roles exceeded their budget");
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
                    return ExecutionFailure("context call eligibility is indeterminate: " + eligibility.message);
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
                return ExecutionFailure(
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
                return ExecutionFailure(
                    "cancel Events Effect exceeded the instruction budget"
                );
            }
            break;
        }
        case kernel::AlgorithmSemanticEffectKind::SampleInteger:
        {
            const auto* upper = std::get_if<std::int64_t>(&operand.Read().data);
            if (!upper || *upper <= 0 || effect.resultContextSlot.value >= frames_.size())
                return ExecutionFailure("integer sampling requires a positive Integer upper bound and bound result slot");
            std::uint64_t selected = 0, consumed = 0;
            const auto error = SampleRng(effect.rngStream, static_cast<std::uint64_t>(*upper), selected, consumed);
            if (!error.empty()) return ExecutionFailure(error);
            auto advance = effect;
            advance.kind = kernel::AlgorithmSemanticEffectKind::AdvanceRngStream;
            advance.operand.reset();
            advance.rngCount = consumed;
            auto result = ExecuteEffect(advance);
            if (!result) return result;
            frames_[effect.resultContextSlot.value] = ScopeValue{
                kernel::AlgorithmSemanticScopeSubjectKind::Value, 0, 0, MechanismValue(static_cast<std::int64_t>(selected))};
            return result;
        }
        case kernel::AlgorithmSemanticEffectKind::CreateRngStream:
            if (!staging_)
            {
                if (FindRng(effect.rngStream)) return ExecutionFailure("create RNG Effect references an existing stream");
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
                return ExecutionFailure(
                    "advance RNG Effect references a missing stream"
                );
            }
            if (effect.rngCount > std::numeric_limits<std::uint64_t>::max() - stream->drawCount)
                return ExecutionFailure("advance RNG Effect draw count overflows");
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
                return ExecutionFailure(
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
                return ExecutionFailure("staged world rejected Effect (status "
                    + std::to_string(static_cast<int>(applied.status)) + ", command "
                    + std::to_string(applied.commandIndex) + ")");
        }
        if (effect.kind == kernel::AlgorithmSemanticEffectKind::InstantiateEntity)
        {
            const auto identity = kernel::StableEntityId(effect.entityDefinition,
                static_cast<std::uint64_t>(std::get<std::int64_t>(operand.Read().data)));
            const auto* entity = staging_->Query().Entities().Find(identity);
            if (!entity) return ExecutionFailure("instantiated Entity is absent from the staged world");
            frames_[effect.resultContextSlot.value] = ScopeValue{
                kernel::AlgorithmSemanticScopeSubjectKind::Entity, entity->type.value, identity.value, {}};
        }
        return output;
    }

    BytecodeTransactionOutcome ExecuteWeighted(
        const kernel::AlgorithmSemanticEffectBlock& block
    )
    {
        currentSpan_ = block.sourceSpan;
        if (!block.selectionStream || block.weights.empty() || block.weights.size() != block.blocks.size()
            || !block.effects.empty() || !block.sequence.empty())
            return ExecutionFailure("weighted selection has an invalid stream or branch layout");
        std::uint64_t total = 0;
        for (const auto weight : block.weights)
        {
            if (!ConsumeWork()) return ExecutionFailure("weighted selection exceeded the instruction budget");
            if (weight > std::numeric_limits<std::uint64_t>::max() - total)
                return ExecutionFailure("weighted selection total overflows");
            total += weight;
        }
        if (total == 0) return ExecutionFailure("weighted selection requires a positive total weight");
        std::uint64_t consumed = 0;
        std::uint64_t selected = 0;
        const auto error = SampleRng(block.selectionStream, total, selected, consumed);
        if (!error.empty()) return ExecutionFailure(error);
        std::size_t branch = 0;
        for (; branch < block.weights.size(); ++branch)
        {
            if (!ConsumeWork()) return ExecutionFailure("weighted selection exceeded the instruction budget");
            if (selected < block.weights[branch]) break;
            selected -= block.weights[branch];
        }
        if (branch == block.blocks.size()) return ExecutionFailure("weighted selection found no branch");
        kernel::AlgorithmSemanticEffect advance;
        advance.kind = kernel::AlgorithmSemanticEffectKind::AdvanceRngStream;
        advance.rngStream = block.selectionStream;
        advance.rngCount = consumed;
        advance.targetContextSlot = block.scope.contextSlot;
        advance.sourceSpan = block.sourceSpan;
        advance.resolved = true;
        auto output = ExecuteEffect(advance);
        if (!output) return output;
        auto effects = ExecuteBlock(block.blocks[branch]);
        if (!effects) return effects;
        output.commands.insert(output.commands.end(), std::make_move_iterator(effects.commands.begin()),
            std::make_move_iterator(effects.commands.end()));
        return output;
    }

    BytecodeTransactionOutcome ExecuteTemplateCall(
        const kernel::AlgorithmSemanticTemplateCall& call,
        kernel::AlgorithmSourceSpan callSpan
    )
    {
        currentSpan_ = callSpan;
        if (!call.definition || !call.program
            || call.arguments.size() != call.definition->parameterTypes.size()
            || call.program->contextSlotCount == 0
            || call.captures.size() >= call.program->contextSlotCount)
            return ExecutionFailure("template call is unresolved or has invalid parameters or captures");
        std::size_t callDepth = call.definition->CallDepthCost();
        for (const auto* active : activeTemplates_) callDepth += active->CallDepthCost();
        if (callDepth > 32
            || std::find(activeTemplates_.begin(), activeTemplates_.end(), call.definition.get())
                != activeTemplates_.end())
            return ExecutionFailure("template call contains a cycle or exceeds depth limit (32)");
        // Charged as if the call captured every caller context: the ones the
        // enclosing calls saw plus the ones this caller bound, then the
        // callee's target and own slots.
        const std::size_t visible = legacyVisible_ + call.legacyLocalCount;
        if (!ConsumeWork()
            || !ConsumeWork(visible + (call.program->contextSlotCount - call.captures.size())))
            return ExecutionFailure("template call frames exceeded the instruction budget");
        std::vector<MechanismValue> parameters;
        parameters.reserve(call.arguments.size());
        for (std::size_t index = 0; index < call.arguments.size(); ++index)
        {
            auto argument = EvaluateExpression(call.arguments[index]);
            currentSpan_ = callSpan;
            if (argument.status != SemanticStatus::Ok || argument.values.size() != 1)
                return ExecutionFailure(argument.message.empty()
                    ? "template argument is missing or is not exactly one value" : argument.message);
            const auto expected = call.definition->parameterTypes[index];
            if ((expected != MechanismValueKind::Integer && expected != MechanismValueKind::Decimal
                    && expected != MechanismValueKind::String && expected != MechanismValueKind::Boolean)
                || argument.values.front().Kind() != expected)
                return ExecutionFailure("template argument does not exactly match its parameter type");
            parameters.push_back(argument.values.front().Take());
        }
        const auto* target = Frame(call.targetContextSlot);
        if (!target) return ExecutionFailure("template target context is missing");
        Frames localFrames(call.program->contextSlotCount);
        localFrames[0] = *target;
        for (std::size_t index = 0; index < call.captures.size(); ++index)
        {
            const auto slot = call.captures[index];
            if (!slot || slot.value >= frames_.size())
                return ExecutionFailure("template capture slot is outside the caller frame");
            localFrames[index + 1] = frames_[slot.value];
        }
        activeTemplates_.push_back(call.definition.get());
        struct TemplateFrameGuard
        {
            SemanticExecutor& executor;
            Frames callerFrames;
            const std::vector<MechanismValue>* callerParameters;
            FrameCheckpoint* callerCheckpoint;
            std::size_t callerVisible;
            ~TemplateFrameGuard()
            {
                executor.frames_ = std::move(callerFrames);
                executor.templateParameters_ = callerParameters;
                executor.frameCheckpoint_ = callerCheckpoint;
                executor.legacyVisible_ = callerVisible;
                executor.activeTemplates_.pop_back();
            }
        } guard{*this, std::move(frames_), templateParameters_, frameCheckpoint_, legacyVisible_};
        frames_ = std::move(localFrames);
        templateParameters_ = &parameters;
        frameCheckpoint_ = nullptr;
        legacyVisible_ = visible;
        auto result = ExecuteBlock(call.program->body);
        if (!result)
        {
            if (!result.sourceSpan.IsKnown())
                result.sourceSpan = call.definition->body.sourceSpan.IsKnown()
                    ? call.definition->body.sourceSpan : callSpan;
            const auto location = [](const kernel::AlgorithmSourceSpan& span) {
                return std::to_string(span.begin.source) + ":" + std::to_string(span.begin.line)
                    + ":" + std::to_string(span.begin.column) + "@" + std::to_string(span.begin.offset);
            };
            result.message += " [template '" + call.definition->identity + "' called at "
                + location(callSpan) + ", defined at " + location(call.definition->body.sourceSpan) + "]";
        }
        else currentSpan_ = callSpan;
        return result;
    }

    BytecodeTransactionOutcome ExecuteBlock(
        const kernel::AlgorithmSemanticEffectBlock& block
    )
    {
        SemanticProfileSpan measured(SemanticProfileStage::Block, block.sourceSpan);
        currentSpan_ = block.sourceSpan;
        if (invocation_ == nullptr && !staging_)
        {
            return ExecutionFailure(
                "Semantic Effect blocks need an Algorithm invocation, and "
                "this context is a Query"
            );
        }
        if (block.effects.size() == 1
            && block.effects.front().kind
                == kernel::AlgorithmSemanticEffectKind::
                    CompatibilityInstruction
            && block.blocks.empty() && !block.templateCall)
        {
            if (staging_)
                return ExecutionFailure("legacy bytecode requires an Algorithm invocation");
            if (!ConsumeWork())
            {
                return ExecutionFailure(
                    "Semantic compatibility Effect exceeded the instruction "
                    "budget"
                );
            }
            if (!block.effects.front().compiledOperation)
                return ExecutionFailure("Semantic compatibility Effect has no compiled operation");
            const kernel::AlgorithmBytecodeInstruction& instruction =
                *block.effects.front().compiledOperation;
            if (!EvaluateBytecodeConditions(
                    instruction,
                    *invocation_,
                    selfValues_))
            {
                return {};
            }
            return EmitBytecodeTransaction(
                instruction,
                *invocation_,
                invocation_->instance,
                selfValues_,
                lifecycle_
            );
        }
        ScopeResult scope = EvaluateScope(block.scope);
        measured.Observe(scope.values.size());
        if (scope.status == SemanticStatus::Fault)
        {
            return ExecutionFailure(scope.message);
        }
        if (scope.values.size() < block.minimumMatches
            || (block.maximumMatches && scope.values.size() > *block.maximumMatches))
            return ExecutionFailure("Effect Scope does not satisfy its declared match count");
        if (scope.status == SemanticStatus::Missing
            || scope.status == SemanticStatus::Empty)
        {
            if (staging_ && scope.status == SemanticStatus::Missing)
                return ExecutionFailure("contextual Effect target is missing");
            return {};
        }
        BytecodeTransactionOutcome output;
        if (!block.scope.contextSlot || block.scope.contextSlot.value >= frames_.size())
            return ExecutionFailure("Effect Scope context slot is outside the program frame");
        for (const ScopeValue& value : scope.values)
        {
            frames_[block.scope.contextSlot.value] = value;
            // Back to the block: an effect or a nested block ran on the
            // previous scope value and left its own span behind, so a trigger
            // that faults on this one would otherwise be reported against
            // whatever ran last.
            currentSpan_ = block.sourceSpan;
            if (block.trigger)
            {
                PredicateResult trigger = EvaluatePredicate(*block.trigger);
                if (trigger.outcome == AlgorithmSemanticPredicateOutcome::Fault)
                {
                    return ExecutionFailure(trigger.message);
                }
                if (trigger.outcome != AlgorithmSemanticPredicateOutcome::Match)
                {
                    if (block.requireTrigger)
                        return ExecutionFailure("Effect required Trigger is not satisfied");
                    if (staging_
                        && trigger.outcome != AlgorithmSemanticPredicateOutcome::NoMatch)
                        return ExecutionFailure("contextual Effect trigger is indeterminate");
                    continue;
                }
            }
            if (block.templateCall)
            {
                auto called = ExecuteTemplateCall(*block.templateCall, block.sourceSpan);
                if (!called) return called;
                output.commands.insert(output.commands.end(), std::make_move_iterator(called.commands.begin()),
                    std::make_move_iterator(called.commands.end()));
                continue;
            }
            if (block.selectionStream || !block.weights.empty())
            {
                auto selection = ExecuteWeighted(block);
                if (!selection) return selection;
                output.commands.insert(output.commands.end(), std::make_move_iterator(selection.commands.begin()),
                    std::make_move_iterator(selection.commands.end()));
                continue;
            }
            const auto runStep = [this, &block](
                kernel::AlgorithmSemanticEffectBlock::Step step)
            {
                return step.kind
                    == kernel::AlgorithmSemanticEffectBlock::StepKind::Effect
                    ? ExecuteEffect(block.effects[step.index])
                    : ExecuteBlock(block.blocks[step.index]);
            };
            const auto appendStep = [&output, &runStep](
                kernel::AlgorithmSemanticEffectBlock::Step step)
            {
                BytecodeTransactionOutcome next = runStep(step);
                if (!next)
                {
                    output = std::move(next);
                    return false;
                }
                output.commands.insert(
                    output.commands.end(),
                    std::make_move_iterator(next.commands.begin()),
                    std::make_move_iterator(next.commands.end())
                );
                return true;
            };
            if (!block.sequence.empty())
            {
                for (const auto& step : block.sequence)
                {
                    if (!appendStep(step)) return output;
                }
            }
            else
            {
                for (std::size_t index = 0; index < block.effects.size();
                    ++index)
                {
                    if (!appendStep({
                            kernel::AlgorithmSemanticEffectBlock::StepKind::Effect,
                            index})) return output;
                }
                for (std::size_t index = 0; index < block.blocks.size();
                    ++index)
                {
                    if (!appendStep({
                            kernel::AlgorithmSemanticEffectBlock::StepKind::Block,
                            index})) return output;
                }
            }
        }
        return output;
    }

    const kernel::AlgorithmSemanticProgram& program_;
    // What Scope, Expression and Predicate read. Always present.
    SemanticQueryContext query_;
    const AlgorithmInvocationContext* invocation_ = nullptr;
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
    std::map<const kernel::AlgorithmSemanticExpression*, std::vector<bool>> expressionShares_;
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
    const SemanticQueryContext& context
)
{
    kernel::AlgorithmSemanticProgram program;
    program.resolved = predicate.resolved;
    program.contextSlotCount = predicate.contextSlotCount;
    std::vector<kernel::MechanismValue> selfValues;
    kernel::MechanismLifecycleState lifecycle =
        kernel::MechanismLifecycleState::Active;
    return SemanticExecutor(program, context, selfValues, lifecycle)
        .EvaluatePredicateStandalone(predicate);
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
    kernel::AlgorithmSemanticProgram program;
    program.resolved = effects.resolved;
    program.contextSlotCount = effects.contextSlotCount;
    std::vector<kernel::MechanismValue> selfValues;
    kernel::MechanismLifecycleState lifecycle = kernel::MechanismLifecycleState::Active;
    return staging.Complete(SemanticExecutor(program, query, selfValues, lifecycle, &staging)
        .LowerContextEffects(effects));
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
