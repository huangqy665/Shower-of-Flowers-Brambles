#include "static_entity_binding.hpp"

#include <algorithm>
#include <set>
#include <utility>

namespace dillen::authoring {

bool BindStaticEntityTable(
    const StaticEntityTableBinding& binding,
    const std::vector<const kernel::StaticDefinition*>& definitions,
    const kernel::StaticDefinitionSchema& sourceSchema,
    const kernel::ComponentSchemaRegistry& schemas,
    std::vector<kernel::EntityDefinition>& output,
    parser::DiagnosticBag& diagnostics
)
{
    output.clear();
    const auto reject = [&](std::string message, parser::SourceSpan span)
    {
        diagnostics.Error("dillen.authoring.static_entity_invalid", std::move(message), span);
        return false;
    };
    if (!schemas.IsFrozen() || binding.components.empty()
        || binding.staticSchemaVersion == 0 || binding.identityField.empty()
        || binding.namePrefix.empty() || binding.staticPackageName.empty()
        || binding.matchField.empty() != binding.matchValue.empty()
        || !kernel::IsValidMechanismSymbol(binding.entityTypeName)
        || !kernel::IsValidMechanismSymbol(binding.staticTypeName))
        return reject("static Entity table requires explicit identity, types and frozen Schemas", binding.sourceSpan);
    std::set<kernel::ComponentTypeId> componentTypes;
    if (sourceSchema.type != kernel::StableStaticDefinitionTypeId(binding.staticTypeName)
        || sourceSchema.version != binding.staticSchemaVersion)
        return reject("static Entity source Schema disagrees with its declaration", binding.sourceSpan);
    const auto identitySchema = std::find_if(sourceSchema.fields.begin(), sourceSchema.fields.end(),
        [&binding](const auto& field) { return field.name == binding.identityField; });
    if (identitySchema == sourceSchema.fields.end()
        || (identitySchema->value.kind != kernel::MechanismValueKind::String && identitySchema->value.kind != kernel::MechanismValueKind::Integer))
        return reject("static Entity identity must have a declared String or Integer Schema", binding.sourceSpan);
    if (!binding.matchField.empty()
        && std::none_of(sourceSchema.fields.begin(), sourceSchema.fields.end(), [&binding](const auto& field)
            { return field.name == binding.matchField && field.value.kind == kernel::MechanismValueKind::String; }))
        return reject("static Entity match field must have a declared String Schema", binding.sourceSpan);
    for (const auto& component : binding.components)
    {
        const auto type = kernel::StableComponentTypeId(component.typeName);
        const auto* schema = schemas.Find(type, component.schemaVersion);
        if (!schema || !componentTypes.insert(type).second)
            return reject("static Entity table names a missing or duplicate Component", component.sourceSpan);
        std::set<std::string> targets;
        for (const auto& field : component.fields)
        {
            const auto declared = std::find_if(schema->fields.begin(), schema->fields.end(),
                [&field](const auto& candidate) { return candidate.name == field.target; });
            if (field.sourceDefinition)
            {
                if (!field.sourceField.empty() || field.packedBits || field.omitMissing
                    || declared == schema->fields.end() || !targets.insert(field.target).second
                    || declared->kind != kernel::MechanismValueKind::Reference
                    || (declared->referenceKind && *declared->referenceKind != kernel::MechanismReferenceKind::StaticDefinition)
                    || (declared->referenceType && *declared->referenceType != sourceSchema.type.value))
                    return reject("source Definition requires a matching Reference target", field.sourceSpan);
                continue;
            }
            const auto source = std::find_if(sourceSchema.fields.begin(), sourceSchema.fields.end(),
                [&field](const auto& candidate) { return candidate.name == field.sourceField; });
            if (field.sourceField.empty() || declared == schema->fields.end()
                || source == sourceSchema.fields.end()
                || !targets.insert(field.target).second || field.packedBits > 63
                || (field.packedBits && (declared->kind != kernel::MechanismValueKind::Integer
                    || source->value.kind != kernel::MechanismValueKind::List || !source->value.listElement
                    || source->value.listElement->kind != kernel::MechanismValueKind::Integer))
                || (!field.packedBits && declared->kind != source->value.kind))
                return reject("invalid static Entity field mapping", field.sourceSpan);
        }
        for (const auto& field : schema->fields)
            if (field.required && !field.defaultValue
                && !targets.count(field.name))
                return reject("static Entity omits a required Component field: " + field.name, component.sourceSpan);
    }
    std::vector<kernel::EntityDefinition> entities;
    std::set<kernel::EntityDefinitionId> identities;
    const auto staticType = kernel::StableStaticDefinitionTypeId(binding.staticTypeName);
    for (const auto* definition : definitions)
    {
        if (!definition || definition->type != staticType
            || definition->schemaVersion != binding.staticSchemaVersion)
            return reject("static Entity source disagrees with its declared type or version", binding.sourceSpan);
        if (!binding.matchField.empty())
        {
            const auto match = definition->fields.find(binding.matchField);
            if (match == definition->fields.end() || !std::holds_alternative<std::string>(match->second.data))
                return reject("static Entity match field must be a declared String", binding.sourceSpan);
            if (std::get<std::string>(match->second.data) != binding.matchValue) continue;
        }
        const auto identity = definition->fields.find(binding.identityField);
        if (identity == definition->fields.end())
            return reject("static Entity identity field is absent", binding.sourceSpan);
        std::string suffix;
        if (const auto* text = std::get_if<std::string>(&identity->second.data)) suffix = *text;
        else if (const auto* integer = std::get_if<std::int64_t>(&identity->second.data)) suffix = std::to_string(*integer);
        else return reject("static Entity identity must be String or Integer", binding.sourceSpan);
        kernel::EntityDefinition entity;
        entity.type = kernel::StableEntityTypeId(binding.entityTypeName);
        entity.canonicalName = kernel::NormalizeMechanismSymbol(binding.namePrefix + suffix);
        entity.id = kernel::StableEntityDefinitionId(entity.type, entity.canonicalName);
        if (suffix.empty() || !kernel::IsValidMechanismSymbol(entity.canonicalName)
            || !identities.insert(entity.id).second)
            return reject("invalid or duplicate static Entity identity", binding.sourceSpan);
        for (const auto& declared : binding.components)
        {
            kernel::EntityComponentDefinition component;
            component.type = kernel::StableComponentTypeId(declared.typeName);
            component.schemaVersion = declared.schemaVersion;
            const auto* schema = schemas.Find(component.type, component.schemaVersion);
            for (const auto& field : declared.fields)
            {
                if (field.sourceDefinition)
                {
                    component.fields.emplace(field.target, kernel::MechanismValue(
                        kernel::MakeStaticDefinitionReference(definition->type, definition->id)));
                    continue;
                }
                const auto source = definition->fields.find(field.sourceField);
                if (source == definition->fields.end())
                {
                    if (field.omitMissing) continue;
                    return reject("mapped static Entity source field is absent: " + field.sourceField, field.sourceSpan);
                }
                kernel::MechanismValue value = source->second;
                if (field.packedBits)
                {
                    const auto* parts = std::get_if<kernel::MechanismValue::List>(&value.data);
                    if (!parts || parts->empty() || parts->size() > 63 / field.packedBits)
                        return reject("packed static Entity value must fit a nonnegative Integer", field.sourceSpan);
                    std::uint64_t packed = 0;
                    const std::uint64_t limit = (std::uint64_t{1} << field.packedBits) - 1;
                    for (const auto& part : *parts)
                    {
                        const auto* integer = std::get_if<std::int64_t>(&part.data);
                        if (!integer || *integer < 0 || static_cast<std::uint64_t>(*integer) > limit)
                            return reject("packed static Entity list member is outside its declared bit width", field.sourceSpan);
                        packed = (packed << field.packedBits) | static_cast<std::uint64_t>(*integer);
                    }
                    value = kernel::MechanismValue(static_cast<std::int64_t>(packed));
                }
                const auto target = std::find_if(schema->fields.begin(), schema->fields.end(),
                    [&field](const auto& candidate) { return candidate.name == field.target; });
                if (!kernel::MechanismValueMatchesSchema(*target, value))
                    return reject("static Entity value does not match its Component Schema", field.sourceSpan);
                component.fields.emplace(field.target, std::move(value));
            }
            for (const auto& field : schema->fields)
                if (field.required && !field.defaultValue && !component.fields.count(field.name))
                    return reject("static Entity omits a required Component field: " + field.name, declared.sourceSpan);
            entity.components.push_back(std::move(component));
        }
        entities.push_back(std::move(entity));
    }
    output = std::move(entities);
    return true;
}

}
