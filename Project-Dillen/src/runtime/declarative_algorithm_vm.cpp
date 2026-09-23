#include "declarative_algorithm_vm.hpp"

#include "algorithm_runtime.hpp"
#include "semantic_algorithm_executor.hpp"

#include <utility>

namespace dillen::runtime {

namespace {

DeclarativeAlgorithmResult Failure(
    DeclarativeAlgorithmStatus status,
    std::string message,
    kernel::AlgorithmSourceSpan sourceSpan = {}
)
{
    DeclarativeAlgorithmResult result;
    result.status = status;
    result.message = std::move(message);
    result.sourceSpan = sourceSpan;
    return result;
}

DeclarativeAlgorithmStatus TranslateStatus(BytecodeTransactionStatus status)
{
    switch (status)
    {
    case BytecodeTransactionStatus::Ok:
        return DeclarativeAlgorithmStatus::Completed;
    case BytecodeTransactionStatus::InvalidFieldSlot:
        return DeclarativeAlgorithmStatus::InvalidFieldSlot;
    case BytecodeTransactionStatus::OperandTypeMismatch:
        return DeclarativeAlgorithmStatus::OperandTypeMismatch;
    case BytecodeTransactionStatus::NumericOverflow:
        return DeclarativeAlgorithmStatus::NumericOverflow;
    case BytecodeTransactionStatus::LifecycleTransitionRejected:
        return DeclarativeAlgorithmStatus::LifecycleTransitionRejected;
    case BytecodeTransactionStatus::InstructionBudgetExceeded:
        return DeclarativeAlgorithmStatus::InstructionBudgetExceeded;
    }
    return DeclarativeAlgorithmStatus::OperandTypeMismatch;
}

}

DeclarativeAlgorithmResult::operator bool() const noexcept
{
    return status == DeclarativeAlgorithmStatus::Completed;
}

DeclarativeAlgorithmResult DeclarativeAlgorithmVm::Execute(
    const kernel::CompiledAlgorithmProgram& program,
    kernel::AlgorithmEntryPoint entryPoint,
    const kernel::MechanismInstance& instance,
    AlgorithmExecutionBudget& budget
) const
{
    WorldQuerySnapshot query;
    kernel::MechanismQuerySnapshot mechanisms;
    kernel::DeterministicRngSnapshot rng;
    kernel::FrozenRuntimeCatalog catalog;
    const std::vector<kernel::CapabilityBindingSlotId> capabilities;
    const AlgorithmInvocationContext context{
        AlgorithmRuntimeStage::Tick,
        0,
        instance,
        query,
        mechanisms,
        rng,
        catalog,
        capabilities,
        nullptr,
        nullptr,
        nullptr,
        budget
    };
    return Execute(program, entryPoint, context);
}

DeclarativeAlgorithmResult DeclarativeAlgorithmVm::Execute(
    const kernel::CompiledAlgorithmProgram& program,
    kernel::AlgorithmEntryPoint entryPoint,
    const AlgorithmInvocationContext& context
) const
{
    using namespace kernel;
    const MechanismInstance& instance = context.instance;
    if (!program.semanticProgram)
    {
        return Failure(
            DeclarativeAlgorithmStatus::OperandTypeMismatch,
            "Compiled declarative program has no resolved Semantic IR"
        );
    }
    if (program.semanticProgram->stages.find(entryPoint)
        == program.semanticProgram->stages.end())
    {
        return Failure(
            DeclarativeAlgorithmStatus::StageMissing,
            "Compiled Semantic IR stage is missing"
        );
    }

    std::vector<MechanismValue> values = instance.values;
    MechanismLifecycleState lifecycle = instance.lifecycle;
    BytecodeTransactionOutcome outcome = ExecuteSemanticAlgorithmStage(
        *program.semanticProgram,
        entryPoint,
        context,
        values,
        lifecycle
    );
    if (!outcome)
    {
        return Failure(
            TranslateStatus(outcome.status),
            std::move(outcome.message),
            // The failing statement's own span, carried out of the executor.
            // This is the hop the Source Map was missing: everything below
            // here is slots and opcodes, everything above is a diagnostic
            // somebody reads.
            outcome.sourceSpan
        );
    }

    DeclarativeAlgorithmResult result;
    result.transaction.commands = std::move(outcome.commands);
    return result;
}

}
