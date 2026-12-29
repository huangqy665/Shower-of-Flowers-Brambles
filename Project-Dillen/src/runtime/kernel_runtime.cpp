#include "kernel_runtime.hpp"

#include <algorithm>
#include <iterator>
#include <limits>
#include <optional>
#include <stdexcept>
#include <utility>

#include "world_transaction_executor.hpp"
#include "execution_profile.hpp"

namespace dillen::runtime {

namespace {

const AlgorithmExecutorRegistry& EmptyAlgorithmExecutors()
{
    static const AlgorithmExecutorRegistry registry = []
    {
        AlgorithmExecutorRegistry value;
        value.Freeze();
        return value;
    }();
    return registry;
}

kernel::AlgorithmFaultStage FaultStageFor(AlgorithmRuntimeStage stage)
{
    switch (stage)
    {
    case AlgorithmRuntimeStage::Create:
        return kernel::AlgorithmFaultStage::Create;
    case AlgorithmRuntimeStage::Tick:
        return kernel::AlgorithmFaultStage::Tick;
    case AlgorithmRuntimeStage::Event:
        return kernel::AlgorithmFaultStage::Event;
    case AlgorithmRuntimeStage::Command:
        return kernel::AlgorithmFaultStage::Command;
    case AlgorithmRuntimeStage::Destroy:
        return kernel::AlgorithmFaultStage::Destroy;
    }
    return kernel::AlgorithmFaultStage::Tick;
}

}

KernelRuntime::KernelRuntime(
    world::AuthoritativeWorld& world,
    const kernel::FrozenRuntimeCatalog& catalog,
    WorldEventRetention eventRetention
)
    : KernelRuntime(world, catalog, EmptyAlgorithmExecutors(), eventRetention)
{
}

KernelRuntime::KernelRuntime(
    world::AuthoritativeWorld& world,
    const kernel::FrozenRuntimeCatalog& catalog,
    const AlgorithmExecutorRegistry& executors,
    WorldEventRetention eventRetention
)
    : world_(world),
      catalog_(catalog),
      algorithmRuntime_(catalog, executors),
      eventRetention_(eventRetention),
    hasEventAlgorithms_(catalog.HasAlgorithmEntryPoint(kernel::AlgorithmEntryPoint::Event)),
    defaultExecutors_(&executors == &EmptyAlgorithmExecutors())
{
    PublishSnapshots();
}

bool KernelRuntime::CanCaptureOpening() const noexcept
{
    return defaultExecutors_ && world_.Tick() == 0 && eventRetention_ == WorldEventRetention::DispatchOnly
        && pendingAlgorithmEvents_.empty() && events_.Empty() && catalog_.IsFrozen();
}

std::optional<KernelRuntime::Opening> KernelRuntime::CaptureOpening() const
{
    if (!CanCaptureOpening()) return std::nullopt;
    Opening opening;
    opening.catalog = &catalog_;
    opening.world = world_;
    opening.commands = commands_;
    opening.nextFactSequence = events_.NextSequence();
    return opening;
}

std::unique_ptr<KernelRuntime> KernelRuntime::FromOpening(world::AuthoritativeWorld& target,
    const kernel::FrozenRuntimeCatalog& catalog, const Opening& opening)
{
    if (&catalog != opening.catalog || !opening.nextFactSequence) return {};
    target = opening.world;
    auto runtime = std::make_unique<KernelRuntime>(target, catalog, WorldEventRetention::DispatchOnly);
    runtime->commands_ = opening.commands;
    runtime->events_.nextSequence_ = opening.nextFactSequence;
    runtime->lastAlgorithmEventSequence_ = opening.nextFactSequence - 1;
    return runtime;
}

const kernel::FrozenRuntimeCatalog& KernelRuntime::Catalog() const noexcept
{
    return catalog_;
}

const kernel::WorldCommandQueue& KernelRuntime::Commands() const noexcept
{
    return commands_;
}

const kernel::WorldEventQueue& KernelRuntime::Events() const noexcept
{
    return events_;
}

const WorldQuerySnapshot& KernelRuntime::Query() const noexcept
{
    return *querySnapshot_;
}

WorldQuerySnapshotHandle KernelRuntime::AcquireQuerySnapshot()
    const noexcept
{
    return queryService_.Acquire();
}

const kernel::MechanismQuerySnapshot& KernelRuntime::Snapshot() const noexcept
{
    return querySnapshot_->Mechanisms();
}

const kernel::DeterministicRngSnapshot&
KernelRuntime::RngSnapshot() const noexcept
{
    return rngSnapshot_;
}

const AlgorithmStageReport& KernelRuntime::LastCreateAlgorithms()
    const noexcept
{
    return lastCreateAlgorithms_;
}

const AlgorithmStageReport& KernelRuntime::LastTickAlgorithms()
    const noexcept
{
    return lastTickAlgorithms_;
}

const AlgorithmStageReport& KernelRuntime::LastEventAlgorithms()
    const noexcept
{
    return lastEventAlgorithms_;
}

const AlgorithmStageReport& KernelRuntime::LastCommandAlgorithms()
    const noexcept
{
    return lastCommandAlgorithms_;
}

const AlgorithmStageReport& KernelRuntime::LastDestroyAlgorithms()
    const noexcept
{
    return lastDestroyAlgorithms_;
}

void KernelRuntime::SetAlgorithmExecutionOrder(
    DispatchExecutionOrder order
) noexcept
{
    algorithmRuntime_.SetExecutionOrder(order);
}

void KernelRuntime::SetWorkerPool(const kernel::WorkerPool* workers) noexcept
{
    workers_ = workers;
    algorithmRuntime_.SetWorkerPool(workers);
}

std::uint64_t KernelRuntime::Enqueue(
    kernel::WorldTransaction transaction,
    std::uint64_t notBeforeTick,
    std::int32_t priority
)
{
    return commands_.Enqueue(
        std::move(transaction),
        notBeforeTick,
        priority
    );
}

SemanticTransactionResult KernelRuntime::ApplyContextProgram(
    kernel::ContextProgramId program,
    std::optional<kernel::ContextEntryId> entry,
    const SemanticEffectArguments& arguments,
    std::uint64_t currentTick,
    const kernel::AlgorithmExecutionPolicy& policy
)
{
    SemanticTransactionResult result;
    const auto* compiled = catalog_.FindContextProgram(program);
    if (!compiled)
    {
        result.status = SemanticTransactionStatus::ProgramMissing;
        return result;
    }
    for (const auto& candidate : compiled->entries)
        if ((!entry && !candidate.id) || (entry && *entry && candidate.id == *entry))
            return ApplySemanticTransaction(candidate.transaction, arguments, currentTick, policy);
    result.status = SemanticTransactionStatus::EntryMissing;
    return result;
}

SemanticTransactionResult KernelRuntime::PreviewContextProgram(
    kernel::ContextProgramId program,
    std::optional<kernel::ContextEntryId> entry,
    const SemanticEffectArguments& arguments,
    const kernel::AlgorithmExecutionPolicy& policy,
    WorldQuerySnapshotHandle& projection
) const
{
    projection.reset();
    auto candidate = world_;
    KernelRuntime preview(candidate, catalog_, WorldEventRetention::DispatchOnly);
    preview.SetWorkerPool(workers_);
    auto result = preview.ApplyContextProgram(program, entry, arguments, world_.Tick(), policy);
    if (result) projection = preview.AcquireQuerySnapshot();
    return result;
}

SemanticPredicateResult KernelRuntime::CheckContextProgram(
    kernel::ContextProgramId program,
    const SemanticEffectArguments& arguments,
    const kernel::AlgorithmExecutionPolicy& policy
) const
{
    AlgorithmExecutionBudget budget(policy);
    const auto snapshot = AcquireQuerySnapshot();
    SemanticQueryContext context{*snapshot, snapshot->Mechanisms(), catalog_, budget};
    context.subject = arguments.subject;
    context.roles = arguments.roles;
    context.inputs = &arguments.inputs;
    return EvaluateContextProgramPrecondition(program, context);
}

SemanticPredicateResult KernelRuntime::QueryContextPredicate(
    kernel::ContextProgramId program,
    kernel::ContextPredicateId predicate,
    const SemanticEffectArguments& arguments,
    const kernel::AlgorithmExecutionPolicy& policy
) const
{
    AlgorithmExecutionBudget budget(policy);
    const auto snapshot = AcquireQuerySnapshot();
    SemanticQueryContext context{*snapshot, snapshot->Mechanisms(), catalog_, budget};
    context.subject = arguments.subject;
    context.roles = arguments.roles;
    context.inputs = &arguments.inputs;
    return EvaluateContextProgramPredicate(program, predicate, context);
}

SemanticTransactionResult KernelRuntime::ApplySemanticTransaction(
    const kernel::AlgorithmSemanticContextTransaction& program,
    const SemanticEffectArguments& arguments,
    std::uint64_t currentTick,
    const kernel::AlgorithmExecutionPolicy& policy
)
{
    return ApplySemanticTransactionCore(program, arguments, currentTick, policy, 0);
}

namespace {

bool EvaluateTransaction(const kernel::AlgorithmSemanticContextTransaction& program,
    const SemanticEffectArguments& arguments, std::uint64_t currentTick,
    const kernel::AlgorithmExecutionPolicy& policy, const world::AuthoritativeWorld& state,
    const kernel::FrozenRuntimeCatalog& catalog, const kernel::WorkerPool* workers, SemanticTransactionResult& result,
    bool admitted = false)
{
    if (!program.resolved || !program.Precondition().resolved || !program.effects.resolved)
        return false;
    if (program.catalogFingerprint != catalog.Fingerprint())
    {
        result.status = SemanticTransactionStatus::CatalogMismatch;
        return false;
    }
    if (currentTick < state.Tick())
    {
        result.status = SemanticTransactionStatus::TickRegression;
        return false;
    }
    AlgorithmExecutionBudget budget(policy);
    WorldQueryService currentView;
    const auto current = currentView.Publish(state);
    SemanticQueryContext query{*current, current->Mechanisms(), catalog, budget};
    query.subject = arguments.subject;
    query.roles = arguments.roles;
    query.inputs = &arguments.inputs;
    result.precondition = EvaluateSemanticPredicate(program.Precondition(), query, admitted);
    result.budget = budget.Report();
    if (result.precondition.outcome != kernel::AlgorithmSemanticPredicateOutcome::Match)
    {
        result.status = SemanticTransactionStatus::PreconditionRejected;
        return false;
    }
    ExecutionProfileSpan lowerProfile("lower_effects");
    result.effects = LowerSemanticContextEffects(program.effects,
        SemanticEffectContext{state, catalog, budget, currentTick, arguments.subject, arguments.roles, workers, &arguments.inputs,
            admitted ? ContextEffectPhase::Response : ContextEffectPhase::All});
    lowerProfile.Finish(&result.effects.commands);
    result.budget = budget.Report();
    if (!result.effects)
    {
        result.status = SemanticTransactionStatus::EffectsRejected;
        return false;
    }
    return true;
}

}

std::optional<ContextBatchResult> KernelRuntime::TryApplyContextBatch(
    kernel::ContextProgramId program, kernel::EntityTypeId type, const std::vector<kernel::EntityId>& subjects,
    const kernel::AlgorithmExecutionPolicy& policy)
{
    if (subjects.empty() || world_.Tick() != 0 || eventRetention_ != WorldEventRetention::DispatchOnly
        || hasEventAlgorithms_ || catalog_.HasAlgorithmEntryPoint(kernel::AlgorithmEntryPoint::Command))
        return std::nullopt;
    const auto* compiled = catalog_.FindContextProgram(program);
    if (!compiled) return std::nullopt;
    const auto entry = std::find_if(compiled->entries.begin(), compiled->entries.end(),
        [](const auto& candidate) { return !candidate.id; });
    if (entry == compiled->entries.end()) return std::nullopt;

    world::WorldTransactionBatch batch(world_, catalog_, world_.Tick());
    if (!batch.IsOpen()) return std::nullopt;
    ContextBatchResult report;
    auto revision = world_.Revision();
    auto nextFact = events_.NextSequence();
    for (const auto subject : subjects)
    {
        SemanticEffectArguments arguments;
        arguments.subject = SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            type.value, subject.value, {}};
        SemanticTransactionResult result;
        ExecutionProfileSpan transactionProfile("semantic_transaction", subject.value);
        if (!EvaluateTransaction(entry->transaction, arguments, world_.Tick(), policy,
                batch.WorkingWorld(revision), catalog_, workers_, result))
        {
            report.rejected = subject;
            report.failure = std::move(result);
            return report;
        }
        report.peakInstructions = std::max(report.peakInstructions,
            static_cast<std::size_t>(result.budget.instructionsConsumed));
        report.peakCommands = std::max(report.peakCommands, result.effects.commands.size());
        kernel::WorldTransaction transaction{std::move(result.effects.commands)};
        std::size_t fields = 0;
        ExecutionProfileSpan commitProfile("final_commit");
        auto committed = batch.Apply(transaction, &fields);
        const auto changes = fields + committed.changes.size();
        commitProfile.Finish(&transaction.commands, changes);
        if (!committed)
        {
            result.status = SemanticTransactionStatus::CommitRejected;
            result.commit = std::move(committed);
            result.effects.commands = std::move(transaction.commands);
            report.rejected = subject;
            report.failure = std::move(result);
            return report;
        }
        if (changes >= std::numeric_limits<std::uint64_t>::max() - nextFact)
            throw std::overflow_error("world event sequence exhausted");
        nextFact += changes + 1;
        if (changes) ++revision;
    }
    for (std::size_t index = 0; index < subjects.size(); ++index) commands_.ReserveSequence();
    batch.Commit();
    world_.revision_ = revision;
    events_.nextSequence_ = nextFact;
    lastAlgorithmEventSequence_ = nextFact - 1;
    PublishSnapshots();
    return report;
}

