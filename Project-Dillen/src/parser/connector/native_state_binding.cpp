#include "native_state_binding.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>

#include "mechanism_ids.hpp"
#include "static_definition.hpp"
#include "token.hpp"

namespace dillen::authoring {

struct NativeStateRelationBaseline
{
    using Edge = std::tuple<kernel::RelationTypeId, kernel::EntityId, kernel::EntityId>;
    using Anchor = std::tuple<kernel::RelationTypeId, kernel::EntityId, bool>;
    std::set<kernel::RelationTypeId> types;
    std::set<Edge> edges;
    std::map<Anchor, std::set<Edge>> byAnchor;

    void Collect(const kernel::FrozenRuntimeCatalog& catalog)
    {
        if (types.empty()) return;
        for (const auto& relation : catalog.RelationDefinitions())
        {
            if (!types.count(relation.type)) continue;
            const auto source = kernel::StableEntityId(relation.source);
            const auto target = kernel::StableEntityId(relation.target);
            const Edge edge{relation.type, source, target};
            edges.insert(edge);
            byAnchor[{relation.type, source, false}].insert(edge);
            byAnchor[{relation.type, target, true}].insert(edge);
        }
    }
};

struct NativeStateCatalogIndex
{
    using Key = std::tuple<kernel::EntityTypeId, kernel::ComponentTypeId, std::string, bool>;
    struct Identities
    {
        bool hasType = false;
        std::map<std::string, kernel::EntityDefinitionId> values;
    };
    const kernel::FrozenRuntimeCatalog* catalog = nullptr;
    std::map<Key, Identities> identities;
    NativeStateRelationBaseline relations;
};

struct NativeStateInvariantSlice
{
    using Target = std::tuple<std::uint64_t, std::uint64_t, std::uint32_t>;
    struct Fields
    {
        NativeStateInput input;
        kernel::EntityDefinitionId subject;
        kernel::MechanismValue::Object origins;
        parser::NativeStateSelection relations;
        std::vector<std::pair<Target, parser::SourceSpan>> claims;
    };
    const std::vector<NativeStateInput>* inputs = nullptr;
    const NativeStateCatalogIndex* index = nullptr;
    std::size_t commands = 0;
    std::map<std::size_t, Fields> records;
};

namespace {

std::string FoldIdentity(std::string text, bool insensitive)
{
    if (insensitive)
        for (auto& character : text)
            if (character >= 'A' && character <= 'Z') character = static_cast<char>(character - 'A' + 'a');
    return text;
}

NativeStateCatalogIndex::Identities IndexIdentities(const kernel::FrozenRuntimeCatalog& catalog,
    kernel::EntityTypeId type, kernel::ComponentTypeId component, const std::string& fieldName, bool insensitive)
{
    NativeStateCatalogIndex::Identities index;
    const auto* layout = catalog.FindComponentLayout(component);
    if (!layout) return index;
    const auto field = layout->fieldSlotsByName.find(fieldName);
    if (field == layout->fieldSlotsByName.end()) return index;
    for (const auto& entity : catalog.EntityDefinitions())
    {
        if (entity.type != type) continue;
        index.hasType = true;
        const auto attached = std::find_if(entity.components.begin(), entity.components.end(),
            [component](const auto& candidate) { return candidate.type == component; });
        if (attached == entity.components.end() || attached->schemaVersion != layout->schemaVersion
            || field->second.value >= attached->initialValues.size()) continue;
        const auto& value = attached->initialValues[field->second.value];
        std::string key;
        if (const auto* text = std::get_if<std::string>(&value.data)) key = FoldIdentity(*text, insensitive);
        else if (const auto* integer = std::get_if<std::int64_t>(&value.data)) key = std::to_string(*integer);
        else continue;
        auto [found, inserted] = index.values.emplace(std::move(key), entity.id);
        if (!inserted) found->second = {};
    }
    return index;
}

class StateIdentityIndex
{
public:
    StateIdentityIndex(const kernel::FrozenRuntimeCatalog& catalog, const NativeStateCatalogIndex* prepared)
        : catalog_(catalog), prepared_(prepared) {}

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
        const auto& indexes = prepared_ ? prepared_->identities : indexes_;
        auto foundIndex = indexes.find(cacheKey);
        if (foundIndex == indexes.end())
        {
            if (prepared_) return reject("index_layout_missing", "state identity layout was not prepared");
            foundIndex = indexes_.emplace(cacheKey, IndexIdentities(catalog_, type, component, fieldName, insensitive)).first;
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
        if (!found->second)
            return reject("identity_ambiguous", "state identity matches multiple Entity Definitions: " + source);
        output = found->second;
        return true;
    }

private:
    const kernel::FrozenRuntimeCatalog& catalog_;
    const NativeStateCatalogIndex* prepared_;
    std::map<NativeStateCatalogIndex::Key, NativeStateCatalogIndex::Identities> indexes_;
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
    std::size_t depth = 0,
    const kernel::MechanismFieldSchema* objectMemberSchema = nullptr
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
                else if (parser::ClassifyScalarToken(source.scalar) == parser::ScalarKind::Number)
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
                    *entry.value, objectMemberSchema, value, diagnostics, depth + 1))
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

kernel::MechanismValue::Object CollectFieldOrigins(const parser::NativeStateTimeline& timeline,
    const parser::NativeStateSelection& selection, SharedOriginValues& sharedOrigins)
{
    const auto& layout = *timeline.layout;
    kernel::MechanismValue::Object origins;
    const auto recordOrigin = [&](const parser::NativeStateEntry* item, const std::string& name, const std::string& via) {
        auto assignment = StateOrigin(*item, "source", &sharedOrigins);
        if (!via.empty())
            std::get<kernel::MechanismValue::Object>(assignment.data).emplace("via_source", kernel::MechanismValue(via));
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
    const auto collect = [&](const parser::NativeStateEntry* item) {
        if (!item->entry || !item->entry->key) return;
        const auto& key = *item->entry->key;
        const auto spelling = key.kind == syntax::TokenKind::QuotedString
            ? syntax::DecodeQuotedString(key.text) : std::string(key.text);
        const auto alias = layout.fieldAliases.find(spelling);
        const auto& name = alias == layout.fieldAliases.end() ? spelling : alias->second;
        for (const auto& relation : layout.relations)
            if (!relation.setBefore.empty() && relation.sourceName == spelling && !item->invalidDate)
                recordOrigin(item, relation.setBefore, spelling);
        recordOrigin(item, name, {});
    };
    for (const auto& item : timeline.entries) if (item.invalidDate) collect(&item);
    for (const auto* item : selection.undated) collect(item);
    for (const auto* item : selection.dated) collect(item);
    return origins;
}

}

std::shared_ptr<const NativeStateCatalogIndex> PrepareNativeStateCatalogIndex(
    const kernel::FrozenRuntimeCatalog& catalog, const std::vector<const parser::NativeStateLayout*>& layouts)
{
    auto prepared = std::make_shared<NativeStateCatalogIndex>();
    prepared->catalog = &catalog;
    const auto add = [&](const std::string& typeName, const std::string& componentName,
        const std::string& fieldName, bool insensitive)
    {
        const auto type = kernel::StableEntityTypeId(typeName);
        const auto component = kernel::StableComponentTypeId(componentName);
        auto [record, inserted] = prepared->identities.try_emplace(std::make_tuple(type, component, fieldName, insensitive));
        if (inserted) record->second = IndexIdentities(catalog, type, component, fieldName, insensitive);
    };
    for (const auto* layout : layouts)
    {
        if (!layout) continue;
        add(layout->subjectEntityType, layout->identityComponent, layout->identityField, layout->identityCaseInsensitive);
        for (const auto& field : layout->fields)
            if (field.referenceKind == "entity")
                add(field.referenceType, field.identityComponent, field.identityField, field.identityCaseInsensitive);
        for (const auto& relation : layout->relations)
        {
            add(relation.entityType, relation.identityComponent, relation.identityField, relation.caseInsensitive);
            prepared->relations.types.insert(kernel::StableRelationTypeId(relation.relationName));
        }
    }
    prepared->relations.Collect(catalog);
    return prepared;
}

bool BindNativeStateSubject(
    const parser::NativeSourceDocument& document,
    const kernel::FrozenRuntimeCatalog& catalog,
    BoundNativeStateSubject& output,
    parser::DiagnosticBag& diagnostics,
    const NativeStateCatalogIndex* prepared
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
    if (prepared && prepared->catalog != &catalog)
    {
        diagnostics.Error("native_state.index_catalog_mismatch", "state index belongs to a different frozen Catalog", span);
        return false;
    }
    StateIdentityIndex index(catalog, prepared);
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
    const parser::NativeStateSelection& selection,
    std::vector<BoundNativeStateWrite>& output,
    parser::DiagnosticBag& diagnostics,
    kernel::MechanismValue::Object& origins,
    StateIdentityIndex& identities,
    SharedOriginValues& sharedOrigins,
    const NativeStateMembers* extra = nullptr
)
{
    output.clear();
    const BoundNativeStateSubject subject{subjectDefinition, &timeline};
    const parser::SourceSpan documentSpan =
        parser::ConvertSyntaxSpan(document.syntax.root.span);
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
    std::set<std::string> keyedFields;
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
        const bool recordOperation = declared.operation == "append_record" || declared.operation == "remove_first_record";
        if (recordOperation && (schema.kind != kernel::MechanismValueKind::List
            || (schema.listElementKind && *schema.listElementKind != kernel::MechanismValueKind::Object)
            || (declared.operation == "remove_first_record" && declared.recordValueMember.empty())
            || !declared.member.empty() || !declared.memberKind.empty() || declared.memberValue))
        {
            diagnostics.Error("native_state.record_schema_invalid", "append_record requires a List accepting Objects and no member binding", documentSpan);
            return false;
        }
        const bool keyed = declared.operation == "collect_by_key";
        if ((declared.operation != "assign" && !keyed && !dynamicMember && !recordOperation)
            || (keyed && (declared.member.empty() || declared.memberKind.empty()
                || declared.memberKind == "reference" || declared.memberValue))
            || (!recordOperation && !declared.recordValueMember.empty())
            || (declared.operation != "append_record" && !declared.recordDateMember.empty())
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
        if (keyed) keyedFields.insert(declared.sourceName);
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
            if (dynamicMember || recordOperation) origin["operation"] = kernel::MechanismValue(declared.operation);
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
        const auto spelling = key.kind == syntax::TokenKind::QuotedString
            ? syntax::DecodeQuotedString(key.text) : std::string(key.text);
        const auto& aliases = subject.timeline->layout->fieldAliases;
        const auto alias = aliases.find(spelling);
        const auto mapping = fields.find(alias == aliases.end() ? spelling : alias->second);
        if (mapping == fields.end())
        {
            if (keyedFields.empty() || !item->entry->value || item->entry->value->kind != syntax::NodeKind::Block)
                return true;
            std::set<std::string> collected;
            for (const auto& nested : item->entry->value->entries)
            {
                if (!nested.key) continue;
                const auto name = nested.key->kind == syntax::TokenKind::QuotedString
                    ? syntax::DecodeQuotedString(nested.key->text) : std::string(nested.key->text);
                if (!keyedFields.count(name)) continue;
                const auto nestedSpan = parser::ConvertSyntaxSpan(nested.span);
                if (spelling.empty() || item->entry->relation != syntax::RelationOperator::Assign
                    || nested.relation != syntax::RelationOperator::Assign || !nested.value
                    || !collected.emplace(name).second)
                {
                    diagnostics.Error("native_state.keyed_assignment_invalid", "expected a unique named assignment in a keyed block", nestedSpan);
                    return false;
                }
                const auto& binding = fields.at(name);
                const auto& declaration = *binding.declaration;
                kernel::MechanismFieldSchema scalar;
                scalar.kind = declaration.memberKind == "integer" ? kernel::MechanismValueKind::Integer
                    : declaration.memberKind == "decimal" ? kernel::MechanismValueKind::Decimal
                    : declaration.memberKind == "boolean" ? kernel::MechanismValueKind::Boolean : kernel::MechanismValueKind::String;
                kernel::MechanismValue parsed;
                if (!ParseStateValue(*nested.value, &scalar, parsed, diagnostics)) return false;
                auto& members = std::get<kernel::MechanismValue::Object>(binding.value->data);
                auto* values = members.Mutable(declaration.member);
                if (!values)
                {
                    members.emplace(declaration.member, kernel::MechanismValue(kernel::MechanismValue::Object{}));
                    values = members.Mutable(declaration.member);
                }
                auto* entries = std::get_if<kernel::MechanismValue::Object>(&values->data);
                if (!entries)
                {
                    diagnostics.Error("native_state.keyed_baseline_invalid", "keyed field requires an Object member", nestedSpan);
                    return false;
                }
                entries->insert_or_assign(spelling, std::move(parsed));
                if (!kernel::MechanismValueMatchesSchema(*binding.schema, *binding.value))
                {
                    diagnostics.Error("native_state.field_value_invalid", "keyed state value does not match its Component Schema", nestedSpan);
                    return false;
                }
                writes.push_back({kernel::WorldCommand::SetComponentField(kernel::StableEntityId(subject.entityDefinition),
                    binding.component, binding.slot, *binding.value), nestedSpan});
                SetOriginStatus(origins, name, "applied");
            }
            if (!collected.empty() && collected.size() == item->entry->value->entries.size())
                SetOriginStatus(origins, spelling, "applied");
            return true;
        }
        if (mapping->second.declaration->operation == "collect_by_key")
        {
            diagnostics.Error("native_state.keyed_parent_missing", "keyed field requires a parent key", parser::ConvertSyntaxSpan(item->entry->span));
            return false;
        }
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
        if (declared.operation == "append_record" || declared.operation == "remove_first_record")
        {
            kernel::MechanismFieldSchema recordSchema;
            recordSchema.kind = kernel::MechanismValueKind::Object;
            memberSchema.kind = kernel::MechanismValueKind::String;
            if (!declared.recordValueMember.empty())
            {
                kernel::MechanismValue scalar;
                if (!ParseStateValue(*item->entry->value, &memberSchema, scalar, diagnostics)) return false;
                value = kernel::MechanismValue(kernel::MechanismValue::Object{{declared.recordValueMember, std::move(scalar)}});
            }
            else if (!ParseStateValue(*item->entry->value, &recordSchema, value, diagnostics, 0, &memberSchema)) return false;
            auto& record = std::get<kernel::MechanismValue::Object>(value.data);
            if (!declared.recordDateMember.empty())
            {
                if (record.count(declared.recordDateMember))
                {
                    diagnostics.Error("native_state.record_date_collision", "record member conflicts with its declared history date member", span);
                    return false;
                }
                if (item->date) record.emplace(declared.recordDateMember, sharedOrigins.Date(*item->date));
            }
            auto* list = std::get_if<kernel::MechanismValue::List>(&mapping->second.value->data);
            if (!list)
            {
                diagnostics.Error("native_state.record_schema_invalid", "append_record requires a List baseline", span);
                return false;
            }
            if (declared.operation == "append_record") list->push_back(std::move(value));
            else
            {
                const auto match = std::find_if(list->begin(), list->end(), [&](const kernel::MechanismValue& candidate) {
                    const auto* members = std::get_if<kernel::MechanismValue::Object>(&candidate.data);
                    return members && members->count(declared.recordValueMember)
                        && members->at(declared.recordValueMember) == record.at(declared.recordValueMember);
                });
                if (match != list->end()) list->erase(match);
            }
        }
        else if (declared.operation != "assign")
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
    for (const parser::NativeStateEntry* item : selection.undated)
    {
        if (!collect(item)) return false;
    }
    for (const parser::NativeStateEntry* item : selection.dated)
    {
        if (!collect(item)) return false;
    }
    if (extra)
    {
        for (const auto& [address, members] : extra->fields)
        {
            const auto component = kernel::StableComponentTypeId(address.first);
            const auto* layout = catalog.FindComponentLayout(component);
            const auto attached = std::find_if(entity->components.begin(), entity->components.end(),
                [&](const auto& candidate) { return candidate.type == component; });
            const auto slot = layout ? catalog.ResolveComponentFieldSlot(component, layout->schemaVersion, address.second)
                                     : std::nullopt;
            if (!slot || attached == entity->components.end() || attached->schemaVersion != layout->schemaVersion
                || slot->value >= attached->initialValues.size())
            {
                diagnostics.Error("native_state.record_target_missing", "record target must be an attached field", documentSpan);
                return false;
            }
            auto& target = values.try_emplace(std::make_pair(component, *slot), attached->initialValues[slot->value]).first->second;
            auto* object = std::get_if<kernel::MechanismValue::Object>(&target.data);
            if (!object)
            {
                diagnostics.Error("native_state.record_target_invalid", "record target must be an Object", documentSpan);
                return false;
            }
            for (const auto& [name, value] : members) (*object)[name] = value;
            if (!kernel::MechanismValueMatchesSchema(layout->fields[slot->value], target))
            {
                diagnostics.Error("native_state.record_value_invalid", "record members violate the target Schema", documentSpan);
                return false;
            }
            writes.push_back({kernel::WorldCommand::SetComponentField(
                kernel::StableEntityId(subjectDefinition), component, *slot, target), documentSpan});
        }
        for (const auto& [key, origin] : extra->origins) origins[key] = origin;
    }
    output = std::move(writes);
    return true;
}

std::shared_ptr<const NativeStateInvariantSlice> PrepareNativeStateInvariantSlice(
    const std::vector<NativeStateInput>& inputs, const kernel::FrozenRuntimeCatalog& catalog,
    const NativeStateCatalogIndex& index, const std::set<kernel::EntityTypeId>& assemblyTypes,
    kernel::WorldTransaction& transaction)
{
    transaction.commands.clear();
    if (index.catalog != &catalog || !catalog.IsFrozen()) return {};
    auto slice = std::make_shared<NativeStateInvariantSlice>();
    slice->inputs = &inputs;
    slice->index = &index;
    StateIdentityIndex identities(catalog, &index);
    std::vector<kernel::EntityDefinitionId> subjects;
    subjects.reserve(inputs.size());
    std::map<kernel::EntityDefinitionId, std::size_t> sourceCounts;
    for (const auto& input : inputs)
    {
        if (!input.document || !input.document->structured || !input.timeline || !input.timeline->layout) return {};
        const auto& layout = *input.timeline->layout;
        kernel::EntityDefinitionId subject;
        parser::DiagnosticBag diagnostics;
        if (!identities.Find(layout.subjectEntityType, layout.identityComponent, layout.identityField,
                input.timeline->subjectKey, layout.identityCaseInsensitive, subject, input.timeline->sourceSpan, diagnostics))
            return {};
        subjects.push_back(subject);
        ++sourceCounts[subject];
    }
    struct LayoutKeys
    {
        std::set<std::string> fields, relations;
    };
    std::map<const parser::NativeStateLayout*, LayoutKeys> keys;
    SharedOriginValues sharedOrigins;
    for (std::size_t position = 0; position < inputs.size(); ++position)
    {
        const auto subject = subjects[position];
        const auto& input = inputs[position];
        const auto& timeline = *input.timeline;
        const auto& layout = *timeline.layout;
        const auto* entity = catalog.FindEntityDefinition(subject);
        if (input.members || sourceCounts.at(subject) != 1 || !entity || !entity->instantiateInitially || assemblyTypes.count(entity->type)
            || !layout.baselineThenChronological || layout.fields.empty()
            || std::any_of(timeline.entries.begin(), timeline.entries.end(), [](const auto& entry) {
                return entry.date.has_value() || entry.invalidDate;
            })) continue;
        auto [cached, inserted] = keys.try_emplace(&layout);
        auto& names = cached->second;
        if (inserted && std::none_of(layout.fields.begin(), layout.fields.end(), [&](const auto& field) {
                return !field.referenceKind.empty() || field.replay
                    || (field.operation != "assign" && field.operation != "set_member" && field.operation != "erase_member")
                    || (field.componentName == layout.provenanceComponent && field.targetName == layout.provenanceField);
            }))
        {
            for (const auto& field : layout.fields) names.fields.insert(field.sourceName);
            for (const auto& alias : layout.fieldAliases)
                if (names.fields.count(alias.second)) names.fields.insert(alias.first);
            for (const auto& relation : layout.relations) names.relations.insert(relation.sourceName);
        }
        if (names.fields.empty()) continue;
        parser::NativeStateSelection selection;
        NativeStateInvariantSlice::Fields frozen;
        bool mapped = false;
        for (const auto& entry : timeline.entries)
        {
            selection.undated.push_back(&entry);
            if (!entry.entry || !entry.entry->key) continue;
            const auto& key = *entry.entry->key;
            const auto spelling = key.kind == syntax::TokenKind::QuotedString
                ? syntax::DecodeQuotedString(key.text) : std::string(key.text);
            mapped = mapped || names.fields.count(spelling);
            if (names.relations.count(spelling)) frozen.relations.undated.push_back(&entry);
        }
        if (!mapped) continue;
        frozen.input = input;
        frozen.subject = subject;
        frozen.origins = CollectFieldOrigins(timeline, selection, sharedOrigins);
        std::vector<BoundNativeStateWrite> bound;
        parser::DiagnosticBag diagnostics;
        if (!BindNativeComponentWrites(*input.document, timeline, catalog, subject, selection, bound, diagnostics,
                frozen.origins, identities, sharedOrigins) || !diagnostics.All().empty() || bound.empty()) continue;
        for (auto& write : bound)
        {
            const auto& command = std::get<kernel::ComponentSetFieldCommand>(write.command.payload);
            frozen.claims.emplace_back(NativeStateInvariantSlice::Target{command.owner.value, command.component.value,
                command.field.value}, write.sourceSpan);
            transaction.commands.push_back(std::move(write.command));
        }
        slice->records.emplace(position, std::move(frozen));
    }
    slice->commands = transaction.commands.size();
    return slice;
}

bool BindPreparedNativeStateInputs(
    const std::vector<NativeStateInput>& documents,
    const kernel::FrozenRuntimeCatalog& catalog,
    parser::NativeStateDate asOf,
    std::vector<BoundNativeStateWrite>& output,
    parser::DiagnosticBag& diagnostics,
    const NativeStateCatalogIndex* prepared,
    const NativeStateInvariantSlice* materialized,
    std::size_t& reusedCommands
)
{
    output.clear();
    std::size_t reused = 0;
    reusedCommands = 0;
    if (materialized && (materialized->inputs != &documents || materialized->index != prepared))
    {
        diagnostics.Error("native_state.invariant_slice_mismatch", "materialized fields belong to different history inputs");
        return false;
    }
    using Target = NativeStateInvariantSlice::Target;
    std::map<Target, std::pair<std::size_t, parser::SourceSpan>> owners;
    using Edge = NativeStateRelationBaseline::Edge;
    using Anchor = NativeStateRelationBaseline::Anchor;
    if (prepared && prepared->catalog != &catalog)
    {
        diagnostics.Error("native_state.index_catalog_mismatch", "state index belongs to a different frozen Catalog");
        return false;
    }
    NativeStateRelationBaseline localRelations;
    if (!prepared)
    {
        for (const auto& input : documents)
            if (input.timeline && input.timeline->layout)
                for (const auto& relation : input.timeline->layout->relations)
                    localRelations.types.insert(kernel::StableRelationTypeId(relation.relationName));
        localRelations.Collect(catalog);
    }
    const auto& baseline = prepared ? prepared->relations : localRelations;
    std::set<Edge> addedEdges, removedEdges;
    std::map<Anchor, std::set<Edge>> touchedAnchors;
    const auto edgesAt = [&](const Anchor& anchor) -> std::set<Edge>& {
        auto [position, inserted] = touchedAnchors.try_emplace(anchor);
        if (inserted)
        {
            const auto previous = baseline.byAnchor.find(anchor);
            if (previous != baseline.byAnchor.end()) position->second = previous->second;
        }
        return position->second;
    };
    const auto eraseEdge = [&](const Edge& edge)
    {
        if (baseline.edges.count(edge)) removedEdges.insert(edge);
        else addedEdges.erase(edge);
        edgesAt({std::get<0>(edge), std::get<1>(edge), false}).erase(edge);
        edgesAt({std::get<0>(edge), std::get<2>(edge), true}).erase(edge);
    };
    const auto insertEdge = [&](const Edge& edge)
    {
        if (baseline.edges.count(edge)) removedEdges.erase(edge);
        else addedEdges.insert(edge);
        edgesAt({std::get<0>(edge), std::get<1>(edge), false}).insert(edge);
        edgesAt({std::get<0>(edge), std::get<2>(edge), true}).insert(edge);
    };
    std::map<Edge, parser::SourceSpan> edgeSources;
    std::map<Anchor, std::pair<std::size_t, parser::SourceSpan>> anchors;
    std::map<kernel::RelationTypeId, std::map<bool, std::set<std::size_t>>> orientations;
    std::vector<std::int64_t> transitionCounts;
    StateIdentityIndex identities(catalog, prepared);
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
            BindNativeStateSubject(document, catalog, rejected, diagnostics, prepared);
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
        const NativeStateInvariantSlice::Fields* frozen = nullptr;
        if (materialized)
        {
            const auto found = materialized->records.find(index);
            if (found != materialized->records.end()) frozen = &found->second;
        }
        std::optional<parser::NativeStateSelection> projected;
        if (!frozen) projected = parser::SelectNativeStateEntries(*timeline, asOf);
        if (!frozen && !projected) { success = false; continue; }
        const auto* selected = frozen ? &frozen->relations : &*projected;
        kernel::MechanismValue::Object origins;
        const auto claim = [&](const Target& target, parser::SourceSpan sourceSpan)
        {
            const auto owner = owners.emplace(target, std::make_pair(index, sourceSpan));
            if (!owner.second && owner.first->second.first != index)
            {
                diagnostics.Error("native_state.cross_document_conflict",
                    "multiple state documents write the same subject field",
                    sourceSpan);
                diagnostics.Note("native_state.previous_document_write",
                    "the conflicting state field was first written here",
                    owner.first->second.second);
                success = false;
            }
        };
        if (frozen)
        {
            if (frozen->subject != subject || frozen->input.document != &document || frozen->input.timeline != timeline)
            {
                diagnostics.Error("native_state.invariant_slice_mismatch", "materialized history input has changed", span);
                return false;
            }
            origins = frozen->origins;
            for (const auto& reservation : frozen->claims) claim(reservation.first, reservation.second);
            reused += frozen->claims.size();
        }
        else
        {
            origins = CollectFieldOrigins(*timeline, *selected, sharedOrigins);
            if ((!layout.fields.empty() || documents[index].members) && !BindNativeComponentWrites(
                    document, *timeline, catalog, subject, *selected, bound, diagnostics, origins, identities, sharedOrigins,
                    documents[index].members))
            {
                success = false;
                continue;
            }
            for (auto& write : bound)
            {
                const auto& command = std::get<kernel::ComponentSetFieldCommand>(write.command.payload);
                claim({command.owner.value, command.component.value, command.field.value}, write.sourceSpan);
                writes.push_back(std::move(write));
            }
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
            if (!baseline.types.count(type))
            {
                diagnostics.Error("native_state.index_layout_missing", "state relation layout was not prepared", span);
                return false;
            }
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
                while (!edgesAt(anchor).empty())
                {
                    const Edge edge = *edgesAt(anchor).begin();
                    edgeSources[edge] = span;
                    eraseEdge(edge);
                }
        }
        transitionCounts.assign(layout.relations.size(), 0);
        const auto applyOne = [&](const parser::NativeStateEntry* item, const auto declared)
        {
            const auto& entry = *item->entry;
            const auto& key = declared->sourceName;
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
                    while (!edgesAt(anchor).empty())
                    {
                        const Edge previous = *edgesAt(anchor).begin();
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
            {
                const auto& current = edgesAt(anchor);
                if (!declared->transitionComponent.empty() && (current.size() != 1 || *current.begin() != edge))
                    ++transitionCounts[static_cast<std::size_t>(declared - layout.relations.begin())];
                while (!current.empty())
                {
                    const Edge previous = *current.begin();
                    edgeSources[previous] = sourceSpan;
                    eraseEdge(previous);
                }
            }
            if (declared->operation == "remove") eraseEdge(edge);
            else insertEdge(edge);
            edgeSources[edge] = sourceSpan;
            SetOriginStatus(origins, key, "applied");
            auto& origin = std::get<kernel::MechanismValue::Object>(origins.at(key).data);
            origin["identity"] = kernel::MechanismValue(text);
            return true;
        };
        const auto applyRelation = [&](const parser::NativeStateEntry* item)
        {
            if (!item->entry || !item->entry->key) return true;
            const auto& token = *item->entry->key;
            const auto key = token.kind == syntax::TokenKind::QuotedString
                ? syntax::DecodeQuotedString(token.text) : std::string(token.text);
            const auto find = [&](const std::string& source) {
                return std::find_if(layout.relations.begin(), layout.relations.end(),
                    [&](const auto& relation) { return relation.sourceName == source; });
            };
            const auto declared = find(key);
            if (declared == layout.relations.end()) return true;
            if (!declared->setBefore.empty())
            {
                const auto first = find(declared->setBefore);
                if (first == layout.relations.end() || first == declared || !first->setBefore.empty())
                {
                    diagnostics.Error("native_state.invalid_set_before", "invalid preceding state relation",
                        parser::ConvertSyntaxSpan(item->entry->span));
                    return false;
                }
                if (!applyOne(item, first)) return false;
            }
            return applyOne(item, declared);
        };
        for (const auto* item : selected->undated) if (!applyRelation(item)) success = false;
        for (const auto* item : selected->dated) if (!applyRelation(item)) success = false;
        for (std::size_t slot = 0; slot < layout.relations.size(); ++slot)
        {
            const auto& relation = layout.relations[slot];
            if (relation.transitionComponent.empty()) continue;
            const auto component = kernel::StableComponentTypeId(relation.transitionComponent);
            const auto* schema = catalog.FindComponentLayout(component);
            const auto* entity = catalog.FindEntityDefinition(subject);
            if (!schema || !entity || relation.operation != "set" ||
                std::none_of(entity->components.begin(), entity->components.end(), [&](const auto& attached) {
                    return attached.type == component && attached.schemaVersion == schema->schemaVersion;
                }))
            {
                diagnostics.Error("native_state.transition_target_invalid", "relation transition count requires a set relation and attached component", span);
                success = false;
                continue;
            }
            const auto field = schema->fieldSlotsByName.find(relation.transitionField);
            kernel::MechanismValue count(transitionCounts[slot]);
            if (field == schema->fieldSlotsByName.end() ||
                schema->fields[field->second.value].kind != kernel::MechanismValueKind::Integer ||
                !kernel::MechanismValueMatchesSchema(schema->fields[field->second.value], count))
            {
                diagnostics.Error("native_state.transition_target_invalid", "relation transition count requires an Integer field accepting the result", span);
                success = false;
                continue;
            }
            const auto entityId = kernel::StableEntityId(subject);
            const Target target{entityId.value, component.value, field->second.value};
            if (!owners.emplace(target, std::make_pair(index, span)).second)
            {
                diagnostics.Error("native_state.cross_document_conflict", "relation transition count overlaps another state write", span);
                success = false;
                continue;
            }
            writes.push_back({kernel::WorldCommand::SetComponentField(entityId, component, field->second, std::move(count)), span});
        }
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
            metadata.emplace("path", kernel::MechanismValue(std::string(document.source->VirtualPath())));
            metadata.emplace("source_id", kernel::MechanismValue(static_cast<std::int64_t>(document.source->Id())));
            metadata.emplace("digest", kernel::MechanismValue(document.source->Identity().contentDigest));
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
    if (success && materialized && reused != materialized->commands)
    {
        diagnostics.Error("native_state.invariant_slice_incomplete", "not all materialized history writes were accounted for");
        return false;
    }
    if (success)
    {
        for (const auto& edge : removedEdges)
            writes.push_back({kernel::WorldCommand::RemoveRelation(
                kernel::StableRelationId(std::get<0>(edge), std::get<1>(edge), std::get<2>(edge))), edgeSources.at(edge)});
        for (const auto& edge : addedEdges)
            writes.push_back({kernel::WorldCommand::AddRelation(
                std::get<0>(edge), std::get<1>(edge), std::get<2>(edge)), edgeSources.at(edge)});
        output = std::move(writes);
        reusedCommands = reused;
    }
    return success;
}

bool BindNativeStateInputs(
    const std::vector<NativeStateInput>& documents, const kernel::FrozenRuntimeCatalog& catalog,
    parser::NativeStateDate asOf, std::vector<BoundNativeStateWrite>& output, parser::DiagnosticBag& diagnostics,
    const NativeStateCatalogIndex* index)
{
    std::size_t reused = 0;
    return BindPreparedNativeStateInputs(documents, catalog, asOf, output, diagnostics, index, nullptr, reused);
}

bool CollectNativeStateInputs(
    const std::vector<const parser::NativeSourceDocument*>& documents,
    const kernel::FrozenRuntimeCatalog& catalog,
    const kernel::StaticDefinitionRegistry* definitions,
    std::vector<NativeStateInput>& inputs,
    parser::DiagnosticBag& diagnostics
)
{
    inputs.clear();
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
                    inputs.clear();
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
                        inputs.clear();
                        return false;
                    }
                    if (selected->source.virtualPath != document->source->VirtualPath()
                        || selected->source.line != timeline.sourceSpan.begin.line
                        || selected->source.column != timeline.sourceSpan.begin.column) continue;
                }
                inputs.push_back({document, &timeline});
            }
        }
        else inputs.push_back({document, document && document->state ? &*document->state : nullptr});
    }
    return true;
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
    if (!CollectNativeStateInputs(documents, catalog, definitions, inputs, diagnostics))
    {
        output.clear();
        return false;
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
