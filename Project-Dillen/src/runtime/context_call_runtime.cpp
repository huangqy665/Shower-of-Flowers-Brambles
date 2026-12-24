#include "kernel_runtime.hpp"

#include "context_call.hpp"

namespace dillen::runtime {
namespace {

kernel::MechanismValue EncodeSubject(const std::optional<SemanticScopeSubject>& subject)
{
    using namespace kernel;
    if (!subject) return {};
    MechanismReferenceKind kind;
    switch (subject->kind)
    {
    case AlgorithmSemanticScopeSubjectKind::Entity: kind = MechanismReferenceKind::Entity; break;
    case AlgorithmSemanticScopeSubjectKind::MechanismInstance: kind = MechanismReferenceKind::MechanismInstance; break;
    case AlgorithmSemanticScopeSubjectKind::Relation: kind = MechanismReferenceKind::Relation; break;
    case AlgorithmSemanticScopeSubjectKind::StaticDefinition: kind = MechanismReferenceKind::StaticDefinition; break;
    case AlgorithmSemanticScopeSubjectKind::Value:
        return MechanismValue(MechanismValue::Object{{"value", subject->value}});
    default: return {};
    }
    return MechanismValue(MechanismReference{kind, subject->type, subject->id});
}

bool ReadCall(const kernel::ScheduledAlgorithmEvent& event, const kernel::FrozenRuntimeCatalog& catalog, PendingContextCall& output)
{
    using namespace kernel;
    ContextCallPayload payload;
    if (!ValidateContextCall(event, catalog) || !DecodeContextCall(event.payload, payload)) return false;
    PendingContextCall call;
    call.sequence = event.sequence;
    call.dueTick = event.dueTick;
    call.program = payload.program;
    call.admitted = payload.admitted;
    call.arguments.inputs = payload.inputs;
    SemanticScopeSubject subject;
    if (const auto* reference = std::get_if<MechanismReference>(&payload.subject.data))
    {
        switch (reference->kind)
        {
        case MechanismReferenceKind::Entity: subject.kind = AlgorithmSemanticScopeSubjectKind::Entity; break;
        case MechanismReferenceKind::MechanismInstance: subject.kind = AlgorithmSemanticScopeSubjectKind::MechanismInstance; break;
        case MechanismReferenceKind::Relation: subject.kind = AlgorithmSemanticScopeSubjectKind::Relation; break;
        case MechanismReferenceKind::StaticDefinition: subject.kind = AlgorithmSemanticScopeSubjectKind::StaticDefinition; break;
        default: return false;
        }
        subject.type = reference->type;
        subject.id = reference->value;
    }
    else
    {
        subject.kind = AlgorithmSemanticScopeSubjectKind::Value;
        subject.value = std::get<MechanismValue::Object>(payload.subject.data).at("value");
    }
    call.arguments.subject = std::move(subject);
    for (const auto& role : payload.roles)
    {
        if (role.Kind() == MechanismValueKind::Null) call.arguments.roles.push_back(std::nullopt);
        else
        {
            std::vector<MechanismReference> references;
            for (const auto& member : std::get<MechanismValue::List>(role.data)) references.push_back(std::get<MechanismReference>(member.data));
            call.arguments.roles.push_back(std::move(references));
        }
    }
    output = std::move(call);
    return true;
}

}

bool KernelRuntime::PrepareContextCall(kernel::ContextProgramId program, const SemanticEffectArguments& arguments,
    std::uint64_t dueTick, kernel::WorldCommand& command) const
{
    kernel::ContextCallPayload payload;
    payload.program = program;
    payload.inputs = arguments.inputs;
    payload.subject = EncodeSubject(arguments.subject);
    for (const auto& role : arguments.roles)
    {
        if (!role) payload.roles.emplace_back();
        else
        {
            kernel::MechanismValue::List references;
            for (const auto& reference : *role) references.emplace_back(reference);
            payload.roles.emplace_back(std::move(references));
        }
    }
    const kernel::ScheduledAlgorithmEvent event{0, kernel::ContextCallEventType(), {}, dueTick, 0, kernel::EncodeContextCall(payload)};
    if (dueTick < world_.Tick() || !kernel::ValidateContextCall(event, catalog_)) return false;
    command = kernel::WorldCommand::ScheduleEvent(event.type, {}, dueTick, 0, event.payload);
    return true;
}

std::vector<PendingContextCall> KernelRuntime::PendingContextCalls() const
{
    std::vector<PendingContextCall> calls;
    for (const auto& event : Query().ScheduledEvents().Pending())
    {
        PendingContextCall call;
        if (ReadCall(event, catalog_, call)) calls.push_back(std::move(call));
    }
    return calls;
}

bool KernelRuntime::FindContextCall(std::uint64_t sequence, PendingContextCall& call) const
{
    for (const auto& event : Query().ScheduledEvents().Pending())
        if (event.sequence == sequence) return ReadCall(event, catalog_, call);
    return false;
}

SemanticPredicateResult KernelRuntime::CheckContextCall(std::uint64_t sequence,
    const kernel::AlgorithmExecutionPolicy& policy) const
{
    PendingContextCall call;
    if (!FindContextCall(sequence, call) || call.dueTick > world_.Tick())
    {
        SemanticPredicateResult result;
        result.message = "pending context call is missing or is not due";
        return result;
    }
    if (!call.admitted) return CheckContextProgram(call.program, call.arguments, policy);
    AlgorithmExecutionBudget budget(policy);
    const auto snapshot = AcquireQuerySnapshot();
    SemanticQueryContext context{*snapshot, snapshot->Mechanisms(), catalog_, budget};
    context.subject = call.arguments.subject;
    context.roles = call.arguments.roles;
    context.inputs = &call.arguments.inputs;
    return EvaluateSemanticPredicate(catalog_.FindContextProgram(call.program)->Precondition(), context, true);
}

SemanticTransactionResult KernelRuntime::ApplyContextCall(std::uint64_t sequence,
    std::optional<kernel::ContextEntryId> entry, const kernel::AlgorithmExecutionPolicy& policy)
{
    SemanticTransactionResult result;
    PendingContextCall call;
    if (!FindContextCall(sequence, call))
    {
        result.status = SemanticTransactionStatus::CallMissing;
        result.precondition.message = "pending context call is missing or was already consumed";
        return result;
    }
    if (call.dueTick > world_.Tick())
    {
        result.status = SemanticTransactionStatus::CallNotReady;
        result.precondition.message = "pending context call is not due";
        return result;
    }
    const auto* program = catalog_.FindContextProgram(call.program);
    for (const auto& candidate : program->entries)
        if ((!entry && !candidate.id) || (entry && *entry && candidate.id == *entry))
            return ApplySemanticTransactionCore(candidate.transaction, call.arguments, world_.Tick(), policy, sequence, call.admitted);
    result.status = SemanticTransactionStatus::EntryMissing;
    return result;
}

}