SemanticTransactionResult KernelRuntime::ApplySemanticTransactionCore(
    const kernel::AlgorithmSemanticContextTransaction& program,
    const SemanticEffectArguments& arguments,
    std::uint64_t currentTick,
    const kernel::AlgorithmExecutionPolicy& policy,
    std::uint64_t consumeContextCall,
    bool admitted
)
{
    SemanticTransactionResult result;
    ExecutionProfileSpan transactionProfile("semantic_transaction", arguments.subject ? arguments.subject->id : 0);
    if (!EvaluateTransaction(program, arguments, currentTick, policy, world_, catalog_, workers_, result, admitted))
        return result;
    if (consumeContextCall) result.effects.commands.push_back(kernel::WorldCommand::CancelEvent(consumeContextCall));
    kernel::WorldTransaction transaction{std::move(result.effects.commands)};
    ExecutionProfileSpan commitProfile("final_commit");
    result.commit = ApplyImmediate(transaction, currentTick);
    commitProfile.Finish(&transaction.commands, result.commit->changes.size());
    result.effects.commands = std::move(transaction.commands);
    result.status = *result.commit ? SemanticTransactionStatus::Committed
        : SemanticTransactionStatus::CommitRejected;
    return result;
}

kernel::WorldTransactionResult KernelRuntime::ApplyImmediate(
    const kernel::WorldTransaction& transaction,
    std::uint64_t currentTick
)
{
    if (currentTick < world_.tick_)
    {
        return ApplyImmediateCore(transaction, currentTick, true);
    }
    lastCommandAlgorithms_ = algorithmRuntime_.DispatchCommand(
        *querySnapshot_,
        rngSnapshot_,
        currentTick,
        transaction
    );
    kernel::WorldTransactionResult result = ApplyImmediateCore(
        transaction,
        currentTick,
        true
    );
    if (result)
    {
        ApplyAlgorithmReport(
            lastCommandAlgorithms_,
            currentTick,
            AlgorithmCommitMode::Standard
        );
    }
    return result;
}

