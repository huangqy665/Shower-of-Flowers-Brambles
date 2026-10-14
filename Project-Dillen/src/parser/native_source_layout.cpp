#include "native_source_layout.hpp"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <map>
#include <set>
#include <string_view>
#include <tuple>
#include <utility>

#include "file_catalog.hpp"
#include "hash_primitive.hpp"
#include "token.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace dillen::parser {

namespace {

using syntax::Entry;
using syntax::Node;
using syntax::NodeKind;

std::string ScalarText(const Node& node)
{
    return node.scalar.kind == syntax::TokenKind::QuotedString
        ? syntax::DecodeQuotedString(node.scalar.text)
        : std::string(node.scalar.text);
}

bool DecodeSourceText(
    std::string_view bytes,
    std::string_view encoding,
    std::string& output,
    std::vector<std::size_t>& offsets
)
{
    output.clear();
    offsets.clear();
    if (encoding.empty()) return true;
    if (encoding == "UTF-8")
    {
        std::size_t offset = 0;
        while (offset < bytes.size())
        {
            const auto first = static_cast<unsigned char>(bytes[offset++]);
            if (first < 0x80) continue;
            const unsigned count = first >= 0xc2 && first <= 0xdf ? 1
                : first >= 0xe0 && first <= 0xef ? 2
                : first >= 0xf0 && first <= 0xf4 ? 3 : 0;
            if (!count || bytes.size() - offset < count) return false;
            unsigned scalar = first & (0x7f >> (count + 1));
            for (unsigned index = 0; index < count; ++index)
            {
                const auto next = static_cast<unsigned char>(bytes[offset++]);
                if ((next & 0xc0) != 0x80) return false;
                scalar = scalar * 64 + (next & 0x3f);
            }
            if (scalar < (count == 1 ? 0x80u : count == 2 ? 0x800u : 0x10000u)
                || scalar > 0x10ffff || (scalar >= 0xd800 && scalar <= 0xdfff))
                return false;
        }
        output.assign(bytes);
        return true;
    }
    if (encoding != "GBK") return false;
#ifdef _WIN32
    output.reserve(bytes.size());
    offsets.reserve(bytes.size() + 1);
    offsets.push_back(0);
    for (std::size_t offset = 0; offset < bytes.size();)
    {
        const unsigned char first = static_cast<unsigned char>(bytes[offset]);
        if (first < 0x80)
        {
            output.push_back(bytes[offset++]);
            offsets.push_back(offset);
            continue;
        }
        const std::size_t count = first >= 0x81 && first <= 0xfe ? 2 : 1;
        if (bytes.size() - offset < count) return false;
        wchar_t wide[2]{};
        const int wideCount = MultiByteToWideChar(
            936, MB_ERR_INVALID_CHARS, bytes.data() + offset,
            static_cast<int>(count), wide, 2);
        if (!wideCount) return false;
        char utf8[8]{};
        const int utf8Count = WideCharToMultiByte(
            CP_UTF8, WC_ERR_INVALID_CHARS, wide, wideCount,
            utf8, 8, nullptr, nullptr);
        if (!utf8Count) return false;
        output.append(utf8, static_cast<std::size_t>(utf8Count));
        for (int index = 1; index < utf8Count; ++index)
            offsets.push_back(offset);
        offset += count;
        offsets.push_back(offset);
    }
    return true;
#else
    return false;
#endif
}

void RestoreSourceLocations(
    syntax::ParseResult& parsed,
    std::string_view bytes,
    const std::vector<std::size_t>& offsets
)
{
    if (offsets.empty()) return;
    std::vector<std::size_t> lines{0};
    for (std::size_t offset = 0; offset < bytes.size(); ++offset)
    {
        if (bytes[offset] == '\r')
        {
            if (offset + 1 < bytes.size() && bytes[offset + 1] == '\n') ++offset;
            lines.push_back(offset + 1);
        }
        else if (bytes[offset] == '\n') lines.push_back(offset + 1);
    }
    const auto restore = [&](syntax::SourceSpan& span)
    {
        for (auto* location : {&span.begin, &span.end})
        {
            location->offset = offsets.at(location->offset);
            const auto line = std::upper_bound(
                lines.begin(), lines.end(), location->offset);
            location->line = static_cast<std::uint32_t>(line - lines.begin());
            location->column = static_cast<std::uint32_t>(
                location->offset - *(line - 1) + 1);
        }
    };
    const auto restoreNode = [&](const auto& recurse, syntax::Node& node) -> void
    {
        restore(node.span);
        if (node.kind == NodeKind::Scalar) restore(node.scalar.span);
        for (auto& entry : node.entries)
        {
            restore(entry.span);
            if (entry.key) restore(entry.key->span);
            if (entry.value) recurse(recurse, *entry.value);
        }
    };
    restoreNode(restoreNode, parsed.document.root);
    for (auto& token : parsed.document.tokens) restore(token.span);
    for (auto& issue : parsed.diagnostics) restore(issue.span);
}

bool KeyEquals(
    std::string_view left,
    std::string_view right,
    bool caseInsensitive
)
{
    if (left.size() != right.size())
    {
        return false;
    }
    if (!caseInsensitive)
    {
        return left == right;
    }
    for (std::size_t index = 0; index < left.size(); ++index)
    {
        if (std::tolower(static_cast<unsigned char>(left[index]))
            != std::tolower(static_cast<unsigned char>(right[index])))
        {
            return false;
        }
    }
    return true;
}

bool ReadContextRole(
    const Entry& entry,
    NativeInteractionLayout::ContextRole& role,
    DiagnosticBag& diagnostics
)
{
    role.sourceSpan = ConvertSyntaxSpan(entry.span);
    const auto reject = [&]()
    {
        diagnostics.Error("source_layout.invalid_context_role",
            "context_role requires unique name, entity_type, cardinality and missing declarations",
            role.sourceSpan);
        return false;
    };
    if (!entry.relation || *entry.relation != syntax::RelationOperator::Assign
        || !entry.value || entry.value->kind != NodeKind::Block) return reject();
    std::map<std::string, std::string> properties;
    for (const auto& property : entry.value->entries)
    {
        if (!property.key || !property.relation
            || *property.relation != syntax::RelationOperator::Assign
            || !property.value || property.value->kind != NodeKind::Scalar)
            return reject();
        const std::string key(property.key->text);
        const auto value = ScalarText(*property.value);
        if ((key != "name" && key != "entity_type"
                && key != "cardinality" && key != "missing")
            || value.empty() || !properties.emplace(key, value).second)
            return reject();
    }
    if (properties.size() != 4) return reject();
    role.name = properties["name"];
    role.entityType = properties["entity_type"];
    role.cardinality = properties["cardinality"];
    role.missing = properties["missing"];
    if ((role.cardinality != "exactly_one" && role.cardinality != "zero_or_one"
            && role.cardinality != "many")
        || (role.missing != "missing" && role.missing != "empty"
            && role.missing != "fault")) return reject();
    return true;
}

bool ReadInteractionLayout(
    const Entry& entry,
    NativeInteractionLayout& layout,
    DiagnosticBag& diagnostics
)
{
    if (!entry.value || entry.value->kind != NodeKind::Block)
    {
        diagnostics.Error(
            "source_layout.invalid_interaction",
            "interaction must be a block",
            ConvertSyntaxSpan(entry.span)
        );
        return false;
    }
    std::string itemPath;
    std::string identity;
    std::set<std::string> roleFields;
    bool caseRuleDeclared = false;
    bool roleRuleDeclared = false;
    for (const Entry& property : entry.value->entries)
    {
        if (property.key && property.key->text == "context_role")
        {
            NativeInteractionLayout::ContextRole role;
            if (!ReadContextRole(property, role, diagnostics)) return false;
            if (std::any_of(layout.contextRoles.begin(), layout.contextRoles.end(),
                    [&role](const auto& previous) { return previous.name == role.name; }))
            {
                diagnostics.Error("source_layout.duplicate_context_role",
                    "context role is declared twice: " + role.name, role.sourceSpan);
                return false;
            }
            layout.contextRoles.push_back(std::move(role));
            continue;
        }
        if (!property.key || !property.relation
            || *property.relation != syntax::RelationOperator::Assign
            || !property.value || property.value->kind != NodeKind::Scalar)
        {
            diagnostics.Error(
                "source_layout.invalid_interaction_property",
                "interaction properties must assign scalar values",
                ConvertSyntaxSpan(property.span)
            );
            return false;
        }
        const std::string key(property.key->text);
        const std::string value = ScalarText(*property.value);
        if (value.empty())
        {
            diagnostics.Error(
                "source_layout.invalid_interaction_property",
                "interaction properties cannot be empty",
                ConvertSyntaxSpan(property.span)
            );
            return false;
        }
        if (key == "item_path" || key == "identity")
        {
            std::string& target = key == "item_path" ? itemPath : identity;
            if (!target.empty())
            {
                diagnostics.Error(
                    "source_layout.duplicate_property",
                    "interaction property is declared twice: " + key,
                    ConvertSyntaxSpan(property.key->span)
                );
                return false;
            }
            target = value;
            continue;
        }
        if (key == "namespace")
        {
            if (!layout.identityNamespace.empty() || value.empty()
                || value.find("::") != std::string::npos)
            {
                diagnostics.Error("source_layout.invalid_namespace",
                    "namespace must be nonempty, declared once and not contain '::'",
                    ConvertSyntaxSpan(property.span));
                return false;
            }
            layout.identityNamespace = value;
            continue;
        }
        if (key == "choice_identity")
        {
            if (!layout.choiceIdentityField.empty() || value.rfind("field:", 0) != 0
                || value.size() == 6)
            {
                diagnostics.Error("source_layout.invalid_choice_identity",
                    "choice_identity must be declared once as field:<name>",
                    ConvertSyntaxSpan(property.span));
                return false;
            }
            layout.choiceIdentityField = value.substr(6);
            continue;
        }
        if (key == "commit_predicate")
        {
            if (!layout.commitPredicateField.empty())
            {
                diagnostics.Error("source_layout.duplicate_property",
                    "commit_predicate must be declared once", ConvertSyntaxSpan(property.span));
                return false;
            }
            layout.commitPredicateField = value;
            continue;
        }
        if (key == "unguarded_invocation_field" || key == "unguarded_invocation_value")
        {
            auto& target = key == "unguarded_invocation_field"
                ? layout.unguardedInvocationField : layout.unguardedInvocationValue;
            if (!target.empty())
            {
                diagnostics.Error("source_layout.duplicate_property",
                    "invocation policy property must be declared once", ConvertSyntaxSpan(property.span));
                return false;
            }
            target = value;
            continue;
        }
        if (key == "subject_type")
        {
            if (!layout.subjectEntityType.empty())
            {
                diagnostics.Error(
                    "source_layout.duplicate_property",
                    "interaction property is declared twice: " + key,
                    ConvertSyntaxSpan(property.key->span)
                );
                return false;
            }
            layout.subjectEntityType = value;
            continue;
        }
        if (key == "subject_guard_component" || key == "subject_guard_field")
        {
            auto& target = key == "subject_guard_component" ? layout.subjectGuardComponent : layout.subjectGuardField;
            if (!target.empty() || value.empty())
            {
                diagnostics.Error("source_layout.invalid_subject_guard", "subject guard must be nonempty and declared once", ConvertSyntaxSpan(property.span));
                return false;
            }
            target = value;
            continue;
        }
        if (key == "logical_all" || key == "logical_any"
            || key == "logical_not")
        {
            std::string& target = key == "logical_all"
                ? layout.logicalAll
                : key == "logical_any"
                    ? layout.logicalAny
                    : layout.logicalNot;
            if (!target.empty())
            {
                diagnostics.Error(
                    "source_layout.duplicate_property",
                    "interaction property is declared twice: " + key,
                    ConvertSyntaxSpan(property.key->span)
                );
                return false;
            }
            target = value;
            continue;
        }
        if (key == "case_insensitive")
        {
            if (caseRuleDeclared)
            {
                diagnostics.Error(
                    "source_layout.duplicate_property",
                    "interaction property is declared twice: " + key,
                    ConvertSyntaxSpan(property.key->span)
                );
                return false;
            }
            caseRuleDeclared = true;
            if (value != "yes" && value != "no")
            {
                diagnostics.Error(
                    "source_layout.invalid_case_rule",
                    "case_insensitive must be yes or no",
                    ConvertSyntaxSpan(property.span)
                );
                return false;
            }
            layout.caseInsensitive = value == "yes";
            continue;
        }
        if (key == "require_role")
        {
            if (roleRuleDeclared || (value != "yes" && value != "no"))
            {
                diagnostics.Error(
                    "source_layout.invalid_role_requirement",
                    "require_role must be declared once as yes or no",
                    ConvertSyntaxSpan(property.span)
                );
                return false;
            }
            roleRuleDeclared = true;
            layout.requireRole = value == "yes";
            continue;
        }
        if (key != "predicate" && key != "effect" && key != "choice"
            && key != "choice_data")
        {
            diagnostics.Error(
                "source_layout.unknown_interaction_property",
                "unknown interaction property: " + key,
                ConvertSyntaxSpan(property.key->span)
            );
            return false;
        }
        if (key == "predicate")
        {
            layout.predicateFields.push_back(value);
        }
        else if (key == "effect")
        {
            layout.effectFields.push_back(value);
        }
        else if (key == "choice")
        {
            layout.choiceFields.push_back(value);
        }
        else
        {
            layout.choiceDataFields.push_back(value);
        }
    }
    if (itemPath.empty() || identity.empty()
        || (!layout.contextRoles.empty() && layout.subjectEntityType.empty()))
    {
        diagnostics.Error(
            "source_layout.missing_interaction_property",
            "interaction requires item_path, identity and a subject_type when context roles are declared",
            ConvertSyntaxSpan(entry.span)
        );
        return false;
    }
    for (const std::vector<std::string>* fields : {
        &layout.predicateFields, &layout.effectFields,
        &layout.choiceFields, &layout.choiceDataFields
    })
    {
        for (const std::string& field : *fields)
        {
            std::string normalized = field;
            if (layout.caseInsensitive)
            {
                std::transform(
                    normalized.begin(), normalized.end(),
                    normalized.begin(),
                    [](unsigned char character)
                    {
                        return static_cast<char>(std::tolower(character));
                    }
                );
            }
            if (!roleFields.emplace(std::move(normalized)).second)
            {
                diagnostics.Error(
                    "source_layout.duplicate_role_field",
                    "interaction field has more than one role: " + field,
                    ConvertSyntaxSpan(entry.span)
                );
                return false;
            }
        }
    }
    if (!layout.commitPredicateField.empty()
        && std::none_of(layout.predicateFields.begin(), layout.predicateFields.end(),
            [&layout](const std::string& name) {
                return KeyEquals(name, layout.commitPredicateField, layout.caseInsensitive);
            }))
    {
        diagnostics.Error("source_layout.invalid_commit_predicate",
            "commit_predicate must name a declared predicate field", ConvertSyntaxSpan(entry.span));
        return false;
    }
    if (layout.unguardedInvocationField.empty() != layout.unguardedInvocationValue.empty()
        || (!layout.unguardedInvocationField.empty()
            && (layout.commitPredicateField.empty()
                || std::any_of(roleFields.begin(), roleFields.end(), [&layout](const auto& field) {
                    return KeyEquals(field, layout.unguardedInvocationField, layout.caseInsensitive);
                }))))
    {
        diagnostics.Error("source_layout.invalid_commit_predicate",
            "unguarded invocation requires a declared commit predicate and a separate data field/value pair",
            ConvertSyntaxSpan(entry.span));
        return false;
    }
    layout.identityFromKey = identity == "key";
    if (!layout.identityFromKey)
    {
        if (identity.rfind("field:", 0) != 0 || identity.size() == 6)
        {
            diagnostics.Error(
                "source_layout.invalid_interaction_identity",
                "interaction identity must be key or field:<name>",
                ConvertSyntaxSpan(entry.span)
            );
            return false;
        }
        layout.identityField = identity.substr(6);
    }
    std::size_t start = 0;
    while (start < itemPath.size())
    {
        const std::size_t end = itemPath.find('/', start);
        const std::string part = itemPath.substr(start, end - start);
        if (part.empty())
        {
            break;
        }
        layout.itemPath.push_back(part);
        if (end == std::string::npos)
        {
            break;
        }
        start = end + 1;
    }
    if (layout.itemPath.empty() || itemPath.back() == '/'
        || itemPath.find("//") != std::string::npos)
    {
        diagnostics.Error(
            "source_layout.invalid_interaction_path",
            "interaction item_path must contain nonempty path segments",
            ConvertSyntaxSpan(entry.span)
        );
        return false;
    }
    std::set<std::string> logicalNames;
    if (layout.subjectGuardComponent.empty() != layout.subjectGuardField.empty()
        || (!layout.subjectGuardComponent.empty() && layout.subjectEntityType.empty()))
    {
        diagnostics.Error("source_layout.invalid_subject_guard", "subject guard requires a declared subject and a Component/field pair", ConvertSyntaxSpan(entry.span));
        return false;
    }
    for (const std::string* name : {
        &layout.logicalAll, &layout.logicalAny, &layout.logicalNot
    })
    {
        std::string normalized = *name;
        if (layout.caseInsensitive)
        {
            std::transform(
                normalized.begin(), normalized.end(), normalized.begin(),
                [](unsigned char character)
                {
                    return static_cast<char>(std::tolower(character));
                }
            );
        }
        if (!normalized.empty()
            && !logicalNames.emplace(std::move(normalized)).second)
        {
            diagnostics.Error(
                "source_layout.duplicate_logical_field",
                "logical operators must use distinct field names",
                ConvertSyntaxSpan(entry.span)
            );
            return false;
        }
    }
    return true;
}

bool ReadStateLayout(
    const Entry& entry,
    NativeStateLayout& layout,
    DiagnosticBag& diagnostics
)
{
    if (!entry.relation
        || *entry.relation != syntax::RelationOperator::Assign
        || !entry.value || entry.value->kind != NodeKind::Block)
    {
        diagnostics.Error(
            "source_layout.invalid_state",
            "state must be an assigned block",
            ConvertSyntaxSpan(entry.span)
        );
        return false;
    }
    std::map<std::string, std::string> properties;
    for (const Entry& property : entry.value->entries)
    {
        if (property.key && property.key->text == "relation")
        {
            if (!property.relation || *property.relation != syntax::RelationOperator::Assign
                || !property.value || property.value->kind != NodeKind::Block)
            {
                diagnostics.Error("source_layout.invalid_state_relation", "state relation must be an assigned block", ConvertSyntaxSpan(property.span));
                return false;
            }
            std::map<std::string, std::string> relationProperties;
            for (const auto& part : property.value->entries)
            {
                if (!part.key || !part.relation || *part.relation != syntax::RelationOperator::Assign
                    || !part.value || part.value->kind != NodeKind::Scalar
                    || !relationProperties.emplace(std::string(part.key->text), ScalarText(*part.value)).second)
                {
                    diagnostics.Error("source_layout.invalid_state_relation", "state relation requires unique scalar properties", ConvertSyntaxSpan(part.span));
                    return false;
                }
            }
            for (const auto& part : relationProperties)
                if (part.first != "source" && part.first != "type" && part.first != "direction"
                    && part.first != "operation" && part.first != "entity_type"
                    && part.first != "identity_component" && part.first != "identity_field" && part.first != "case_insensitive")
                {
                    diagnostics.Error("source_layout.invalid_state_relation", "unknown state relation property: " + part.first, ConvertSyntaxSpan(property.span));
                    return false;
                }
            NativeStateLayout::Relation relation;
            relation.sourceName = relationProperties["source"];
            relation.relationName = relationProperties["type"];
            relation.direction = relationProperties["direction"];
            relation.operation = relationProperties["operation"];
            relation.entityType = relationProperties["entity_type"];
            relation.identityComponent = relationProperties["identity_component"];
            relation.identityField = relationProperties["identity_field"];
            const auto& caseRule = relationProperties["case_insensitive"];
            if (relation.sourceName.empty() || relation.relationName.empty() || relation.entityType.empty()
                || relation.identityComponent.empty() || relation.identityField.empty()
                || (relation.direction != "incoming" && relation.direction != "outgoing")
                || (relation.operation != "set" && relation.operation != "add" && relation.operation != "remove")
                || (!caseRule.empty() && caseRule != "yes" && caseRule != "no"))
            {
                diagnostics.Error("source_layout.invalid_state_relation", "invalid state relation declaration", ConvertSyntaxSpan(property.span));
                return false;
            }
            relation.caseInsensitive = caseRule == "yes";
            layout.relations.push_back(std::move(relation));
            continue;
        }
        if (property.key && property.key->text == "field")
        {
            if (!property.relation
                || *property.relation != syntax::RelationOperator::Assign
                || !property.value
                || property.value->kind != NodeKind::Block)
            {
                diagnostics.Error(
                    "source_layout.invalid_state_field",
                    "state field must be an assigned block",
                    ConvertSyntaxSpan(property.span)
                );
                return false;
            }
            std::map<std::string, std::string> fieldProperties;
            for (const Entry& part : property.value->entries)
            {
                if (!part.key || !part.relation
                    || *part.relation
                        != syntax::RelationOperator::Assign
                    || !part.value
                    || part.value->kind != NodeKind::Scalar
                    || (part.key->text != "source"
                        && part.key->text != "component"
                        && part.key->text != "target")
                    || !fieldProperties.emplace(
                        std::string(part.key->text),
                        ScalarText(*part.value)).second)
                {
                    diagnostics.Error(
                        "source_layout.invalid_state_field",
                        "state field requires unique scalar source, component and target properties",
                        ConvertSyntaxSpan(part.span)
                    );
                    return false;
                }
            }
            if (fieldProperties["source"].empty()
                || fieldProperties["component"].empty()
                || fieldProperties["target"].empty())
            {
                diagnostics.Error(
                    "source_layout.invalid_state_field",
                    "state field requires source, component and target",
                    ConvertSyntaxSpan(property.span)
                );
                return false;
            }
            layout.fields.push_back({
                fieldProperties["source"],
                fieldProperties["component"],
                fieldProperties["target"]
            });
            continue;
        }
        if (!property.key || !property.relation
            || *property.relation != syntax::RelationOperator::Assign
            || !property.value || property.value->kind != NodeKind::Scalar)
        {
            diagnostics.Error(
                "source_layout.invalid_state_property",
                "state properties must assign scalar values",
                ConvertSyntaxSpan(property.span)
            );
            return false;
        }
        const std::string key(property.key->text);
        if (key != "subject_type" && key != "identity_component"
            && key != "identity_field"
            && key != "identity_prefix_bytes"
            && key != "identity_source_field"
            && key != "identity_filename_token" && key != "identity_case_insensitive"
            && key != "relation_baseline"
            && key != "date_format" && key != "precedence")
        {
            diagnostics.Error(
                "source_layout.unknown_state_property",
                "unknown state property: " + key,
                ConvertSyntaxSpan(property.key->span)
            );
            return false;
        }
        if (!properties.emplace(key, ScalarText(*property.value)).second)
        {
            diagnostics.Error(
                "source_layout.duplicate_property",
                "state property is declared twice: " + key,
                ConvertSyntaxSpan(property.key->span)
            );
            return false;
        }
    }
    for (const std::string_view required : {
        "subject_type", "identity_component", "identity_field",
        "date_format"
    })
    {
        if (properties[std::string(required)].empty())
        {
            diagnostics.Error(
                "source_layout.missing_state_property",
                "state requires " + std::string(required),
                ConvertSyntaxSpan(entry.span)
            );
            return false;
        }
    }
    if (properties["date_format"] != "ymd_dots")
    {
        diagnostics.Error(
            "source_layout.invalid_state_date_format",
            "state date_format must be ymd_dots",
            ConvertSyntaxSpan(entry.span)
        );
        return false;
    }
    if (!properties["precedence"].empty())
    {
        if (properties["precedence"]
            != "baseline_then_chronological")
        {
            diagnostics.Error(
                "source_layout.invalid_state_precedence",
                "state precedence must be baseline_then_chronological",
                ConvertSyntaxSpan(entry.span)
            );
            return false;
        }
        layout.baselineThenChronological = true;
    }
    if ((!layout.fields.empty() || !layout.relations.empty()) && !layout.baselineThenChronological)
    {
        diagnostics.Error(
            "source_layout.state_precedence_required",
            "mapped state fields require an explicit precedence rule",
            ConvertSyntaxSpan(entry.span)
        );
        return false;
    }
    std::set<std::string> sourceNames;
    std::set<std::pair<std::string, std::string>> targets;
    for (const NativeStateLayout::Field& field : layout.fields)
    {
        if (!sourceNames.emplace(field.sourceName).second
            || !targets.emplace(
                field.componentName, field.targetName).second)
        {
            diagnostics.Error(
                "source_layout.duplicate_state_field",
                "state field source and destination must be unique",
                ConvertSyntaxSpan(entry.span)
            );
            return false;
        }
    }
    for (const auto& relation : layout.relations)
        if (!sourceNames.emplace(relation.sourceName).second)
        {
            diagnostics.Error("source_layout.duplicate_state_field", "state source field is mapped twice", ConvertSyntaxSpan(entry.span));
            return false;
        }
    layout.relationBaseline = properties["relation_baseline"];
    if ((!layout.relations.empty() && layout.relationBaseline.empty())
        || (!layout.relationBaseline.empty() && layout.relationBaseline != "empty" && layout.relationBaseline != "catalog"))
    {
        diagnostics.Error("source_layout.invalid_relation_baseline", "state relations require explicit empty or catalog baseline", ConvertSyntaxSpan(entry.span));
        return false;
    }
    const std::string& prefix = properties["identity_prefix_bytes"];
    const std::string& sourceField = properties["identity_source_field"];
    const std::string& filenameToken = properties["identity_filename_token"];
    const std::string& caseRule = properties["identity_case_insensitive"];
    if (static_cast<unsigned>(!prefix.empty()) + static_cast<unsigned>(!sourceField.empty())
            + static_cast<unsigned>(!filenameToken.empty()) != 1
        || (!filenameToken.empty() && filenameToken != "unsigned_integer")
        || (!caseRule.empty() && caseRule != "yes" && caseRule != "no"))
    {
        diagnostics.Error(
            "source_layout.invalid_state_identity_source",
            "state requires one declared identity source and a valid case policy",
            ConvertSyntaxSpan(entry.span)
        );
        return false;
    }
    if (!prefix.empty())
    {
        const auto parsed = std::from_chars(
            prefix.data(), prefix.data() + prefix.size(),
            layout.identityPrefixBytes
        );
        if (parsed.ec != std::errc{}
            || parsed.ptr != prefix.data() + prefix.size()
            || layout.identityPrefixBytes == 0
            || layout.identityPrefixBytes > 64)
        {
            diagnostics.Error(
                "source_layout.invalid_state_identity_prefix",
                "state identity_prefix_bytes must be between 1 and 64",
                ConvertSyntaxSpan(entry.span)
            );
            return false;
        }
    }
    layout.identitySourceField = sourceField;
    layout.identityFilenameInteger = filenameToken == "unsigned_integer";
    layout.identityCaseInsensitive = caseRule == "yes";
    layout.subjectEntityType = properties["subject_type"];
    layout.identityComponent = properties["identity_component"];
    layout.identityField = properties["identity_field"];
    return true;
}

bool ReadProperty(
    const Entry& entry,
    std::map<std::string, const Node*>& properties,
    DiagnosticBag& diagnostics
)
{
    if (!entry.key || !entry.value || !entry.relation
        || *entry.relation != syntax::RelationOperator::Assign
        || entry.value->kind != NodeKind::Scalar)
    {
        diagnostics.Error(
            "source_layout.expected_property",
            "layout properties must assign a scalar value",
            ConvertSyntaxSpan(entry.span)
        );
        return false;
    }
    const std::string key(entry.key->text);
    if (key != "name" && key != "pattern"
        && key != "content_type" && key != "priority" && key != "mode"
        && key != "text_encoding")
    {
        diagnostics.Error(
            "source_layout.unknown_property",
            "unknown source binding property: " + key,
            ConvertSyntaxSpan(entry.key->span)
        );
        return false;
    }
    if (!properties.emplace(key, entry.value.get()).second)
    {
        diagnostics.Error(
            "source_layout.duplicate_property",
            "source binding property is declared twice: " + key,
            ConvertSyntaxSpan(entry.key->span)
        );
        return false;
    }
    return true;
}

bool ReadOperatorDeclaration(
    const Entry& entry,
    NativeOperatorDeclaration& output,
    DiagnosticBag& diagnostics
)
{
    if (!entry.relation
        || *entry.relation != syntax::RelationOperator::Assign
        || !entry.value || entry.value->kind != NodeKind::Block)
    {
        diagnostics.Error(
            "source_layout.invalid_operator",
            "operator must be an assigned block",
            ConvertSyntaxSpan(entry.span)
        );
        return false;
    }
    output.declarationSpan = ConvertSyntaxSpan(entry.span);
    for (const Entry& property : entry.value->entries)
    {
        if (!property.key || !property.relation
            || *property.relation != syntax::RelationOperator::Assign
            || !property.value || property.value->kind != NodeKind::Scalar)
        {
            diagnostics.Error(
                "source_layout.invalid_operator_property",
                "operator properties must assign scalar values",
                ConvertSyntaxSpan(property.span)
            );
            return false;
        }
        const std::string key(property.key->text);
        if (!output.properties.emplace(key, ScalarText(*property.value)).second)
        {
            diagnostics.Error(
                "source_layout.duplicate_operator_property",
                "operator property is declared twice: " + key,
                ConvertSyntaxSpan(property.span)
            );
            return false;
        }
    }
    const auto name = output.properties.find("name");
    const auto role = output.properties.find("role");
    if (name == output.properties.end() || name->second.empty()
        || role == output.properties.end() || role->second.empty())
    {
        diagnostics.Error(
            "source_layout.operator_identity_missing",
            "operator requires name and role",
            output.declarationSpan
        );
        return false;
    }
    output.name = name->second;
    output.role = role->second;
    return true;
}

bool ReadBinding(
    const Entry& entry,
    NativeSourceBinding& binding,
    DiagnosticBag& diagnostics
)
{
    if (!entry.key || entry.key->text != "binding"
        || !entry.relation
        || *entry.relation != syntax::RelationOperator::Assign
        || !entry.value || entry.value->kind != NodeKind::Block)
    {
        diagnostics.Error(
            "source_layout.expected_binding",
            "source layout entries must be binding blocks",
            ConvertSyntaxSpan(entry.span)
        );
        return false;
    }
    binding.declarationSpan = ConvertSyntaxSpan(entry.span);
    std::map<std::string, const Node*> properties;
    std::vector<const Entry*> aliases;
    for (const Entry& property : entry.value->entries)
    {
        if (property.key && property.key->text == "definition")
        {
            if (!property.relation
                || *property.relation != syntax::RelationOperator::Assign
                || !property.value || property.value->kind != NodeKind::Block)
            {
                diagnostics.Error("source_layout.invalid_definition",
                    "definition must be an assigned block",
                    ConvertSyntaxSpan(property.span));
                return false;
            }
            NativeDefinitionLayout layout;
            layout.declarationSpan = ConvertSyntaxSpan(property.span);
            for (const auto& part : property.value->entries)
            {
                const bool field = part.key && part.key->text == "field";
                if (field)
                {
                    if (!part.relation
                        || *part.relation != syntax::RelationOperator::Assign
                        || !part.value || part.value->kind != NodeKind::Block)
                    {
                        diagnostics.Error("source_layout.invalid_definition",
                            "definition field must be an assigned block",
                            ConvertSyntaxSpan(part.span));
                        return false;
                    }
                    layout.fields.emplace_back();
                }
                const auto read = [&](const Entry& item)
                {
                    auto& target = field ? layout.fields.back() : layout.properties;
                    if (!item.key || !item.relation
                        || *item.relation != syntax::RelationOperator::Assign
                        || !item.value || item.value->kind != NodeKind::Scalar
                        || !target.emplace(std::string(item.key->text),
                            ScalarText(*item.value)).second)
                    {
                        diagnostics.Error("source_layout.invalid_definition",
                            "definition properties must be unique scalar assignments",
                            ConvertSyntaxSpan(item.span));
                        return false;
                    }
                    return true;
                };
                if (field)
                {
                    for (const auto& item : part.value->entries)
                        if (!read(item)) return false;
                }
                else if (!read(part)) return false;
            }
            binding.definitions.push_back(std::move(layout));
            continue;
        }
        if (property.key && property.key->text == "pattern_alias")
        {
            if (!property.relation
                || *property.relation != syntax::RelationOperator::Assign
                || !property.value || property.value->kind != NodeKind::Scalar)
            {
                diagnostics.Error("source_layout.expected_property",
                    "pattern_alias must assign a scalar relative pattern",
                    ConvertSyntaxSpan(property.span));
                return false;
            }
            aliases.push_back(&property);
            continue;
        }
        if (property.key && property.key->text == "interaction")
        {
            if (!property.relation
                || *property.relation != syntax::RelationOperator::Assign)
            {
                diagnostics.Error(
                    "source_layout.invalid_interaction",
                    "interaction must be an assigned block",
                    ConvertSyntaxSpan(property.span)
                );
                return false;
            }
            binding.interactions.emplace_back();
            if (!ReadInteractionLayout(
                property, binding.interactions.back(), diagnostics))
            {
                return false;
            }
            continue;
        }
        if (property.key && property.key->text == "state")
        {
            if (binding.state)
            {
                diagnostics.Error(
                    "source_layout.duplicate_state",
                    "source binding declares state more than once",
                    ConvertSyntaxSpan(property.span)
                );
                return false;
            }
            binding.state.emplace();
            if (!ReadStateLayout(
                    property, *binding.state, diagnostics))
            {
                return false;
            }
            continue;
        }
        if (property.key && property.key->text == "operator")
        {
            binding.operators.emplace_back();
            if (!ReadOperatorDeclaration(
                    property, binding.operators.back(), diagnostics))
            {
                return false;
            }
            continue;
        }
        if (!ReadProperty(property, properties, diagnostics))
        {
            return false;
        }
    }
    const auto name = properties.find("name");
    const auto pattern = properties.find("pattern");
    const auto contentType = properties.find("content_type");
    const auto encoding = properties.find("text_encoding");
    if (encoding != properties.end())
    {
        binding.textEncoding = ScalarText(*encoding->second);
        if (binding.textEncoding != "UTF-8" && binding.textEncoding != "GBK")
        {
            diagnostics.Error("source_layout.invalid_text_encoding",
                "text_encoding must be UTF-8 or GBK", binding.declarationSpan);
            return false;
        }
    }
    if (name == properties.end() || pattern == properties.end()
        || contentType == properties.end())
    {
        diagnostics.Error(
            "source_layout.missing_property",
            "source binding requires name, pattern and content_type",
            binding.declarationSpan
        );
        return false;
    }
    binding.name = ScalarText(*name->second);
    binding.pattern = ScalarText(*pattern->second);
    binding.contentType = ScalarText(*contentType->second);
    if (binding.name.empty() || binding.pattern.empty()
        || binding.contentType.empty()
        || binding.pattern.front() == '/'
        || binding.pattern.find("..") != std::string::npos
        || binding.pattern.find('\\') != std::string::npos)
    {
        diagnostics.Error(
            "source_layout.invalid_binding",
            "source binding has an empty name/type or invalid relative pattern",
            binding.declarationSpan
        );
        return false;
    }
    binding.pattern = FileCatalog::NormalizeVirtualPath(binding.pattern);
    std::set<std::string> patterns{binding.pattern};
    for (const Entry* alias : aliases)
    {
        std::string patternAlias = ScalarText(*alias->value);
        if (patternAlias.empty() || patternAlias.front() == '/'
            || patternAlias.find("..") != std::string::npos
            || patternAlias.find('\\') != std::string::npos)
        {
            diagnostics.Error("source_layout.invalid_binding",
                "pattern_alias must be a nonempty relative pattern",
                ConvertSyntaxSpan(alias->span));
            return false;
        }
        patternAlias = FileCatalog::NormalizeVirtualPath(patternAlias);
        if (!patterns.emplace(patternAlias).second)
        {
            diagnostics.Error("source_layout.duplicate_property",
                "source binding pattern is declared twice: " + patternAlias,
                ConvertSyntaxSpan(alias->span));
            return false;
        }
        binding.patternAliases.push_back(std::move(patternAlias));
    }
    if (const auto priority = properties.find("priority");
        priority != properties.end())
    {
        const std::string text = ScalarText(*priority->second);
        const auto parsed = std::from_chars(
            text.data(), text.data() + text.size(), binding.priority
        );
        if (parsed.ec != std::errc{}
            || parsed.ptr != text.data() + text.size())
        {
            diagnostics.Error(
                "source_layout.invalid_priority",
                "source binding priority must be an integer",
                ConvertSyntaxSpan(priority->second->span)
            );
            return false;
        }
    }
    if (const auto mode = properties.find("mode");
        mode != properties.end())
    {
        const std::string text = ScalarText(*mode->second);
        if (text == "tokens")
        {
            binding.mode = NativeSourceMode::Tokens;
        }
        else if (text == "document_or_tokens")
        {
            binding.mode = NativeSourceMode::DocumentOrTokens;
        }
        else if (text != "document")
        {
            diagnostics.Error(
                "source_layout.invalid_mode",
                "source binding mode must be document, tokens or document_or_tokens",
                ConvertSyntaxSpan(mode->second->span)
            );
            return false;
        }
    }
    if ((!binding.interactions.empty() || binding.state)
        && binding.mode == NativeSourceMode::Tokens)
    {
        diagnostics.Error(
            "source_layout.interaction_requires_document",
            "structured extraction requires document or document_or_tokens mode",
            binding.declarationSpan
        );
        return false;
    }
    std::set<std::vector<std::string>> interactionPaths;
    for (const NativeInteractionLayout& layout : binding.interactions)
    {
        if (!interactionPaths.emplace(layout.itemPath).second)
        {
            diagnostics.Error(
                "source_layout.duplicate_interaction_path",
                "interaction item_path is declared twice",
                binding.declarationSpan
            );
            return false;
        }
    }
    std::set<std::pair<std::string, std::string>> operatorNames;
    for (const NativeOperatorDeclaration& declared : binding.operators)
    {
        const std::string family = declared.role == "predicate"
                || declared.role == "predicate_scope"
            ? "predicate" : "effect";
        std::string operatorName = declared.name;
        std::transform(
            operatorName.begin(), operatorName.end(), operatorName.begin(),
            [](unsigned char character)
            {
                return static_cast<char>(std::tolower(character));
            }
        );
        if (!operatorNames.emplace(
                family, std::move(operatorName)).second)
        {
            diagnostics.Error(
                "source_layout.duplicate_operator",
                "operator name and role are declared twice",
                declared.declarationSpan
            );
            return false;
        }
    }
    return true;
}

void CollectInteractionEntries(
    const Node& parent,
    const std::vector<std::string>& path,
    std::size_t depth,
    bool caseInsensitive,
    std::vector<const Entry*>& entries
)
{
    for (const Entry& entry : parent.entries)
    {
        if (!entry.key || !entry.relation
            || *entry.relation != syntax::RelationOperator::Assign
            || !entry.value || entry.value->kind != NodeKind::Block
            || (path[depth] != "*" && !KeyEquals(
                entry.key->text, path[depth], caseInsensitive)))
        {
            continue;
        }
        if (depth + 1 == path.size())
        {
            entries.push_back(&entry);
        }
        else
        {
            CollectInteractionEntries(
                *entry.value, path, depth + 1, caseInsensitive, entries
            );
        }
    }
}

NativeInteractionFieldRole FieldRole(
    std::string_view key,
    const NativeInteractionLayout& layout
)
{
    const auto contains = [key, &layout](
        const std::vector<std::string>& fields)
    {
        return std::any_of(
            fields.begin(), fields.end(),
            [key, &layout](const std::string& field)
            {
                return KeyEquals(key, field, layout.caseInsensitive);
            }
        );
    };
    if (contains(layout.predicateFields))
    {
        return NativeInteractionFieldRole::Predicate;
    }
    if (contains(layout.effectFields))
    {
        return NativeInteractionFieldRole::Effect;
    }
    if (contains(layout.choiceFields))
    {
        return NativeInteractionFieldRole::Choice;
    }
    return NativeInteractionFieldRole::Data;
}

NativePredicate BuildPredicate(
    const Entry& entry,
    const NativeInteractionLayout& layout,
    bool fieldRoot = false
)
{
    NativePredicate predicate;
    predicate.entry = &entry;
    if (!entry.value || entry.value->kind != NodeKind::Block)
    {
        return predicate;
    }
    const std::string_view key = entry.key
        ? entry.key->text : std::string_view{};
    if (fieldRoot || (!layout.logicalAll.empty()
        && KeyEquals(key, layout.logicalAll, layout.caseInsensitive)))
    {
        predicate.kind = NativePredicateKind::All;
    }
    else if (!layout.logicalAny.empty()
        && KeyEquals(key, layout.logicalAny, layout.caseInsensitive))
    {
        predicate.kind = NativePredicateKind::Any;
    }
    else if (!layout.logicalNot.empty()
        && KeyEquals(key, layout.logicalNot, layout.caseInsensitive))
    {
        predicate.kind = NativePredicateKind::Not;
        NativePredicate all;
        all.kind = NativePredicateKind::All;
        all.entry = &entry;
        for (const Entry& child : entry.value->entries)
        {
            all.children.push_back(BuildPredicate(child, layout));
        }
        predicate.children.push_back(std::move(all));
        return predicate;
    }
    else
    {
        for (const Entry& child : entry.value->entries)
        {
            predicate.children.push_back(BuildPredicate(child, layout));
        }
        return predicate;
    }
    for (const Entry& child : entry.value->entries)
    {
        predicate.children.push_back(BuildPredicate(child, layout));
    }
    return predicate;
}

NativeInteractionChoice ExtractChoice(
    const Entry& entry,
    const NativeInteractionLayout& layout
)
{
    NativeInteractionChoice choice;
    choice.entry = &entry;
    if (!entry.value || entry.value->kind != NodeKind::Block) return choice;
    std::size_t identityCount = 0;
    for (const Entry& field : entry.value->entries)
    {
        const bool identity = field.key && !layout.choiceIdentityField.empty()
            && KeyEquals(field.key->text, layout.choiceIdentityField,
                layout.caseInsensitive);
        bool data = identity;
        for (const std::string& name : layout.choiceDataFields)
        {
            data = data || (field.key && KeyEquals(field.key->text, name,
                layout.caseInsensitive));
        }
        NativeInteractionField projected;
        projected.entry = &field;
        projected.role = data ? NativeInteractionFieldRole::Data
            : NativeInteractionFieldRole::Effect;
        choice.fields.push_back(std::move(projected));
        if (identity)
        {
            ++identityCount;
            if (field.relation && *field.relation == syntax::RelationOperator::Assign
                && field.value && field.value->kind == NodeKind::Scalar)
            {
                choice.identity = ScalarText(*field.value);
            }
        }
    }
    choice.identityValid = identityCount == 1 && !choice.identity.empty();
    return choice;
}

void ExtractInteractions(
    NativeSourceDocument& document,
    const NativeInteractionLayout& layout,
    DiagnosticBag& diagnostics
)
{
    std::vector<const Entry*> entries;
    CollectInteractionEntries(
        document.syntax.root, layout.itemPath, 0,
        layout.caseInsensitive, entries
    );
    for (const Entry* entry : entries)
    {
        NativeInteraction interaction;
        interaction.entry = entry;
        interaction.choiceDataFields = layout.choiceDataFields;
        interaction.layout = layout;
        bool hasRole = false;
        if (layout.identityFromKey)
        {
            interaction.identity = std::string(entry->key->text);
        }
        for (const Entry& field : entry->value->entries)
        {
            if (!layout.identityFromKey && field.key
                && KeyEquals(
                    field.key->text, layout.identityField,
                    layout.caseInsensitive)
                && field.relation
                && *field.relation == syntax::RelationOperator::Assign
                && field.value && field.value->kind == NodeKind::Scalar
                && interaction.identity.empty())
            {
                interaction.identity = ScalarText(*field.value);
            }
            NativeInteractionField boundField;
            boundField.role = field.key
                ? FieldRole(field.key->text, layout)
                : NativeInteractionFieldRole::Data;
            boundField.entry = &field;
            hasRole = hasRole
                || boundField.role != NativeInteractionFieldRole::Data;
            if (boundField.role == NativeInteractionFieldRole::Predicate)
            {
                boundField.predicate = BuildPredicate(field, layout, true);
            }
            if (boundField.role == NativeInteractionFieldRole::Choice)
            {
                interaction.choices.push_back(ExtractChoice(field, layout));
            }
            interaction.fields.push_back(std::move(boundField));
        }
        if (layout.requireRole && !hasRole)
        {
            continue;
        }
        if (interaction.identity.empty())
        {
            diagnostics.Warning(
                "native_source.interaction_missing_identity",
                "interaction has no identity; its syntax is retained",
                ConvertSyntaxSpan(entry->span)
            );
        }
        document.interactions.push_back(std::move(interaction));
    }
}

bool ParseStateDate(
    std::string_view key,
    NativeStateDate& output
)
{
    const std::size_t firstDot = key.find('.');
    const std::size_t secondDot = firstDot == std::string_view::npos
        ? firstDot : key.find('.', firstDot + 1);
    if (firstDot == std::string_view::npos
        || secondDot == std::string_view::npos
        || key.find('.', secondDot + 1) != std::string_view::npos)
    {
        return false;
    }
    const auto parsePart = [](std::string_view part, std::uint32_t& value)
    {
        if (part.empty()) return false;
        const auto parsed = std::from_chars(
            part.data(), part.data() + part.size(), value
        );
        return parsed.ec == std::errc{}
            && parsed.ptr == part.data() + part.size();
    };
    return parsePart(key.substr(0, firstDot), output.year)
        && parsePart(
            key.substr(firstDot + 1, secondDot - firstDot - 1),
            output.month)
        && parsePart(key.substr(secondDot + 1), output.day)
        && IsValidNativeStateDate(output);
}

bool ExtractState(
    NativeSourceDocument& document,
    const NativeStateLayout& layout,
    DiagnosticBag& diagnostics
)
{
    NativeStateTimeline state;
    if (!layout.identitySourceField.empty())
    {
        bool found = false;
        for (const Entry& entry : document.syntax.root.entries)
        {
            if (!entry.key
                || entry.key->text != layout.identitySourceField) continue;
            if (found)
            {
                diagnostics.Error(
                    "native_source.state_identity_duplicate",
                    "state subject identity is assigned more than once",
                    ConvertSyntaxSpan(entry.span)
                );
                return false;
            }
            if (!entry.relation
                || *entry.relation != syntax::RelationOperator::Assign
                || !entry.value || entry.value->kind != NodeKind::Scalar)
            {
                diagnostics.Error(
                    "native_source.state_identity_invalid",
                    "state subject identity must be a scalar assignment",
                    ConvertSyntaxSpan(entry.span)
                );
                return false;
            }
            state.subjectKey = ScalarText(*entry.value);
            found = true;
        }
        if (!found || state.subjectKey.empty())
        {
            diagnostics.Error(
                "native_source.state_identity_missing",
                "state subject identity field is missing or empty",
                ConvertSyntaxSpan(document.syntax.root.span)
            );
            return false;
        }
    }
    else
    {
        const std::string_view path = document.source.PhysicalPath();
        const std::size_t slash = path.find_last_of("/\\");
        const std::string_view filename = path.substr(
            slash == std::string_view::npos ? 0 : slash + 1
        );
        const std::size_t extension = filename.find_last_of('.');
        const std::string_view stem = filename.substr(0, extension);
        std::size_t prefixLength = layout.identityPrefixBytes;
        if (layout.identityFilenameInteger)
        {
            prefixLength = 0;
            while (prefixLength < stem.size() && stem[prefixLength] >= '0' && stem[prefixLength] <= '9') ++prefixLength;
            if (prefixLength == 0 || (prefixLength < stem.size()
                && stem[prefixLength] != ' ' && stem[prefixLength] != '\t' && stem[prefixLength] != '-'))
            {
                diagnostics.Error("native_source.state_identity_missing", "source filename does not start with a delimited unsigned integer", ConvertSyntaxSpan(document.syntax.root.span));
                return false;
            }
        }
        if (stem.size() < prefixLength)
        {
            diagnostics.Error(
                "native_source.state_identity_missing",
                "source filename is shorter than state identity prefix",
                ConvertSyntaxSpan(document.syntax.root.span)
            );
            return false;
        }
        state.subjectKey = std::string(stem.substr(
            0, prefixLength
        ));
    }
    state.layout = layout;
    for (const Entry& entry : document.syntax.root.entries)
    {
        if (!entry.key || !entry.relation
            || *entry.relation != syntax::RelationOperator::Assign
            || !entry.value)
        {
            diagnostics.Warning(
                "native_source.state_unassigned_entry",
                "state entry has no named assignment; syntax is retained",
                ConvertSyntaxSpan(entry.span)
            );
            state.entries.push_back({&entry, std::nullopt});
            continue;
        }
        NativeStateDate date;
        if (ParseStateDate(entry.key->text, date))
        {
            if (entry.value->kind != NodeKind::Block)
            {
                diagnostics.Error(
                    "native_source.state_date_block_required",
                    "dated state entries require a block",
                    ConvertSyntaxSpan(entry.span)
                );
                return false;
            }
            for (const Entry& assignment : entry.value->entries)
            {
                if (!assignment.key || !assignment.relation
                    || *assignment.relation
                        != syntax::RelationOperator::Assign
                    || !assignment.value)
                {
                    diagnostics.Warning(
                        "native_source.state_unassigned_entry",
                        "dated state entry has no named assignment; syntax is retained",
                        ConvertSyntaxSpan(assignment.span)
                    );
                }
                state.entries.push_back({&assignment, date});
            }
        }
        else
        {
            if (!entry.key->text.empty()
                && std::isdigit(static_cast<unsigned char>(
                    entry.key->text.front()))
                && entry.key->text.find('.') != std::string_view::npos)
            {
                diagnostics.Error(
                    "native_source.state_date_invalid",
                    "numeric dotted state key is not a valid ymd_dots date",
                    ConvertSyntaxSpan(entry.key->span)
                );
                return false;
            }
            state.entries.push_back({&entry, std::nullopt});
        }
    }
    document.state = std::move(state);
    return true;
}

bool ParseSourceLayout(
    const SourceBuffer& source,
    DiagnosticBag& diagnostics,
    ParseArtifact& artifact
)
{
    syntax::ParseResult parsed = syntax::ParseStructuredText(
        source.Bytes(), source.Id()
    );
    for (const syntax::Diagnostic& issue : parsed.diagnostics)
    {
        diagnostics.Error(
            issue.code,
            issue.message,
            ConvertSyntaxSpan(issue.span)
        );
    }
    if (!parsed.Succeeded())
    {
        return false;
    }
    const Node& root = parsed.document.root;
    if (root.entries.size() != 1
        || !root.entries.front().key
        || root.entries.front().key->text != "source_layout"
        || !root.entries.front().relation
        || *root.entries.front().relation != syntax::RelationOperator::Assign
        || !root.entries.front().value
        || root.entries.front().value->kind != NodeKind::Block)
    {
        diagnostics.Error(
            "source_layout.expected_root",
            "source layout requires one source_layout block",
            ConvertSyntaxSpan(root.span)
        );
        return false;
    }
    std::vector<NativeSourceBinding> bindings;
    for (const Entry& entry : root.entries.front().value->entries)
    {
        NativeSourceBinding binding;
        if (!ReadBinding(entry, binding, diagnostics))
        {
            return false;
        }
        bindings.push_back(std::move(binding));
    }
    artifact.value = std::move(bindings);
    return true;
}

bool ParseNativeSource(
    const SourceBuffer& source,
    const NativeSourceBinding& binding,
    DiagnosticBag& diagnostics,
    ParseArtifact& artifact
)
{
    auto document = std::make_shared<NativeSourceDocument>();
    document->source = source;
    document->bindingName = binding.name;
    document->contentType = binding.contentType;
    document->stateLayout = binding.state;
    document->definitionLayouts = binding.definitions;
    document->operators = binding.operators;
    std::vector<std::size_t> originalOffsets;
    if (!DecodeSourceText(document->source.Bytes(), binding.textEncoding,
            document->decodedBytes, originalOffsets))
    {
        diagnostics.Error("native_source.text_decode_failed",
            "declared text encoding is invalid or unsupported on this platform",
            {{source.Id(), 0, 1, 1}, {source.Id(), 0, 1, 1}});
        diagnostics.Note("native_source.text_encoding_declaration",
            "text encoding is declared here", binding.declarationSpan);
        return false;
    }
    const std::string_view parseBytes = binding.textEncoding.empty()
        ? document->source.Bytes() : std::string_view(document->decodedBytes);
    syntax::ParseResult parsed = syntax::ParseStructuredText(
        parseBytes,
        document->source.Id(),
        binding.mode == NativeSourceMode::Tokens
            ? syntax::ParseMode::TokensOnly
            : syntax::ParseMode::Document
    );
    RestoreSourceLocations(parsed, document->source.Bytes(), originalOffsets);
    if (!parsed.Succeeded()
        && binding.mode == NativeSourceMode::DocumentOrTokens)
    {
        document->structuralIssues = std::move(parsed.diagnostics);
        parsed = syntax::ParseStructuredText(
            parseBytes,
            document->source.Id(),
            syntax::ParseMode::TokensOnly
        );
        RestoreSourceLocations(parsed, document->source.Bytes(), originalOffsets);
        if (parsed.Succeeded())
        {
            for (const syntax::Diagnostic& issue
                : document->structuralIssues)
            {
                diagnostics.Warning(
                    "native_source.structure_recovered",
                    issue.message,
                    ConvertSyntaxSpan(issue.span)
                );
            }
        }
    }
    for (const syntax::Diagnostic& issue : parsed.diagnostics)
    {
        diagnostics.Error(
            issue.code,
            issue.message,
            ConvertSyntaxSpan(issue.span)
        );
    }
    if (!parsed.Succeeded())
    {
        return false;
    }
    document->structured = binding.mode != NativeSourceMode::Tokens
        && document->structuralIssues.empty();
    document->syntax = std::move(parsed.document);
    if (document->structured)
    {
        for (const NativeInteractionLayout& layout : binding.interactions)
        {
            ExtractInteractions(*document, layout, diagnostics);
        }
        std::stable_sort(
            document->interactions.begin(),
            document->interactions.end(),
            [](const NativeInteraction& left, const NativeInteraction& right)
            {
                return left.entry->span.begin.offset
                    < right.entry->span.begin.offset;
            }
        );
        if (binding.state
            && !ExtractState(*document, *binding.state, diagnostics))
        {
            return false;
        }
    }
    artifact.value = std::move(document);
    return true;
}

}

