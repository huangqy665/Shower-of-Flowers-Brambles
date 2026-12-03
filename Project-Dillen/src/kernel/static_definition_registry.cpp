#include "static_definition_registry.hpp"

#include <algorithm>
#include <utility>
#include <vector>

namespace dillen::kernel {

namespace {

constexpr std::size_t kMaximumStaticDefinitionDepth = 64;

const StaticDefinitionFieldSchema* FindField(
    const StaticDefinitionSchema& schema,
    std::string_view name
)
{
    const auto iterator = std::find_if(
        schema.fields.begin(),
        schema.fields.end(),
        [name](const StaticDefinitionFieldSchema& field)
        {
            return field.name == name;
        }
    );
    return iterator == schema.fields.end() ? nullptr : &*iterator;
}

void ValidateReferences(
    const MechanismValue& value,
    const StaticDefinitionRegistry& registry,
    StaticDefinitionId owner,
    const std::string& path,
    StaticDefinitionFreezeReport& report,
    std::size_t depth
)
{
    struct Work
    {
        const MechanismValue* value;
        std::string path;
        std::size_t depth;
    };
    std::vector<Work> pending{{&value, path, depth}};
    while (!pending.empty())
    {
        Work work = std::move(pending.back());
        pending.pop_back();
        if (work.depth > kMaximumStaticDefinitionDepth) continue;
        if (const auto* ref = std::get_if<MechanismReference>(&work.value->data))
        {
            const StaticDefinition* target = registry.Find(
                StaticDefinitionId{ref->value});
            if (!target)
                report.issues.push_back({
                    StaticDefinitionFreezeIssueCode::ReferenceMissing,
                    owner, work.path, StaticDefinitionId{ref->value}});
            else if (target->type.value != ref->type)
                report.issues.push_back({
                    StaticDefinitionFreezeIssueCode::ReferenceTypeMismatch,
                    owner, work.path, target->id});
        }
        else if (const auto* list =
            std::get_if<MechanismValue::List>(&work.value->data))
        {
            for (std::size_t index = list->size(); index-- > 0;)
                pending.push_back({&(*list)[index],
                    work.path + "[" + std::to_string(index) + "]", work.depth + 1});
        }
        else if (const auto* object =
            std::get_if<MechanismValue::Object>(&work.value->data))
        {
            for (auto it = object->rbegin(); it != object->rend(); ++it)
                pending.push_back({&it->second, work.path + "." + it->first,
                    work.depth + 1});
        }
    }
}


}

MechanismReference MakeStaticDefinitionReference(
    StaticDefinitionTypeId type,
    StaticDefinitionId definition
)
{
    return {
        MechanismReferenceKind::StaticDefinition,
        type.value,
        definition.value
    };
}

bool StaticDefinitionFreezeReport::Success() const noexcept
{
    return issues.empty();
}

StaticDefinitionDeclareResult StaticDefinitionRegistry::Declare(
    StaticDefinition definition,
    const StaticDefinitionSchemaRegistry& schemas
)
{
    if (frozen_)
    {
        return StaticDefinitionDeclareResult::Frozen;
    }
    if (!schemas.IsFrozen())
    {
        return StaticDefinitionDeclareResult::SchemasNotFrozen;
    }
    if (!definition.id
        || !definition.type
        || definition.schemaVersion == 0
        || definition.source.sourceName.empty()
        || !IsValidMechanismSymbol(definition.canonicalName)
        || definition.canonicalName != NormalizeMechanismSymbol(
            definition.canonicalName)
        || definition.id != StableStaticDefinitionId(
            definition.type,
            definition.canonicalName))
    {
        return StaticDefinitionDeclareResult::InvalidDefinition;
    }
    const StaticDefinitionSchema* schema = schemas.Find(
        definition.type,
        definition.schemaVersion
    );
    if (schema == nullptr)
    {
        return StaticDefinitionDeclareResult::SchemaMissing;
    }
    for (auto& field : definition.fields)
    {
        const StaticDefinitionFieldSchema* fieldSchema = FindField(
            *schema,
            field.first
        );
        if (fieldSchema == nullptr)
        {
            return StaticDefinitionDeclareResult::UnknownField;
        }
        if (!ValidateAndCompleteStaticDefinitionValue(
                fieldSchema->value,
                field.second))
        {
            return StaticDefinitionDeclareResult::FieldValueInvalid;
        }
    }
    for (const StaticDefinitionFieldSchema& fieldSchema : schema->fields)
    {
        if (definition.fields.find(fieldSchema.name)
            != definition.fields.end())
        {
            continue;
        }
        if (fieldSchema.defaultValue)
        {
            MechanismValue completed = *fieldSchema.defaultValue;
            if (!ValidateAndCompleteStaticDefinitionValue(
                    fieldSchema.value,
                    completed))
            {
                return StaticDefinitionDeclareResult::FieldValueInvalid;
            }
            definition.fields.emplace(
                fieldSchema.name,
                std::move(completed)
            );
        }
        else if (fieldSchema.required)
        {
            return StaticDefinitionDeclareResult::RequiredFieldMissing;
        }
    }
    const auto existing = indexById_.find(definition.id);
    if (existing != indexById_.end())
    {
        const StaticDefinition& stored = definitions_[existing->second];
        return stored.type == definition.type
                && stored.canonicalName == definition.canonicalName
            ? StaticDefinitionDeclareResult::DuplicateDefinition
            : StaticDefinitionDeclareResult::IdCollision;
    }
    indexById_[definition.id] = definitions_.size();
    definitions_.push_back(std::move(definition));
    return StaticDefinitionDeclareResult::Added;
}

void StaticDefinitionRegistry::Clear()
{
    if (!frozen_)
    {
        definitions_.clear();
        indexById_.clear();
    }
}

bool StaticDefinitionRegistry::Freeze(
    StaticDefinitionFreezeReport& report
)
{
    report = {};
    if (frozen_)
    {
        return true;
    }
    for (const StaticDefinition& definition : definitions_)
    {
        for (const auto& field : definition.fields)
        {
            ValidateReferences(
                field.second,
                *this,
                definition.id,
                field.first,
                report,
                0
            );
        }
    }
    if (!report.Success())
    {
        return false;
    }
    std::sort(
        definitions_.begin(),
        definitions_.end(),
        [](const StaticDefinition& first,
           const StaticDefinition& second)
        {
            return first.id < second.id;
        }
    );
    RebuildIndex();
    frozen_ = true;
    return true;
}

bool StaticDefinitionRegistry::IsFrozen() const noexcept
{
    return frozen_;
}

std::size_t StaticDefinitionRegistry::Size() const noexcept
{
    return definitions_.size();
}

const StaticDefinition* StaticDefinitionRegistry::Find(
    StaticDefinitionId id
) const
{
    const auto iterator = indexById_.find(id);
    return iterator == indexById_.end()
        ? nullptr
        : &definitions_[iterator->second];
}

const StaticDefinition* StaticDefinitionRegistry::Find(
    StaticDefinitionTypeId type,
    std::string_view canonicalName
) const
{
    const StaticDefinition* definition = Find(
        StableStaticDefinitionId(type, canonicalName)
    );
    return definition != nullptr
            && definition->type == type
            && definition->canonicalName == canonicalName
        ? definition
        : nullptr;
}

const StaticDefinition* StaticDefinitionRegistry::Resolve(
    const MechanismReference& reference
) const
{
    if (reference.kind != MechanismReferenceKind::StaticDefinition
        || reference.type == 0
        || reference.value == 0)
    {
        return nullptr;
    }
    const StaticDefinition* definition = Find(
        StaticDefinitionId{reference.value}
    );
    return definition != nullptr
            && definition->type.value == reference.type
        ? definition
        : nullptr;
}

const std::vector<StaticDefinition>&
StaticDefinitionRegistry::All() const noexcept
{
    return definitions_;
}

void StaticDefinitionRegistry::RebuildIndex()
{
    indexById_.clear();
    for (std::size_t index = 0; index < definitions_.size(); ++index)
    {
        indexById_[definitions_[index].id] = index;
    }
}

}