kernel::WorldTransactionResult KernelRuntime::ApplyImmediateCore(
    const kernel::WorldTransaction& transaction,
    std::uint64_t currentTick,
    bool dispatchResultToAlgorithms
)
{
    const std::uint64_t sequence = commands_.ReserveSequence();
    if (currentTick < world_.tick_)
    {
        kernel::WorldTransactionResult rejected;
        rejected.status = kernel::WorldTransactionStatus::TickRegression;
        rejected.mechanism.status =
            kernel::MechanismTransactionStatus::TickRegression;
        const bool retainPayload = eventRetention_ != WorldEventRetention::DispatchOnly || hasEventAlgorithms_;
        events_.PublishTransactionResult(currentTick, sequence, rejected, retainPayload);
        if (!retainPayload) CaptureAlgorithmEvents(false);
        return rejected;
    }

    kernel::WorldTransactionResult result =
        world::WorldTransactionExecutor{}.Apply(
        world_,
        transaction,
        catalog_,
        currentTick
    );
    events_.PublishTransactionResult(currentTick, sequence, result,
        eventRetention_ != WorldEventRetention::DispatchOnly || hasEventAlgorithms_);
    CaptureAlgorithmEvents(dispatchResultToAlgorithms);
    if (result)
    {
        if (result.Changed())
        {
            ++world_.revision_;
        }
        world_.tick_ = currentTick;
        PublishSnapshots();
    }
    return result;
}

