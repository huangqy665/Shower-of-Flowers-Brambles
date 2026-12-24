#pragma once

#include <string>
#include <vector>

#include "algorithm_semantic_ir.hpp"
#include "bytecode_transaction.hpp"
#include "semantic_query_context.hpp"

namespace dillen::world {
class AuthoritativeWorld;
}

namespace dillen::kernel {
class WorkerPool;
}

namespace dillen::runtime {

struct AlgorithmInvocationContext;

struct SemanticPredicateResult
{
    kernel::AlgorithmSemanticPredicateOutcome outcome =
        kernel::AlgorithmSemanticPredicateOutcome::Fault;
    std::string message;
    kernel::AlgorithmSourceSpan sourceSpan;
    bool budgetExceeded = false;
};

enum class SemanticExpressionStatus { Ok, Missing, Empty, Fault };

struct SemanticExpressionResult
{
    SemanticExpressionStatus status = SemanticExpressionStatus::Fault;
    kernel::MechanismValue value;
    std::string message;
    bool budgetExceeded = false;
    kernel::AlgorithmSourceSpan sourceSpan;
};

SemanticExpressionResult EvaluateSemanticExpression(
    const kernel::AlgorithmSemanticQueryExpression& expression,
    const SemanticQueryContext& context
);

SemanticPredicateResult EvaluateSemanticPredicate(
    const kernel::AlgorithmSemanticQueryPredicate& predicate,
    const SemanticQueryContext& context,
    bool admitted = false
);

SemanticPredicateResult EvaluateContextProgramPrecondition(
    kernel::ContextProgramId program,
    const SemanticQueryContext& context
);

SemanticPredicateResult EvaluateContextProgramPredicate(
    kernel::ContextProgramId program,
    kernel::ContextPredicateId predicate,
    const SemanticQueryContext& context
);

enum class ContextEffectPhase { All, Admission, Response };

struct SemanticEffectContext
{
    const world::AuthoritativeWorld& world;
    const kernel::FrozenRuntimeCatalog& catalog;
    AlgorithmExecutionBudget& budget;
    std::uint64_t tick;
    std::optional<SemanticScopeSubject> subject;
    std::vector<std::optional<std::vector<kernel::MechanismReference>>> roles;
    // See AlgorithmInvocationContext::workers.
    const kernel::WorkerPool* workers = nullptr;
    const kernel::MechanismValue::Object* inputs = nullptr;
    ContextEffectPhase phase = ContextEffectPhase::All;
};

struct SemanticEffectArguments
{
    std::optional<SemanticScopeSubject> subject;
    std::vector<std::optional<std::vector<kernel::MechanismReference>>> roles;
    kernel::MechanismValue::Object inputs;
};

enum class SemanticTransactionStatus
{
    Unresolved,
    CatalogMismatch,
    TickRegression,
    PreconditionRejected,
    EffectsRejected,
    CommitRejected,
    Committed,
    ProgramMissing,
    EntryMissing,
    CallMissing,
    CallNotReady
};

struct SemanticTransactionResult
{
    SemanticTransactionStatus status = SemanticTransactionStatus::Unresolved;
    SemanticPredicateResult precondition;
    BytecodeTransactionOutcome effects;
    AlgorithmBudgetReport budget;
    std::optional<kernel::WorldTransactionResult> commit;

    explicit operator bool() const noexcept
    {
        return status == SemanticTransactionStatus::Committed;
    }
};

BytecodeTransactionOutcome LowerSemanticContextEffects(
    const kernel::AlgorithmSemanticContextEffects& effects,
    const SemanticEffectContext& context
);

BytecodeTransactionOutcome ExecuteSemanticAlgorithmStage(
    const kernel::AlgorithmSemanticProgram& program,
    kernel::AlgorithmEntryPoint entryPoint,
    const AlgorithmInvocationContext& context,
    std::vector<kernel::MechanismValue>& selfValues,
    kernel::MechanismLifecycleState& lifecycle
);

BytecodeTransactionOutcome ExecuteSemanticEffectBlock(
    const kernel::AlgorithmSemanticEffectBlock& block,
    std::uint32_t contextSlotCount,
    const AlgorithmInvocationContext& context,
    std::vector<kernel::MechanismValue>& selfValues,
    kernel::MechanismLifecycleState& lifecycle
);

// SemanticScopeSubject lives in semantic_query_context.hpp: a Query supplies
// one as its root and receives them as its answer, so it belongs with the
// context rather than with the evaluator.

enum class SemanticScopeStatus
{
    Ok,
    // The Scope resolved to nothing. Distinct from Fault: a Scope over "every
    // province this country owns" legitimately yields nothing, and a caller
    // that cannot tell that from a broken Scope will report the first as the
    // second forever.
    Empty,
    // A root the context does not supply -- `self` with no invoking instance,
    // a named Scope with no enclosing frame. Distinct from Fault because it
    // is a statement about the CONTEXT, not about the Scope.
    Unavailable,
    Fault,
    BudgetExceeded
};

struct SemanticScopeResult
{
    SemanticScopeStatus status = SemanticScopeStatus::Ok;
    std::vector<SemanticScopeSubject> values;
    std::string message;

    explicit operator bool() const noexcept
    {
        return status == SemanticScopeStatus::Ok;
    }
};

struct SemanticProjectionItem
{
    SemanticScopeSubject subject;
    SemanticExpressionResult expression;
};

struct SemanticProjectionResult
{
    SemanticScopeStatus status = SemanticScopeStatus::Ok;
    std::vector<SemanticProjectionItem> items;
    std::string message;
};

SemanticProjectionResult EvaluateSemanticScopeProjection(
    const std::vector<kernel::AlgorithmSemanticScope>& scopes,
    const kernel::AlgorithmSemanticQueryExpression& expression,
    const SemanticQueryContext& context
);

// Evaluates one Scope with no Algorithm around it.
//
// This is the entry point that makes the Semantic IR's Scope machinery
// available to anything other than an Algorithm -- see SemanticQueryContext
// for why the context narrows instead of the evaluator forking. The Scope's
// own `contextSlot` must be less than `contextSlotCount`; filters are
// evaluated against the frame the Scope binds, exactly as they are inside an
// Algorithm, which is the entire reason this shares the executor's code
// rather than reimplementing it.
SemanticScopeResult EvaluateSemanticScope(
    const kernel::AlgorithmSemanticScope& scope,
    std::uint32_t contextSlotCount,
    const SemanticQueryContext& context
);
SemanticScopeResult EvaluateSemanticScopes(
    const std::vector<kernel::AlgorithmSemanticScope>& scopes,
    std::uint32_t contextSlotCount,
    const SemanticQueryContext& context
);

}
