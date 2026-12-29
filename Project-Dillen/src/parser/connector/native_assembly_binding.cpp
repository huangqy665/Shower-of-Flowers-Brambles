#include "native_assembly_binding.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <deque>
#include <set>
#include <tuple>
#include <utility>

#include "file_catalog.hpp"
#include "token.hpp"

namespace dillen::authoring {
namespace {

std::string Text(const syntax::Token& token)
{
    return token.kind == syntax::TokenKind::QuotedString
        ? syntax::DecodeQuotedString(token.text) : std::string(token.text);
}

bool FileIdentity(const parser::NativeAssemblyLayout& layout, const syntax::Entry& entry,
    std::string& output, parser::DiagnosticBag& diagnostics)
{
    if (!entry.relation || *entry.relation != syntax::RelationOperator::Assign
        || !entry.value || entry.value->kind != syntax::NodeKind::Scalar)
    {
        diagnostics.Error("native_assembly.invalid_selector", "assembly selector requires an assigned relative file name", parser::ConvertSyntaxSpan(entry.span));
        return false;
    }
    const auto path = parser::FileCatalog::NormalizeVirtualPath(Text(entry.value->scalar));
    const auto directory = parser::FileCatalog::NormalizeVirtualPath(layout.directory);
    const auto safe = [](const std::string& value)
    {
        if (value.empty() || value.front() == '/' || value.find(':') != std::string::npos) return false;
        std::size_t start = 0;
        while (start < value.size())
        {
            const auto end = value.find('/', start);
            const auto part = value.substr(start, end == std::string::npos ? end : end - start);
            if (part.empty() || part == "." || part == "..") return false;
            if (end == std::string::npos) break;
            start = end + 1;
        }
        return value.back() != '/';
    };
    if (!safe(path) || !safe(directory))
    {
        diagnostics.Error("native_assembly.invalid_path", "assembly references must remain inside their declared source directory", parser::ConvertSyntaxSpan(entry.span));
        return false;
    }
    output = directory + "/" + path;
    return true;
}

std::string SelectorIdentity(std::string value, bool insensitive)
{
    if (insensitive)
        for (auto& character : value)
            if (character >= 'A' && character <= 'Z') character = static_cast<char>(character - 'A' + 'a');
    return value;
}

std::string EncodeIdentity(const std::string& value)
{
    static constexpr char digits[] = "0123456789abcdef";
    std::string result;
    for (const unsigned char character : value)
    {
        result.push_back(digits[character >> 4]);
        result.push_back(digits[character & 15]);
    }
    return result;
}

bool IsNode(const parser::NativeAssemblyLayout& layout, const syntax::Entry& entry)
{
    return entry.key && std::find(layout.nodes.begin(), layout.nodes.end(), Text(*entry.key)) != layout.nodes.end();
}

template<class HasDefinition>
bool OmitUnavailableLeaf(const parser::NativeAssemblyLayout& layout, const std::string& kind,
    const syntax::Node& node, const HasDefinition& available, parser::DiagnosticBag& diagnostics)
{
    const auto required = layout.leafReferences.find(kind);
    if (required == layout.leafReferences.end()) return false;
    const auto& mapping = layout.state.fields.at(required->second);
    const syntax::Entry* selected = nullptr;
    for (const auto& item : node.entries)
    {
        if (IsNode(layout, item)) return false;
        if (item.key && Text(*item.key) == mapping.sourceName) selected = &item;
    }
    if (!selected)
    {
        diagnostics.Warning("native_assembly.leaf_unavailable", "omitted " + kind + " without " + mapping.sourceName,
            parser::ConvertSyntaxSpan(node.span));
        return true;
    }
    if (selected->relation != syntax::RelationOperator::Assign || !selected->value
        || selected->value->kind != syntax::NodeKind::Scalar) return false;
    const auto identity = Text(selected->value->scalar);
    const auto key = kernel::NormalizeMechanismSymbol(mapping.referencePrefix + identity);
    if (!identity.empty() && kernel::IsValidMechanismSymbol(key)
        && available(kernel::StableStaticDefinitionTypeId(mapping.referenceType), key)) return false;
    diagnostics.Warning("native_assembly.leaf_unavailable", "omitted " + kind + " with missing definition: " + key,
        parser::ConvertSyntaxSpan(selected->span));
    return true;
}

bool AssemblyScalar(const syntax::Entry& source, const std::string& kind, kernel::MechanismValue& result)
{
    using Value = kernel::MechanismValue;
    if (!source.relation || *source.relation != syntax::RelationOperator::Assign
        || !source.value || source.value->kind != syntax::NodeKind::Scalar) return false;
    const auto text = Text(source.value->scalar);
    if (kind == "string") { result = Value(text); return true; }
    if (kind == "boolean") {
        if (text != "yes" && text != "no") return false;
        result = Value(text == "yes"); return true;
    }
    const auto numeric = !text.empty() && text.front() == '+' ? text.substr(1) : text;
    if (kind == "integer") {
        std::int64_t number = 0;
        const auto parsed = std::from_chars(numeric.data(), numeric.data() + numeric.size(), number);
        if (parsed.ec != std::errc{} || parsed.ptr != numeric.data() + numeric.size()) return false;
        result = Value(number); return true;
    }
    if (kind == "decimal") {
        double number = 0;
        const auto parsed = std::from_chars(numeric.data(), numeric.data() + numeric.size(), number);
        if (parsed.ec != std::errc{} || parsed.ptr != numeric.data() + numeric.size() || !std::isfinite(number)) return false;
        result = Value(number); return true;
    }
    return false;
}

template<typename Lookup>
bool AppendAssemblyRecord(const parser::NativeAssemblyLayout& layout,
    const parser::NativeAssemblyLayout::RuntimeRecords& schema, const std::string& key, const syntax::Entry& item,
    NativeStateMembers& members, const Lookup& resolve, parser::DiagnosticBag& diagnostics)
{
    using Value = kernel::MechanismValue;
    const auto reject = [&](const std::string& code, const std::string& message, syntax::SourceSpan span) {
        diagnostics.Error(code, message, parser::ConvertSyntaxSpan(span));
        return false;
    };
    if (!item.relation || *item.relation != syntax::RelationOperator::Assign
        || !item.value || item.value->kind != syntax::NodeKind::Block)
        return reject("native_assembly.record_expected", "record must be an assigned block: " + key, item.span);
    const auto identity = std::find_if(layout.state.fields.begin(), layout.state.fields.end(),
        [&](const auto& field) { return field.sourceName == schema.keyField; });
    if (identity == layout.state.fields.end())
        return reject("native_assembly.record_key_missing", "missing record key mapping: " + schema.keyField, item.span);
    const auto type = kernel::StableStaticDefinitionTypeId(identity->referenceType);
    Value::Object row;
    Value::List items;
    for (const auto& child : item.value->entries)
    {
        if (!child.key || !child.relation || *child.relation != syntax::RelationOperator::Assign || !child.value)
            return reject("native_assembly.record_invalid", "record members require assignments", child.span);
        const auto name = Text(*child.key);
        const auto column = schema.columns.find(name);
        if (column != schema.columns.end())
        {
            Value value;
            if (!AssemblyScalar(child, column->second, value) || !row.emplace(name, std::move(value)).second)
                return reject("native_assembly.record_invalid", "invalid or repeated record column: " + name, child.span);
            continue;
        }
        const auto* definition = resolve(type, kernel::NormalizeMechanismSymbol(identity->referencePrefix + name));
        if (!definition || child.value->kind != syntax::NodeKind::Block)
            return reject("native_assembly.record_key_invalid", "undeclared record item: " + name, child.span);
        Value::Object fields;
        fields.emplace(schema.keyField, Value(kernel::MechanismReference{
            kernel::MechanismReferenceKind::StaticDefinition, type.value, definition->id.value}));
        for (const auto& field : child.value->entries)
        {
            if (!field.key) return reject("native_assembly.record_invalid", "unnamed record item field", field.span);
            const auto label = Text(*field.key);
            const auto kind = schema.itemColumns.find(label);
            Value value;
            if (kind == schema.itemColumns.end() || !AssemblyScalar(field, kind->second, value)
                || !fields.emplace(label, std::move(value)).second)
                return reject("native_assembly.record_invalid", "invalid or repeated record item field: " + label, field.span);
        }
        items.emplace_back(std::move(fields));
    }
    if (items.empty()) return reject("native_assembly.record_empty", "record requires at least one typed item", item.span);
    row.emplace(schema.items, Value(std::move(items)));
    auto& destination = members.fields[{schema.component, schema.target}];
    destination.try_emplace(schema.member, Value::List{});
    auto* rows = std::get_if<Value::List>(&destination.at(schema.member).data);
    if (!rows) return reject("native_assembly.effect_target_duplicate", "conflicting record destination: " + key, item.span);
    rows->emplace_back(std::move(row));
    const auto recordSpan = parser::ConvertSyntaxSpan(item.span);
    members.origins.emplace(key + ":" + std::to_string(rows->size()), Value(Value::Object{
        {"status", Value("applied")}, {"line", Value(std::int64_t(recordSpan.begin.line))},
        {"column", Value(std::int64_t(recordSpan.begin.column))}}));
    return true;
}

}

bool BindNativeAssemblyEffect(
    const syntax::Entry& entry,
    const parser::NativeOperatorDeclaration& declaration,
    const NativeAssemblyBindingContext& context,
    const kernel::StaticDefinitionRegistry& definitions,
    kernel::AlgorithmSemanticEffectBlock& output,
    bool& skipped,
    parser::DiagnosticBag& diagnostics
)
{
    skipped = false;
    using Value = kernel::MechanismValue;
    using Expression = kernel::AlgorithmSemanticExpression;
    using ExpressionNode = kernel::AlgorithmSemanticExpressionNode;
    using ExpressionKind = kernel::AlgorithmSemanticExpressionKind;
    using Block = kernel::AlgorithmSemanticEffectBlock;
    using Effect = kernel::AlgorithmSemanticEffect;
    using EffectKind = kernel::AlgorithmSemanticEffectKind;
    using Root = kernel::AlgorithmSemanticScopeRootKind;
    const auto property = [&](const char* name) { return declaration.properties.at(name); };
    const auto reject = [&](const std::string& code, const std::string& message, syntax::SourceSpan span) {
        diagnostics.Error(code, message, parser::ConvertSyntaxSpan(span));
        return false;
    };
    if (!entry.value || entry.value->kind != syntax::NodeKind::Scalar || (!context.schemas && !context.catalog))
        return reject("native_assembly.effect_invalid", "assembly effect requires a literal file and a Schema catalog", entry.span);
    const parser::NativeSourceDocument* selected = nullptr;
    std::string path;
    for (const auto* document : context.sources)
    {
        if (!document || !document->assemblyLayout || document->bindingName != property("assembly_binding")) continue;
        if (path.empty() && !FileIdentity(*document->assemblyLayout, entry, path, diagnostics)) return false;
        if (path != parser::FileCatalog::NormalizeVirtualPath(document->source->VirtualPath())) continue;
        if (selected) return reject("native_assembly.effect_ambiguous", "assembly file resolves to more than one source", entry.span);
        selected = document;
    }
    if (!selected && !path.empty() && declaration.properties.count("missing_file")
        && property("missing_file") == "report")
    {
        diagnostics.Warning("native_assembly.optional_file_missing", "No assembly file mounted: " + path,
            parser::ConvertSyntaxSpan(entry.span));
        skipped = true;
        return true;
    }
    if (!selected || !selected->structured)
        return reject("native_assembly.effect_source_missing", "assembly effect source is missing or structurally invalid", entry.span);
    const auto& layout = *selected->assemblyLayout;
    struct Node { const syntax::Node* source; std::string kind; std::string context; std::string parent; bool omitted = false; };
    std::vector<Node> nodes;
    const auto visit = [&](const auto& recurse, const syntax::Node& source, const std::string& kind,
        const std::string& parent, std::size_t depth) -> bool {
        if (depth > 128 || nodes.size() >= 4096)
            return reject("native_assembly.effect_limit", "assembly effect exceeds its depth or node limit", source.span);
        const auto name = "assembly_node_" + std::to_string(nodes.size());
        nodes.push_back({&source, kind, name, parent});
        for (const auto& child : source.entries)
        {
            if (!IsNode(layout, child)) continue;
            if (!child.relation || *child.relation != syntax::RelationOperator::Assign
                || !child.value || child.value->kind != syntax::NodeKind::Block)
                return reject("native_assembly.effect_node_invalid", "assembly hierarchy requires assigned blocks", child.span);
            if (!recurse(recurse, *child.value, Text(*child.key), name, depth + 1)) return false;
        }
        return true;
    };
    if (!visit(visit, selected->syntax.root, layout.rootKind, {}, 0)) return false;
    const auto constant = [](Value value, kernel::AlgorithmSourceSpan span) {
        Expression result;
        ExpressionNode node;
        node.kind = ExpressionKind::Constant;
        node.constant = std::move(value);
        node.sourceSpan = span;
        result.nodes.push_back(std::move(node));
        result.root = 0;
        return result;
    };
    const auto field = [](const std::string& target, const std::string& component,
        const std::string& name, kernel::AlgorithmSourceSpan span) {
        Expression result;
        ExpressionNode reference;
        reference.kind = ExpressionKind::ScopeValue;
        reference.contextName = target;
        reference.sourceSpan = span;
        result.nodes.push_back(std::move(reference));
        ExpressionNode read;
        read.kind = ExpressionKind::Field;
        read.target = 0;
        read.fieldKind = kernel::AlgorithmSemanticFieldKind::Component;
        read.component = kernel::StableComponentTypeId(component);
        read.fieldName = name;
        read.sourceSpan = span;
        result.nodes.push_back(std::move(read));
        result.root = 1;
        return result;
    };
    const auto appendEffect = [](Block& block, Effect effect) {
        block.sequence.push_back({Block::StepKind::Effect, block.effects.size()});
        block.effects.push_back(std::move(effect));
    };
    const auto appendBlock = [](Block& block, Block nested) {
        block.sequence.push_back({Block::StepKind::Block, block.blocks.size()});
        block.blocks.push_back(std::move(nested));
    };
    const auto set = [&](Block& block, const std::string& target, const std::string& component,
        const std::string& name, Expression value, kernel::AlgorithmSourceSpan span) {
        Effect effect;
        effect.kind = EffectKind::SetComponentField;
        effect.targetContext = target;
        effect.component = kernel::StableComponentTypeId(component);
        effect.fieldName = name;
        effect.operand = std::move(value);
        effect.sourceSpan = span;
        appendEffect(block, std::move(effect));
    };
    const auto relate = [&](Block& block, const std::string& relation, const std::string& source,
        const std::string& target, kernel::AlgorithmSourceSpan span) {
        Effect effect;
        effect.kind = EffectKind::AddRelation;
        effect.relationType = kernel::StableRelationTypeId(relation);
        effect.sourceContext = source;
        effect.targetContext = target;
        effect.sourceSpan = span;
        appendEffect(block, std::move(effect));
    };
    Block result;
    result.sourceSpan = parser::ConvertSyntaxSpan(entry.span);
    result.scope.root = Root::Current;
    result.scope.name = "assembly_subject";
    result.scope.sourceSpan = result.sourceSpan;
    result.minimumMatches = 1;
    result.maximumMatches = 1;
    Block body;
    body.scope.root = Root::Role;
    body.scope.role = property("counter_role");
    body.scope.name = "assembly_counter";
    body.scope.sourceSpan = result.sourceSpan;
    body.sourceSpan = result.sourceSpan;
    body.minimumMatches = 1;
    body.maximumMatches = 1;
    struct ReferenceGroup
    {
        std::map<std::tuple<std::string, std::string, std::string, std::string, std::string>, std::size_t> indices;
        std::vector<Block> scopes;
    };
    ReferenceGroup required, reported;
    const auto resolvedOrigin = [&](const std::string& contextName, const std::string& key,
                                    const Value::Object& origin, kernel::AlgorithmSourceSpan span) {
        auto expression = field(contextName, layout.state.provenanceComponent, layout.state.provenanceField, span);
        const auto append = [&](ExpressionNode node) {
            const auto index = static_cast<kernel::AlgorithmSemanticExpressionNodeId>(expression.nodes.size());
            expression.nodes.push_back(std::move(node));
            return index;
        };
        const auto fields = append(constant(Value("fields"), span).nodes.front());
        ExpressionNode read;
        read.kind = ExpressionKind::ObjectGet;
        read.memberKind = kernel::MechanismValueKind::Object;
        read.target = expression.root;
        read.left = fields;
        read.sourceSpan = span;
        ExpressionNode patch;
        patch.kind = ExpressionKind::ObjectSet;
        patch.target = append(std::move(read));
        patch.left = append(constant(Value(key), span).nodes.front());
        patch.right = append(constant(Value(origin), span).nodes.front());
        patch.sourceSpan = span;
        ExpressionNode update;
        update.kind = ExpressionKind::ObjectSet;
        update.target = expression.root;
        update.left = fields;
        update.right = append(std::move(patch));
        update.sourceSpan = span;
        expression.root = append(std::move(update));
        return expression;
    };
    const bool omitMissingLeaf = declaration.properties.count("missing_leaf_reference")
        && property("missing_leaf_reference") == "report";
    const bool lastWins = declaration.properties.count("duplicate_fields") && property("duplicate_fields") == "last";
    const bool reportUnkeyed = declaration.properties.count("unkeyed") && property("unkeyed") == "report";
    std::set<const syntax::Entry*> superseded;
    for (auto& node : nodes)
    {
        const auto span = parser::ConvertSyntaxSpan(node.source->span);
        auto increment = field("assembly_counter", property("counter_component"), property("counter_field"), span);
        increment.nodes.push_back(constant(Value(std::int64_t{1}), span).nodes.front());
        ExpressionNode addition;
        addition.kind = ExpressionKind::Binary;
        addition.binaryOperator = kernel::AlgorithmBinaryOperator::Add;
        addition.left = 1;
        addition.right = 2;
        addition.sourceSpan = span;
        increment.nodes.push_back(std::move(addition));
        increment.root = 3;
        set(body, "assembly_counter", property("counter_component"), property("counter_field"), std::move(increment), span);
        if (omitMissingLeaf && OmitUnavailableLeaf(layout, node.kind, *node.source,
                [&](auto type, const std::string& key) { return definitions.Find(type, key) != nullptr; }, diagnostics))
        {
            node.omitted = true;
            continue;
        }
        if (omitMissingLeaf || lastWins)
        {
            std::map<std::string, const syntax::Entry*> last;
            bool leaf = !node.parent.empty();
            for (const auto& item : node.source->entries)
            {
                if (IsNode(layout, item)) leaf = false;
                if (!item.key || !item.value || item.value->kind != syntax::NodeKind::Scalar
                    || item.relation != syntax::RelationOperator::Assign) continue;
                const auto key = Text(*item.key);
                auto& previous = last[key];
                if (lastWins && previous && std::any_of(layout.state.fields.begin(), layout.state.fields.end(),
                    [&](const auto& candidate) { return candidate.sourceName == key && candidate.operation == "assign"; }))
                {
                    superseded.insert(previous);
                    diagnostics.Warning("native_assembly.superseded_field", "later value replaces field: " + key,
                        parser::ConvertSyntaxSpan(previous->span));
                }
                previous = &item;
            }
            if (leaf && omitMissingLeaf && !layout.leafReferences.count(node.kind))
            {
                for (const auto& mapping : layout.state.fields)
                {
                    if (mapping.referenceKind != "static_definition" || mapping.memberKind != "reference") continue;
                    const auto assigned = last.find(mapping.sourceName);
                    Value value;
                    if (assigned == last.end() || !AssemblyScalar(*assigned->second, "string", value)) continue;
                    const auto key = kernel::NormalizeMechanismSymbol(mapping.referencePrefix + std::get<std::string>(value.data));
                    if (definitions.Find(kernel::StableStaticDefinitionTypeId(mapping.referenceType), key)) continue;
                    diagnostics.Warning("native_assembly.leaf_unavailable", "omitted leaf with missing definition: " + key,
                        parser::ConvertSyntaxSpan(assigned->second->span));
                    node.omitted = true;
                    break;
                }
            }
        }
        if (node.omitted) continue;
        Effect create;
        create.kind = EffectKind::InstantiateEntity;
        create.entityDefinition = kernel::StableEntityDefinitionId(
            kernel::StableEntityTypeId(layout.state.subjectEntityType), property("prototype"));
        create.resultContext = node.context;
        create.operand = field("assembly_counter", property("counter_component"), property("counter_field"), span);
        create.sourceSpan = span;
        appendEffect(body, std::move(create));
    }
    for (const auto& node : nodes)
    {
        if (node.omitted) continue;
        const auto span = parser::ConvertSyntaxSpan(node.source->span);
        set(body, node.context, layout.state.identityComponent, layout.state.identityField,
            constant(Value(std::string(selected->source->VirtualPath()) + ":" + node.context), span), span);
        set(body, node.context, layout.state.identityComponent, layout.kindField, constant(Value(node.kind), span), span);
        relate(body, layout.subjectRelation, "assembly_subject", node.context, span);
        if (!node.parent.empty()) relate(body, layout.parentRelation, node.context, node.parent, span);
        NativeStateMembers bound;
        auto& objects = bound.fields;
        auto& origins = bound.origins;
        std::set<std::string> assigned;
        for (const auto& item : node.source->entries)
        {
            if (IsNode(layout, item) || superseded.count(&item)) continue;
            if (!item.key && reportUnkeyed && item.value && item.value->kind == syntax::NodeKind::Scalar)
            {
                diagnostics.Warning("native_assembly.unkeyed_scalar", "ignored unnamed scalar",
                    parser::ConvertSyntaxSpan(item.span));
                continue;
            }
            if (!item.key) return reject("native_assembly.effect_field_invalid", "assembly fields require explicit names", item.span);
            const auto key = Text(*item.key);
            const auto records = layout.runtimeRecords.find(key);
            if (node.parent.empty() && records != layout.runtimeRecords.end())
            {
                const auto resolve = [&](kernel::StaticDefinitionTypeId type, const std::string& name) {
                    return definitions.Find(type, name);
                };
                if (!AppendAssemblyRecord(layout, records->second, key, item, bound, resolve, diagnostics)) return false;
                continue;
            }
            if (!assigned.insert(key).second)
                return reject("native_assembly.effect_duplicate_field", "runtime assembly field assigned more than once: " + key, item.span);
            const auto itemSpan = parser::ConvertSyntaxSpan(item.span);
            Value::Object origin{{"status", Value("applied")}, {"line", Value(std::int64_t(itemSpan.begin.line))},
                {"column", Value(std::int64_t(itemSpan.begin.column))}};
            const auto declared = std::find_if(layout.state.fields.begin(), layout.state.fields.end(),
                [&](const auto& candidate) { return candidate.sourceName == key; });
            if (declared != layout.state.fields.end())
            {
                Value value;
                if (declared->operation != "assign" || declared->member.empty() || declared->memberValue)
                    return reject("native_assembly.effect_mapping_unsupported", "runtime assembly requires explicit assigned typed members", item.span);
                if (declared->memberKind == "reference")
                {
                    if (declared->referenceKind != "static_definition" || !AssemblyScalar(item, "string", value))
                        return reject("native_assembly.effect_reference_invalid", "runtime assembly field requires a declared static reference", item.span);
                    const auto type = kernel::StableStaticDefinitionTypeId(declared->referenceType);
                    const auto* definition = definitions.Find(type, kernel::NormalizeMechanismSymbol(
                        declared->referencePrefix + std::get<std::string>(value.data)));
                    if (!definition) return reject("native_assembly.effect_reference_missing", "runtime assembly static reference is missing: " + key, item.span);
                    value = Value(kernel::MechanismReference{kernel::MechanismReferenceKind::StaticDefinition, type.value, definition->id.value});
                }
                else if (!AssemblyScalar(item, declared->memberKind, value))
                    return reject("native_assembly.effect_value_invalid", "runtime assembly field does not match its declared type: " + key, item.span);
                if (!objects[{declared->componentName, declared->targetName}].emplace(declared->member, value).second)
                    return reject("native_assembly.effect_target_duplicate", "runtime assembly fields overlap the same member", item.span);
                origins.emplace(key, Value(std::move(origin)));
                continue;
            }
            const auto relation = std::find_if(layout.state.relations.begin(), layout.state.relations.end(),
                [&](const auto& candidate) { return candidate.sourceName == key; });
            if (relation == layout.state.relations.end() && !key.empty() && item.relation == syntax::RelationOperator::Assign
                && item.value && item.value->kind == syntax::NodeKind::Block && !item.value->entries.empty())
            {
                for (const auto& nested : item.value->entries)
                {
                    const auto column = std::find_if(layout.state.fields.begin(), layout.state.fields.end(),
                        [&](const auto& candidate) { return nested.key && candidate.operation == "collect_by_key"
                            && candidate.sourceName == Text(*nested.key); });
                    if (column == layout.state.fields.end())
                        return reject("native_assembly.effect_field_undefined", "unknown keyed assembly field under " + key, nested.span);
                    Value member;
                    if (!AssemblyScalar(nested, column->memberKind, member))
                        return reject("native_assembly.effect_value_invalid", "invalid value for keyed assembly field: " + column->sourceName, nested.span);
                    auto& members = objects[{column->componentName, column->targetName}];
                    members.emplace(column->member, Value(Value::Object{}));
                    auto* values = std::get_if<Value::Object>(&members.at(column->member).data);
                    if (!values || !values->emplace(key, std::move(member)).second)
                        return reject("native_assembly.effect_target_duplicate", "conflicting keyed assembly field: " + key, nested.span);
                }
                origins.emplace(key, Value(std::move(origin)));
                continue;
            }
            if (relation == layout.state.relations.end())
                return reject("native_assembly.effect_field_undefined", "runtime assembly field has no declared binding: " + key, item.span);
            if (relation->operation != "set" || relation->caseInsensitive)
                return reject("native_assembly.effect_relation_unsupported", "runtime assembly relation requires a case-exact identity and set operation", item.span);
            std::string kind;
            const auto inspectSchema = [&](const auto& fields) {
                for (const auto& candidate : fields)
                    if (candidate.name == relation->identityField)
                    {
                        const std::string next = candidate.kind == kernel::MechanismValueKind::Integer ? "integer"
                            : candidate.kind == kernel::MechanismValueKind::String ? "string" : "";
                        if (next.empty() || (!kind.empty() && next != kind)) return false;
                        kind = next;
                    }
                return true;
            };
            if (context.catalog)
            {
                const auto* schema = context.catalog->FindComponentLayout(kernel::StableComponentTypeId(relation->identityComponent));
                if (!schema || !inspectSchema(schema->fields))
                    return reject("native_assembly.effect_identity_invalid", "runtime assembly identity Schema is missing or unsupported", item.span);
            }
            else for (const auto& schema : context.schemas->All())
            {
                if (schema.canonicalName == relation->identityComponent && !inspectSchema(schema.fields))
                    return reject("native_assembly.effect_identity_invalid", "runtime assembly identity Schema is unsupported or ambiguous", item.span);
            }
            Value identity;
            if (!AssemblyScalar(item, kind, identity))
                return reject("native_assembly.effect_identity_invalid", "runtime assembly relation identity does not match its Schema", item.span);
            const auto identityText = kind == "integer" ? std::to_string(std::get<std::int64_t>(identity.data))
                : std::get<std::string>(identity.data);
            auto& group = relation->reportMissingTarget ? reported : required;
            const auto inserted = group.indices.emplace(std::make_tuple(relation->entityType, relation->identityComponent,
                relation->identityField, kind, identityText), group.scopes.size());
            const auto targetName = (relation->reportMissingTarget ? "assembly_report_" : "assembly_reference_")
                + std::to_string(inserted.first->second);
            if (inserted.second)
            {
                Block target;
                target.sourceSpan = itemSpan;
                target.scope.root = Root::EntityType;
                target.scope.queryKind = kernel::AlgorithmQueryKind::EntityType;
                target.scope.queryType = kernel::StableEntityTypeId(relation->entityType).value;
                target.scope.name = targetName;
                target.scope.sourceSpan = itemSpan;
                target.minimumMatches = relation->reportMissingTarget ? 0 : 1;
                target.maximumMatches = 1;
                kernel::AlgorithmSemanticScopeFilter filter;
                filter.left = field("", relation->identityComponent, relation->identityField, itemSpan);
                filter.right = constant(identity, itemSpan);
                filter.sourceSpan = itemSpan;
                target.scope.filters.push_back(std::move(filter));
                group.scopes.push_back(std::move(target));
            }
            const bool incoming = relation->direction == "incoming";
            auto& destination = relation->reportMissingTarget ? group.scopes[inserted.first->second] : body;
            relate(destination, relation->relationName, incoming ? targetName : node.context,
                incoming ? node.context : targetName, itemSpan);
            if (relation->reportMissingTarget)
            {
                origin.emplace("identity", Value(identityText));
                set(destination, node.context, layout.state.provenanceComponent, layout.state.provenanceField,
                    resolvedOrigin(node.context, key, origin, itemSpan), itemSpan);
                origin.at("status") = Value("unresolved");
            }
            origins.emplace(key, Value(std::move(origin)));
        }
        for (auto& object : objects)
            set(body, node.context, object.first.first, object.first.second, constant(Value(std::move(object.second)), span), span);
        if (!layout.state.provenanceComponent.empty())
        {
            Value provenance(Value::Object{});
            auto& metadata = std::get<Value::Object>(provenance.data);
            metadata.emplace("path", Value(std::string(selected->source->VirtualPath())));
            metadata.emplace("source_id", Value(std::int64_t(selected->source->Id())));
            metadata.emplace("digest", Value(selected->source->Identity().contentDigest));
            metadata.emplace("record_line", Value(std::int64_t(span.begin.line)));
            metadata.emplace("fields", Value(std::move(origins)));
            set(body, node.context, layout.state.provenanceComponent, layout.state.provenanceField, constant(std::move(provenance), span), span);
        }
    }
    for (auto& target : reported.scopes) appendBlock(body, std::move(target));
    for (auto iterator = required.scopes.rbegin(); iterator != required.scopes.rend(); ++iterator)
    {
        appendBlock(*iterator, std::move(body));
        body = std::move(*iterator);
    }
    appendBlock(result, std::move(body));
    output = std::move(result);
    return true;
}

bool DeclareNativeAssemblies(
    const std::vector<NativeAssemblySource>& sources,
    const std::vector<NativeAssemblyDeclaration>& declarations,
    const kernel::ComponentSchemaRegistry& schemas,
    kernel::EntityDefinitionRegistry& entities,
    std::vector<NativeAssemblySelection>& output,
    parser::DiagnosticBag& diagnostics
)
{
    output.clear();
    using Group = std::pair<std::string, std::string>;
    std::set<Group> groups;
    for (const auto& declaration : declarations)
    {
        const auto& layout = declaration.layout;
        const auto stateLayout = std::make_shared<const parser::NativeStateLayout>(layout.state);
        if (!groups.emplace(declaration.sourceLayer, declaration.bindingName).second)
        {
            diagnostics.Error("native_assembly.duplicate_layout", "assembly binding is declared twice", layout.declarationSpan);
            return false;
        }
        std::map<std::string, std::shared_ptr<const parser::NativeSourceDocument>> files;
        for (const auto& source : sources)
            if (source.document && source.sourceLayer == declaration.sourceLayer && source.document->bindingName == declaration.bindingName
                && !files.emplace(parser::FileCatalog::NormalizeVirtualPath(source.document->source->VirtualPath()), source.document).second)
            {
                diagnostics.Error("native_assembly.duplicate_file", "assembly file identity is ambiguous", layout.declarationSpan);
                return false;
            }
        for (const auto& source : sources)
        {
            if (!source.document || source.sourceLayer != declaration.sourceLayer
                || source.document->bindingName != layout.selectorBinding || !source.document->state) continue;
            NativeAssemblySelection selection{source.document, layout, {}};
            for (const auto& item : source.document->state->entries)
            {
                if (!item.entry || !item.entry->key || Text(*item.entry->key) != layout.selectorField) continue;
                std::string file;
                if (!FileIdentity(layout, *item.entry, file, diagnostics)) return false;
                if (selection.candidates.count(file)) continue;
                const auto found = files.find(file);
                if (found == files.end()) continue;
                NativeAssemblyCandidate candidate{found->second, {}};
                if (candidate.document->structured)
                {
                    const auto subject = SelectorIdentity(source.document->state->subjectKey,
                        source.document->state->layout && source.document->state->layout->identityCaseInsensitive);
                    const auto prefix = layout.namePrefix + EncodeIdentity(subject) + "." + EncodeIdentity(file);
                    const auto append = [&](const auto& recurse, const syntax::Node& node, const std::string& ordinal,
                        const std::string& kind, kernel::EntityDefinitionId parent, std::size_t depth) -> bool
                    {
                        const auto span = parser::ConvertSyntaxSpan(node.span);
                        if (depth > 128)
                        {
                            diagnostics.Error("native_assembly.depth_limit", "assembly hierarchy exceeds 128 levels", span);
                            return false;
                        }
                        kernel::EntityDefinition entity;
                        entity.type = kernel::StableEntityTypeId(layout.state.subjectEntityType);
                        entity.canonicalName = prefix + "." + ordinal;
                        entity.id = kernel::StableEntityDefinitionId(entity.type, entity.canonicalName);
                        entity.instantiateInitially = false;
                        entity.source = {source.sourceLayer, std::string(candidate.document->source->VirtualPath()), span.begin.line, span.begin.column};
                        for (const auto& declared : layout.components)
                        {
                            kernel::EntityComponentDefinition component;
                            component.type = kernel::StableComponentTypeId(declared.first);
                            component.schemaVersion = declared.second;
                            if (declared.first == layout.state.identityComponent)
                            {
                                component.fields.emplace(layout.state.identityField, kernel::MechanismValue(entity.canonicalName));
                                component.fields.emplace(layout.kindField, kernel::MechanismValue(kind));
                            }
                            entity.components.push_back(std::move(component));
                        }
                        const auto identity = entity.canonicalName;
                        const auto definition = entity.id;
                        if (entities.Declare(std::move(entity), schemas) != kernel::EntityDefinitionDeclareResult::Added)
                        {
                            diagnostics.Error("native_assembly.entity_rejected", "assembly instance identity or Component declaration is invalid or duplicated", span);
                            return false;
                        }
                        parser::NativeStateTimeline timeline{identity, stateLayout, {}};
                        for (const auto& entry : node.entries)
                            if (!IsNode(layout, entry)) timeline.entries.push_back({&entry, std::nullopt});
                        candidate.nodes.push_back({definition, parent, &node, std::move(timeline)});
                        std::size_t child = 0;
                        for (const auto& entry : node.entries)
                        {
                            if (!IsNode(layout, entry)) continue;
                            if (!entry.relation || *entry.relation != syntax::RelationOperator::Assign
                                || !entry.value || entry.value->kind != syntax::NodeKind::Block)
                            {
                                diagnostics.Error("native_assembly.invalid_node", "declared hierarchy node must be an assigned block", parser::ConvertSyntaxSpan(entry.span));
                                return false;
                            }
                            if (!recurse(recurse, *entry.value, ordinal + "." + std::to_string(child++),
                                    Text(*entry.key), definition, depth + 1)) return false;
                        }
                        return true;
                    };
                    if (!append(append, candidate.document->syntax.root, "0", layout.rootKind, {}, 0)) return false;
                }
                selection.candidates.emplace(file, std::move(candidate));
            }
            output.push_back(std::move(selection));
        }
    }
    return true;
}

bool AppendNativeAssemblyWrites(
    const std::vector<NativeAssemblySelection>& selections,
    const kernel::FrozenRuntimeCatalog& catalog,
    parser::NativeStateDate asOf,
    std::vector<BoundNativeStateWrite>& output,
    parser::DiagnosticBag& diagnostics,
    const NativeStateCatalogIndex* index
)
{
    auto staged = output;
    std::vector<BoundNativeStateWrite> creates;
    std::vector<BoundNativeStateWrite> relations;
    std::vector<NativeStateInput> inputs;
    std::deque<NativeStateMembers> selectedRecords;
    std::set<std::pair<kernel::EntityDefinitionId, std::string>> subjects;
    bool success = true;
    std::size_t selectedCount = 0;
    std::size_t missingCount = 0;
    std::size_t invalidCount = 0;
    std::size_t omittedLeaves = 0;
    std::map<kernel::RelationTypeId, std::set<kernel::EntityId>> eligible;
    for (const auto& selection : selections)
    {
        if (selection.layout.selectorRequiresOutgoing.empty()) continue;
        const auto key = kernel::StableRelationTypeId(selection.layout.selectorRequiresOutgoing);
        const auto* relation = catalog.FindRelationLayout(key);
        if (!relation || !selection.selector || !selection.selector->state || !selection.selector->state->layout
            || (relation->sourceType && *relation->sourceType != kernel::StableEntityTypeId(
                selection.selector->state->layout->subjectEntityType)))
        {
            diagnostics.Error("native_assembly.invalid_selector_relation",
                "selector_requires_outgoing must identify an outgoing relation of the selector subject");
            return false;
        }
        eligible.try_emplace(key);
    }
    if (!eligible.empty())
    {
        std::set<kernel::RelationId> removed;
        for (auto write = output.rbegin(); write != output.rend(); ++write)
        {
            if (const auto* removal = std::get_if<kernel::RelationRemoveCommand>(&write->command.payload))
                removed.insert(removal->relation);
            else if (const auto* addition = std::get_if<kernel::RelationAddCommand>(&write->command.payload))
            {
                const auto group = eligible.find(addition->type);
                if (group != eligible.end() && !removed.count(kernel::StableRelationId(
                    addition->type, addition->source, addition->target)))
                    group->second.insert(addition->source);
            }
        }
        for (const auto& edge : catalog.RelationDefinitions())
        {
            const auto group = eligible.find(edge.type);
            if (group == eligible.end()) continue;
            const auto source = kernel::StableEntityId(edge.source);
            if (!removed.count(kernel::StableRelationId(edge.type, source, kernel::StableEntityId(edge.target))))
                group->second.insert(source);
        }
    }
    for (const auto& selection : selections)
    {
        if (!selection.selector || !selection.selector->state) return false;
        const auto entries = parser::SelectNativeStateEntries(*selection.selector->state, asOf);
        if (!entries) return false;
        const syntax::Entry* selected = nullptr;
        const auto choose = [&](const auto& items)
        {
            for (const auto* item : items)
                if (item->entry && item->entry->key && Text(*item->entry->key) == selection.layout.selectorField) selected = item->entry;
        };
        choose(entries->undated);
        choose(entries->dated);
        if (!selected) continue;
        ++selectedCount;
        const auto span = parser::ConvertSyntaxSpan(selected->span);
        std::string file;
        if (!FileIdentity(selection.layout, *selected, file, diagnostics)) return false;
        const auto found = selection.candidates.find(file);
        BoundNativeStateSubject subject;
        if (!BindNativeStateSubject(*selection.selector, catalog, subject, diagnostics, index)) return false;
        if (!subjects.emplace(subject.entityDefinition, selection.layout.selectorField).second)
        {
            diagnostics.Error("native_assembly.selector_conflict", "multiple histories select the same subject assembly", span);
            return false;
        }
        const auto inputStart = inputs.size();
        const auto recordStatus = [&](const std::string& status, const std::string& reason) -> bool
        {
            const auto& selectorLayout = *selection.selector->state->layout;
            if (selectorLayout.provenanceComponent.empty() && !selection.layout.reportUnavailableSource) return true;
            const auto component = kernel::StableComponentTypeId(selectorLayout.provenanceComponent);
            const auto* componentLayout = catalog.FindComponentLayout(component);
            if (componentLayout)
            {
                const auto slot = componentLayout->fieldSlotsByName.find(selectorLayout.provenanceField);
                if (slot != componentLayout->fieldSlotsByName.end())
                    for (auto& write : staged)
                    {
                        auto* command = std::get_if<kernel::ComponentSetFieldCommand>(&write.command.payload);
                        if (!command || command->owner != kernel::StableEntityId(subject.entityDefinition)
                            || command->component != component || command->field != slot->second) continue;
                        using Value = kernel::MechanismValue;
                        auto provenance = command->value.Take();
                        auto* metadata = std::get_if<Value::Object>(&provenance.data);
                        if (!metadata) break;
                        auto* fields = metadata->Mutable("fields");
                        auto* origins = fields == nullptr ? nullptr : std::get_if<Value::Object>(&fields->data);
                        if (!origins) break;
                        auto* origin = origins->Mutable(selection.layout.selectorField);
                        auto* record = origin == nullptr ? nullptr : std::get_if<Value::Object>(&origin->data);
                        if (!record) break;
                        (*record)["status"] = Value(status);
                        (*record)["identity"] = Value(file);
                        (*record)["assembly_status"] = Value(reason);
                        if (status == "assembled")
                        {
                            const auto planned = inputs.size() - inputStart;
                            const auto declared = found->second.nodes.size();
                            (*record)["node_count"] = Value(static_cast<std::int64_t>(planned));
                            (*record)["source_node_count"] = Value(static_cast<std::int64_t>(declared));
                            (*record)["omitted_leaves"] = Value(static_cast<std::int64_t>(declared - planned));
                            (*record)["root"] = Value(kernel::MechanismReference{
                                kernel::MechanismReferenceKind::Entity,
                                kernel::StableEntityTypeId(selection.layout.state.subjectEntityType).value,
                                kernel::StableEntityId(found->second.nodes.front().definition).value});
                        }
                        command->value = std::move(provenance);
                        return true;
                    }
            }
            diagnostics.Error("native_assembly.provenance_missing", "assembly reporting requires explicit selector provenance in the same initialization transaction", span);
            return false;
        };
        if (!selection.layout.selectorRequiresOutgoing.empty())
        {
            const auto relation = kernel::StableRelationTypeId(selection.layout.selectorRequiresOutgoing);
            const auto& timeline = *selection.selector->state;
            const bool insensitive = timeline.layout->identityCaseInsensitive;
            const bool exempt = !selection.layout.selectorExemptIdentity.empty()
                && SelectorIdentity(timeline.subjectKey, insensitive) == SelectorIdentity(selection.layout.selectorExemptIdentity, insensitive);
            if (!exempt && !eligible.at(relation).count(kernel::StableEntityId(subject.entityDefinition)))
            {
                if (!recordStatus("skipped", "ineligible_subject")) return false;
                continue;
            }
        }
        if (found == selection.candidates.end() || !found->second.document->structured || found->second.nodes.empty())
        {
            const bool missing = found == selection.candidates.end();
            if (missing) ++missingCount;
            else ++invalidCount;
            const auto message = std::string(missing ? "selected assembly file is missing: " : "selected assembly file is structurally invalid: ") + file;
            if (selection.layout.reportUnavailableSource)
            {
                if (!recordStatus("unresolved", missing ? "missing_source" : "invalid_source")) return false;
                diagnostics.Warning("native_assembly.source_unavailable", message, span);
            }
            else
            {
                diagnostics.Error("native_assembly.source_unavailable", message, span);
                success = false;
            }
            continue;
        }
        const auto subjectType = catalog.FindEntityDefinition(subject.entityDefinition)->type;
        const auto nodeType = kernel::StableEntityTypeId(selection.layout.state.subjectEntityType);
        const auto parentType = kernel::StableRelationTypeId(selection.layout.parentRelation);
        const auto ownerType = kernel::StableRelationTypeId(selection.layout.subjectRelation);
        const auto matches = [&](kernel::RelationTypeId type, kernel::EntityTypeId source, kernel::EntityTypeId target)
        {
            const auto* relation = catalog.FindRelationLayout(type);
            return relation && (!relation->sourceType || *relation->sourceType == source)
                && (!relation->targetType || *relation->targetType == target);
        };
        if (!matches(parentType, nodeType, nodeType) || !matches(ownerType, subjectType, nodeType))
        {
            diagnostics.Error("native_assembly.relation_type_mismatch", "assembly parent or subject relation has no matching selected Schema", span);
            return false;
        }
        const auto identityComponent = selection.layout.components.find(selection.layout.state.identityComponent);
        const auto identityType = kernel::StableComponentTypeId(selection.layout.state.identityComponent);
        const auto kindSlot = identityComponent == selection.layout.components.end() || selection.layout.leafReferences.empty()
            ? std::nullopt : catalog.ResolveComponentFieldSlot(identityType, identityComponent->second, selection.layout.kindField);
        for (const auto& node : found->second.nodes)
        {
            const auto* definition = catalog.FindEntityDefinition(node.definition);
            const auto nodeSpan = parser::ConvertSyntaxSpan(node.source->span);
            if (!definition || definition->instantiateInitially || definition->type != nodeType)
            {
                diagnostics.Error("native_assembly.definition_missing", "assembly requires selected deferred Entity Definitions", nodeSpan);
                return false;
            }
            if (node.parent && !selection.layout.leafReferences.empty())
            {
                const auto data = std::find_if(definition->components.begin(), definition->components.end(),
                    [&](const auto& item) { return item.type == identityType; });
                const auto* kind = data != definition->components.end() && kindSlot && kindSlot->value < data->initialValues.size()
                    ? std::get_if<std::string>(&data->initialValues[kindSlot->value].data) : nullptr;
                if (!kind)
                {
                    diagnostics.Error("native_assembly.kind_missing", "missing hierarchy kind for leaf validation", nodeSpan);
                    return false;
                }
                if (OmitUnavailableLeaf(selection.layout, *kind, *node.source, [&](auto type, const std::string& key) {
                    const auto* selected = catalog.FindStaticDefinition(kernel::StableStaticDefinitionId(type, key));
                    return selected && selected->type == type;
                }, diagnostics))
                {
                    ++omittedLeaves;
                    continue;
                }
            }
            creates.push_back({kernel::WorldCommand::CreateEntity(node.definition), nodeSpan});
            const auto entity = kernel::StableEntityId(node.definition);
            relations.push_back({kernel::WorldCommand::AddRelation(ownerType, kernel::StableEntityId(subject.entityDefinition), entity), span});
            if (node.parent)
                relations.push_back({kernel::WorldCommand::AddRelation(parentType, entity, kernel::StableEntityId(node.parent)), nodeSpan});
            const NativeStateMembers* members = nullptr;
            if (!node.parent && !selection.layout.runtimeRecords.empty())
            {
                const auto resolve = [&](kernel::StaticDefinitionTypeId type, const std::string& name) {
                    return catalog.FindStaticDefinition(kernel::StableStaticDefinitionId(type, name));
                };
                for (const auto& entry : node.source->entries)
                {
                    if (!entry.key) continue;
                    const auto record = selection.layout.runtimeRecords.find(Text(*entry.key));
                    if (record == selection.layout.runtimeRecords.end()) continue;
                    if (!members)
                    {
                        selectedRecords.emplace_back();
                        members = &selectedRecords.back();
                    }
                    if (!AppendAssemblyRecord(selection.layout, record->second, record->first, entry,
                            selectedRecords.back(), resolve, diagnostics)) return false;
                }
            }
            inputs.push_back({found->second.document.get(), &node.timeline, members});
        }
        if (!recordStatus("assembled", "complete_source")) return false;
    }
    if (selectedCount)
        diagnostics.Note("native_assembly.selection_summary", "selected=" + std::to_string(selectedCount)
            + " missing=" + std::to_string(missingCount) + " invalid=" + std::to_string(invalidCount)
            + " planned_nodes=" + std::to_string(inputs.size()) + " omitted_leaves=" + std::to_string(omittedLeaves));
    std::vector<BoundNativeStateWrite> writes;
    if (!BindNativeStateInputs(inputs, catalog, asOf, writes, diagnostics, index) || !success) return false;
    for (auto& write : staged) creates.push_back(std::move(write));
    for (auto& write : writes) creates.push_back(std::move(write));
    for (auto& relation : relations) creates.push_back(std::move(relation));
    output = std::move(creates);
    return true;
}

}