kernel::MechanismTransactionResult
KernelRuntime::ApplyMechanismImmediate(
    const std::vector<kernel::MechanismCommand>& commands,
    std::uint64_t currentTick
)
{
    kernel::WorldTransactionResult result = ApplyImmediate(
        kernel::WorldTransaction::FromMechanismCommands(commands),
        currentTick
    );
    if (result.status
        == kernel::WorldTransactionStatus::RuntimeCatalogNotFrozen)
    {
        result.mechanism.status =
            kernel::MechanismTransactionStatus::RuntimeCatalogNotFrozen;
    }
    return std::move(result.mechanism);
}

MechanismSchedulerTickResult KernelRuntime::RunTick(
    std::uint64_t nextTick
)
{
    lastCreateAlgorithms_ = {};
    lastTickAlgorithms_ = {};
    lastEventAlgorithms_ = {};
    lastCommandAlgorithms_ = {};
    lastDestroyAlgorithms_ = {};
    MechanismSchedulerTickResult result = scheduler_.RunTick(
        commands_,
        events_,
        catalog_,
        nextTick,
        world_.tick_,
        world_.revision_,
        [this](
            const kernel::WorldTransaction& transaction,
            std::uint64_t tick)
        {
            return world::WorldTransactionExecutor{}.Apply(
                world_,
                transaction,
                catalog_,
                tick
            );
        }
    );
    if (!result)
    {
        return result;
    }
    PublishSnapshots();

    CaptureAlgorithmEvents();
    std::vector<kernel::WorldEvent> undispatchedEvents;
    undispatchedEvents.swap(pendingAlgorithmEvents_);

    lastCreateAlgorithms_ = algorithmRuntime_.DispatchCreate(
        *querySnapshot_,
        rngSnapshot_,
        nextTick
    );
    ApplyAlgorithmReport(
        lastCreateAlgorithms_,
        nextTick,
        AlgorithmCommitMode::CompleteCreate
    );

    AlgorithmStageReport deferredAlgorithms =
        algorithmRuntime_.DispatchDeferred(
            *querySnapshot_,
            rngSnapshot_,
            nextTick
        );
    ApplyAlgorithmReport(
        deferredAlgorithms,
        nextTick,
        AlgorithmCommitMode::Standard
    );
    for (AlgorithmInvocationResult& invocation
        : deferredAlgorithms.invocations)
    {
        AlgorithmStageReport& destination = invocation.stage
                == AlgorithmRuntimeStage::Event
            ? lastEventAlgorithms_
            : lastCommandAlgorithms_;
        destination.invocations.push_back(std::move(invocation));
    }

    std::vector<kernel::ScheduledAlgorithmEvent> scheduledEvents =
        world_.algorithmInbox_.TakeReady(nextTick);
    if (!scheduledEvents.empty())
    {
        ++world_.revision_;
        PublishSnapshots();
    }

    lastEventAlgorithms_ = algorithmRuntime_.DispatchEvent(
        *querySnapshot_,
        rngSnapshot_,
        nextTick,
        undispatchedEvents,
        scheduledEvents
    );
    ApplyAlgorithmReport(
        lastEventAlgorithms_,
        nextTick,
        AlgorithmCommitMode::Standard
    );

    for (const ScheduledWorldTransactionResult& scheduled
        : result.transactions)
    {
        if (!scheduled.result)
        {
            continue;
        }
        AlgorithmStageReport commandReport =
            algorithmRuntime_.DispatchCommand(
                *querySnapshot_,
                rngSnapshot_,
                nextTick,
                scheduled.transaction
            );
        ApplyAlgorithmReport(
            commandReport,
            nextTick,
            AlgorithmCommitMode::Standard
        );
        lastCommandAlgorithms_.invocations.insert(
            lastCommandAlgorithms_.invocations.end(),
            std::make_move_iterator(
                commandReport.invocations.begin()
            ),
            std::make_move_iterator(
                commandReport.invocations.end()
            )
        );
    }

    const auto phases = algorithmRuntime_.PlanTick(*querySnapshot_);
    lastTickAlgorithms_.invocations.clear();
    for (const auto& phase : phases)
    {
        auto report = algorithmRuntime_.DispatchTickPhase(
            *querySnapshot_, rngSnapshot_, nextTick, phase.second);
        ApplyAlgorithmReport(report, nextTick, AlgorithmCommitMode::Standard);
        lastTickAlgorithms_.invocations.insert(
            lastTickAlgorithms_.invocations.end(),
            std::make_move_iterator(report.invocations.begin()),
            std::make_move_iterator(report.invocations.end()));
    }
    lastDestroyAlgorithms_ = algorithmRuntime_.DispatchDestroy(
        *querySnapshot_,
        rngSnapshot_,
        nextTick
    );
    ApplyAlgorithmReport(
        lastDestroyAlgorithms_,
        nextTick,
        AlgorithmCommitMode::DestroyInstance
    );
    result.revision = world_.revision_;
    return result;
}

