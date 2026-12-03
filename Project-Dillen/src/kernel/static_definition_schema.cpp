#include "static_definition_schema.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <memory>
#include <utility>
#include <vector>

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
    // Do not change the Schema's default completion semantics: validate
    // existing fields first (in key order), then inject missing defaults in
    // Schema declaration order, after each default has been validated.
    struct Frame
    {
        enum class Phase { Enter, Children, Defaults } phase = Phase::Enter;
        const StaticDefinitionValueSchema* schema;
        MechanismValue* value;
        std::size_t depth;
        std::size_t next = 0;
        std::vector<std::string> keys;
        std::unique_ptr<MechanismValue> completing;
    };
    std::vector<Frame> pending;
    pending.push_back({Frame::Phase::Enter, &schema, &value, depth});

    while (!pending.empty())
    {
        Frame& frame = pending.back();
        const auto& spec = *frame.schema;
        MechanismValue& current = *frame.value;
        if (frame.phase == Frame::Phase::Enter)
        {
            if (frame.depth > kMaximumStaticDefinitionDepth
                || !MatchesKind(spec.kind, current.Kind())) return false;
            if (const auto number = NumericValue(current))
                if (!std::isfinite(*number)
                    || (spec.minimumNumber && *number < *spec.minimumNumber)
                    || (spec.maximumNumber && *number > *spec.maximumNumber))
                    return false;
            if (const auto size = ValueSize(current))
                if ((spec.minimumSize && *size < *spec.minimumSize)
                    || (spec.maximumSize && *size > *spec.maximumSize))
                    return false;
            if (!spec.allowedValues.empty())
            {
                const auto* text = std::get_if<std::string>(&current.data);
                if (!text || std::find(spec.allowedValues.begin(),
                        spec.allowedValues.end(), *text)
                        == spec.allowedValues.end()) return false;
            }
            if (spec.kind == MechanismValueKind::Reference)
            {
                const auto* ref = std::get_if<MechanismReference>(&current.data);
                if (!ref || !spec.referenceType || !*spec.referenceType
                    || ref->kind != MechanismReferenceKind::StaticDefinition
                    || ref->type != spec.referenceType->value
                    || ref->value == 0) return false;
                pending.pop_back();
                continue;
            }
            if (spec.kind == MechanismValueKind::List)
            {
                if (!std::get_if<MechanismValue::List>(&current.data)
                    || !spec.listElement) return false;
            }
            if (spec.kind == MechanismValueKind::Object)
            {
                const auto* object = std::get_if<MechanismValue::Object>(&current.data);
                if (!object) return false;
                for (const auto& item : *object)
                    frame.keys.push_back(item.first);
            }
            if (spec.kind != MechanismValueKind::List
                && spec.kind != MechanismValueKind::Object)
            {
                pending.pop_back();
                continue;
            }
            frame.phase = Frame::Phase::Children;
        }
        if (frame.phase == Frame::Phase::Children)
        {
            if (spec.kind == MechanismValueKind::List)
            {
                auto& list = std::get<MechanismValue::List>(current.data);
                if (frame.next == list.size())
                {
                    pending.pop_back();
                    continue;
                }
                const std::size_t next = frame.next++;
                const auto level = frame.depth + 1;
                pending.push_back({Frame::Phase::Enter, spec.listElement.get(),
                    &list[next], level});
                continue;
            }
            auto& object = std::get<MechanismValue::Object>(current.data);
            if (frame.next < frame.keys.size())
            {
                const auto& key = frame.keys[frame.next++];
                const auto* field = FindField(spec, key);
                if (!field) return false;
                auto* child = object.Mutable(key);
                if (!child) return false;
                const auto level = frame.depth + 1;
                pending.push_back({Frame::Phase::Enter, &field->value,
                    child, level});
                continue;
            }
            frame.phase = Frame::Phase::Defaults;
            frame.next = 0;
        }
        if (frame.phase == Frame::Phase::Defaults)
        {
            auto& object = std::get<MechanismValue::Object>(current.data);
            if (frame.completing)
            {
                const auto& field = spec.objectFields[frame.next];
                object.emplace(field.name, std::move(*frame.completing));
                frame.completing.reset();
                ++frame.next;
                continue;
            }
            if (frame.next == spec.objectFields.size())
            {
                pending.pop_back();
                continue;
            }
            const auto& field = spec.objectFields[frame.next];
            if (object.find(field.name) != object.end())
            {
                ++frame.next;
                continue;
            }
            if (field.defaultValue)
            {
                frame.completing = std::make_unique<MechanismValue>(
                    *field.defaultValue);
                const std::size_t level = frame.depth + 1;
                pending.push_back({Frame::Phase::Enter, &field.value,
                    frame.completing.get(), level});
                continue;
            }
            if (field.required) return false;
            ++frame.next;
        }
    }
    return true;
}