NativePredicate BuildNativePredicate(
    const syntax::Entry& entry,
    const NativeInteractionLayout& layout,
    bool fieldRoot
)
{
    return BuildPredicate(entry, layout, fieldRoot);
}

std::optional<NativeStateSelection> SelectNativeStateEntries(
    const NativeStateTimeline& timeline,
    NativeStateDate asOf
)
{
    if (!IsValidNativeStateDate(asOf)) return std::nullopt;
    const auto dateKey = [](const NativeStateDate& date)
    {
        return std::tuple(date.year, date.month, date.day);
    };
    NativeStateSelection selected;
    for (const NativeStateEntry& entry : timeline.entries)
    {
        if (!entry.date)
        {
            selected.undated.push_back(&entry);
        }
        else if (dateKey(*entry.date) <= dateKey(asOf))
        {
            selected.dated.push_back(&entry);
        }
    }
    std::stable_sort(
        selected.dated.begin(), selected.dated.end(),
        [&dateKey](const NativeStateEntry* left,
                   const NativeStateEntry* right)
        {
            return dateKey(*left->date) < dateKey(*right->date);
        }
    );
    return selected;
}

bool RegisterSourceLayoutFrontend(
    TemplateRegistry& templates,
    ParserRegistry& parsers
)
{
    FileTemplate fileTemplate;
    fileTemplate.id = kSourceLayoutTemplate;
    fileTemplate.name = "source_layout";
    fileTemplate.pattern = "**/*.dsource";
    fileTemplate.parser = kSourceLayoutParser;
    fileTemplate.priority = 1000;
    ParserDescriptor parser;
    parser.id = kSourceLayoutParser;
    parser.name = "source_layout";
    parser.outputType = kSourceLayoutDocumentType;
    parser.parseSource = ParseSourceLayout;
    return templates.Register(std::move(fileTemplate))
        && parsers.Register(std::move(parser));
}

