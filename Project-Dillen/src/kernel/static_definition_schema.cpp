#include "static_definition_schema.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <utility>

namespace dillen::kernel {

namespace {

constexpr std::size_t kMaximumStaticDefinitionDepth = 64;

bool MatchesKind(MechanismValueKind expected, MechanismValueKind actual)
{
    return expected == actual
        || (expected == MechanismValueKind::Decimal
            && actual == MechanismValueKind::Integer);
}

std::optional<double> NumericValue(const MechanismValue& value)
{
    if (const auto* integer = std::get_if<std::int64_t>(&value.data))
    {
        return static_cast<double>(*integer);
    }
    if (const auto* decimal = std::get_if<double>(&value.data))
    {
        return *decimal;
    }
    return std::nullopt;
}

std::optional<std::size_t> ValueSize(const MechanismValue& value)
{
    if (const auto* text = std::get_if<std::string>(&value.data))
    {
        return text->size();
    }
    if (const auto* list = std::get_if<MechanismValue::List>(&value.data))
    {
        return list->size();
    }
    if (const auto* object = std::get_if<MechanismValue::Object>(&value.data))
    {
        return object->size();
    }
    return std::nullopt;
}

const StaticDefinitionFieldSchema* FindField(
    const StaticDefinitionValueSchema& schema,
    std::string_view name
)
{
    const auto iterator = std::find_if(
        schema.objectFields.begin(),
        schema.objectFields.end(),
        [name](const StaticDefinitionFieldSchema& field)
        {
            return field.name == name;
        }
    );
    return iterator == schema.objectFields.end() ? nullptr : &*iterator;
}

bool ValidateAndComplete(
    const StaticDefinitionValueSchema& schema,
    MechanismValue& value,
    std::size_t depth
)
{
    if (depth > kMaximumStaticDefinitionDepth
        || !MatchesKind(schema.kind, value.Kind()))
    {
        return false;
    }
    if (const std::optional<double> number = NumericValue(value))
    {
        if (!std::isfinite(*number)
            || (schema.minimumNumber && *number < *schema.minimumNumber)
            || (schema.maximumNumber && *number > *schema.maximumNumber))
        {
            return false;
        }
    }
    if (const std::optional<std::size_t> size = ValueSize(value))
    {
        if ((schema.minimumSize && *size < *schema.minimumSize)
            || (schema.maximumSize && *size > *schema.maximumSize))
        {
            return false;
        }
    }
    if (!schema.allowedValues.empty())
    {
        const auto* text = std::get_if<std::string>(&value.data);
        if (text == nullptr
            || std::find(
                schema.allowedValues.begin(),
                schema.allowedValues.end(),
                *text) == schema.allowedValues.end())
        {
            return false;
        }
    }
    if (schema.kind == MechanismValueKind::Reference)
    {
        const auto* reference = std::get_if<MechanismReference>(&value.data);
        return reference != nullptr
            && schema.referenceType
            && *schema.referenceType
            && reference->kind == MechanismReferenceKind::StaticDefinition
            && reference->type == schema.referenceType->value
            && reference->value != 0;
    }
    if (schema.kind == MechanismValueKind::List)
    {
        auto* list = std::get_if<MechanismValue::List>(&value.data);
        if (list == nullptr || schema.listElement == nullptr)
        {
            return false;
        }
        for (MechanismValue& element : list->MutableItems())
        {
            if (!ValidateAndComplete(
                    *schema.listElement,
                    element,
                    depth + 1))
            {
                return false;
            }
        }
    }
    if (schema.kind == MechanismValueKind::Object)
    {
        auto* object = std::get_if<MechanismValue::Object>(&value.data);
        if (object == nullptr)
        {
            return false;
        }
        for (auto& entry : object->MutableItems())
        {
            const StaticDefinitionFieldSchema* field = FindField(
                schema,
                entry.first
            );
            if (field == nullptr
                || !ValidateAndComplete(
                    field->value,
                    entry.second,
                    depth + 1))
            {
                return false;
            }
        }
        for (const StaticDefinitionFieldSchema& field : schema.objectFields)
        {
            if (object->find(field.name) != object->end())
            {
                continue;
            }
            if (field.defaultValue)
            {
                MechanismValue completed = *field.defaultValue;
                if (!ValidateAndComplete(
                        field.value,
                        completed,
                        depth + 1))
                {
                    return false;
                }
                object->emplace(field.name, std::move(completed));
            }
            else if (field.required)
            {
                return false;
            }
        }
    }
    return true;
}

bool ValidValueSchema(
    const StaticDefinitionValueSchema& schema,
    std::size_t depth
)
{
    if (depth > kMaximumStaticDefinitionDepth)
    {
        return false;
    }
    const bool numeric = schema.kind == MechanismValueKind::Integer
        || schema.kind == MechanismValueKind::Decimal;
    const bool sized = schema.kind == MechanismValueKind::String
        || schema.kind == MechanismValueKind::List
        || schema.kind == MechanismValueKind::Object;
    if (((schema.minimumNumber || schema.maximumNumber) && !numeric)
        || ((schema.minimumSize || schema.maximumSize) && !sized)
        || (schema.minimumNumber && !std::isfinite(*schema.minimumNumber))
        || (schema.maximumNumber && !std::isfinite(*schema.maximumNumber))
        || (schema.minimumNumber && schema.maximumNumber
            && *schema.minimumNumber > *schema.maximumNumber)
        || (schema.minimumSize && schema.maximumSize
            && *schema.minimumSize > *schema.maximumSize)
        || (schema.kind == MechanismValueKind::Reference
            && (!schema.referenceType || !*schema.referenceType))
        || (schema.kind != MechanismValueKind::Reference
            && schema.referenceType)
        || (schema.kind == MechanismValueKind::List
            && schema.listElement == nullptr)
        || (schema.kind != MechanismValueKind::List
            && schema.listElement != nullptr)
        || (schema.kind != MechanismValueKind::Object
            && !schema.objectFields.empty())
        || (!schema.allowedValues.empty()
            && schema.kind != MechanismValueKind::String))
    {
        return false;
    }
    if (schema.listElement
        && !ValidValueSchema(*schema.listElement, depth + 1))
    {
        return false;
    }
    std::set<std::string> allowedValues;
    for (const std::string& value : schema.allowedValues)
    {
        if (!allowedValues.emplace(value).second)
        {
            return false;
        }
    }
    std::set<std::string> names;
    for (const StaticDefinitionFieldSchema& field : schema.objectFields)
    {
        if (!IsValidMechanismSymbol(field.name)
            || field.name != NormalizeMechanismSymbol(field.name)
            || !names.emplace(field.name).second
            || !ValidValueSchema(field.value, depth + 1))
        {
            return false;
        }
        if (field.defaultValue)
        {
            MechanismValue value = *field.defaultValue;
            if (!ValidateAndComplete(field.value, value, depth + 1))
            {
                return false;
            }
        }
    }
    return true;
}

}

StaticDefinitionValueSchema::StaticDefinitionValueSchema() = default;

StaticDefinitionValueSchema::StaticDefinitionValueSchema(
    const StaticDefinitionValueSchema& other
)
    : kind(other.kind),
      minimumNumber(other.minimumNumber),
      maximumNumber(other.maximumNumber),
      minimumSize(other.minimumSize),
      maximumSize(other.maximumSize),
      allowedValues(other.allowedValues),
      referenceType(other.referenceType),
      listElement(other.listElement
            ? std::make_unique<StaticDefinitionValueSchema>(
                *other.listElement)
            : nullptr),
      objectFields(other.objectFields)
{
}

StaticDefinitionValueSchema& StaticDefinitionValueSchema::operator=(
    const StaticDefinitionValueSchema& other
)
{
    if (this != &other)
    {
        StaticDefinitionValueSchema copy(other);
        *this = std::move(copy);
    }
    return *this;
}

StaticDefinitionValueSchema::StaticDefinitionValueSchema(
    StaticDefinitionValueSchema&& other
) noexcept = default;

StaticDefinitionValueSchema& StaticDefinitionValueSchema::operator=(
    StaticDefinitionValueSchema&& other
) noexcept = default;

StaticDefinitionValueSchema::~StaticDefinitionValueSchema() = default;

bool IsValidStaticDefinitionValueSchema(
    const StaticDefinitionValueSchema& schema
)
{
    return ValidValueSchema(schema, 0);
}

bool ValidateAndCompleteStaticDefinitionValue(
    const StaticDefinitionValueSchema& schema,
    MechanismValue& value
)
{
    return ValidateAndComplete(schema, value, 0);
}

StaticDefinitionSchemaRegisterResult StaticDefinitionSchemaRegistry::Register(
    StaticDefinitionSchema schema
)
{
    if (frozen_)
    {
        return StaticDefinitionSchemaRegisterResult::Frozen;
    }
    if (!schema.type
        || schema.version == 0
        || !IsValidMechanismSymbol(schema.canonicalName)
        || schema.canonicalName != NormalizeMechanismSymbol(
            schema.canonicalName)
        || schema.type != StableStaticDefinitionTypeId(
            schema.canonicalName))
    {
        return StaticDefinitionSchemaRegisterResult::InvalidSchema;
    }
    const auto key = std::make_pair(schema.type.value, schema.version);
    if (indexByVersion_.find(key) != indexByVersion_.end())
    {
        return StaticDefinitionSchemaRegisterResult::DuplicateVersion;
    }
    for (const StaticDefinitionSchema& existing : schemas_)
    {
        if (existing.type == schema.type
            && existing.canonicalName != schema.canonicalName)
        {
            return StaticDefinitionSchemaRegisterResult::TypeCollision;
        }
    }
    std::set<std::string> names;
    for (const StaticDefinitionFieldSchema& field : schema.fields)
    {
        if (!IsValidMechanismSymbol(field.name)
            || field.name != NormalizeMechanismSymbol(field.name)
            || !names.emplace(field.name).second
            || !IsValidStaticDefinitionValueSchema(field.value))
        {
            return StaticDefinitionSchemaRegisterResult::InvalidSchema;
        }
        if (field.defaultValue)
        {
            MechanismValue value = *field.defaultValue;
            if (!ValidateAndCompleteStaticDefinitionValue(
                    field.value,
                    value))
            {
                return StaticDefinitionSchemaRegisterResult::InvalidSchema;
            }
        }
    }
    indexByVersion_[key] = schemas_.size();
    schemas_.push_back(std::move(schema));
    return StaticDefinitionSchemaRegisterResult::Added;
}

void StaticDefinitionSchemaRegistry::Clear()
{
    if (!frozen_)
    {
        schemas_.clear();
        indexByVersion_.clear();
        latestByType_.clear();
    }
}

void StaticDefinitionSchemaRegistry::Freeze()
{
    if (frozen_)
    {
        return;
    }
    std::sort(
        schemas_.begin(),
        schemas_.end(),
        [](const StaticDefinitionSchema& first,
           const StaticDefinitionSchema& second)
        {
            if (first.type != second.type)
            {
                return first.type < second.type;
            }
            return first.version < second.version;
        }
    );
    RebuildIndexes();
    frozen_ = true;
}

bool StaticDefinitionSchemaRegistry::IsFrozen() const noexcept
{
    return frozen_;
}

std::size_t StaticDefinitionSchemaRegistry::Size() const noexcept
{
    return schemas_.size();
}

const StaticDefinitionSchema* StaticDefinitionSchemaRegistry::Find(
    StaticDefinitionTypeId type,
    std::uint32_t version
) const
{
    const auto iterator = indexByVersion_.find({type.value, version});
    return iterator == indexByVersion_.end()
        ? nullptr
        : &schemas_[iterator->second];
}

const StaticDefinitionSchema* StaticDefinitionSchemaRegistry::Find(
    std::string_view canonicalName,
    std::uint32_t version
) const
{
    const StaticDefinitionTypeId type = StableStaticDefinitionTypeId(
        canonicalName
    );
    const StaticDefinitionSchema* schema = Find(type, version);
    return schema != nullptr && schema->canonicalName == canonicalName
        ? schema
        : nullptr;
}

const StaticDefinitionSchema* StaticDefinitionSchemaRegistry::Latest(
    StaticDefinitionTypeId type
) const
{
    const auto iterator = latestByType_.find(type);
    return iterator == latestByType_.end()
        ? nullptr
        : &schemas_[iterator->second];
}

const std::vector<StaticDefinitionSchema>&
StaticDefinitionSchemaRegistry::All() const noexcept
{
    return schemas_;
}

void StaticDefinitionSchemaRegistry::RebuildIndexes()
{
    indexByVersion_.clear();
    latestByType_.clear();
    for (std::size_t index = 0; index < schemas_.size(); ++index)
    {
        const StaticDefinitionSchema& schema = schemas_[index];
        indexByVersion_[{schema.type.value, schema.version}] = index;
        latestByType_[schema.type] = index;
    }
}

}
