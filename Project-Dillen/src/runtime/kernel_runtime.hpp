#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "algorithm_runtime.hpp"
#include "authoritative_world.hpp"
#include "frozen_runtime_catalog.hpp"
#include "mechanism_scheduler.hpp"
#include "world_query_snapshot.hpp"
#include "world_command_queue.hpp"
#include "world_event.hpp"
#include "semantic_algorithm_executor.hpp"

namespace dillen::persistence {
class RuntimePersistenceService;
}

namespace dillen::runtime {

enum class WorldEventRetention
{
    Retained,
    DispatchOnly
};

struct PendingContextCall
{
    std::uint64_t sequence = 0;
    std::uint64_t dueTick = 0;
    kernel::ContextProgramId program;
    SemanticEffectArguments arguments;
    bool admitted = false;
};

struct ContextBatchResult
{
    std::size_t peakInstructions = 0;
    std::size_t peakCommands = 0;
    kernel::EntityId rejected;
    SemanticTransactionResult failure;
};

class KernelRuntime
{
public:
    class Opening
    {
        friend class KernelRuntime;
        Opening() = default;
        const kernel::FrozenRuntimeCatalog* catalog = nullptr;
        world::AuthoritativeWorld world;
        kernel::WorldCommandQueue commands;
        std::uint64_t nextFactSequence = 0;
    };

    bool CanCaptureOpening() const noexcept;
    std::optional<Opening> CaptureOpening() const;
    static std::unique_ptr<KernelRuntime> FromOpening(world::AuthoritativeWorld& target,
        const kernel::FrozenRuntimeCatalog& catalog, const Opening& opening);

    KernelRuntime(
        world::AuthoritativeWorld& world,
        const kernel::FrozenRuntimeCatalog& catalog,
        WorldEventRetention eventRetention = WorldEventRetention::Retained
    );
    KernelRuntime(
        world::AuthoritativeWorld& world,
        const kernel::FrozenRuntimeCatalog& catalog,
        const AlgorithmExecutorRegistry& executors,
        WorldEventRetention eventRetention = WorldEventRetention::Retained
    );

    const kernel::WorldCommandQueue& Commands() const noexcept;
    const kernel::FrozenRuntimeCatalog& Catalog() const noexcept;
    const kernel::WorldEventQueue& Events() const noexcept;
    const WorldQuerySnapshot& Query() const noexcept;
    WorldQuerySnapshotHandle AcquireQuerySnapshot() const noexcept;
    const kernel::MechanismQuerySnapshot& Snapshot() const noexcept;
    const kernel::DeterministicRngSnapshot& RngSnapshot() const noexcept;
    const AlgorithmStageReport& LastCreateAlgorithms() const noexcept;
    const AlgorithmStageReport& LastTickAlgorithms() const noexcept;
    const AlgorithmStageReport& LastEventAlgorithms() const noexcept;
    const AlgorithmStageReport& LastCommandAlgorithms() const noexcept;
    const AlgorithmStageReport& LastDestroyAlgorithms() const noexcept;

    // Order in which each stage's planned invocations are executed. Changing
    // it must not change a single authoritative byte -- see
    // DispatchExecutionOrder in algorithm_runtime.hpp and
    // thread_contract_probe.
    void SetAlgorithmExecutionOrder(DispatchExecutionOrder order) noexcept;

    // Threads Semantic programs may evaluate independent Effect Block
    // iterations on. The pool must outlive the runtime; null (the default)
    // keeps every evaluation on the calling thread. Results are identical
    // either way -- see SemanticExecutor's parallel iterations.
    void SetWorkerPool(const kernel::WorkerPool* workers) noexcept;