void KernelRuntime::PublishSnapshots()
{
    querySnapshot_ = queryService_.Publish(world_);
    rngSnapshot_.Publish(
        world_.rngStreams_,
        world_.tick_,
        world_.revision_
    );
}

void KernelRuntime::CaptureAlgorithmEvents(bool dispatch)
{
    if (eventRetention_ == WorldEventRetention::DispatchOnly)
    {
        auto pending = events_.Drain();
        for (auto& event : pending)
        {
            if (event.sequence <= lastAlgorithmEventSequence_) continue;
            lastAlgorithmEventSequence_ = event.sequence;
            if (dispatch && hasEventAlgorithms_)
                pendingAlgorithmEvents_.push_back(std::move(event));
        }
        if (!hasEventAlgorithms_) lastAlgorithmEventSequence_ = events_.NextSequence() - 1;
        return;
    }
    const auto& pending = events_.Pending();
    const auto first = std::upper_bound(pending.begin(), pending.end(),
        lastAlgorithmEventSequence_, [](std::uint64_t sequence, const kernel::WorldEvent& event) {
            return sequence < event.sequence;
        });
    for (auto event = first; event != pending.end(); ++event)
    {
        if (dispatch && hasEventAlgorithms_) pendingAlgorithmEvents_.push_back(*event);
        lastAlgorithmEventSequence_ = event->sequence;
    }
}

