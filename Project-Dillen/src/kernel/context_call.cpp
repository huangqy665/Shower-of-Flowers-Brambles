#include "context_call.hpp"

#include "frozen_runtime_catalog.hpp"

namespace dillen::kernel {

MechanismValue EncodeContextCall(const ContextCallPayload& call)
{
    return MechanismValue(MechanismValue::Object{
        {"program", MechanismValue(MechanismReference{MechanismReferenceKind::Custom,
            StableOpaqueReferenceTypeId("dillen.context_program"), call.program.value})},
        {"subject", call.subject},
        {"roles", MechanismValue(call.roles)}
    });
}

bool DecodeContextCall(const MechanismValue& value, ContextCallPayload& call)
{
    const auto* object = std::get_if<MechanismValue::Object>(&value.data);
    if (!object || object->size() != 3 || !object->count("program") || !object->count("subject") || !object->count("roles")) return false;
    const auto* program = std::get_if<MechanismReference>(&object->at("program").data);
    const auto* roles = std::get_if<MechanismValue::List>(&object->at("roles").data);
    if (!program || program->kind != MechanismReferenceKind::Custom || !program->value
        || program->type != StableOpaqueReferenceTypeId("dillen.context_program") || !roles) return false;
    call = {ContextProgramId{program->value}, object->at("subject"), *roles};
    return true;
}

bool ValidateContextCall(const ScheduledAlgorithmEvent& event, const FrozenRuntimeCatalog& catalog)
{
    ContextCallPayload call;
    if (event.type != ContextCallEventType() || event.target || event.priority != 0 || !DecodeContextCall(event.payload, call)) return false;
    const auto* program = catalog.FindContextProgram(call.program);
    if (!program || program->entries.empty()) return false;
    const auto& expected = program->entries.front().transaction.effects.subject;
    if (expected.kind == AlgorithmSemanticScopeSubjectKind::Value)
    {
        const auto* wrapped = std::get_if<MechanismValue::Object>(&call.subject.data);
        if (!wrapped || wrapped->size() != 1 || !wrapped->count("value")) return false;
    }
    else
    {
        const auto* subject = std::get_if<MechanismReference>(&call.subject.data);
        if (!subject || !subject->value || !subject->type || subject->kind != expected.referenceKind
            || (expected.referenceType && subject->type != *expected.referenceType)) return false;
    }
    if (call.roles.size() > expected.roles.size()) return false;
    for (std::size_t index = 0; index < call.roles.size(); ++index)
    {
        const auto& role = call.roles[index];
        if (role.Kind() == MechanismValueKind::Null) continue;
        const auto* members = std::get_if<MechanismValue::List>(&role.data);
        if (!members) return false;
        if (members->size() < expected.roles[index].schema.minimumCount
            || (expected.roles[index].schema.maximumCount && members->size() > *expected.roles[index].schema.maximumCount)) return false;
        for (const auto& member : *members)
        {
            const auto* reference = std::get_if<MechanismReference>(&member.data);
            if (!reference || !reference->value || !reference->type || reference->kind != expected.roles[index].schema.referenceKind
                || (expected.roles[index].schema.referenceType && reference->type != *expected.roles[index].schema.referenceType)) return false;
        }
    }
    return true;
}

}