    std::uint64_t Enqueue(
        kernel::WorldTransaction transaction,
        std::uint64_t notBeforeTick,
        std::int32_t priority = 0
    );
    kernel::WorldTransactionResult ApplyImmediate(
        const kernel::WorldTransaction& transaction,
        std::uint64_t currentTick
    );
    SemanticTransactionResult ApplyContextProgram(
        kernel::ContextProgramId program,
        std::optional<kernel::ContextEntryId> entry,
        const SemanticEffectArguments& arguments,
        std::uint64_t currentTick,
        const kernel::AlgorithmExecutionPolicy& policy
    );
    std::optional<ContextBatchResult> TryApplyContextBatch(
        kernel::ContextProgramId program,
        kernel::EntityTypeId type,
        const std::vector<kernel::EntityId>& subjects,
        const kernel::AlgorithmExecutionPolicy& policy
    );
    SemanticTransactionResult PreviewContextProgram(
        kernel::ContextProgramId program,
        std::optional<kernel::ContextEntryId> entry,
        const SemanticEffectArguments& arguments,
        const kernel::AlgorithmExecutionPolicy& policy,
        WorldQuerySnapshotHandle& projection
    ) const;
    bool PrepareContextCall(
        kernel::ContextProgramId program,
        const SemanticEffectArguments& arguments,
        std::uint64_t dueTick,
        kernel::WorldCommand& command
    ) const;
    std::vector<PendingContextCall> PendingContextCalls() const;
    bool FindContextCall(std::uint64_t sequence, PendingContextCall& call) const;
    SemanticTransactionResult ApplyContextCall(
        std::uint64_t sequence,
        std::optional<kernel::ContextEntryId> entry,
        const kernel::AlgorithmExecutionPolicy& policy
    );
    SemanticPredicateResult CheckContextProgram(
        kernel::ContextProgramId program,
        const SemanticEffectArguments& arguments,
        const kernel::AlgorithmExecutionPolicy& policy
    ) const;
    SemanticPredicateResult CheckContextCall(std::uint64_t sequence,
        const kernel::AlgorithmExecutionPolicy& policy) const;
    SemanticPredicateResult QueryContextPredicate(
        kernel::ContextProgramId program,
        kernel::ContextPredicateId predicate,
        const SemanticEffectArguments& arguments,
        const kernel::AlgorithmExecutionPolicy& policy
    ) const;
    SemanticTransactionResult ApplySemanticTransaction(
        const kernel::AlgorithmSemanticContextTransaction& program,
        const SemanticEffectArguments& arguments,
        std::uint64_t currentTick,
        const kernel::AlgorithmExecutionPolicy& policy
    );
    kernel::MechanismTransactionResult ApplyMechanismImmediate(
        const std::vector<kernel::MechanismCommand>& commands,
        std::uint64_t currentTick
    );
    MechanismSchedulerTickResult RunTick(
        std::uint64_t nextTick
    );
    std::vector<kernel::WorldEvent> DrainEvents();
    std::size_t PendingAlgorithmEventCount() const noexcept;

private:
    friend class persistence::RuntimePersistenceService;

    enum class AlgorithmCommitMode
    {
        Standard,
        CompleteCreate,
        DestroyInstance
    };

    SemanticTransactionResult ApplySemanticTransactionCore(
        const kernel::AlgorithmSemanticContextTransaction& program,
        const SemanticEffectArguments& arguments,
        std::uint64_t currentTick,
        const kernel::AlgorithmExecutionPolicy& policy,
        std::uint64_t consumeContextCall,
        bool admitted = false
    );

    kernel::WorldTransactionResult ApplyImmediateCore(
        const kernel::WorldTransaction& transaction,
        std::uint64_t currentTick,
        bool dispatchResultToAlgorithms
    );
    void ApplyAlgorithmReport(
        AlgorithmStageReport& report,
        std::uint64_t currentTick,
        AlgorithmCommitMode mode
    );
    // Optimistic phase-batched commit: applies every invocation's transaction
    // to a single working copy of the world and publishes one snapshot for the
    // whole stage, instead of one copy + one snapshot per invocation.
    // Returns false without touching the world, the command sequence, the
    // event queue or any invocation record when anything in the stage is not
    // on the clean path (a failed invocation, a target destroyed or isolated
    // mid-stage, a rejected transaction). The caller then runs the
    // per-transaction path for the whole stage, so observable behaviour in
    // those cases is exactly what it was before batching existed.
    bool TryApplyAlgorithmReportBatched(
        AlgorithmStageReport& report,
        std::uint64_t currentTick,
        AlgorithmCommitMode mode
    );
    void ApplyAlgorithmFault(
        AlgorithmInvocationResult& invocation,
        std::uint64_t currentTick
    );
    // The invocation's transaction plus the lifecycle command its stage
    // appends, or nothing when the stage appends none and the transaction can
    // be applied where it is.
    static std::optional<kernel::WorldTransaction> WithLifecycleCommand(
        const AlgorithmInvocationResult& invocation,
        AlgorithmCommitMode mode
    );
    // After a commit the stage report keeps status, budget and source span;
    // the applied commands are dropped instead of living until the next tick.
    static void ReleaseCommittedTransaction(
        AlgorithmInvocationResult& invocation
    ) noexcept;
    void CaptureAlgorithmEvents(bool dispatch = true);
    void PublishSnapshots();

    world::AuthoritativeWorld& world_;
    const kernel::FrozenRuntimeCatalog& catalog_;
    const kernel::WorkerPool* workers_ = nullptr;
    AlgorithmRuntime algorithmRuntime_;
    MechanismScheduler scheduler_;
    kernel::WorldCommandQueue commands_;
    kernel::WorldEventQueue events_;
    WorldQueryService queryService_;
    WorldQuerySnapshotHandle querySnapshot_;
    kernel::DeterministicRngSnapshot rngSnapshot_;
    AlgorithmStageReport lastCreateAlgorithms_;
    AlgorithmStageReport lastTickAlgorithms_;
    AlgorithmStageReport lastEventAlgorithms_;
    AlgorithmStageReport lastCommandAlgorithms_;
    AlgorithmStageReport lastDestroyAlgorithms_;
    std::vector<kernel::WorldEvent> pendingAlgorithmEvents_;
    std::uint64_t lastAlgorithmEventSequence_ = 0;
    WorldEventRetention eventRetention_ = WorldEventRetention::Retained;
    bool hasEventAlgorithms_ = false;
    bool defaultExecutors_ = false;
};

}
