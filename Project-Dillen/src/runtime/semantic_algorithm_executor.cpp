#include "semantic_algorithm_executor.hpp"

#include <algorithm>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <utility>

#include "algorithm_runtime.hpp"
#include "fixed_point.hpp"
#include "read_path.hpp"
#include "world_transaction_executor.hpp"

namespace dillen::runtime {

namespace {

using kernel::AlgorithmSemanticPredicateOutcome;
using kernel::MechanismValue;
using kernel::MechanismValueKind;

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
    std::vector<MechanismValue> values;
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

    kernel::WorldTransactionResult Apply(const std::vector<kernel::WorldCommand>& commands)
    {
        const auto result = world::WorldTransactionExecutor{}.Apply(
            world_, kernel::WorldTransaction{commands}, catalog_, Tick());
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
};

class SemanticExecutor
{
public:
    // From an Algorithm invocation: everything is available.
    SemanticExecutor(
        const kernel::AlgorithmSemanticProgram& program,
        const AlgorithmInvocationContext& context,
        std::vector<MechanismValue>& selfValues,
        kernel::MechanismLifecycleState& lifecycle
    )
        : program_(program),
          query_{
              context.query,
              context.snapshot,
              context.catalog,
              context.budget,
              &context.instance,
              &context.rng,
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
          frames_(program.contextSlotCount)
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
            for (const ScopeValue& value : selected.values)
            {
                frames_[scope.contextSlot.value] = value;
                ScopeResult nested = self(self, index + 1);
                if (nested.status == SemanticStatus::Fault)
                {
                    return nested;
                }
                combined.values.insert(
                    combined.values.end(),
                    nested.values.begin(),
                    nested.values.end());
            }
            std::sort(
                combined.values.begin(),
                combined.values.end(),
                [](const ScopeValue& first, const ScopeValue& second)
                {
                    if (first.kind != second.kind)
                        return first.kind < second.kind;
                    if (first.type != second.type)
                        return first.type < second.type;
                    return first.id < second.id;
                });
            combined.values.erase(
                std::unique(
                    combined.values.begin(),
                    combined.values.end(),
                    [](const ScopeValue& first, const ScopeValue& second)
                    {
                        return first.kind == second.kind
                            && first.type == second.type
                            && first.id == second.id;
                    }),
                combined.values.end());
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
    const MechanismValue* ReadContextComponent(
        kernel::EntityId owner,
        kernel::ComponentTypeId component,
        kernel::ComponentFieldSlotId field
    ) const
    {
        return query_.query.Components().FindField(owner, component, field);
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

    ExpressionResult EvaluateExpression(
        const kernel::AlgorithmSemanticExpression& expression
    )
    {
        std::vector<std::optional<ExpressionResult>> cache(
            expression.nodes.size()
        );
        const auto evaluate = [&](const auto& self,
                                  kernel::AlgorithmSemanticExpressionNodeId id)
            -> ExpressionResult
        {
            if (id >= expression.nodes.size())
            {
                return ExpressionFault("expression node is out of range");
            }
            if (cache[id]) return *cache[id];
            if (!ConsumeWork())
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
                const ReadPathResult read = EvaluateReadPath(
                    node.compiledReadPath,
                    *invocation_,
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
                        value = ReadContextComponent(
                            kernel::EntityId{reference->value},
                            node.component,
                            node.componentField
                        );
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
                    if (value == nullptr)
                    {
                        result.status = SemanticStatus::Missing;
                        result.values.clear();
                        break;
                    }
                    result.values.push_back(*value);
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
                        "binary expression arithmetic was rejected"
                    );
                    break;
                }
                result.values.push_back(std::move(value));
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
                    ? std::get_if<MechanismValue::Object>(&object.values.front().data) : nullptr;
                const auto* name = key.values.size() == 1
                    ? std::get_if<std::string>(&key.values.front().data) : nullptr;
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
                    else result.values.push_back(member->second);
                    break;
                }
                if (!ConsumeWork(members->size()))
                {
                    result = ExpressionFault("Object member update exceeded the instruction budget");
                    break;
                }
                if (node.kind == kernel::AlgorithmSemanticExpressionKind::ObjectSet)
                {
                    ExpressionResult value = self(self, node.right);
                    if (value.status != SemanticStatus::Ok || value.values.size() != 1)
                    {
                        result = value.status != SemanticStatus::Ok ? std::move(value)
                            : ExpressionFault("Object member update requires one value");
                        break;
                    }
                    members->insert_or_assign(*name, std::move(value.values.front()));
                }
                else members->erase(*name);
                result.values.push_back(std::move(object.values.front()));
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
                        list.push_back(std::move(child.values.front()));
                    }
                    else
                    {
                        object.emplace(
                            node.objectKeys[index],
                            std::move(child.values.front())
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
            cache[id] = result;
            return result;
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

    ScopeResult EvaluateScope(const kernel::AlgorithmSemanticScope& scope)
    {
        ScopeResult output;
        if (!ConsumeWork())
        {
            return ScopeFault(
                "Semantic Scope exceeded the instruction budget"
            );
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
            if (value == nullptr || (staging_ && !SubjectType(*value)))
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
            // The Catalog's Definitions are sorted by id at freeze time, so
            // filtering in place already yields the stable order every Scope
            // iteration is required to have -- no sort, and no dependence on
            // the order the content happened to be authored in.
            for (const kernel::CompiledStaticDefinition& definition
                : query_.catalog.StaticDefinitions())
            {
                if (definition.type != scope.staticDefinitionType)
                {
                    continue;
                }
                pushReference(
                    kernel::AlgorithmSemanticScopeSubjectKind
                        ::StaticDefinition,
                    definition.type.value,
                    definition.id.value
                );
            }
            break;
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
            for (const ScopeValue& value : output.values)
            {
                if (step.kind
                    == kernel::AlgorithmSemanticScopeStepKind
                        ::RelationEndpoint)
                {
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
                    reached.push_back({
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
                const std::vector<kernel::RelationId>& edges =
                    step.direction
                            == kernel::AlgorithmRelationDirection::Outgoing
                        ? query_.query.Relations().Outgoing(
                            step.relationType,
                            kernel::EntityId{value.id})
                        : query_.query.Relations().Incoming(
                            step.relationType,
                            kernel::EntityId{value.id});
                for (const kernel::RelationId edge : edges)
                {
                    const world::RelationRecord* relation =
                        query_.query.Relations().Find(edge);
                    if (relation == nullptr) continue;
                    const kernel::EntityId other = step.direction
                            == kernel::AlgorithmRelationDirection::Outgoing
                        ? relation->target
                        : relation->source;
                    const world::EntityRecord* entity =
                        query_.query.Entities().Find(other);
                    reached.push_back({
                        kernel::AlgorithmSemanticScopeSubjectKind::Entity,
                        entity == nullptr ? 0 : entity->type.value,
                        other.value,
                        {}
                    });
                }
            }
            if (!reached.empty() && !ConsumeWork(reached.size()))
            {
                return ScopeFault(
                    "Semantic Scope traversal exceeded the instruction budget"
                );
            }
            output.values = std::move(reached);
        }
        std::sort(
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
        if (!scope.filters.empty())
        {
            std::vector<ScopeValue> filtered;
            for (const ScopeValue& value : output.values)
            {
                frames_[scope.contextSlot.value] = value;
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
                frames_[predicate.scope->contextSlot.value] = value;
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
            return EmitBytecodeTransaction(
                effect.compiledOperation,
                *invocation_,
                invocation_->instance,
                selfValues_,
                lifecycle_
            );
        }
        MechanismValue operand;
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
                selfValues_[effect.mechanismField.value] = std::move(operand);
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
            output.commands.push_back(kernel::WorldCommand::RemoveRelation(
                kernel::RelationId{target->id}
            ));
            break;
        case kernel::AlgorithmSemanticEffectKind::SpawnMechanism:
            output.commands.push_back(kernel::WorldCommand::SpawnMechanism(
                effect.spawn
            ));
            break;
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
                std::move(operand)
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
                std::move(operand),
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
            const auto applied = staging_->Apply(output.commands);
            if (!applied)
                return ExecutionFailure("staged world rejected Effect (status "
                    + std::to_string(static_cast<int>(applied.status)) + ", command "
                    + std::to_string(applied.commandIndex) + ")");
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
        const auto* stream = FindRng(block.selectionStream);
        if (!stream) return ExecutionFailure("weighted selection references a missing RNG stream");
        const auto seed = stream->seed;
        const auto initialCount = stream->drawCount;
        const auto threshold = (std::uint64_t{0} - total) % total;
        std::uint64_t consumed = 0;
        std::uint64_t selected = 0;
        for (;;)
        {
            if (!ConsumeWork()) return ExecutionFailure("weighted selection exceeded the instruction budget");
            if (consumed == std::numeric_limits<std::uint64_t>::max() - initialCount)
                return ExecutionFailure("weighted selection RNG draw count overflows");
            const auto draw = kernel::DeterministicRngValue(seed, initialCount + consumed);
            ++consumed;
            if (draw >= threshold)
            {
                selected = draw % total;
                break;
            }
        }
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

    BytecodeTransactionOutcome ExecuteBlock(
        const kernel::AlgorithmSemanticEffectBlock& block
    )
    {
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
            && block.blocks.empty())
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
            const kernel::AlgorithmBytecodeInstruction& instruction =
                block.effects.front().compiledOperation;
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
        if (scope.status == SemanticStatus::Fault)
        {
            return ExecutionFailure(scope.message);
        }
        if (scope.status == SemanticStatus::Missing
            || scope.status == SemanticStatus::Empty)
        {
            if (staging_ && scope.status == SemanticStatus::Missing)
                return ExecutionFailure("contextual Effect target is missing");
            return {};
        }
        BytecodeTransactionOutcome output;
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
                    if (staging_
                        && trigger.outcome != AlgorithmSemanticPredicateOutcome::NoMatch)
                        return ExecutionFailure("contextual Effect trigger is indeterminate");
                    continue;
                }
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
    return SemanticExecutor(program, query, selfValues, lifecycle, &staging)
        .LowerContextEffects(effects);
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
    return EvaluateSemanticPredicate(compiled->precondition, context);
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
