#include "native_state_binding.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>

#include "mechanism_ids.hpp"
#include "static_definition.hpp"
#include "token.hpp"

namespace dillen::authoring {

namespace {

std::string FoldIdentity(std::string text, bool insensitive)
{
    if (insensitive)
        for (auto& character : text)
            if (character >= 'A' && character <= 'Z') character = static_cast<char>(character - 'A' + 'a');
    return text;
}

class StateIdentityIndex
{
public:
    explicit StateIdentityIndex(const kernel::FrozenRuntimeCatalog& catalog) : catalog_(catalog) {}

    bool Find(const std::string& typeName, const std::string& componentName,
        const std::string& fieldName, const std::string& source, bool insensitive,
        kernel::EntityDefinitionId& output, parser::SourceSpan span, parser::DiagnosticBag& diagnostics,
        bool* missing = nullptr)
    {
        output = {};
        if (missing) *missing = false;
        const auto reject = [&](const std::string& code, const std::string& message)
        {
            diagnostics.Error("native_state." + code, message, span);
            return false;
        };
        const auto type = kernel::StableEntityTypeId(typeName);
        const auto component = kernel::StableComponentTypeId(componentName);
        const auto* layout = catalog_.FindComponentLayout(component);
        if (!layout) return reject("identity_component_missing", "state identity Component is absent from the selected Ruleset");
        const auto field = layout->fieldSlotsByName.find(fieldName);
        if (field == layout->fieldSlotsByName.end())
            return reject("identity_field_invalid", "state identity field is missing");
        const auto kind = layout->fields[field->second.value].kind;
        std::string key;
        if (kind == kernel::MechanismValueKind::String) key = FoldIdentity(source, insensitive);
        else if (kind == kernel::MechanismValueKind::Integer)
        {
            std::int64_t value = 0;
            const auto parsed = std::from_chars(source.data(), source.data() + source.size(), value);
            if (parsed.ec != std::errc{} || parsed.ptr != source.data() + source.size())
                return reject("identity_field_invalid", "state identity does not match its Integer field");
            key = std::to_string(value);
        }
        else return reject("identity_field_invalid", "state identity must use a String or Integer field");
        const auto cacheKey = std::make_tuple(type, component, fieldName, insensitive);
        auto foundIndex = indexes_.find(cacheKey);
        if (foundIndex == indexes_.end())
        {
            Index index;
            for (const auto& entity : catalog_.EntityDefinitions())
            {
                if (entity.type != type) continue;
                index.hasType = true;
                const auto attached = std::find_if(entity.components.begin(), entity.components.end(),
                    [component](const auto& candidate) { return candidate.type == component; });
                if (attached == entity.components.end() || attached->schemaVersion != layout->schemaVersion
                    || field->second.value >= attached->initialValues.size()) continue;
                const auto& value = attached->initialValues[field->second.value];
                if (const auto* text = std::get_if<std::string>(&value.data))
                    index.values[FoldIdentity(*text, insensitive)].push_back(entity.id);
                else if (const auto* integer = std::get_if<std::int64_t>(&value.data))
                    index.values[std::to_string(*integer)].push_back(entity.id);
            }
            foundIndex = indexes_.emplace(cacheKey, std::move(index)).first;
        }
        const auto found = foundIndex->second.values.find(key);
        if (found == foundIndex->second.values.end())
        {
            if (missing)
            {
                *missing = true;
                return false;
            }
            return reject(foundIndex->second.hasType ? "identity_unresolved" : "subject_type_missing",
                "state identity cannot resolve to an Entity Definition: " + source);
        }
        if (found->second.size() != 1)
            return reject("identity_ambiguous", "state identity matches multiple Entity Definitions: " + source);
        output = found->second.front();
        return true;
    }

private:
    struct Index
    {
        bool hasType = false;
        std::map<std::string, std::vector<kernel::EntityDefinitionId>> values;
    };
    const kernel::FrozenRuntimeCatalog& catalog_;
    std::map<std::tuple<kernel::EntityTypeId, kernel::ComponentTypeId, std::string, bool>, Index> indexes_;
};

bool ParseScalar(
    const syntax::Node& source,
    const kernel::MechanismFieldSchema& schema,
    kernel::MechanismValue& output
)
{
    if (source.kind != syntax::NodeKind::Scalar) return false;
    const std::string text = source.scalar.kind
            == syntax::TokenKind::QuotedString
        ? syntax::DecodeQuotedString(source.scalar.text)
        : std::string(source.scalar.text);
    std::string_view numberText = text;
    if (!numberText.empty() && numberText.front() == '+')
    {
        numberText.remove_prefix(1);
        if (!numberText.empty() && numberText.front() == '-')
            numberText.remove_suffix(numberText.size());
    }
    switch (schema.kind)
    {
    case kernel::MechanismValueKind::Null:
        if (text != "null") return false;
        output = {};
        break;
    case kernel::MechanismValueKind::Boolean:
        if (text != "yes" && text != "true"
            && text != "no" && text != "false") return false;
        output = kernel::MechanismValue(
            text == "yes" || text == "true"
        );
        break;
    case kernel::MechanismValueKind::Integer:
    {
        std::int64_t integer = 0;
        const auto parsed = std::from_chars(
            numberText.data(), numberText.data() + numberText.size(), integer
        );
        if (parsed.ec != std::errc{}
            || parsed.ptr != numberText.data() + numberText.size()) return false;
        output = kernel::MechanismValue(integer);
        break;
    }
    case kernel::MechanismValueKind::Decimal:
    {
        double decimal = 0.0;
        const auto parsed = std::from_chars(
            numberText.data(), numberText.data() + numberText.size(), decimal
        );
        if (parsed.ec != std::errc{}
            || parsed.ptr != numberText.data() + numberText.size()
            || !std::isfinite(decimal)) return false;
        output = kernel::MechanismValue(decimal);
        break;
    }
    case kernel::MechanismValueKind::String:
        output = kernel::MechanismValue(text);
        break;
    case kernel::MechanismValueKind::Reference:
    case kernel::MechanismValueKind::List:
    case kernel::MechanismValueKind::Object:
        return false;
    }
    return kernel::MechanismValueMatchesSchema(schema, output);
}

bool ParseStateValue(
    const syntax::Node& source,
    const kernel::MechanismFieldSchema* schema,
    kernel::MechanismValue& output,
    parser::DiagnosticBag& diagnostics,
    std::size_t depth = 0
)
{
    const auto reject = [&](const syntax::SourceSpan& span,
                            std::string message)
    {
        diagnostics.Error(
            "native_state.field_value_invalid", std::move(message),
            parser::ConvertSyntaxSpan(span)
        );
        return false;
    };
    if (depth > 64)
    {
        return reject(source.span, "state value nesting exceeds 64 levels");
    }
    if (source.kind == syntax::NodeKind::Scalar)
    {
        kernel::MechanismFieldSchema inferred;
        if (!schema)
        {
            const std::string_view text = source.scalar.text;
            inferred.kind = kernel::MechanismValueKind::String;
            if (source.scalar.kind != syntax::TokenKind::QuotedString)
            {
                if (text == "null")
                    inferred.kind = kernel::MechanismValueKind::Null;
                else if (text == "yes" || text == "true"
                    || text == "no" || text == "false")
                    inferred.kind = kernel::MechanismValueKind::Boolean;
                else if (parser::ConvertSyntaxToken(source.scalar).kind
                    == parser::TokenKind::Number)
                {
                    inferred.kind = text.find_first_of(".eE")
                            == std::string_view::npos
                        ? kernel::MechanismValueKind::Integer
                        : kernel::MechanismValueKind::Decimal;
                }
            }
            schema = &inferred;
        }
        return ParseScalar(source, *schema, output)
            || reject(source.span, "state scalar does not match its type");
    }

    const syntax::Node* body = &source;
    kernel::MechanismValueKind kind;
    if (schema)
    {
        kind = schema->kind;
    }
    else
    {
        if (source.entries.size() != 1)
        {
            return reject(source.span,
                "nested state structure requires one object or list wrapper");
        }
        const syntax::Entry& wrapper = source.entries.front();
        if (!wrapper.key || !wrapper.relation
            || *wrapper.relation != syntax::RelationOperator::Assign
            || !wrapper.value
            || wrapper.value->kind != syntax::NodeKind::Block)
        {
            return reject(wrapper.span,
                "nested state structure requires an object or list block");
        }
        if (wrapper.key->text == "object")
            kind = kernel::MechanismValueKind::Object;
        else if (wrapper.key->text == "list")
            kind = kernel::MechanismValueKind::List;
        else
            return reject(wrapper.span, "unknown state value wrapper");
        body = wrapper.value.get();
    }
    if (kind == kernel::MechanismValueKind::Object)
    {
        kernel::MechanismValue::Object object;
        for (const syntax::Entry& entry : body->entries)
        {
            if (!entry.key || !entry.relation
                || *entry.relation != syntax::RelationOperator::Assign
                || !entry.value)
            {
                return reject(entry.span,
                    "state object members must be named assignments");
            }
            const std::string key = entry.key->kind
                    == syntax::TokenKind::QuotedString
                ? syntax::DecodeQuotedString(entry.key->text)
                : std::string(entry.key->text);
            kernel::MechanismValue value;
            if (!ParseStateValue(
                    *entry.value, nullptr, value, diagnostics, depth + 1))
                return false;
            if (!object.emplace(key, std::move(value)).second)
            {
                return reject(entry.span,
                    "duplicate member in a single state object: " + key);
            }
        }
        output = kernel::MechanismValue(std::move(object));
        return true;
    }
    if (kind == kernel::MechanismValueKind::List)
    {
        kernel::MechanismValue::List list;
        for (const syntax::Entry& entry : body->entries)
        {
            if (!entry.value || (entry.key
                    ? entry.key->text != "item" || !entry.relation
                        || *entry.relation != syntax::RelationOperator::Assign
                    : entry.relation.has_value()))
            {
                return reject(entry.span,
                    "state list expects bare values or item assignments");
            }
            kernel::MechanismValue value;
            if (!ParseStateValue(
                    *entry.value, nullptr, value, diagnostics, depth + 1))
                return false;
            list.push_back(std::move(value));
        }
        output = kernel::MechanismValue(std::move(list));
        return true;
    }
    return reject(source.span, "state block requires an Object or List field");
}

void MergeStateValue(
    kernel::MechanismValue& previous,
    kernel::MechanismValue incoming
)
{
    if (auto* object = std::get_if<kernel::MechanismValue::Object>(
            &previous.data))
    {
        if (auto* additions = std::get_if<kernel::MechanismValue::Object>(
                &incoming.data))
        {
            for (auto& member : additions->MutableItems())
            {
                if (auto* existing = object->Mutable(member.first))
                    MergeStateValue(*existing, std::move(member.second));
                else
                    object->emplace(member.first, std::move(member.second));
            }
            return;
        }
    }
    if (auto* list = std::get_if<kernel::MechanismValue::List>(
            &previous.data))
    {
        if (auto* additions = std::get_if<kernel::MechanismValue::List>(
                &incoming.data))
        {
            for (auto& element : additions->MutableItems())
                list->push_back(std::move(element));
            return;
        }
    }
    previous = std::move(incoming);
}

struct ResolvedStateField
{
    kernel::ComponentTypeId component;
    kernel::ComponentFieldSlotId slot;
    const kernel::MechanismFieldSchema* schema = nullptr;
    kernel::MechanismValue* value = nullptr;
    const parser::NativeStateLayout::Field* declaration = nullptr;
};

kernel::MechanismValue DateValue(parser::NativeStateDate date)
{
    return kernel::MechanismValue(kernel::MechanismValue::List{
        kernel::MechanismValue(static_cast<std::int64_t>(date.year)),
        kernel::MechanismValue(static_cast<std::int64_t>(date.month)),
        kernel::MechanismValue(static_cast<std::int64_t>(date.day))});
}

// Provenance values that are equal by construction are built once per bind
// and shared: collections are structurally shared, so every entity holding
// one of these holds the same nodes. Readers see exactly the values they
// saw before; only the storage is shared.
struct SharedOriginValues
{
    // A declaration's record when the subject has no entry for it depends
    // on the declaration (and whether the baseline already holds the
    // member) alone.
    std::map<std::pair<const void*, int>, kernel::MechanismValue> absent;
    std::map<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t>, kernel::MechanismValue> dates;

