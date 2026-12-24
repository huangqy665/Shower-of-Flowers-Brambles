#include "context_call.hpp"

#include "frozen_runtime_catalog.hpp"

namespace dillen::kernel {

MechanismValue EncodeContextCall(const ContextCallPayload& call)
{
    MechanismValue::Object object{
        {"program", MechanismValue(MechanismReference{MechanismReferenceKind::Custom,
            StableOpaqueReferenceTypeId("dillen.context_program"), call.program.value})},
        {"subject", call.subject},
        {"roles", MechanismValue(call.roles)}
    };
    if (!call.inputs.empty()) object.emplace("inputs", MechanismValue(call.inputs));
    if (call.admitted) object.emplace("admitted", MechanismValue(true));
    return MechanismValue(std::move(object));
}

bool DecodeContextCall(const MechanismValue& value, ContextCallPayload& call)
{
    const auto* object = std::get_if<MechanismValue::Object>(&value.data);
    if (!object || object->size() != 3 + object->count("inputs") + object->count("admitted")
        || !object->count("program") || !object->count("subject") || !object->count("roles")) return false;
    const auto input = object->find("inputs");
    if (input != object->end() && input->second.Kind() != MechanismValueKind::Object) return false;
    const auto admission = object->find("admitted");
    if (admission != object->end() && admission->second != MechanismValue(true)) return false;
    const auto* program = std::get_if<MechanismReference>(&object->at("program").data);
    const auto* roles = std::get_if<MechanismValue::List>(&object->at("roles").data);
    if (!program || program->kind != MechanismReferenceKind::Custom || !program->value
        || program->type != StableOpaqueReferenceTypeId("dillen.context_program") || !roles) return false;
    call = {ContextProgramId{program->value}, object->at("subject"), *roles};
    call.admitted = admission != object->end();
    if (input != object->end()) call.inputs = std::get<MechanismValue::Object>(input->second.data);
    return true;
}

bool ValidateContextCall(const ScheduledAlgorithmEvent& event, const FrozenRuntimeCatalog& catalog)
{
    ContextCallPayload call;
    if (event.type != ContextCallEventType() || event.target || event.priority != 0 || !DecodeContextCall(event.payload, call)) return false;
    const auto* program = catalog.FindContextProgram(call.program);
    if (!program || program->entries.empty() || (call.admitted && !program->admitOnSchedule)) return false;
    const auto& expected = program->entries.front().transaction.effects.subject;
    if (expected.inputs.size() != call.inputs.size()) return false;
    for (const auto& schema : expected.inputs)
    {
        const auto value = call.inputs.find(schema.name);
        if (value == call.inputs.end() || value->second.Kind() != schema.kind
            || !MechanismValueMatchesSchema(schema, value->second)) return false;
    }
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
    if (call.admitted)
        for (std::size_t index = 0; index < expected.roles.size(); ++index)
            if (expected.roles[index].schema.minimumCount
                && (index >= call.roles.size() || call.roles[index].Kind() == MechanismValueKind::Null))
                return false;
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