std::size_t KernelRuntime::PendingAlgorithmEventCount() const noexcept
{
    return pendingAlgorithmEvents_.size();
}

std::vector<kernel::WorldEvent> KernelRuntime::DrainEvents()
{
    return events_.Drain();
}

bool KernelRuntime::TryApplyAlgorithmReportBatched(
    AlgorithmStageReport& report,
    std::uint64_t currentTick,
    AlgorithmCommitMode mode
)
{
    // Any failed invocation needs ApplyAlgorithmFault, which commits its own
    // transaction and reads the republished snapshot. Leave the whole stage to
    // the per-transaction path rather than model that here.
    for (const AlgorithmInvocationResult& invocation : report.invocations)
    {
        if (!invocation)
        {
            return false;
        }
    }

    // The batch is created lazily, on the first invocation that actually has
    // commands to apply. A stage whose invocations all produce empty
    // transactions must stay a complete no-op -- no store copy, no sequence,
    // no snapshot publication -- exactly as the per-transaction path is.
    std::optional<world::WorldTransactionBatch> batch;
    std::vector<kernel::WorldTransactionResult> committed;
    committed.reserve(report.invocations.size());
    for (const AlgorithmInvocationResult& invocation : report.invocations)
    {
        // Availability and isolation are read from the batch's working copies
        // once it exists, since those already reflect every transaction
        // applied earlier in this stage -- which is what the per-transaction
        // path gets from republishing the Query Snapshot after each commit.
        // Before the first Apply the published snapshot is still in sync with
        // the authoritative world, so it answers the same question.
        const kernel::MechanismInstance* current = batch
            ? batch->Mechanisms().Find(invocation.target)
            : querySnapshot_->Mechanisms().Find(invocation.target);
        if (current == nullptr || current->algorithmFault.isolated)
        {
            return false;
        }
        // Applied in place unless the stage appends its own lifecycle
        // command: a tick's output can be hundreds of thousands of commands,
        // and the invocation keeps it intact in case the batch is discarded
        // and the per-transaction path has to run it again.
        const std::optional<kernel::WorldTransaction> extended =
            WithLifecycleCommand(invocation, mode);
        const kernel::WorldTransaction& transaction =
            extended ? *extended : invocation.transaction;
        if (transaction.commands.empty())
        {
            continue;
        }
        if (!batch)
        {
            batch.emplace(world_, catalog_, currentTick);
            if (!batch->IsOpen())
            {
                return false;
            }
        }
        kernel::WorldTransactionResult result = batch->Apply(transaction);
        if (!result)
        {
            return false;
        }
        committed.push_back(std::move(result));
    }

    if (committed.empty())
    {
        return true;
    }
    batch->Commit();
    // Sequence reservation and result publication are deferred to here so a
    // discarded batch consumes no sequence numbers: the values handed out are
    // the same ones, in the same order, the per-transaction path would use.
    for (const kernel::WorldTransactionResult& result : committed)
    {
        const std::uint64_t sequence = commands_.ReserveSequence();
        events_.PublishTransactionResult(currentTick, sequence, result,
            eventRetention_ != WorldEventRetention::DispatchOnly || hasEventAlgorithms_);
        if (result.Changed())
        {
            ++world_.revision_;
        }
    }
    CaptureAlgorithmEvents(false);
    world_.tick_ = currentTick;
    PublishSnapshots();
    for (AlgorithmInvocationResult& invocation : report.invocations)
    {
        ReleaseCommittedTransaction(invocation);
    }
    return true;
}