bool ValidValueSchema(
    const StaticDefinitionValueSchema& schema,
    std::size_t depth
)
{
    struct Frame
    {
        const StaticDefinitionValueSchema* schema;
        std::size_t depth;
        bool entered = false;
        bool listDone = false;
        bool waitingField = false;
        std::size_t next = 0;
        std::set<std::string> names;
    };
    std::vector<Frame> pending{{&schema, depth}};
    while (!pending.empty())
    {
        Frame& frame = pending.back();
        const auto& spec = *frame.schema;
        if (!frame.entered)
        {
            if (frame.depth > kMaximumStaticDefinitionDepth) return false;
            const bool numeric = spec.kind == MechanismValueKind::Integer
                || spec.kind == MechanismValueKind::Decimal;
            const bool sized = spec.kind == MechanismValueKind::String
                || spec.kind == MechanismValueKind::List
                || spec.kind == MechanismValueKind::Object;
            if (((spec.minimumNumber || spec.maximumNumber) && !numeric)
                || ((spec.minimumSize || spec.maximumSize) && !sized)
                || (spec.minimumNumber && !std::isfinite(*spec.minimumNumber))
                || (spec.maximumNumber && !std::isfinite(*spec.maximumNumber))
                || (spec.minimumNumber && spec.maximumNumber
                    && *spec.minimumNumber > *spec.maximumNumber)
                || (spec.minimumSize && spec.maximumSize
                    && *spec.minimumSize > *spec.maximumSize)
                || (spec.kind == MechanismValueKind::Reference
                    && (!spec.referenceType || !*spec.referenceType))
                || (spec.kind != MechanismValueKind::Reference && spec.referenceType)
                || (spec.kind == MechanismValueKind::List && !spec.listElement)
                || (spec.kind != MechanismValueKind::List && spec.listElement)
                || (spec.kind != MechanismValueKind::Object && !spec.objectFields.empty())
                || (!spec.allowedValues.empty() && spec.kind != MechanismValueKind::String))
                return false;
            std::set<std::string> allowed;
            for (const auto& text : spec.allowedValues)
                if (!allowed.emplace(text).second) return false;
            frame.entered = true;
        }
        if (!frame.listDone)
        {
            frame.listDone = true;
            if (spec.listElement)
            {
                pending.push_back({spec.listElement.get(), frame.depth + 1});
                continue;
            }
        }
        if (frame.waitingField)
        {
            const auto& field = spec.objectFields[frame.next];
            if (field.defaultValue)
            {
                MechanismValue completed = *field.defaultValue;
                if (!ValidateAndComplete(field.value, completed, frame.depth + 1))
                    return false;
            }
            frame.waitingField = false;
            ++frame.next;
            continue;
        }
        if (frame.next == spec.objectFields.size())
        {
            pending.pop_back();
            continue;
        }
        const auto& field = spec.objectFields[frame.next];
        if (!IsValidMechanismSymbol(field.name)
            || field.name != NormalizeMechanismSymbol(field.name)
            || !frame.names.emplace(field.name).second) return false;
        frame.waitingField = true;
        pending.push_back({&field.value, frame.depth + 1});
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