    const kernel::MechanismValue& Date(parser::NativeStateDate date)
    {
        auto& value = dates[{date.year, date.month, date.day}];
        if (value.Kind() == kernel::MechanismValueKind::Null) value = DateValue(date);
        return value;
    }
};

kernel::MechanismValue StateOrigin(const parser::NativeStateEntry& item, const std::string& status,
    SharedOriginValues* shared = nullptr)
{
    const auto span = parser::ConvertSyntaxSpan(item.entry->span);
    kernel::MechanismValue::Object record{
        {"status", kernel::MechanismValue(status)},
        {"offset", kernel::MechanismValue(static_cast<std::int64_t>(span.begin.offset))},
        {"length", kernel::MechanismValue(static_cast<std::int64_t>(span.Length()))},
        {"line", kernel::MechanismValue(static_cast<std::int64_t>(span.begin.line))},
        {"column", kernel::MechanismValue(static_cast<std::int64_t>(span.begin.column))}};
    if (item.date) record.emplace("date", shared ? shared->Date(*item.date) : DateValue(*item.date));
    return kernel::MechanismValue(std::move(record));
}

void SetOriginStatus(kernel::MechanismValue::Object& origins, const std::string& key, const std::string& status)
{
    auto& origin = std::get<kernel::MechanismValue::Object>(origins.at(key).data);
    origin["status"] = kernel::MechanismValue(status);
}

}

bool BindNativeStateSubject(
    const parser::NativeSourceDocument& document,
    const kernel::FrozenRuntimeCatalog& catalog,
    BoundNativeStateSubject& output,
    parser::DiagnosticBag& diagnostics
)
{
    output = {};
    if (!document.stateLayout || (document.state && !document.state->layout))
    {
        diagnostics.Error(
            "native_state.layout_missing",
            "native source has no state layout",
            parser::ConvertSyntaxSpan(document.syntax.root.span)
        );
        return false;
    }
    if (!document.structured || !document.state)
    {
        const parser::SourceSpan span = document.structuralIssues.empty()
            ? parser::ConvertSyntaxSpan(document.syntax.root.span)
            : parser::ConvertSyntaxSpan(
                document.structuralIssues.front().span
            );
        diagnostics.Error(
            "native_state.structure_unavailable",
            "state subject cannot bind without a complete syntax tree",
            span
        );
        return false;
    }
    if (!catalog.IsFrozen())
    {
        diagnostics.Error(
            "native_state.catalog_not_frozen",
            "state subject requires a frozen Runtime Catalog",
            parser::ConvertSyntaxSpan(document.syntax.root.span)
        );
        return false;
    }
    const parser::NativeStateTimeline& timeline = *document.state;
    const parser::NativeStateLayout& layout = *timeline.layout;
    const auto span = parser::ConvertSyntaxSpan(document.syntax.root.span);
    StateIdentityIndex index(catalog);
    if (!index.Find(layout.subjectEntityType, layout.identityComponent, layout.identityField,
            timeline.subjectKey, layout.identityCaseInsensitive, output.entityDefinition, span, diagnostics)) return false;
    output.timeline = &timeline;
    return true;
}

static bool BindNativeComponentWrites(
    const parser::NativeSourceDocument& document,
    const parser::NativeStateTimeline& timeline,
    const kernel::FrozenRuntimeCatalog& catalog,
    kernel::EntityDefinitionId subjectDefinition,
    parser::NativeStateDate asOf,
    std::vector<BoundNativeStateWrite>& output,
    parser::DiagnosticBag& diagnostics,
    kernel::MechanismValue::Object& origins,
    StateIdentityIndex& identities,
    SharedOriginValues& sharedOrigins
)
{
    output.clear();
    const BoundNativeStateSubject subject{subjectDefinition, &timeline};
    const auto selection = parser::SelectNativeStateEntries(
        *subject.timeline, asOf
    );
    const parser::SourceSpan documentSpan =
        parser::ConvertSyntaxSpan(document.syntax.root.span);
    if (!selection)
    {
        diagnostics.Error(
            "native_state.date_invalid",
            "state initialization requires a valid explicit date",
            documentSpan
        );
        return false;
    }
    if (!subject.timeline->layout->fields.empty()
        && !subject.timeline->layout->baselineThenChronological)
    {
        diagnostics.Error(
            "native_state.precedence_missing",
            "state initialization requires an explicit precedence rule",
            documentSpan
        );
        return false;
    }
    const kernel::CompiledEntityDefinition* entity =
        catalog.FindEntityDefinition(subject.entityDefinition);
    if (!entity) return false;
    std::map<std::string, ResolvedStateField> fields;
    std::map<std::pair<kernel::ComponentTypeId, kernel::ComponentFieldSlotId>, kernel::MechanismValue> values;
    for (const parser::NativeStateLayout::Field& declared
        : subject.timeline->layout->fields)
    {
        const kernel::ComponentTypeId componentType =
            kernel::StableComponentTypeId(declared.componentName);
        const kernel::CompiledComponentLayout* layout =
            catalog.FindComponentLayout(componentType);
        const auto attached = std::find_if(
            entity->components.begin(), entity->components.end(),
            [componentType](
                const kernel::CompiledEntityComponentDefinition& component)
            {
                return component.type == componentType;
            }
        );
        if (!layout || attached == entity->components.end()
            || attached->schemaVersion != layout->schemaVersion)
        {
            diagnostics.Error(
                "native_state.target_component_missing",
                "mapped state Component is not attached to the subject",
                documentSpan
            );
            return false;
        }
        const auto field = layout->fieldSlotsByName.find(
            declared.targetName
        );
        if (field == layout->fieldSlotsByName.end())
        {
            diagnostics.Error(
                "native_state.target_field_missing",
                "mapped state field is absent from its Component Schema",
                documentSpan
            );
            return false;
        }
        const kernel::MechanismFieldSchema& schema =
            layout->fields[field->second.value];
        const bool reference = !declared.referenceKind.empty();
        const bool referenceTarget = declared.member.empty()
            ? schema.kind == kernel::MechanismValueKind::Reference : declared.memberKind == "reference";
        if (reference != referenceTarget)
        {
            diagnostics.Error(
                "native_state.target_field_unsupported",
                "mapped state Reference field requires an explicit reference binding",
                documentSpan
            );
            return false;
        }
        if (reference)
        {
            const bool entityReference = declared.referenceKind == "entity";
            const auto kind = entityReference ? kernel::MechanismReferenceKind::Entity : kernel::MechanismReferenceKind::StaticDefinition;
            const auto type = entityReference ? kernel::StableEntityTypeId(declared.referenceType).value
                : kernel::StableStaticDefinitionTypeId(declared.referenceType).value;
            if ((declared.referenceKind != "entity" && declared.referenceKind != "static_definition")
                || declared.referenceType.empty() || declared.operation != "assign"
                || (entityReference && (declared.identityComponent.empty() || declared.identityField.empty() || !declared.referencePrefix.empty()))
                || (!entityReference && (!declared.identityComponent.empty() || !declared.identityField.empty() || declared.identityCaseInsensitive))
                || (declared.member.empty() && ((schema.referenceKind && *schema.referenceKind != kind)
                    || (schema.referenceType && *schema.referenceType != type))))
            {
                diagnostics.Error("native_state.reference_schema_invalid", "state Reference binding disagrees with its target Schema", documentSpan);
                return false;
            }
            if (!entityReference && !catalog.FindStaticDefinitionLayout({type}))
            {
                diagnostics.Error("native_state.reference_type_missing", "static Reference type is absent from the selected Ruleset", documentSpan);
                return false;
            }
        }
        const bool dynamicMember = declared.operation == "set_member" || declared.operation == "erase_member";
        if ((declared.operation != "assign" && !dynamicMember)
            || ((!declared.member.empty() || dynamicMember) && schema.kind != kernel::MechanismValueKind::Object)
            || (declared.operation == "assign" && (declared.member.empty() != declared.memberKind.empty() || declared.memberValue))
            || (dynamicMember && !declared.member.empty())
            || (declared.operation == "set_member" && (declared.memberKind.empty() || !declared.memberValue))
            || (declared.operation == "erase_member" && (!declared.memberKind.empty() || declared.memberValue))
            || (!declared.memberKind.empty() && declared.memberKind != "integer" && declared.memberKind != "decimal"
                && declared.memberKind != "boolean" && declared.memberKind != "string" && declared.memberKind != "reference"))
        {
            diagnostics.Error("native_state.member_schema_invalid", "state member requires an Object target and explicit scalar kind", documentSpan);
            return false;
        }
        if (declared.operation == "set_member")
        {
            kernel::MechanismFieldSchema constantSchema;
            constantSchema.kind = declared.memberKind == "integer" ? kernel::MechanismValueKind::Integer
                : declared.memberKind == "decimal" ? kernel::MechanismValueKind::Decimal
                : declared.memberKind == "boolean" ? kernel::MechanismValueKind::Boolean : kernel::MechanismValueKind::String;
            syntax::Node constant;
            constant.kind = syntax::NodeKind::Scalar;
            constant.scalar.text = *declared.memberValue;
            kernel::MechanismValue parsed;
            if (!ParseScalar(constant, constantSchema, parsed))
            {
                diagnostics.Error("native_state.field_value_invalid", "declared member value does not match its type", documentSpan);
                return false;
            }
        }
        if (field->second.value >= attached->initialValues.size())
        {
            diagnostics.Error(
                "native_state.target_field_missing",
                "mapped state field has no compiled initial value",
                documentSpan
            );
            return false;
        }
        auto& value = values.try_emplace(std::make_pair(componentType, field->second),
            attached->initialValues[field->second.value]).first->second;
        if (!fields.emplace(
                declared.sourceName,
                ResolvedStateField{
                    componentType, field->second, &schema,
                    &value, &declared
                }).second)
        {
            diagnostics.Error(
                "native_state.source_field_duplicate",
                "mapped state source field is declared twice",
                documentSpan
            );
            return false;
        }
        bool present = true;
        if (!declared.member.empty() || dynamicMember)
        {
            const auto* members = std::get_if<kernel::MechanismValue::Object>(&value.data);
            if (!members)
            {
                diagnostics.Error("native_state.member_schema_invalid", "state member target has no Object baseline", documentSpan);
                return false;
            }
            if (!dynamicMember) present = members->count(declared.member) != 0;
        }
        const auto describe = [&](kernel::MechanismValue::Object& origin)
        {
            origin["component"] = kernel::MechanismValue(declared.componentName);
            origin["field"] = kernel::MechanismValue(declared.targetName);
            if (dynamicMember) origin["operation"] = kernel::MechanismValue(declared.operation);
            if (reference)
            {
                origin["reference_kind"] = kernel::MechanismValue(declared.referenceKind);
                origin["reference_type"] = kernel::MechanismValue(declared.referenceType);
            }
            if (!declared.member.empty()) origin["member"] = kernel::MechanismValue(declared.member);
        };
        if (!origins.count(declared.sourceName))
        {
            // No entry: the record is {status, declaration metadata}, the
            // same for every subject of this layout with the same baseline.
            auto& shared = sharedOrigins.absent[{&declared, present ? 1 : 0}];
            if (shared.Kind() == kernel::MechanismValueKind::Null)
            {
                kernel::MechanismValue::Object record{
                    {"status", kernel::MechanismValue(present ? "catalog_baseline" : "missing")}};
                describe(record);
                shared = kernel::MechanismValue(std::move(record));
            }
            origins.emplace(declared.sourceName, shared);
        }
        else describe(std::get<kernel::MechanismValue::Object>(origins.at(declared.sourceName).data));
    }
    std::vector<BoundNativeStateWrite> writes;
    const auto collect = [&](const parser::NativeStateEntry* item)
    {
        if (!item->entry || !item->entry->key) return true;
        const auto& key = *item->entry->key;
        const auto mapping = fields.find(key.kind == syntax::TokenKind::QuotedString
            ? syntax::DecodeQuotedString(key.text) : std::string(key.text));
        if (mapping == fields.end()) return true;
        const parser::SourceSpan span = parser::ConvertSyntaxSpan(
            item->entry->span
        );
        if (!item->entry->relation
            || *item->entry->relation
                != syntax::RelationOperator::Assign
            || !item->entry->value)
        {
            diagnostics.Error(
                "native_state.field_assignment_invalid",
                "mapped state field must be an assignment",
                span
            );
            return false;
        }
        kernel::MechanismValue value;
        bool unresolvedReference = false;
        kernel::MechanismFieldSchema memberSchema;
        const auto& declared = *mapping->second.declaration;
        if (!declared.memberKind.empty())
        {
            memberSchema.kind = declared.memberKind == "integer" ? kernel::MechanismValueKind::Integer
                : declared.memberKind == "decimal" ? kernel::MechanismValueKind::Decimal
                : declared.memberKind == "boolean" ? kernel::MechanismValueKind::Boolean : kernel::MechanismValueKind::String;
        }
        if (declared.operation != "assign")
        {
            const auto& node = *item->entry->value;
            if (node.kind != syntax::NodeKind::Scalar)
            {
                diagnostics.Error("native_state.member_key_invalid", "state member operation requires a scalar key", span);
                return false;
            }
            const std::string member = node.scalar.kind == syntax::TokenKind::QuotedString
                ? syntax::DecodeQuotedString(node.scalar.text) : std::string(node.scalar.text);
            if (member.empty())
            {
                diagnostics.Error("native_state.member_key_invalid", "state member key cannot be empty", span);
                return false;
            }
            auto* members = std::get_if<kernel::MechanismValue::Object>(&mapping->second.value->data);
            if (!members)
            {
                diagnostics.Error("native_state.member_schema_invalid", "state member target has no Object baseline", span);
                return false;
            }
            if (declared.operation == "set_member")
            {
                syntax::Node constant;
                constant.kind = syntax::NodeKind::Scalar;
                constant.scalar.text = *declared.memberValue;
                if (!ParseScalar(constant, memberSchema, value))
                {
                    diagnostics.Error("native_state.field_value_invalid", "declared member value does not match its type", span);
                    return false;
                }
                (*members)[member] = std::move(value);
            }
            else members->erase(member);
        }
        else if (!declared.referenceKind.empty())
        {
            const auto& node = *item->entry->value;
            if (node.kind != syntax::NodeKind::Scalar)
            {
                diagnostics.Error("native_state.reference_value_invalid", "state Reference requires a scalar identity", span);
                return false;
            }
            const std::string identity = node.scalar.kind == syntax::TokenKind::QuotedString
                ? syntax::DecodeQuotedString(node.scalar.text) : std::string(node.scalar.text);
            kernel::MechanismReference reference;
            if (declared.referenceKind == "entity")
            {
                kernel::EntityDefinitionId target;
                bool missing = false;
                if (!identities.Find(declared.referenceType, declared.identityComponent, declared.identityField,
                        identity, declared.identityCaseInsensitive, target, span, diagnostics,
                        declared.reportMissingTarget ? &missing : nullptr))
                {
                    if (!missing || timeline.layout->provenanceComponent.empty()) return false;
                    unresolvedReference = true;
                }
                reference = {kernel::MechanismReferenceKind::Entity,
                    kernel::StableEntityTypeId(declared.referenceType).value, kernel::StableEntityId(target).value};
            }
            else
            {
                const auto type = kernel::StableStaticDefinitionTypeId(declared.referenceType);
                const auto name = kernel::NormalizeMechanismSymbol(declared.referencePrefix + identity);
                const auto definition = kernel::StableStaticDefinitionId(type, name);
                const auto* target = catalog.FindStaticDefinition(definition);
                if (identity.empty() || !kernel::IsValidMechanismSymbol(name) || !target || target->type != type)
                {
                    if (!declared.reportMissingTarget || timeline.layout->provenanceComponent.empty())
                    {
                        diagnostics.Error("native_state.reference_unresolved", "state Reference has no selected static Definition: " + identity, span);
                        return false;
                    }
                    diagnostics.Warning("native_state.reference_unresolved", "state Reference target missing; no placeholder is created: " + identity, span);
                    unresolvedReference = true;
                }
                reference = kernel::MakeStaticDefinitionReference(type, definition);
            }
            value = kernel::MechanismValue(reference);
            if (unresolvedReference) std::get<kernel::MechanismValue::Object>(mapping->second.value->data).erase(declared.member);
            else if (declared.member.empty()) *mapping->second.value = std::move(value);
            else std::get<kernel::MechanismValue::Object>(mapping->second.value->data)[declared.member] = std::move(value);
            auto& origin = std::get<kernel::MechanismValue::Object>(origins.at(declared.sourceName).data);
            origin["identity"] = kernel::MechanismValue(identity);
        }
        else if (!ParseStateValue(
                *item->entry->value, declared.member.empty() ? mapping->second.schema : &memberSchema,
                value, diagnostics)) return false;
        else if (declared.member.empty()) MergeStateValue(*mapping->second.value, std::move(value));
        else std::get<kernel::MechanismValue::Object>(mapping->second.value->data)[declared.member] = std::move(value);
        if (!kernel::MechanismValueMatchesSchema(
                *mapping->second.schema, *mapping->second.value))
        {
            diagnostics.Error(
                "native_state.field_value_invalid",
                "accumulated state value does not match its Component Schema",
                span
            );
            return false;
        }
        writes.push_back({
            kernel::WorldCommand::SetComponentField(
                kernel::StableEntityId(subject.entityDefinition),
                mapping->second.component,
                mapping->second.slot,
                *mapping->second.value
            ),
            span
        });
        SetOriginStatus(origins, declared.sourceName, unresolvedReference ? "unresolved" : "applied");
        return true;
    };
    for (const parser::NativeStateEntry* item : selection->undated)
    {
        if (!collect(item)) return false;
    }
    for (const parser::NativeStateEntry* item : selection->dated)
    {
        if (!collect(item)) return false;
    }
    output = std::move(writes);
    return true;
}

bool BindNativeStateInputs(
    const std::vector<NativeStateInput>& documents,
    const kernel::FrozenRuntimeCatalog& catalog,
    parser::NativeStateDate asOf,
    std::vector<BoundNativeStateWrite>& output,
    parser::DiagnosticBag& diagnostics
)
{
    output.clear();
    using Target = std::tuple<std::uint64_t, std::uint64_t, std::uint32_t>;
    std::map<Target, std::pair<std::size_t, parser::SourceSpan>> owners;
    using Edge = std::tuple<kernel::RelationTypeId, kernel::EntityId, kernel::EntityId>;
    using Anchor = std::tuple<kernel::RelationTypeId, kernel::EntityId, bool>;
    std::set<kernel::RelationTypeId> selectedRelationTypes;
    for (const auto& input : documents)
        if (input.timeline && input.timeline->layout)
            for (const auto& relation : input.timeline->layout->relations)
                selectedRelationTypes.insert(kernel::StableRelationTypeId(relation.relationName));
    std::set<Edge> initialEdges;
    for (const auto& relation : catalog.RelationDefinitions())
        if (selectedRelationTypes.count(relation.type))
            initialEdges.emplace(relation.type, kernel::StableEntityId(relation.source), kernel::StableEntityId(relation.target));
    std::set<Edge> edges = initialEdges;
    std::map<Anchor, std::set<Edge>> edgeIndex;
    for (const auto& edge : edges)
    {
        edgeIndex[{std::get<0>(edge), std::get<1>(edge), false}].insert(edge);
        edgeIndex[{std::get<0>(edge), std::get<2>(edge), true}].insert(edge);
    }
    const auto eraseEdge = [&](const Edge& edge)
    {
        edges.erase(edge);
        edgeIndex[{std::get<0>(edge), std::get<1>(edge), false}].erase(edge);
        edgeIndex[{std::get<0>(edge), std::get<2>(edge), true}].erase(edge);
    };
    const auto insertEdge = [&](const Edge& edge)
    {
        edges.insert(edge);
        edgeIndex[{std::get<0>(edge), std::get<1>(edge), false}].insert(edge);
        edgeIndex[{std::get<0>(edge), std::get<2>(edge), true}].insert(edge);
    };
    std::map<Edge, parser::SourceSpan> edgeSources;
    std::map<Anchor, std::pair<std::size_t, parser::SourceSpan>> anchors;
    std::map<kernel::RelationTypeId, std::map<bool, std::set<std::size_t>>> orientations;
    StateIdentityIndex identities(catalog);
    // Every layout this bind reads stays alive until it returns, so the
    // declaration addresses keying the shared records are unique within it.
    SharedOriginValues sharedOrigins;
    std::vector<BoundNativeStateWrite> writes;
    bool success = true;
    if (!catalog.IsFrozen() || !parser::IsValidNativeStateDate(asOf))
    {
        diagnostics.Error("native_state.date_invalid", "state initialization requires a frozen Catalog and positive explicit date");
        return false;
    }
    for (std::size_t index = 0; index < documents.size(); ++index)
    {
        std::vector<BoundNativeStateWrite> bound;
        if (!documents[index].document)
        {
            diagnostics.Error("native_state.document_missing",
                "state initialization received a null document");
            success = false;
            continue;
        }
        const auto& document = *documents[index].document;
        const auto* timeline = documents[index].timeline;
        if (!document.structured || !timeline)
        {
            BoundNativeStateSubject rejected;
            BindNativeStateSubject(document, catalog, rejected, diagnostics);
            success = false;
            continue;
        }
        if (!timeline->layout)
        {
            diagnostics.Error("native_state.layout_missing", "state timeline has no state layout", timeline->sourceSpan);
            success = false;
            continue;
        }
        const auto& layout = *timeline->layout;
        const auto span = timeline->sourceSpan.IsKnown() ? timeline->sourceSpan : parser::ConvertSyntaxSpan(document.syntax.root.span);
        kernel::EntityDefinitionId subject;
        if (!identities.Find(layout.subjectEntityType, layout.identityComponent, layout.identityField,
                timeline->subjectKey, layout.identityCaseInsensitive, subject, span, diagnostics))
        {
            success = false;
            continue;
        }
        if ((!layout.fields.empty() || !layout.relations.empty()) && !layout.baselineThenChronological)
        {
            diagnostics.Error("native_state.precedence_missing", "state initialization requires explicit precedence", span);
            success = false;
            continue;
        }
        const auto selected = parser::SelectNativeStateEntries(*timeline, asOf);
        if (!selected) { success = false; continue; }
        kernel::MechanismValue::Object origins;
        const auto collectOrigin = [&](const parser::NativeStateEntry* item)
        {
            if (!item->entry || !item->entry->key) return;
            const auto& key = *item->entry->key;
            const auto name = key.kind == syntax::TokenKind::QuotedString
                ? syntax::DecodeQuotedString(key.text) : std::string(key.text);
            // The summary is this entry's own assignment record with its
            // status: built from it, it shares the position nodes.
            const auto assignment = StateOrigin(*item, "source", &sharedOrigins);
            auto origin = assignment;
            auto& record = std::get<kernel::MechanismValue::Object>(origin.data);
            record.insert_or_assign("status", kernel::MechanismValue(
                item->invalidDate ? "invalid_date" : name == layout.identitySourceField ? "identity" : "unbound"));
            kernel::MechanismValue::List assignments;
            if (auto* previous = origins.Mutable(name))
                if (auto* earlier = std::get<kernel::MechanismValue::Object>(previous->data).Mutable("assignments"))
                    assignments = std::move(std::get<kernel::MechanismValue::List>(earlier->data));
            assignments.push_back(assignment);
            record.emplace("assignments", kernel::MechanismValue(std::move(assignments)));
            origins[name] = std::move(origin);
        };
        for (const auto& item : timeline->entries) if (item.invalidDate) collectOrigin(&item);
        for (const auto* item : selected->undated) collectOrigin(item);
        for (const auto* item : selected->dated) collectOrigin(item);
        if (!layout.fields.empty() && !BindNativeComponentWrites(
                document, *timeline, catalog, subject, asOf, bound, diagnostics, origins, identities, sharedOrigins))
        {
            success = false;
            continue;
        }
        for (BoundNativeStateWrite& write : bound)
        {
            const auto& command = std::get<kernel::ComponentSetFieldCommand>(
                write.command.payload
            );
            const Target target{
                command.owner.value, command.component.value,
                command.field.value
            };
            const auto owner = owners.emplace(
                target, std::make_pair(index, write.sourceSpan)
            );
            if (!owner.second && owner.first->second.first != index)
            {
                diagnostics.Error("native_state.cross_document_conflict",
                    "multiple state documents write the same subject field",
                    write.sourceSpan);
                diagnostics.Note("native_state.previous_document_write",
                    "the conflicting state field was first written here",
                    owner.first->second.second);
                success = false;
            }
            writes.push_back(std::move(write));
        }
        if (!layout.relations.empty() && layout.relationBaseline != "empty" && layout.relationBaseline != "catalog")
        {
            diagnostics.Error("native_state.relation_baseline_missing", "state relations require explicit empty or catalog baseline", span);
            success = false;
            continue;
        }
        for (const auto& declared : layout.relations)
        {
            const bool emptyBaseline = layout.relationBaseline == "empty";
            const auto describe = [&](kernel::MechanismValue::Object& origin)
            {
                origin["relation"] = kernel::MechanismValue(declared.relationName);
                origin["direction"] = kernel::MechanismValue(declared.direction);
                origin["operation"] = kernel::MechanismValue(declared.operation);
            };
            if (!origins.count(declared.sourceName))
            {
                // No entry: shared exactly like an absent field record.
                auto& shared = sharedOrigins.absent[{&declared, emptyBaseline ? 1 : 0}];
                if (shared.Kind() == kernel::MechanismValueKind::Null)
                {
                    kernel::MechanismValue::Object record{
                        {"status", kernel::MechanismValue(emptyBaseline ? "empty_baseline" : "catalog_baseline")}};
                    describe(record);
                    shared = kernel::MechanismValue(std::move(record));
                }
                origins.emplace(declared.sourceName, shared);
            }
            else describe(std::get<kernel::MechanismValue::Object>(origins.at(declared.sourceName).data));
            const auto type = kernel::StableRelationTypeId(declared.relationName);
            const auto* relationLayout = catalog.FindRelationLayout(type);
            const bool incoming = declared.direction == "incoming";
            const auto subjectType = kernel::StableEntityTypeId(layout.subjectEntityType);
            const auto remoteType = kernel::StableEntityTypeId(declared.entityType);
            const auto* identityLayout = catalog.FindComponentLayout(kernel::StableComponentTypeId(declared.identityComponent));
            if (!relationLayout || !identityLayout
                || (declared.direction != "incoming" && declared.direction != "outgoing")
                || (declared.operation != "set" && declared.operation != "add" && declared.operation != "remove"))
            {
                diagnostics.Error("native_state.relation_schema_invalid", "invalid state relation declaration or missing Schema", span);
                success = false;
                continue;
            }
            const auto identity = identityLayout->fieldSlotsByName.find(declared.identityField);
            const auto expectedSubject = incoming ? relationLayout->targetType : relationLayout->sourceType;
            const auto expectedRemote = incoming ? relationLayout->sourceType : relationLayout->targetType;
            if (identity == identityLayout->fieldSlotsByName.end()
                || (identityLayout->fields[identity->second.value].kind != kernel::MechanismValueKind::String
                    && identityLayout->fields[identity->second.value].kind != kernel::MechanismValueKind::Integer)
                || (expectedSubject && *expectedSubject != subjectType) || (expectedRemote && *expectedRemote != remoteType))
            {
                diagnostics.Error("native_state.relation_type_mismatch", "state relation types or identity disagree with their Schemas", span);
                success = false;
                continue;
            }
            const Anchor anchor{type, kernel::StableEntityId(subject), incoming};
            const auto owner = anchors.emplace(anchor, std::make_pair(index, span));
            const auto opposite = orientations[type].find(!incoming);
            if ((!owner.second && owner.first->second.first != index)
                || (opposite != orientations[type].end()
                    && (opposite->second.size() > 1 || !opposite->second.count(index))))
            {
                diagnostics.Error("native_state.cross_document_conflict", "multiple state documents have overlapping relation scopes", span);
                if (!owner.second && owner.first->second.first != index)
                    diagnostics.Note("native_state.previous_document_write", "conflicting relation scope was first declared here", owner.first->second.second);
                success = false;
                continue;
            }
            orientations[type][incoming].insert(index);
            if (layout.relationBaseline == "empty" && owner.second)
                while (!edgeIndex[anchor].empty())
                {
                    const Edge edge = *edgeIndex[anchor].begin();
                    edgeSources[edge] = span;
                    eraseEdge(edge);
                }
        }
        const auto applyRelation = [&](const parser::NativeStateEntry* item)
        {
            if (!item->entry || !item->entry->key) return true;
            const auto& entry = *item->entry;
            const auto key = entry.key->kind == syntax::TokenKind::QuotedString
                ? syntax::DecodeQuotedString(entry.key->text) : std::string(entry.key->text);
            const auto declared = std::find_if(layout.relations.begin(), layout.relations.end(),
                [&key](const auto& candidate) { return candidate.sourceName == key; });
            if (declared == layout.relations.end()) return true;
            const auto sourceSpan = parser::ConvertSyntaxSpan(entry.span);
            const auto reject = [&](const std::string& code, const std::string& message)
            {
                diagnostics.Error("native_state." + code, message, sourceSpan);
                return false;
            };
            if (!entry.relation || *entry.relation != syntax::RelationOperator::Assign
                || !entry.value || entry.value->kind != syntax::NodeKind::Scalar)
                return reject("relation_value_invalid", "state relation expects an assigned scalar identity");
            const auto type = kernel::StableRelationTypeId(declared->relationName);
            const auto* relationLayout = catalog.FindRelationLayout(type);
            const bool incoming = declared->direction == "incoming";
            if (!relationLayout || (declared->direction != "incoming" && declared->direction != "outgoing")
                || (declared->operation != "set" && declared->operation != "add" && declared->operation != "remove"))
                return reject("relation_schema_invalid", "state relation requires a selected Schema, direction and operation");
            const auto subjectType = kernel::StableEntityTypeId(layout.subjectEntityType);
            const auto remoteType = kernel::StableEntityTypeId(declared->entityType);
            const auto expectedSubject = incoming ? relationLayout->targetType : relationLayout->sourceType;
            const auto expectedRemote = incoming ? relationLayout->sourceType : relationLayout->targetType;
            if ((expectedSubject && *expectedSubject != subjectType) || (expectedRemote && *expectedRemote != remoteType))
                return reject("relation_type_mismatch", "state relation endpoint types disagree with its Schema");
            const auto& token = entry.value->scalar;
            const auto text = token.kind == syntax::TokenKind::QuotedString
                ? syntax::DecodeQuotedString(token.text) : std::string(token.text);
            kernel::EntityDefinitionId target;
            bool missing = false;
            if (!identities.Find(declared->entityType, declared->identityComponent, declared->identityField,
                    text, declared->caseInsensitive, target, sourceSpan, diagnostics,
                    declared->reportMissingTarget ? &missing : nullptr))
            {
                if (!missing || layout.provenanceComponent.empty()) return false;
                const Anchor anchor{type, kernel::StableEntityId(subject), incoming};
                if (declared->operation == "set")
                    while (!edgeIndex[anchor].empty())
                    {
                        const Edge previous = *edgeIndex[anchor].begin();
                        edgeSources[previous] = sourceSpan;
                        eraseEdge(previous);
                    }
                SetOriginStatus(origins, key, "unresolved");
                auto& origin = std::get<kernel::MechanismValue::Object>(origins.at(key).data);
                origin["identity"] = kernel::MechanismValue(text);
                diagnostics.Warning("native_state.relation_target_missing",
                    "state relation target has no registered Entity: " + text, sourceSpan);
                return true;
            }
            const auto entity = kernel::StableEntityId(subject);
            const auto remote = kernel::StableEntityId(target);
            if (!relationLayout->allowSelf && entity == remote)
                return reject("relation_self_rejected", "state relation does not allow self endpoints");
            const Anchor anchor{type, entity, incoming};
            const auto owner = anchors.emplace(anchor, std::make_pair(index, sourceSpan));
            if (!owner.second && owner.first->second.first != index)
            {
                diagnostics.Note("native_state.previous_document_write", "conflicting relation scope was first written here", owner.first->second.second);
                return reject("cross_document_conflict", "multiple state documents write the same relation scope");
            }
            const auto opposite = orientations[type].find(!incoming);
            if (opposite != orientations[type].end()
                && (opposite->second.size() > 1 || !opposite->second.count(index)))
                return reject("cross_document_conflict", "opposite endpoint scopes in different documents can overlap");
            orientations[type][incoming].insert(index);
            const Edge edge = incoming ? Edge{type, remote, entity} : Edge{type, entity, remote};
            if (declared->operation == "set")
                while (!edgeIndex[anchor].empty())
                {
                    const Edge previous = *edgeIndex[anchor].begin();
                    edgeSources[previous] = sourceSpan;
                    eraseEdge(previous);
                }
            if (declared->operation == "remove") eraseEdge(edge);
            else insertEdge(edge);
            edgeSources[edge] = sourceSpan;
            SetOriginStatus(origins, key, "applied");
            auto& origin = std::get<kernel::MechanismValue::Object>(origins.at(key).data);
            origin["identity"] = kernel::MechanismValue(text);
            return true;
        };
        for (const auto* item : selected->undated) if (!applyRelation(item)) success = false;
        for (const auto* item : selected->dated) if (!applyRelation(item)) success = false;
        if (!layout.provenanceComponent.empty())
        {
            const auto component = kernel::StableComponentTypeId(layout.provenanceComponent);
            const auto* componentLayout = catalog.FindComponentLayout(component);
            const auto* entity = catalog.FindEntityDefinition(subject);
            if (!entity || !componentLayout)
            {
                diagnostics.Error("native_state.provenance_target_invalid", "state provenance requires a selected Entity and Component Schema", span);
                success = false;
                continue;
            }
            const auto attached = std::find_if(entity->components.begin(), entity->components.end(),
                [component](const auto& candidate) { return candidate.type == component; });
            const auto field = componentLayout->fieldSlotsByName.find(layout.provenanceField);
            if (attached == entity->components.end()
                || attached->schemaVersion != componentLayout->schemaVersion
                || field == componentLayout->fieldSlotsByName.end()
                || componentLayout->fields[field->second.value].kind != kernel::MechanismValueKind::Object)
            {
                diagnostics.Error("native_state.provenance_target_invalid", "state provenance requires an attached Object field", span);
                success = false;
                continue;
            }
            const Target target{kernel::StableEntityId(subject).value, component.value, field->second.value};
            if (!owners.emplace(target, std::make_pair(index, span)).second)
            {
                diagnostics.Error("native_state.cross_document_conflict", "state provenance overlaps another state write", span);
                success = false;
                continue;
            }
            kernel::MechanismValue provenance(kernel::MechanismValue::Object{});
            auto& metadata = std::get<kernel::MechanismValue::Object>(provenance.data);
            metadata.emplace("as_of", sharedOrigins.Date(asOf));
            metadata.emplace("path", kernel::MechanismValue(std::string(document.source.VirtualPath())));
            metadata.emplace("source_id", kernel::MechanismValue(static_cast<std::int64_t>(document.source.Id())));
            metadata.emplace("digest", kernel::MechanismValue(document.source.Identity().contentDigest));
            metadata.emplace("fields", kernel::MechanismValue(std::move(origins)));
            if (!layout.itemPath.empty())
            {
                metadata.emplace("record_identity", kernel::MechanismValue(timeline->subjectKey));
                metadata.emplace("record_line", kernel::MechanismValue(static_cast<std::int64_t>(span.begin.line)));
                metadata.emplace("record_column", kernel::MechanismValue(static_cast<std::int64_t>(span.begin.column)));
            }
            if (!kernel::MechanismValueMatchesSchema(componentLayout->fields[field->second.value], provenance))
            {
                diagnostics.Error("native_state.provenance_target_invalid", "state provenance does not match its Component Schema", span);
                success = false;
                continue;
            }
            writes.push_back({kernel::WorldCommand::SetComponentField(kernel::StableEntityId(subject), component, field->second,
                std::move(provenance)), span});
        }
    }
    if (success)
    {
        for (const auto& edge : initialEdges)
            if (!edges.count(edge)) writes.push_back({kernel::WorldCommand::RemoveRelation(
                kernel::StableRelationId(std::get<0>(edge), std::get<1>(edge), std::get<2>(edge))), edgeSources.at(edge)});
        for (const auto& edge : edges)
            if (!initialEdges.count(edge)) writes.push_back({kernel::WorldCommand::AddRelation(
                std::get<0>(edge), std::get<1>(edge), std::get<2>(edge)), edgeSources.at(edge)});
        output = std::move(writes);
    }
    return success;
}

bool BindNativeStateDocuments(
    const std::vector<const parser::NativeSourceDocument*>& documents,
    const kernel::FrozenRuntimeCatalog& catalog,
    parser::NativeStateDate asOf,
    std::vector<BoundNativeStateWrite>& output,
    parser::DiagnosticBag& diagnostics,
    const kernel::StaticDefinitionRegistry* definitions
)
{
    std::vector<NativeStateInput> inputs;
    for (const auto* document : documents)
    {
        if (document && !document->structured && document->reportUnavailableStructure)
        {
            diagnostics.Warning("native_state.structure_unavailable", "incomplete source is retained but contributes no initialized records", parser::ConvertSyntaxSpan(document->syntax.root.span));
            continue;
        }
        if (document && document->structured && document->stateLayout && !document->stateLayout->itemPath.empty())
        {
            for (const auto& timeline : document->stateRecords)
            {
                if (!timeline.layout)
                {
                    diagnostics.Error("native_state.layout_missing", "state timeline has no state layout", timeline.sourceSpan);
                    output.clear();
                    return false;
                }
                const auto& layout = *timeline.layout;
                if (!layout.recordDefinitionType.empty())
                {
                    const auto type = kernel::StableStaticDefinitionTypeId(layout.recordDefinitionType);
                    const auto id = kernel::StableStaticDefinitionId(type, layout.recordDefinitionPrefix + timeline.subjectKey);
                    const auto* selected = definitions ? definitions->Find(id) : nullptr;
                    if (!selected || !catalog.FindStaticDefinition(id))
                    {
                        diagnostics.Error("native_state.record_definition_missing", "record selection requires its selected static Definition and source registry", timeline.sourceSpan);
                        output.clear();
                        return false;
                    }
                    if (selected->source.virtualPath != document->source.VirtualPath()
                        || selected->source.line != timeline.sourceSpan.begin.line
                        || selected->source.column != timeline.sourceSpan.begin.column) continue;
                }
                inputs.push_back({document, &timeline});
            }
        }
        else inputs.push_back({document, document && document->state ? &*document->state : nullptr});
    }
    return BindNativeStateInputs(inputs, catalog, asOf, output, diagnostics);
}

bool BindNativeStateWrites(
    const parser::NativeSourceDocument& document,
    const kernel::FrozenRuntimeCatalog& catalog,
    parser::NativeStateDate asOf,
    std::vector<BoundNativeStateWrite>& output,
    parser::DiagnosticBag& diagnostics
)
{
    return BindNativeStateDocuments({&document}, catalog, asOf, output, diagnostics);
}

}