std::optional<kernel::WorldTransaction> KernelRuntime::WithLifecycleCommand(
    const AlgorithmInvocationResult& invocation,
    AlgorithmCommitMode mode
)
{
    if (invocation.status != AlgorithmInvocationStatus::Completed
        || (mode != AlgorithmCommitMode::CompleteCreate
            && mode != AlgorithmCommitMode::DestroyInstance))
    {
        return std::nullopt;
    }
    kernel::WorldTransaction transaction = invocation.transaction;
    transaction.commands.push_back(kernel::WorldCommand::Mechanism(
        mode == AlgorithmCommitMode::CompleteCreate
            ? kernel::MechanismCommand::CompleteAlgorithmCreate(
                invocation.target)
            : kernel::MechanismCommand::Destroy(invocation.target)
    ));
    return transaction;
}

void KernelRuntime::ReleaseCommittedTransaction(
    AlgorithmInvocationResult& invocation
) noexcept
{
    // The world now holds what the commands produced, and the published
    // events carry whatever subscribers need. Keeping every intermediate
    // value alive until the next tick only pins memory; the report keeps the
    // status, budget and source span it exists to explain.
    invocation.transaction = kernel::WorldTransaction{};
}

void KernelRuntime::ApplyAlgorithmReport(
    AlgorithmStageReport& report,
    std::uint64_t currentTick,
    AlgorithmCommitMode mode
)
{
    if (TryApplyAlgorithmReportBatched(report, currentTick, mode))
    {
        return;
    }
    for (AlgorithmInvocationResult& invocation : report.invocations)
    {
        const kernel::MechanismInstance* current =
            querySnapshot_->Mechanisms().Find(invocation.target);
        if (current == nullptr)
        {
            invocation.status =
                AlgorithmInvocationStatus::InstanceUnavailable;
            invocation.faultCode = kernel::AlgorithmFaultCode::None;
            invocation.message =
                "Algorithm target is no longer available";
            continue;
        }
        if (current->algorithmFault.isolated)
        {
            invocation.status = AlgorithmInvocationStatus::InstanceIsolated;
            invocation.faultCode = kernel::AlgorithmFaultCode::None;
            invocation.message =
                "Algorithm target was isolated earlier in this stage";
            continue;
        }
        if (!invocation)
        {
            ApplyAlgorithmFault(invocation, currentTick);
            continue;
        }
        const std::optional<kernel::WorldTransaction> extended =
            WithLifecycleCommand(invocation, mode);
        const kernel::WorldTransaction& transaction =
            extended ? *extended : invocation.transaction;
        if (transaction.commands.empty())
        {
            continue;
        }
        const kernel::WorldTransactionResult committed = ApplyImmediateCore(
            transaction,
            currentTick,
            false
        );
        if (!committed)
        {
            invocation.status = AlgorithmInvocationStatus::TransactionRejected;
            invocation.faultCode =
                kernel::AlgorithmFaultCode::TransactionRejected;
            invocation.message = "Algorithm output transaction was rejected";
            ApplyAlgorithmFault(invocation, currentTick);
            continue;
        }
        ReleaseCommittedTransaction(invocation);
    }
}

