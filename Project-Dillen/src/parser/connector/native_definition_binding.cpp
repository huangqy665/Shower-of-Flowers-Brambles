#include "native_definition_binding.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <regex>
#include <optional>
#include <set>
#include <string_view>
#include <vector>

#include "file_catalog.hpp"
#include "source_identity.hpp"

namespace dillen::authoring {
namespace {

using Properties = std::map<std::string, std::string>;

std::string Property(const Properties& properties, const std::string& key)
{
    const auto found = properties.find(key);
    return found == properties.end() ? std::string{} : found->second;
}

std::string Text(const syntax::Token& token)
{
    return token.kind == syntax::TokenKind::QuotedString
        ? syntax::DecodeQuotedString(token.text) : std::string(token.text);
}

std::vector<std::string> Split(std::string_view text, char separator)
{
    std::vector<std::string> output;
    while (!text.empty())
    {
        const auto end = text.find(separator);
        output.emplace_back(text.substr(0, end));
        if (end == std::string_view::npos) break;
        text.remove_prefix(end + 1);
    }
    return output;
}

bool Assigned(const syntax::Entry& entry)
{
    return entry.key && entry.relation
        && *entry.relation == syntax::RelationOperator::Assign && entry.value;
}

bool MatchesParent(const syntax::Node& node, const std::vector<std::string>& path, std::string_view parent)
{
    const auto* current = &node;
    for (const auto& segment : path)
    {
        const auto child = std::find_if(current->entries.begin(), current->entries.end(), [&](const auto& entry) {
            return Assigned(entry) && Text(*entry.key) == segment;
        });
        if (child == current->entries.end()) return false;
        current = child->value.get();
    }
    return current->kind == syntax::NodeKind::Scalar && Text(current->scalar) == parent;
}

struct ValueReadOptions
{
    bool lowerObjectKeys = false;
    bool collectNestedLists = false;
};

ValueReadOptions ReadOptions(const Properties& properties)
{
    return {Property(properties, "key_case") == "lower_ascii",
        Property(properties, "nested_repeat") == "collect"};
}

bool ReadValue(
    const syntax::Node& node,
    const kernel::StaticDefinitionValueSchema& schema,
    const std::string& referencePrefix,
    const std::string& duplicatePolicy,
    kernel::MechanismValue& output,
    parser::DiagnosticBag& diagnostics,
    const ValueReadOptions& options = {},
    std::size_t depth = 0
)
{
    using Kind = kernel::MechanismValueKind;
    using Value = kernel::MechanismValue;
    struct Frame
    {
        const syntax::Node* node;
        const kernel::StaticDefinitionValueSchema* schema;
        std::size_t depth;
        bool entered = false;
        bool waiting = false;
        std::size_t next = 0;
        std::string key;
        bool collect = false;
        Value::List list;
        Value::Object object;
    };
    const auto reject = [&](const syntax::Node& at, std::string message)
    {
        diagnostics.Error("native_definition.value_invalid", std::move(message),
            parser::ConvertSyntaxSpan(at.span));
        return false;
    };
    std::vector<Frame> pending{{&node, &schema, depth}};
    std::optional<Value> completed;
    while (true)
    {
        if (completed)
        {
            if (pending.empty())
            {
                output = std::move(*completed);
                return true;
            }
            Frame& frame = pending.back();
            if (!frame.waiting) return false;
            if (frame.schema->kind == Kind::List)
            {
                frame.list.push_back(std::move(*completed));
            }
            else if (frame.collect)
            {
                frame.object.try_emplace(frame.key, Value(Value::List{}));
                std::get<Value::List>(frame.object.at(frame.key).data)
                    .push_back(std::move(*completed));
            }
            else
            {
                if (duplicatePolicy == "reject" && frame.object.find(frame.key) != frame.object.end())
                    return reject(*frame.node, "duplicate static Object field: " + frame.key);
                if (duplicatePolicy == "first")
                    frame.object.try_emplace(frame.key, std::move(*completed));
                else
                    frame.object.insert_or_assign(frame.key, std::move(*completed));
            }
            ++frame.next;
            frame.waiting = false;
            completed.reset();
            continue;
        }
        Frame& frame = pending.back();
        const auto& spec = *frame.schema;
        const auto& current = *frame.node;
        if (!frame.entered)
        {
            if (frame.depth > 64)
                return reject(current, "static value nesting exceeds 64 levels");
            if (current.kind == syntax::NodeKind::Scalar)
            {
                const std::string text = Text(current.scalar);
                std::string_view number = text;
                if (!number.empty() && number.front() == '+') number.remove_prefix(1);
                Value converted;
                switch (spec.kind)
                {
                case Kind::String:
                    converted = Value(text);
                    break;
                case Kind::Boolean:
                    if (text != "yes" && text != "no" && text != "true" && text != "false")
                        return reject(current, "expected a Boolean static value");
                    converted = Value(text == "yes" || text == "true");
                    break;
                case Kind::Integer:
                {
                    std::int64_t stored = 0;
                    const auto parsed = std::from_chars(number.data(),
                        number.data() + number.size(), stored);
                    if (parsed.ec != std::errc{}
                        || parsed.ptr != number.data() + number.size()
                        || (text.size() > 1 && text.front() == '+' && text[1] == '-'))
                        return reject(current, "expected an Integer static value");
                    converted = Value(stored);
                    break;
                }
                case Kind::Decimal:
                {
                    double stored = 0;
                    const auto parsed = std::from_chars(number.data(),
                        number.data() + number.size(), stored);
                    if (parsed.ec != std::errc{}
                        || parsed.ptr != number.data() + number.size()
                        || !std::isfinite(stored)
                        || (text.size() > 1 && text.front() == '+' && text[1] == '-'))
                        return reject(current, "expected a finite Decimal static value");
                    converted = Value(stored);
                    break;
                }
                case Kind::Reference:
                {
                    const auto name = kernel::NormalizeMechanismSymbol(
                        referencePrefix + text);
                    if (!spec.referenceType || !kernel::IsValidMechanismSymbol(name))
                        return reject(current,
                            "expected a declared static reference type and valid identity");
                    converted = Value(kernel::MakeStaticDefinitionReference(
                        *spec.referenceType,
                        kernel::StableStaticDefinitionId(*spec.referenceType, name)));
                    break;
                }
                case Kind::Null:
                    if (text != "null") return reject(current, "expected null");
                    converted = {};
                    break;
                default:
                    return reject(current, "expected a structured static value");
                }
                if (!kernel::ValidateAndCompleteStaticDefinitionValue(spec, converted))
                    return reject(current, "static value violates its Schema");
                pending.pop_back();
                completed.emplace(std::move(converted));
                continue;
            }
            if (spec.kind != Kind::Object
                && !(spec.kind == Kind::List && spec.listElement))
                return reject(current, "static block does not match its declared type");
            frame.entered = true;
        }
        if (frame.next == current.entries.size())
        {
            Value converted = spec.kind == Kind::Object
                ? Value(std::move(frame.object)) : Value(std::move(frame.list));
            if (!kernel::ValidateAndCompleteStaticDefinitionValue(spec, converted))
                return reject(current, "static value violates its Schema");
            pending.pop_back();
            completed.emplace(std::move(converted));
            continue;
        }
        const auto& entry = current.entries[frame.next];
        const kernel::StaticDefinitionValueSchema* childSpec = nullptr;
        if (spec.kind == Kind::Object)
        {
            if (!Assigned(entry))
                return reject(current, "static Object expects named assignments");
            std::string key = Text(*entry.key);
            if (options.lowerObjectKeys)
                for (char& character : key)
                    if (character >= 'A' && character <= 'Z')
                        character = static_cast<char>(character - 'A' + 'a');
            const auto field = std::find_if(spec.objectFields.begin(),
                spec.objectFields.end(), [&key](const auto& candidate)
                { return candidate.name == key; });
            if (field == spec.objectFields.end())
            {
                diagnostics.Error("native_definition.field_unknown",
                    "unknown static Object field: " + key,
                    parser::ConvertSyntaxSpan(entry.span));
                return false;
            }
            frame.collect = options.collectNestedLists
                && field->value.kind == Kind::List;
            if (frame.collect)
            {
                if (!field->value.listElement)
                    return reject(current,
                        "collected static field requires a List element Schema");
                childSpec = field->value.listElement.get();
            }
            else
            {
                childSpec = &field->value;
            }
            frame.key = std::move(key);
        }
        else
        {
            if (entry.key || entry.relation || !entry.value)
                return reject(current, "static List expects bare values");
            childSpec = spec.listElement.get();
        }
        frame.waiting = true;
        pending.push_back({entry.value.get(), childSpec, frame.depth + 1});
    }
}

struct Container
{
    const syntax::Node* node = nullptr;
    std::string key;
};

bool ReadEntries(
    const syntax::Node& node,
    const kernel::StaticDefinitionValueSchema& schema,
    const Properties& properties,
    const std::string& duplicatePolicy,
    kernel::MechanismValue& output,
    parser::DiagnosticBag& diagnostics
)
{
    const auto reject = [&](std::string message)
    {
        diagnostics.Error("native_definition.value_invalid", std::move(message),
            parser::ConvertSyntaxSpan(node.span));
        return false;
    };
    if (node.kind != syntax::NodeKind::Block) return reject("keyed entries require a block");
    const std::string keyName = Property(properties, "entry_key_field");
    const std::string valueName = Property(properties, "entry_value_field");
    const auto& element = *schema.listElement;
    const auto valueField = std::find_if(element.objectFields.begin(), element.objectFields.end(),
        [&valueName](const auto& field) { return field.name == valueName; });
    kernel::MechanismValue::List entries;
    for (const auto& entry : node.entries)
    {
        if (!Assigned(entry)) return reject("keyed entries require named assignments");
        kernel::MechanismValue value;
        if (!ReadValue(*entry.value, valueField->value, Property(properties, "reference_prefix"),
                duplicatePolicy, value, diagnostics, ReadOptions(properties))) return false;
        kernel::MechanismValue record(kernel::MechanismValue::Object{
            {keyName, kernel::MechanismValue(Text(*entry.key))}, {valueName, std::move(value)}});
        if (!kernel::ValidateAndCompleteStaticDefinitionValue(element, record))
            return reject("keyed entry violates its element Schema");
        entries.push_back(std::move(record));
    }
    output = kernel::MechanismValue(std::move(entries));
    return kernel::ValidateAndCompleteStaticDefinitionValue(schema, output)
        || reject("keyed entries violate their List Schema");
}

}

bool BindNativeDefinitions(
    const parser::NativeSourceDocument& document,
    const kernel::StaticDefinitionSchemaRegistry& schemas,
    std::vector<BoundNativeDefinition>& output,
    parser::DiagnosticBag& diagnostics,
    const std::map<std::string, const parser::NativeSourceDocument*>* documents
)
{
    output.clear();
    if (document.definitionLayouts.empty()) return true;
    const auto reject = [&](std::string code, std::string message, parser::SourceSpan span)
    {
        diagnostics.Error("native_definition." + code, std::move(message), span);
        return false;
    };
    if (!document.structured || !schemas.IsFrozen())
    {
        if (!document.structured && schemas.IsFrozen() && document.reportUnavailableStructure)
        {
            diagnostics.Warning("native_definition.structure_unavailable", "incomplete source is retained but contributes no static Definitions", parser::ConvertSyntaxSpan(document.syntax.root.span));
            return true;
        }
        return reject("structure_unavailable", "static binding requires complete syntax and frozen Schemas",
            parser::ConvertSyntaxSpan(document.syntax.root.span));
    }
    std::vector<BoundNativeDefinition> bound;
    for (const auto& layout : document.definitionLayouts)
    {
        for (const auto& property : layout.properties)
            if (property.first != "type" && property.first != "schema_version"
                && property.first != "item_path" && property.first != "item_keys" && property.first != "item_excluded_keys"
                && property.first != "name_prefix" && property.first != "duplicate_fields"
                && property.first != "excluded_fields" && property.first != "identity_encoding"
                && property.first != "identity_fields"
                && property.first != "duplicate_definitions"
                && property.first != "file_order_source"
                && property.first != "document_from" && property.first != "document_excluded_fields")
                return reject("layout_invalid", "unknown static layout property: " + property.first,
                    layout.declarationSpan);
        const std::string typeName = Property(layout.properties, "type");
        const std::string versionText = Property(layout.properties, "schema_version");
        std::uint32_t version = 0;
        const auto parsedVersion = std::from_chars(
            versionText.data(), versionText.data() + versionText.size(), version);
        const std::string prefix = Property(layout.properties, "name_prefix");
        const std::string identityEncoding = Property(layout.properties, "identity_encoding");
        const auto identityFields = Split(Property(layout.properties, "identity_fields"), ',');
        if (layout.properties.count("identity_fields")
            && (identityFields.empty() || identityEncoding != "escaped"
                || std::set<std::string>(identityFields.begin(), identityFields.end()).size() != identityFields.size()
                || std::any_of(identityFields.begin(), identityFields.end(), [](const auto& name) { return name.empty(); })
                || Property(layout.properties, "identity_fields").back() == ','))
            return reject("layout_invalid", "composite identities require unique fields and escaped encoding", layout.declarationSpan);
        const std::string path = Property(layout.properties, "item_path");
        const std::string duplicates = Property(layout.properties, "duplicate_fields");
        const std::string duplicateDefinitions = Property(layout.properties, "duplicate_definitions");
        const std::string orderSource = Property(layout.properties, "file_order_source");
        const std::string documentFrom = Property(layout.properties, "document_from");
        if (typeName.empty() || prefix.empty() || path.empty() || version == 0
            || !ValidSourceIdentityEncoding(identityEncoding)
            || parsedVersion.ec != std::errc{}
            || parsedVersion.ptr != versionText.data() + versionText.size()
            || (duplicates != "reject" && duplicates != "first" && duplicates != "last")
            || (!duplicateDefinitions.empty() && duplicateDefinitions != "reject" && duplicateDefinitions != "last")
            || (duplicateDefinitions == "last") != !orderSource.empty()
            || (!documentFrom.empty() && documentFrom != "value")
            || (documentFrom.empty() && !Property(layout.properties, "document_excluded_fields").empty()))
            return reject("layout_invalid", "static layout requires type, schema_version, name_prefix, item_path and duplicate_fields",
                layout.declarationSpan);
        const auto type = kernel::StableStaticDefinitionTypeId(typeName);
        const auto* schema = schemas.Find(type, version);
        if (!schema) return reject("schema_missing", "static Schema is not loaded: " + typeName,
            layout.declarationSpan);
        std::map<std::string, const Properties*> mappings;
        std::map<std::string, std::regex> itemPatterns;
        std::map<std::string, std::set<std::string>> sourceFields;
        std::string seriesOrdinalField;
        for (const auto& field : layout.fields)
        {
            for (const auto& property : field)
                if (property.first != "target" && property.first != "source"
                    && property.first != "source_field" && property.first != "reference_prefix"
                    && property.first != "repeat" && property.first != "entry_key_field"
                    && property.first != "entry_value_field" && property.first != "value"
                    && property.first != "item_pattern" && property.first != "format" && property.first != "empty"
                    && property.first != "key_case" && property.first != "nested_repeat"
                    && property.first != "match_parent_path")
                    return reject("layout_invalid", "unknown static field property: " + property.first,
                        layout.declarationSpan);
            const std::string target = Property(field, "target");
            const std::string source = Property(field, "source");
            const std::string repeat = Property(field, "repeat");
            const std::string entryKey = Property(field, "entry_key_field");
            const std::string entryValue = Property(field, "entry_value_field");
            const std::string format = Property(field, "format");
            const std::string empty = Property(field, "empty");
            const std::string keyCase = Property(field, "key_case");
            const std::string nestedRepeat = Property(field, "nested_repeat");
            const auto declared = std::find_if(schema->fields.begin(), schema->fields.end(),
                [&target](const auto& candidate) { return candidate.name == target; });
            if (declared == schema->fields.end() || !mappings.emplace(target, &field).second
                || (source == "series_ordinal" && (!seriesOrdinalField.empty() || !orderSource.empty()
                    || declared->value.kind != kernel::MechanismValueKind::Integer))
                || (source != "key" && source != "parent_key" && source != "ordinal" && source != "series_ordinal"
                    && source != "value" && source != "field" && source != "document_field" && source != "constant"
                    && source != "items" && source != "keys")
                || (field.count("match_parent_path") && (source != "keys" || Property(field, "match_parent_path").empty()))
                || (source == "constant") != field.count("value")
                || (field.count("key_case") && keyCase != "preserve" && keyCase != "lower_ascii")
                || (field.count("nested_repeat") && nestedRepeat != "collect")
                || ((field.count("key_case") || field.count("nested_repeat"))
                    && declared->value.kind != kernel::MechanismValueKind::Object
                    && declared->value.kind != kernel::MechanismValueKind::List)
                || (field.count("empty") && (empty != "omit" || declared->required
                    || (source != "field" && source != "document_field") || !repeat.empty()))
                || (source == "field" || source == "document_field" || source == "keys") != !Property(field, "source_field").empty()
                || (source == "document_field" && documentFrom.empty())
                || (source == "items" || source == "keys") != field.count("item_pattern")
                || ((source == "items" || source == "keys") && (Property(field, "item_pattern").empty()
                    || declared->value.kind != kernel::MechanismValueKind::List
                    || !declared->value.listElement || !entryKey.empty() || !repeat.empty()))
                || (!repeat.empty() && (repeat != "collect" || source != "field"
                    || declared->value.kind != kernel::MechanismValueKind::List
                    || !declared->value.listElement))
                || (!format.empty() && (format != "ymd_dots" || !repeat.empty() || !entryKey.empty()
                    || source == "items" || source == "keys" || declared->value.kind != kernel::MechanismValueKind::List
                    || !declared->value.listElement
                    || declared->value.listElement->kind != kernel::MechanismValueKind::Integer))
                || entryKey.empty() != entryValue.empty()
                || (!entryKey.empty() && (entryKey == entryValue || !repeat.empty()
                    || declared->value.kind != kernel::MechanismValueKind::List
                    || !declared->value.listElement
                    || declared->value.listElement->kind != kernel::MechanismValueKind::Object))
                || (!Property(field, "reference_prefix").empty() && entryKey.empty()
                    && declared->value.kind != kernel::MechanismValueKind::Reference))
                return reject("layout_invalid", "invalid or duplicate static field mapping: " + target,
                    layout.declarationSpan);
            if (source == "series_ordinal") seriesOrdinalField = target;
            if (source == "items" || source == "keys")
            {
                try { itemPatterns.emplace(target, std::regex(Property(field, "item_pattern"))); }
                catch (const std::regex_error&)
                {
                    return reject("layout_invalid", "item_pattern must be a valid ECMAScript regular expression",
                        layout.declarationSpan);
                }
            }
            if (source == "field" && !sourceFields[Property(field, "source_field")].insert(format).second)
                return reject("layout_invalid", "static source field is mapped twice with the same format", layout.declarationSpan);
            if (!entryKey.empty())
            {
                const auto& fields = declared->value.listElement->objectFields;
                const auto keyField = std::find_if(fields.begin(), fields.end(),
                    [&entryKey](const auto& candidate) { return candidate.name == entryKey; });
                if (keyField == fields.end() || keyField->value.kind != kernel::MechanismValueKind::String
                    || std::none_of(fields.begin(), fields.end(),
                        [&entryValue](const auto& candidate) { return candidate.name == entryValue; }))
                    return reject("layout_invalid", "keyed entries require declared String key and value fields", layout.declarationSpan);
            }
        }
        if (!itemPatterns.empty() && std::any_of(layout.fields.begin(), layout.fields.end(),
                [](const auto& field) { return Property(field, "source") == "value"; }))
            return reject("layout_invalid", "whole-value and selected-item mappings cannot share a source block",
                layout.declarationSpan);
        const auto excluded = Split(Property(layout.properties, "excluded_fields"), ',');
        for (const auto& name : excluded)
            if (sourceFields.count(name) || std::any_of(schema->fields.begin(), schema->fields.end(),
                    [&name](const auto& field) { return field.name == name; }))
                return reject("layout_invalid", "excluded static field is also mapped: " + name,
                    layout.declarationSpan);
        std::vector<Container> containers{{&document.syntax.root, {}}};
        if (path != ".")
        {
            for (const auto& segment : Split(path, '/'))
            {
                std::vector<Container> next;
                for (const auto& container : containers)
                    for (const auto& entry : container.node->entries)
                    {
                        if (!entry.key || (segment != "*" && Text(*entry.key) != segment)) continue;
                        if (!Assigned(entry) || entry.value->kind != syntax::NodeKind::Block)
                            return reject("item_invalid", "static item path requires assigned blocks",
                                parser::ConvertSyntaxSpan(entry.span));
                        next.push_back({entry.value.get(), Text(*entry.key)});
                    }
                containers = std::move(next);
            }
        }
        const auto keys = Split(Property(layout.properties, "item_keys"), ',');
        const auto excludedKeys = Split(Property(layout.properties, "item_excluded_keys"), ',');
        for (const auto& container : containers)
        {
            std::int64_t ordinal = 0;
            for (const auto& entry : container.node->entries)
            {
                const auto span = parser::ConvertSyntaxSpan(entry.span);
                if (!Assigned(entry)) return reject("item_invalid", "static items must be named assignments", span);
                const std::string key = Text(*entry.key);
                if (!keys.empty() && std::find(keys.begin(), keys.end(), key) == keys.end()) continue;
                if (std::find(excludedKeys.begin(), excludedKeys.end(), key) != excludedKeys.end()) continue;
                BoundNativeDefinition item;
                item.sourceSpan = span;
                item.replacementOrderSource = orderSource;
                item.seriesOrdinalField = seriesOrdinalField;
                const parser::NativeSourceDocument* imported = nullptr;
                if (!documentFrom.empty())
                {
                    if (!documents || entry.value->kind != syntax::NodeKind::Scalar)
                        return reject("document_missing", "referenced documents require a loaded index and scalar path", span);
                    const std::filesystem::path relative(Text(entry.value->scalar));
                    if (relative.empty() || relative.is_absolute() || relative.has_root_name()
                        || std::find(relative.begin(), relative.end(), std::filesystem::path("..")) != relative.end())
                        return reject("document_path_invalid", "referenced document path must be relative and stay inside its source", span);
                    item.importedDocumentPath = parser::FileCatalog::NormalizeVirtualPath(
                        (std::filesystem::path(document.source->VirtualPath()).parent_path() / relative).generic_string());
                    const auto found = documents->find(item.importedDocumentPath);
                    if (found == documents->end() || !found->second || !found->second->structured)
                        return reject("document_missing", "referenced document is missing or structurally incomplete: " + item.importedDocumentPath, span);
                    imported = found->second;
                }
                auto& definition = item.draft.definition;
                definition.type = type;
                definition.schemaVersion = version;
                std::string identity = EncodeSourceIdentity(key, identityEncoding);
                for (const auto& identityField : identityFields)
                {
                    const syntax::Entry* selected = nullptr;
                    for (const auto& member : entry.value->entries)
                        if (member.key && Text(*member.key) == identityField)
                        {
                            if (selected || !Assigned(member) || member.value->kind != syntax::NodeKind::Scalar)
                                return reject("identity_invalid", "identity fields must be unique scalar assignments: " + identityField, span);
                            selected = &member;
                        }
                    if (!selected || Text(selected->value->scalar).empty())
                        return reject("identity_invalid", "identity field is missing or empty: " + identityField, span);
                    identity += "." + EncodeSourceIdentity(Text(selected->value->scalar), identityEncoding);
                }
                definition.canonicalName = kernel::NormalizeMechanismSymbol(prefix + identity);
                if (!kernel::IsValidMechanismSymbol(definition.canonicalName))
                    return reject("identity_invalid", "invalid static identity: " + key, span);
                definition.id = kernel::StableStaticDefinitionId(type, definition.canonicalName);
                std::set<const syntax::Entry*> consumed;
                std::set<const syntax::Entry*> consumedImported;
                for (const auto& field : schema->fields)
                {
                    const auto mapping = mappings.find(field.name);
                    const Properties empty;
                    const auto& properties = mapping == mappings.end() ? empty : *mapping->second;
                    const std::string source = mapping == mappings.end() ? "field" : Property(properties, "source");
                    const std::string referencePrefix = Property(properties, "reference_prefix");
                    const bool collectRepeated = Property(properties, "repeat") == "collect";
                    if (source == "items")
                    {
                        if (entry.value->kind != syntax::NodeKind::Block)
                            return reject("value_invalid", "selected items require a block", span);
                        kernel::MechanismValue::List selected;
                        for (const auto& member : entry.value->entries)
                        {
                            if (member.key || member.relation || !member.value
                                || member.value->kind != syntax::NodeKind::Scalar
                                || !std::regex_match(Text(member.value->scalar), itemPatterns.at(field.name))) continue;
                            if (!consumed.insert(&member).second)
                                return reject("layout_invalid", "a source item matches more than one field",
                                    parser::ConvertSyntaxSpan(member.span));
                            kernel::MechanismValue value;
                            if (!ReadValue(*member.value, *field.value.listElement, referencePrefix,
                                    duplicates, value, diagnostics, ReadOptions(properties))) return false;
                            selected.push_back(std::move(value));
                        }
                        kernel::MechanismValue value(std::move(selected));
                        if (!kernel::ValidateAndCompleteStaticDefinitionValue(field.value, value))
                            return reject("value_invalid", "selected items violate their List Schema", span);
                        definition.fields.insert_or_assign(field.name, std::move(value));
                        continue;
                    }
                    std::vector<const syntax::Node*> values;
                    syntax::Node synthetic;
                    std::string syntheticText;
                if (source == "field" || source == "document_field" || source == "keys")
                    {
                        const std::string name = mapping == mappings.end()
                            ? field.name : Property(properties, "source_field");
                        const auto* body = source == "document_field" ? &imported->syntax.root : entry.value.get();
                        auto& used = source == "document_field" ? consumedImported : consumed;
                        if (body->kind == syntax::NodeKind::Block)
                            for (const auto& member : body->entries)
                                if (member.key && Text(*member.key) == name)
                                {
                                    if (!Assigned(member)) return reject("item_invalid", "static fields must be assigned", parser::ConvertSyntaxSpan(member.span));
                                    values.push_back(member.value.get());
                                    used.insert(&member);
                                }
                    }
                    else if (source == "value")
                    {
                        values.push_back(entry.value.get());
                        for (const auto& member : entry.value->entries) consumed.insert(&member);
                    }
                    else
                    {
                        syntheticText = source == "constant" ? Property(properties, "value") : source == "key" ? key : source == "parent_key"
                            ? container.key : std::to_string(ordinal);
                        if (syntheticText.empty() && source != "constant") return reject("layout_invalid", "parent_key has no named parent", span);
                        synthetic.scalar.text = syntheticText;
                        synthetic.scalar.kind = syntax::TokenKind::BareScalar;
                        synthetic.span = entry.span;
                        values.push_back(&synthetic);
                    }
                    if (collectRepeated)
                    {
                        if (values.empty()) continue;
                        kernel::MechanismValue::List collected;
                        for (const auto* value : values)
                        {
                            kernel::MechanismValue parsed;
                            if (!ReadValue(*value, *field.value.listElement, referencePrefix,
                                    duplicates, parsed, diagnostics, ReadOptions(properties))) return false;
                            collected.push_back(std::move(parsed));
                        }
                        kernel::MechanismValue value(std::move(collected));
                        if (!kernel::ValidateAndCompleteStaticDefinitionValue(field.value, value))
                            return reject("value_invalid", "collected static values violate their List Schema", span);
                        definition.fields.insert_or_assign(field.name, std::move(value));
                        continue;
                    }
                    if (values.size() > 1 && duplicates == "reject")
                        return reject("field_duplicate", "static field is assigned more than once: " + field.name, span);
                    for (const auto* value : values)
                    {
                        if (Property(properties, "empty") == "omit" && value->kind == syntax::NodeKind::Scalar
                            && Text(value->scalar).empty())
                        {
                            definition.fields.erase(field.name);
                            continue;
                        }
                        kernel::MechanismValue parsed;
                        if (Property(properties, "format") == "ymd_dots")
                        {
                            parser::NativeStateDate date;
                            if (value->kind != syntax::NodeKind::Scalar
                                || !parser::ParseNativeStateDate(Text(value->scalar), date))
                                return reject("value_invalid", "expected a positive year.month.day tuple", parser::ConvertSyntaxSpan(value->span));
                            parsed = kernel::MechanismValue(kernel::MechanismValue::List{
                                kernel::MechanismValue(static_cast<std::int64_t>(date.year)),
                                kernel::MechanismValue(static_cast<std::int64_t>(date.month)),
                                kernel::MechanismValue(static_cast<std::int64_t>(date.day))});
                            if (!kernel::ValidateAndCompleteStaticDefinitionValue(field.value, parsed))
                                return reject("value_invalid", "date tuple violates its List Schema", parser::ConvertSyntaxSpan(value->span));
                        }
                    else if (source == "keys")
                    {
                        if (value->kind != syntax::NodeKind::Block)
                            return reject("value_invalid", "key selection requires a block", parser::ConvertSyntaxSpan(value->span));
                        const auto path = Split(Property(properties, "match_parent_path"), '.');
                        kernel::MechanismValue::List selected;
                        for (const auto& member : value->entries)
                        {
                            if (!Assigned(member))
                                return reject("item_invalid", "key selection requires assigned members", parser::ConvertSyntaxSpan(member.span));
                            if (!std::regex_match(Text(*member.key), itemPatterns.at(field.name))
                                || (!path.empty() && !MatchesParent(*member.value, path, container.key))) continue;
                            syntax::Node selectedKey;
                            selectedKey.scalar = *member.key;
                            selectedKey.span = member.key->span;
                            kernel::MechanismValue itemValue;
                            if (!ReadValue(selectedKey, *field.value.listElement, referencePrefix, duplicates,
                                itemValue, diagnostics, ReadOptions(properties))) return false;
                            selected.push_back(std::move(itemValue));
                        }
                        parsed = kernel::MechanismValue(std::move(selected));
                        if (!kernel::ValidateAndCompleteStaticDefinitionValue(field.value, parsed))
                            return reject("value_invalid", "selected keys violate their List Schema", span);
                    }
                    else if (!Property(properties, "entry_key_field").empty())
                        {
                            if (!ReadEntries(*value, field.value, properties, duplicates, parsed, diagnostics)) return false;
                        }
                        else if (!ReadValue(*value, field.value, referencePrefix, duplicates, parsed, diagnostics,
                                ReadOptions(properties))) return false;
                        if (duplicates == "first")
                            definition.fields.try_emplace(field.name, std::move(parsed));
                        else
                            definition.fields.insert_or_assign(field.name, std::move(parsed));
                    }
                }
                if (entry.value->kind == syntax::NodeKind::Block)
                    for (const auto& member : entry.value->entries)
                    {
                        if (consumed.count(&member)) continue;
                        if (Assigned(member) && std::find(excluded.begin(), excluded.end(), Text(*member.key)) != excluded.end()) continue;
                        return reject("field_unknown", "unmapped static field",
                            parser::ConvertSyntaxSpan(member.span));
                    }
                else if (std::none_of(layout.fields.begin(), layout.fields.end(),
                        [](const auto& field) { return Property(field, "source") == "value"; }))
                    return reject("field_unknown", "static scalar item requires an explicit value mapping", span);
                if (imported)
                {
                    const auto excludedImported = Split(Property(layout.properties, "document_excluded_fields"), ',');
                    for (const auto& member : imported->syntax.root.entries)
                    {
                        if (consumedImported.count(&member)) continue;
                        if (Assigned(member) && std::find(excludedImported.begin(), excludedImported.end(), Text(*member.key)) != excludedImported.end()) continue;
                        return reject("field_unknown", "unmapped referenced document field", parser::ConvertSyntaxSpan(member.span));
                    }
                }
                bound.push_back(std::move(item));
                ++ordinal;
            }
        }
    }
    output = std::move(bound);
    return true;
}

}
