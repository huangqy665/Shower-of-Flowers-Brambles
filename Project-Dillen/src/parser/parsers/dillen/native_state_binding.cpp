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
        kernel::EntityDefinitionId& output, parser::SourceSpan span, parser::DiagnosticBag& diagnostics)
    {
        output = {};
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
            return reject(foundIndex->second.hasType ? "identity_unresolved" : "subject_type_missing",
                "state identity cannot resolve to an Entity Definition: " + source);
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
            for (auto& member : *additions)
            {
                const auto found = object->find(member.first);
                if (found == object->end())
                    object->emplace(member.first, std::move(member.second));
                else
                    MergeStateValue(found->second, std::move(member.second));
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
            for (auto& element : *additions)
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
    kernel::MechanismValue value;
};

}

bool BindNativeStateSubject(
    const parser::NativeSourceDocument& document,
    const kernel::FrozenRuntimeCatalog& catalog,
    BoundNativeStateSubject& output,
    parser::DiagnosticBag& diagnostics
)
{
    output = {};
    if (!document.stateLayout)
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
    const parser::NativeStateLayout& layout = timeline.layout;
    const auto span = parser::ConvertSyntaxSpan(document.syntax.root.span);
    StateIdentityIndex index(catalog);
    if (!index.Find(layout.subjectEntityType, layout.identityComponent, layout.identityField,
            timeline.subjectKey, layout.identityCaseInsensitive, output.entityDefinition, span, diagnostics)) return false;
    output.timeline = &timeline;
    return true;
}

static bool BindNativeComponentWrites(
    const parser::NativeSourceDocument& document,
    const kernel::FrozenRuntimeCatalog& catalog,
    kernel::EntityDefinitionId subjectDefinition,
    parser::NativeStateDate asOf,
    std::vector<BoundNativeStateWrite>& output,
    parser::DiagnosticBag& diagnostics
)
{
    output.clear();
    const BoundNativeStateSubject subject{subjectDefinition, &*document.state};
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
    if (!subject.timeline->layout.fields.empty()
        && !subject.timeline->layout.baselineThenChronological)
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
    for (const parser::NativeStateLayout::Field& declared
        : subject.timeline->layout.fields)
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
        if (schema.kind == kernel::MechanismValueKind::Reference)
        {
            diagnostics.Error(
                "native_state.target_field_unsupported",
                "mapped state Reference field requires an explicit reference binding",
                documentSpan
            );
            return false;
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
        if (!fields.emplace(
                declared.sourceName,
                ResolvedStateField{
                    componentType, field->second, &schema,
                    attached->initialValues[field->second.value]
                }).second)
        {
            diagnostics.Error(
                "native_state.source_field_duplicate",
                "mapped state source field is declared twice",
                documentSpan
            );
            return false;
        }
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
        if (!ParseStateValue(
                *item->entry->value, mapping->second.schema,
                value, diagnostics)) return false;
        MergeStateValue(mapping->second.value, std::move(value));
        if (!kernel::MechanismValueMatchesSchema(
                *mapping->second.schema, mapping->second.value))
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
                mapping->second.value
            ),
            span
        });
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

bool BindNativeStateDocuments(
    const std::vector<const parser::NativeSourceDocument*>& documents,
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
    for (const auto* document : documents)
        if (document && document->state)
            for (const auto& relation : document->state->layout.relations)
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
        if (!documents[index])
        {
            diagnostics.Error("native_state.document_missing",
                "state initialization received a null document");
            success = false;
            continue;
        }
        const auto& document = *documents[index];
        if (!document.stateLayout || !document.structured || !document.state)
        {
            BoundNativeStateSubject rejected;
            BindNativeStateSubject(document, catalog, rejected, diagnostics);
            success = false;
            continue;
        }
        const auto& layout = document.state->layout;
        const auto span = parser::ConvertSyntaxSpan(document.syntax.root.span);
        kernel::EntityDefinitionId subject;
        if (!identities.Find(layout.subjectEntityType, layout.identityComponent, layout.identityField,
                document.state->subjectKey, layout.identityCaseInsensitive, subject, span, diagnostics))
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
        if (!layout.fields.empty() && !BindNativeComponentWrites(
                document, catalog, subject, asOf, bound, diagnostics))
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
        const auto selected = parser::SelectNativeStateEntries(*document.state, asOf);
        if (!selected) { success = false; continue; }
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
            if (!identities.Find(declared->entityType, declared->identityComponent, declared->identityField,
                    text, declared->caseInsensitive, target, sourceSpan, diagnostics)) return false;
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
            return true;
        };
        for (const auto* item : selected->undated) if (!applyRelation(item)) success = false;
        for (const auto* item : selected->dated) if (!applyRelation(item)) success = false;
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