void KernelRuntime::ApplyAlgorithmFault(
    AlgorithmInvocationResult& invocation,
    std::uint64_t currentTick
)
{
    const kernel::MechanismInstance* instance =
        querySnapshot_->Mechanisms().Find(invocation.target);
    if (instance == nullptr
        || invocation.faultCode == kernel::AlgorithmFaultCode::None)
    {
        return;
    }

    std::vector<kernel::MechanismCommand> commands;
    commands.push_back(kernel::MechanismCommand::RecordAlgorithmFault(
        invocation.target,
        invocation.faultCode,
        FaultStageFor(invocation.stage)
    ));
    if (invocation.failurePolicy
        == kernel::AlgorithmFailurePolicy::PauseInstance)
    {
        if (instance->lifecycle == kernel::MechanismLifecycleState::Active)
        {
            commands.push_back(kernel::MechanismCommand::TransitionLifecycle(
                invocation.target,
                kernel::MechanismLifecycleState::Paused
            ));
        }
        else if (instance->lifecycle
            == kernel::MechanismLifecycleState::Created)
        {
            commands.push_back(kernel::MechanismCommand::TransitionLifecycle(
                invocation.target,
                kernel::MechanismLifecycleState::Failed
            ));
        }
    }
    else if (invocation.failurePolicy
            == kernel::AlgorithmFailurePolicy::FailInstance
        && !kernel::IsTerminalMechanismLifecycleState(instance->lifecycle))
    {
        commands.push_back(kernel::MechanismCommand::TransitionLifecycle(
            invocation.target,
            kernel::MechanismLifecycleState::Failed
        ));
    }

    const kernel::WorldTransactionResult isolated = ApplyImmediateCore(
        kernel::WorldTransaction::FromMechanismCommands(
            std::move(commands)
        ),
        currentTick,
        false
    );
    if (!isolated)
    {
        invocation.message +=
            "; Algorithm fault isolation transaction was rejected";
    }
}

}