bool RegisterNativeSourceBindings(
    const std::vector<NativeSourceBinding>& bindings,
    TemplateRegistry& templates,
    ParserRegistry& parsers,
    DiagnosticBag& diagnostics
)
{
    for (const NativeSourceBinding& binding : bindings)
    {
        const TemplateId templateId = hash_register::HashSymbol(
            "native_source.template", binding.name
        );
        const ParserId parserId = hash_register::HashSymbol(
            "native_source.parser", binding.name
        );
        FileTemplate fileTemplate;
        fileTemplate.id = templateId;
        fileTemplate.name = binding.name;
        fileTemplate.pattern = binding.pattern;
        fileTemplate.parser = parserId;
        fileTemplate.priority = binding.priority;
        ParserDescriptor descriptor;
        descriptor.id = parserId;
        descriptor.name = binding.name;
        descriptor.outputType = hash_register::HashSymbol(
            "native_source.content_type", binding.contentType
        );
        descriptor.parseSource = [binding](
            const SourceBuffer& source,
            DiagnosticBag& parseDiagnostics,
            ParseArtifact& artifact
        )
        {
            return ParseNativeSource(
                source, binding, parseDiagnostics, artifact
            );
        };
        if (!templates.Register(std::move(fileTemplate))
            || !parsers.Register(std::move(descriptor)))
        {
            diagnostics.Error(
                "source_layout.binding_registration_failed",
                "duplicate or invalid source binding: " + binding.name,
                binding.declarationSpan
            );
            return false;
        }
        for (const std::string& alias : binding.patternAliases)
        {
            FileTemplate aliasTemplate;
            aliasTemplate.id = hash_register::HashSymbol("native_source.pattern",
                std::to_string(binding.name.size()) + ":" + binding.name + alias);
            aliasTemplate.name = binding.name;
            aliasTemplate.pattern = alias;
            aliasTemplate.parser = parserId;
            aliasTemplate.priority = binding.priority;
            if (!templates.Register(std::move(aliasTemplate)))
            {
                diagnostics.Error("source_layout.binding_registration_failed",
                    "duplicate or invalid source pattern alias: " + alias,
                    binding.declarationSpan);
                return false;
            }
        }
    }
    return true;
}

}
