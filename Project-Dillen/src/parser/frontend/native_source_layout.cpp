#include "native_source_layout.hpp"
#include "delimited_source.hpp"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <functional>
#include <initializer_list>
#include <limits>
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
    if (encoding != "GBK" && encoding != "windows-1252") return false;
#ifdef _WIN32
    const unsigned codePage = encoding == "windows-1252" ? 1252 : 936;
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
        const std::size_t count = codePage == 936 && first >= 0x81 && first <= 0xfe ? 2 : 1;
        if (bytes.size() - offset < count) return false;
        wchar_t wide[2]{};
        const int wideCount = MultiByteToWideChar(
            codePage, MB_ERR_INVALID_CHARS, bytes.data() + offset,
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
    bool admissionDeclared = false;
    bool roleRuleDeclared = false;
    for (const Entry& property : entry.value->entries)
    {
        if (property.key && property.key->text == "context_input")
        {
            NativeInteractionLayout::ContextInput input;
            input.sourceSpan = ConvertSyntaxSpan(property.span);
            std::map<std::string, std::string> fields;
            bool valid = property.relation && *property.relation == syntax::RelationOperator::Assign
                && property.value && property.value->kind == NodeKind::Block;
            if (valid)
                for (const auto& field : property.value->entries)
                {
                    if (!field.key || !field.relation || *field.relation != syntax::RelationOperator::Assign
                        || !field.value || field.value->kind != NodeKind::Scalar
                        || (field.key->text != "name" && field.key->text != "kind")
                        || !fields.emplace(std::string(field.key->text), ScalarText(*field.value)).second)
                        valid = false;
                }
            input.name = fields["name"];
            input.kind = fields["kind"];
            const std::set<std::string> kinds{"integer", "decimal", "boolean", "string", "reference", "object", "list"};
            if (!valid || fields.size() != 2 || input.name.empty() || !kinds.count(input.kind)
                || std::any_of(layout.contextInputs.begin(), layout.contextInputs.end(),
                    [&](const auto& previous) { return previous.name == input.name; }))
            {
                diagnostics.Error("source_layout.invalid_context_input",
                    "context_input requires a unique name and an explicit value kind", input.sourceSpan);
                return false;
            }
            layout.contextInputs.push_back(std::move(input));
            continue;
        }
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
        if (key == "select_identity")
        {
            if (std::find(layout.selectedIdentities.begin(), layout.selectedIdentities.end(), value) != layout.selectedIdentities.end())
            {
                diagnostics.Error("source_layout.duplicate_property", "interaction identity selection is repeated", ConvertSyntaxSpan(property.span));
                return false;
            }
            layout.selectedIdentities.push_back(value);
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
        if (key == "metadata_profile")
        {
            if (!layout.metadataProfile.empty())
            {
                diagnostics.Error("source_layout.duplicate_property", "metadata_profile is declared twice",
                    ConvertSyntaxSpan(property.span));
                return false;
            }
            layout.metadataProfile = value;
            continue;
        }
        if (key == "choice_identity")
        {
            if (!layout.choiceIdentityField.empty() || value.rfind("field:", 0) != 0
                || value.size() == 6 || std::string_view(value).substr(6) == NativeInteractionLayout::choiceIndexSuffix)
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
            layout.commitPredicateFields.push_back(value);
            continue;
        }
        if (key == "empty_predicate_true")
        {
            layout.emptyPredicateTrueFields.push_back(value);
            continue;
        }
        if (key == "missing_predicate_true")
        {
            layout.missingPredicateTrueFields.push_back(value);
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
            || key == "logical_not" || key == "logical_none")
        {
            std::string& target = key == "logical_all"
                ? layout.logicalAll
                : key == "logical_any"
                    ? layout.logicalAny
                    : key == "logical_not" ? layout.logicalNot : layout.logicalNone;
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
        if (key == "admit_on_schedule")
        {
            if (admissionDeclared || (value != "yes" && value != "no"))
            {
                diagnostics.Error("source_layout.invalid_admission",
                    "admit_on_schedule must be a single yes or no", ConvertSyntaxSpan(property.span));
                return false;
            }
            admissionDeclared = true;
            layout.admitOnSchedule = value == "yes";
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
        || ((!layout.contextRoles.empty() || !layout.contextInputs.empty()) && layout.subjectEntityType.empty()))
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
    for (std::size_t index = 0; index < layout.commitPredicateFields.size(); ++index)
    {
        const auto& field = layout.commitPredicateFields[index];
        if (std::none_of(layout.predicateFields.begin(), layout.predicateFields.end(),
                [&layout, &field](const auto& name) { return KeyEquals(name, field, layout.caseInsensitive); })
            || std::any_of(layout.commitPredicateFields.begin(), layout.commitPredicateFields.begin() + index,
                [&layout, &field](const auto& name) { return KeyEquals(name, field, layout.caseInsensitive); }))
        {
            diagnostics.Error("source_layout.invalid_commit_predicate",
                "commit_predicate must name distinct declared predicate fields", ConvertSyntaxSpan(entry.span));
            return false;
        }
    }
    if (layout.unguardedInvocationField.empty() != layout.unguardedInvocationValue.empty()
        || (!layout.unguardedInvocationField.empty()
            && (layout.commitPredicateFields.size() != 1
                || std::any_of(roleFields.begin(), roleFields.end(), [&layout](const auto& field) {
                    return KeyEquals(field, layout.unguardedInvocationField, layout.caseInsensitive);
                }))))
    {
        diagnostics.Error("source_layout.invalid_commit_predicate",
            "unguarded invocation requires a declared commit predicate and a separate data field/value pair",
            ConvertSyntaxSpan(entry.span));
        return false;
    }
    for (std::size_t index = 0; index < layout.emptyPredicateTrueFields.size(); ++index)
    {
        const auto& field = layout.emptyPredicateTrueFields[index];
        if (std::none_of(layout.predicateFields.begin(), layout.predicateFields.end(),
                [&layout, &field](const auto& name) { return KeyEquals(name, field, layout.caseInsensitive); })
            || std::any_of(layout.emptyPredicateTrueFields.begin(), layout.emptyPredicateTrueFields.begin() + index,
                [&layout, &field](const auto& name) { return KeyEquals(name, field, layout.caseInsensitive); }))
        {
            diagnostics.Error("source_layout.invalid_empty_predicate", "empty_predicate_true must name distinct declared predicate fields", ConvertSyntaxSpan(entry.span));
            return false;
        }
    }
    for (std::size_t index = 0; index < layout.missingPredicateTrueFields.size(); ++index)
    {
        const auto& field = layout.missingPredicateTrueFields[index];
        if (std::none_of(layout.predicateFields.begin(), layout.predicateFields.end(),
                [&layout, &field](const auto& name) { return KeyEquals(name, field, layout.caseInsensitive); })
            || std::any_of(layout.missingPredicateTrueFields.begin(), layout.missingPredicateTrueFields.begin() + index,
                [&layout, &field](const auto& name) { return KeyEquals(name, field, layout.caseInsensitive); }))
        {
            diagnostics.Error("source_layout.invalid_missing_predicate",
                "missing_predicate_true must name distinct declared predicate fields", ConvertSyntaxSpan(entry.span));
            return false;
        }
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
        &layout.logicalAll, &layout.logicalAny, &layout.logicalNot, &layout.logicalNone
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
                    && part.first != "identity_component" && part.first != "identity_field" && part.first != "case_insensitive"
                    && part.first != "transition_component" && part.first != "transition_field"
                    && part.first != "missing_target")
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
            relation.transitionComponent = relationProperties["transition_component"];
            relation.transitionField = relationProperties["transition_field"];
            const auto& caseRule = relationProperties["case_insensitive"];
            if (relation.sourceName.empty() || relation.relationName.empty() || relation.entityType.empty()
                || relation.identityComponent.empty() || relation.identityField.empty()
                || relation.transitionComponent.empty() != relation.transitionField.empty()
                || (!relation.transitionComponent.empty() && relation.operation != "set")
                || (relation.direction != "incoming" && relation.direction != "outgoing")
                || (relation.operation != "set" && relation.operation != "add" && relation.operation != "remove")
                || (!caseRule.empty() && caseRule != "yes" && caseRule != "no"))
            {
                diagnostics.Error("source_layout.invalid_state_relation", "invalid state relation declaration", ConvertSyntaxSpan(property.span));
                return false;
            }
            relation.caseInsensitive = caseRule == "yes";
            const auto& missingTarget = relationProperties["missing_target"];
            if (!missingTarget.empty() && missingTarget != "error" && missingTarget != "report")
            {
                diagnostics.Error("source_layout.invalid_state_relation", "missing_target must be error or report", ConvertSyntaxSpan(property.span));
                return false;
            }
            relation.reportMissingTarget = missingTarget == "report";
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
            std::vector<std::string> replayGroups;
            for (const Entry& part : property.value->entries)
            {
                if (part.key && part.key->text == "replay_group" && part.relation == syntax::RelationOperator::Assign
                    && part.value && part.value->kind == NodeKind::Scalar && !ScalarText(*part.value).empty())
                {
                    replayGroups.push_back(ScalarText(*part.value));
                    continue;
                }
                if (!part.key || !part.relation
                    || *part.relation
                        != syntax::RelationOperator::Assign
                    || !part.value
                    || part.value->kind != NodeKind::Scalar
                    || (part.key->text != "source"
                        && part.key->text != "source_alias"
                        && part.key->text != "component"
                        && part.key->text != "target"
                        && part.key->text != "member"
                        && part.key->text != "member_kind"
                        && part.key->text != "operation"
                        && part.key->text != "member_value"
                        && part.key->text != "record_date_member"
                        && part.key->text != "record_value_member"
                        && part.key->text != "replay_content_type"
                        && part.key->text != "replay_effect"
                        && part.key->text != "replay_after"
                        && part.key->text != "reference_kind"
                        && part.key->text != "reference_type"
                        && part.key->text != "reference_prefix"
                        && part.key->text != "identity_component"
                        && part.key->text != "identity_field"
                        && part.key->text != "missing_target"
                        && part.key->text != "case_insensitive")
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
            const auto& member = fieldProperties["member"];
            const auto& memberKind = fieldProperties["member_kind"];
            const auto operation = fieldProperties.count("operation") ? fieldProperties["operation"] : "assign";
            const bool hasValue = fieldProperties.count("member_value") != 0;
            const auto& referenceKind = fieldProperties["reference_kind"];
            const auto& referenceType = fieldProperties["reference_type"];
            const auto& referencePrefix = fieldProperties["reference_prefix"];
            const auto& identityComponent = fieldProperties["identity_component"];
            const auto& identityField = fieldProperties["identity_field"];
            const auto& caseRule = fieldProperties["case_insensitive"];
            const auto& missingTarget = fieldProperties["missing_target"];
            if ((!missingTarget.empty() && missingTarget != "error" && missingTarget != "report")
                || (!missingTarget.empty() && (referenceKind.empty() || member.empty())))
            {
                diagnostics.Error("source_layout.invalid_state_reference", "missing_target requires a Reference Object member and error or report", ConvertSyntaxSpan(property.span));
                return false;
            }
            if ((!caseRule.empty() && caseRule != "yes" && caseRule != "no")
                || (referenceKind.empty() && (!referenceType.empty() || !referencePrefix.empty()
                    || !identityComponent.empty() || !identityField.empty() || !caseRule.empty()))
                || (!referenceKind.empty() && (referenceType.empty() || operation != "assign"
                    || (!member.empty() && memberKind != "reference")))
                || (referenceKind == "entity" && (identityComponent.empty() || identityField.empty() || !referencePrefix.empty()))
                || (referenceKind == "static_definition" && (!identityComponent.empty() || !identityField.empty() || !caseRule.empty()))
                || (!referenceKind.empty() && referenceKind != "entity" && referenceKind != "static_definition")
                || (memberKind == "reference" && referenceKind.empty()))
            {
                diagnostics.Error("source_layout.invalid_state_reference", "state Reference requires an explicit target type and compatible identity binding", ConvertSyntaxSpan(property.span));
                return false;
            }
            const auto recordDate = fieldProperties.find("record_date_member");
            const auto recordValue = fieldProperties.find("record_value_member");
            const bool recordOperation = operation == "append_record" || operation == "remove_first_record";
            if ((operation != "assign" && operation != "set_member" && operation != "erase_member"
                    && operation != "collect_by_key" && !recordOperation)
                || (operation == "collect_by_key" && (member.empty() || memberKind.empty() || memberKind == "reference"
                    || hasValue || fieldProperties.count("source_alias")))
                || (recordDate != fieldProperties.end() && (operation != "append_record" || recordDate->second.empty()))
                || (recordValue != fieldProperties.end() && (!recordOperation || recordValue->second.empty()
                    || (recordDate != fieldProperties.end() && recordDate->second == recordValue->second)))
                || (operation == "remove_first_record" && recordValue == fieldProperties.end())
                || (recordOperation && (!member.empty() || !memberKind.empty() || hasValue))
                || (!memberKind.empty() && memberKind != "integer" && memberKind != "decimal"
                    && memberKind != "boolean" && memberKind != "string" && memberKind != "reference")
                || (operation == "assign" && (member.empty() != memberKind.empty() || hasValue))
                || (operation == "set_member" && (!member.empty() || memberKind.empty() || !hasValue))
                || (operation == "erase_member" && (!member.empty() || !memberKind.empty() || hasValue)))
            {
                diagnostics.Error("source_layout.invalid_state_field", "invalid state field operation or member declaration", ConvertSyntaxSpan(property.span));
                return false;
            }
            NativeStateLayout::Field field{
                fieldProperties["source"],
                fieldProperties["component"],
                fieldProperties["target"], member, memberKind
            };
            field.operation = operation;
            if (recordValue != fieldProperties.end()) field.recordValueMember = recordValue->second;
            if (!replayGroups.empty() || fieldProperties.count("replay_content_type") || fieldProperties.count("replay_after") || fieldProperties.count("replay_effect"))
            {
                if (operation != "append_record" || field.recordValueMember.empty() || replayGroups.empty()
                    || fieldProperties["replay_content_type"].empty() || fieldProperties["replay_after"].empty() || fieldProperties["replay_effect"].empty())
                {
                    diagnostics.Error("source_layout.invalid_record_replay", "record replay requires scalar append, source type, ordered groups, effect and initialization phase", ConvertSyntaxSpan(property.span));
                    return false;
                }
                field.replay = std::make_shared<NativeStateLayout::Field::Replay>(NativeStateLayout::Field::Replay{
                    fieldProperties["replay_content_type"], std::move(replayGroups), fieldProperties["replay_effect"], fieldProperties["replay_after"]});
            }
            const auto alias = fieldProperties.find("source_alias");
            if (alias != fieldProperties.end()
                && (alias->second.empty() || !layout.fieldAliases.emplace(alias->second, field.sourceName).second))
            {
                diagnostics.Error("source_layout.invalid_state_alias", "state field alias must be nonempty and unique", ConvertSyntaxSpan(property.span));
                return false;
            }
            if (recordDate != fieldProperties.end()) field.recordDateMember = recordDate->second;
            if (hasValue) field.memberValue = fieldProperties["member_value"];
            field.referenceKind = referenceKind;
            field.referenceType = referenceType;
            field.referencePrefix = referencePrefix;
            field.identityComponent = identityComponent;
            field.identityField = identityField;
            field.identityCaseInsensitive = caseRule == "yes";
            field.reportMissingTarget = missingTarget == "report";
            layout.fields.push_back(std::move(field));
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
            && key != "provenance_component" && key != "provenance_field"
            && key != "item_path" && key != "identity_from_key" && key != "timeline_field"
            && key != "record_definition_type" && key != "record_definition_prefix"
            && key != "date_format" && key != "precedence" && key != "invalid_dates")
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
    const auto invalidDates = properties.find("invalid_dates");
    if (invalidDates != properties.end())
    {
        if (invalidDates->second != "report" && invalidDates->second != "reject")
        {
            diagnostics.Error("source_layout.invalid_date_policy", "invalid_dates must be reject or report", ConvertSyntaxSpan(entry.span));
            return false;
        }
        layout.reportInvalidDates = invalidDates->second == "report";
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
    std::map<std::pair<std::string, std::string>, std::set<std::string>> targets;
    for (const auto& alias : layout.fieldAliases) sourceNames.emplace(alias.first);
    std::set<std::pair<std::string, std::string>> dynamicTargets;
    for (const NativeStateLayout::Field& field : layout.fields)
    {
        const auto target = std::make_pair(field.componentName, field.targetName);
        auto& members = targets[target];
        const bool dynamic = field.operation != "assign" && field.operation != "collect_by_key";
        if (!sourceNames.emplace(field.sourceName).second
            || (dynamic && !members.empty())
            || (!dynamic && (dynamicTargets.count(target)
                || (!members.empty() && (field.member.empty() || members.count("")))
                || !members.insert(field.member).second)))
        {
            diagnostics.Error(
                "source_layout.duplicate_state_field",
                "state field source and destination must be unique",
                ConvertSyntaxSpan(entry.span)
            );
            return false;
        }
        if (dynamic) dynamicTargets.insert(target);
    }
    for (const auto& relation : layout.relations)
        if (!sourceNames.emplace(relation.sourceName).second)
        {
            diagnostics.Error("source_layout.duplicate_state_field", "state source field is mapped twice", ConvertSyntaxSpan(entry.span));
            return false;
        }
    layout.relationBaseline = properties["relation_baseline"];
    layout.provenanceComponent = properties["provenance_component"];
    layout.provenanceField = properties["provenance_field"];
    if (layout.provenanceComponent.empty() != layout.provenanceField.empty()
        || (!layout.provenanceComponent.empty()
            && targets.count({layout.provenanceComponent, layout.provenanceField}))
          || (layout.provenanceComponent.empty()
              && (std::any_of(layout.relations.begin(), layout.relations.end(),
                      [](const auto& relation) { return relation.reportMissingTarget; })
                  || std::any_of(layout.fields.begin(), layout.fields.end(),
                      [](const auto& field) { return field.reportMissingTarget; }))))
    {
        diagnostics.Error("source_layout.invalid_state_provenance", "provenance requires an unmapped component/field pair; missing_target=report requires provenance", ConvertSyntaxSpan(entry.span));
        return false;
    }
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
    const auto& fromKey = properties["identity_from_key"];
    layout.itemPath = properties["item_path"];
    layout.identityFromKey = fromKey == "yes";
    layout.timelineField = properties["timeline_field"];
    layout.recordDefinitionType = properties["record_definition_type"];
    layout.recordDefinitionPrefix = properties["record_definition_prefix"];
    if ((!fromKey.empty() && fromKey != "yes" && fromKey != "no")
        || (layout.identityFromKey != !layout.itemPath.empty())
        || (!layout.itemPath.empty() && (layout.itemPath.front() == '/'
            || layout.itemPath.back() == '/' || layout.itemPath.find("//") != std::string::npos))
        || (layout.recordDefinitionType.empty() != layout.recordDefinitionPrefix.empty())
        || (!layout.recordDefinitionType.empty() && !layout.identityFromKey))
    {
        diagnostics.Error("source_layout.invalid_state_records", "record state requires item_path, key identity and an optional complete Definition selector", ConvertSyntaxSpan(entry.span));
        return false;
    }
    if (static_cast<unsigned>(!prefix.empty()) + static_cast<unsigned>(!sourceField.empty())
            + static_cast<unsigned>(!filenameToken.empty()) + static_cast<unsigned>(layout.identityFromKey) != 1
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

bool ReadAssemblyLayout(const Entry& entry, NativeAssemblyLayout& layout, DiagnosticBag& diagnostics)
{
    layout.declarationSpan = ConvertSyntaxSpan(entry.span);
    const auto reject = [&]()
    {
        diagnostics.Error("source_layout.invalid_assembly", "assembly requires explicit selector, hierarchy, components and state bindings", layout.declarationSpan);
        return false;
    };
    if (!entry.relation || *entry.relation != syntax::RelationOperator::Assign
        || !entry.value || entry.value->kind != NodeKind::Block) return reject();
    std::map<std::string, std::string> properties;
    std::map<std::string, std::string> requiredReferences;
    bool hasState = false;
    for (const auto& part : entry.value->entries)
    {
        if (!part.key || !part.relation || *part.relation != syntax::RelationOperator::Assign || !part.value) return reject();
        const std::string key(part.key->text);
        if (key == "state")
        {
            if (hasState || !ReadStateLayout(part, layout.state, diagnostics)) return reject();
            hasState = true;
        }
        else if (key == "leaf_reference")
        {
            if (part.value->kind != NodeKind::Block || part.value->entries.empty() || !requiredReferences.empty())
                return reject();
            for (const auto& field : part.value->entries)
                if (!field.key || field.relation != syntax::RelationOperator::Assign
                    || !field.value || field.value->kind != NodeKind::Scalar
                    || !requiredReferences.emplace(std::string(field.key->text), ScalarText(*field.value)).second)
                    return reject();
        }
        else if (key == "runtime_records")
        {
            if (part.value->kind != NodeKind::Block) return reject();
            NativeAssemblyLayout::RuntimeRecords records;
            std::map<std::string, std::string> values;
            for (const auto& property : part.value->entries)
            {
                if (!property.key || !property.relation || *property.relation != syntax::RelationOperator::Assign
                    || !property.value) return reject();
                const std::string name(property.key->text);
                if (name == "columns" || name == "item_columns")
                {
                    auto& columns = name == "columns" ? records.columns : records.itemColumns;
                    if (!columns.empty() || property.value->kind != NodeKind::Block
                        || property.value->entries.empty()) return reject();
                    for (const auto& column : property.value->entries)
                    {
                        if (!column.key || column.key->text.empty() || !column.relation
                            || *column.relation != syntax::RelationOperator::Assign
                            || !column.value || column.value->kind != NodeKind::Scalar) return reject();
                        const auto kind = ScalarText(*column.value);
                        if ((kind != "integer" && kind != "decimal" && kind != "boolean" && kind != "string")
                            || !columns.emplace(std::string(column.key->text), kind).second) return reject();
                    }
                }
                else if (property.value->kind != NodeKind::Scalar
                    || !values.emplace(name, ScalarText(*property.value)).second) return reject();
            }
            if (values.size() != 6 || values["source"].empty() || values["component"].empty()
                || values["target"].empty() || values["member"].empty() || values["items"].empty()
                || values["key_field"].empty() || records.columns.count(values["items"])
                || records.itemColumns.count(values["key_field"])) return reject();
            records.component = values["component"];
            records.target = values["target"];
            records.member = values["member"];
            records.items = values["items"];
            records.keyField = values["key_field"];
            if (!layout.runtimeRecords.emplace(values["source"], std::move(records)).second) return reject();
        }
        else if (key == "component")
        {
            if (part.value->kind != NodeKind::Block) return reject();
            std::map<std::string, std::string> component;
            for (const auto& field : part.value->entries)
                if (!field.key || !field.relation || *field.relation != syntax::RelationOperator::Assign
                    || !field.value || field.value->kind != NodeKind::Scalar
                    || !component.emplace(std::string(field.key->text), ScalarText(*field.value)).second) return reject();
            std::uint32_t version = 0;
            const auto& text = component["schema_version"];
            const auto parsed = std::from_chars(text.data(), text.data() + text.size(), version);
            if (component.size() != 2 || component["type"].empty() || !version
                || parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size()
                || !layout.components.emplace(component["type"], version).second) return reject();
        }
        else if (key == "node")
        {
            if (part.value->kind != NodeKind::Scalar) return reject();
            const auto name = ScalarText(*part.value);
            if (name.empty() || std::find(layout.nodes.begin(), layout.nodes.end(), name) != layout.nodes.end()) return reject();
            layout.nodes.push_back(name);
        }
        else
        {
            if (part.value->kind != NodeKind::Scalar
                || (key != "selector_binding" && key != "selector_field" && key != "directory"
                    && key != "name_prefix" && key != "kind_field" && key != "root_kind"
                    && key != "parent_relation" && key != "subject_relation" && key != "unavailable_source")
                || !properties.emplace(key, ScalarText(*part.value)).second) return reject();
        }
    }
    if (properties.count("unavailable_source"))
    {
        const auto policy = properties.at("unavailable_source");
        if (policy != "error" && policy != "report") return reject();
        layout.reportUnavailableSource = policy == "report";
        properties.erase("unavailable_source");
    }
    if (properties.size() != 8 || !hasState || layout.nodes.empty()
        || !layout.components.count(layout.state.identityComponent)
        || !layout.state.itemPath.empty() || !layout.state.timelineField.empty()
        || layout.state.identityCaseInsensitive || !layout.state.baselineThenChronological) return reject();
    for (const auto& property : properties) if (property.second.empty()) return reject();
    layout.selectorBinding = properties["selector_binding"];
    layout.selectorField = properties["selector_field"];
    layout.directory = properties["directory"];
    layout.namePrefix = properties["name_prefix"];
    layout.kindField = properties["kind_field"];
    layout.rootKind = properties["root_kind"];
    layout.parentRelation = properties["parent_relation"];
    layout.subjectRelation = properties["subject_relation"];
    if (layout.kindField == layout.state.identityField) return reject();
    for (const auto& [kind, source] : requiredReferences)
    {
        const auto& fields = layout.state.fields;
        const auto found = std::find_if(fields.begin(), fields.end(),
            [&](const auto& field) { return field.sourceName == source; });
        if (std::find(layout.nodes.begin(), layout.nodes.end(), kind) == layout.nodes.end()
            || found == fields.end() || found->operation != "assign" || !found->reportMissingTarget
            || found->memberKind != "reference" || found->referenceKind != "static_definition"
            || found->referenceType.empty()) return reject();
        layout.leafReferences.emplace(kind, static_cast<std::size_t>(found - fields.begin()));
    }
    for (const auto& [source, records] : layout.runtimeRecords)
    {
        if (!layout.components.count(records.component)
            || std::find(layout.nodes.begin(), layout.nodes.end(), source) != layout.nodes.end()
            || std::any_of(layout.state.relations.begin(), layout.state.relations.end(),
                [&](const auto& relation) { return relation.sourceName == source; })
            || std::any_of(layout.state.fields.begin(), layout.state.fields.end(),
                [&](const auto& field) { return field.sourceName == source || (field.componentName == records.component
                    && field.targetName == records.target && field.member == records.member); })
            || std::none_of(layout.state.fields.begin(), layout.state.fields.end(),
                [&](const auto& field) { return field.sourceName == records.keyField
                    && field.memberKind == "reference" && field.referenceKind == "static_definition"; }))
            return reject();
    }
    for (const auto& field : layout.state.fields)
        if (field.componentName == layout.state.identityComponent
            && (field.targetName == layout.state.identityField || field.targetName == layout.kindField)) return reject();
    for (const auto& node : layout.nodes)
    {
        if (layout.state.fieldAliases.count(node)) return reject();
        for (const auto& field : layout.state.fields) if (field.sourceName == node) return reject();
        for (const auto& relation : layout.state.relations) if (relation.sourceName == node) return reject();
    }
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
        && key != "text_encoding" && key != "unavailable_structure" && key != "unavailable_interaction"
        && key != "operators_from" && key != "delimiter" && key != "end_row" && key != "brace_recovery"
        && key != "duplicate_interaction" && key != "repeated_predicate_blocks")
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

bool MetadataProperties(const Entry& entry, std::map<std::string, std::string>& values,
    std::initializer_list<std::string_view> scalars, std::initializer_list<std::string_view> blocks)
{
    if (!entry.key || !entry.relation || *entry.relation != syntax::RelationOperator::Assign
        || !entry.value || entry.value->kind != NodeKind::Block) return false;
    for (const auto& property : entry.value->entries)
    {
        if (!property.key || !property.relation || *property.relation != syntax::RelationOperator::Assign
            || !property.value) return false;
        const auto key = property.key->text;
        if (property.value->kind == NodeKind::Block)
        {
            if (std::find(blocks.begin(), blocks.end(), key) == blocks.end()) return false;
            continue;
        }
        const auto value = ScalarText(*property.value);
        if (std::find(scalars.begin(), scalars.end(), key) == scalars.end()
            || value.empty() || !values.emplace(std::string(key), value).second) return false;
    }
    return true;
}

bool ReadMetadataNumbers(const Node& group, std::vector<NativeMetadataProfile::Number>& numbers,
    std::set<std::string>& outputs)
{
    std::set<std::string> inputs;
    for (const auto& entry : group.entries)
    {
        if (entry.key->text != "integer" && entry.key->text != "decimal") continue;
        auto& number = numbers.emplace_back();
        number.integer = entry.key->text == "integer";
        std::map<std::string, std::string> fields;
        if (!MetadataProperties(entry, fields, {"name", "default", "precision"}, {"units"})) return false;
        number.name = fields["name"];
        number.fallback = fields["default"];
        if (number.name.empty() || !outputs.insert(number.name).second || number.fallback.empty()) return false;
        if (!number.integer)
        {
            const auto& text = fields["precision"];
            const auto end = text.data() + text.size();
            const auto result = std::from_chars(text.data(), end, number.precision);
            if (result.ec != std::errc{} || result.ptr != end || number.precision > 15) return false;
        }
        else if (fields.count("precision")) return false;
        for (const auto& property : entry.value->entries)
        {
            if (property.key->text != "units") continue;
            if (property.value->kind != NodeKind::Block || !number.units.empty()) return false;
            for (const auto& unit : property.value->entries)
            {
                if (!unit.key || unit.key->text.empty() || !unit.relation
                    || *unit.relation != syntax::RelationOperator::Assign
                    || !unit.value || unit.value->kind != NodeKind::Scalar) return false;
                const auto text = ScalarText(*unit.value);
                std::int64_t multiplier = 0;
                const auto end = text.data() + text.size();
                const auto result = std::from_chars(text.data(), end, multiplier);
                const std::string name(unit.key->text);
                if (result.ec != std::errc{} || result.ptr != end || multiplier <= 0
                    || !inputs.insert(name).second) return false;
                number.units.emplace(name, multiplier);
            }
            if (number.units.empty()) return false;
        }
        if (number.units.empty()) return false;
    }
    return true;
}

bool ReadMetadataProfile(const Entry& entry, NativeMetadataProfile& profile)
{
    std::map<std::string, std::string> properties;
    if (!MetadataProperties(entry, properties, {}, {"flag", "group", "choices", "variant", "selector"})
        || entry.value->entries.empty()) return false;
    std::set<std::string> names;
    for (const auto& item : entry.value->entries)
    {
        std::map<std::string, std::string> fields;
        if (item.key->text == "selector")
        {
            if (!MetadataProperties(item, fields, {"name", "source", "member"}, {})
                || fields["source"].empty() || fields["member"].empty() || fields["name"].empty()
                || !names.insert(fields["name"]).second) return false;
            profile.selectors.push_back({fields["name"], fields["source"], fields["member"]});
            continue;
        }
        if (item.key->text == "flag")
        {
            if (!MetadataProperties(item, fields,
                    {"name", "source", "default", "invert", "require_choice", "subject_type"}, {})) return false;
            for (const auto* key : {"default", "invert", "require_choice"})
                if (fields.count(key) && fields[key] != "yes" && fields[key] != "no") return false;
            if ((fields["source"].empty() && fields["subject_type"].empty())
                || fields["name"].empty() || !names.insert(fields["name"]).second
                || !fields.count("default")) return false;
            profile.flags.push_back({fields["name"], fields["source"], fields["subject_type"],
                fields["default"] == "yes", fields["invert"] == "yes", fields["require_choice"] == "yes"});
            continue;
        }
        if (item.key->text == "variant")
        {
            if (!MetadataProperties(item, fields, {"name", "source", "subject_type", "replace", "with"}, {})
                || fields["name"].empty() || fields["source"].empty()
                || fields["replace"].empty() || fields["with"].empty()) return false;
            profile.variants.push_back({fields["name"], fields["source"], fields["subject_type"],
                fields["replace"], fields["with"]});
            continue;
        }
        const bool choices = item.key->text == "choices";
        if (!MetadataProperties(item, fields, {"name", "identity", "source"}, {"integer", "decimal", "conditions"})
            || fields["source"].empty() || choices != (fields.count("name") != 0)
            || choices != (fields.count("identity") != 0)) return false;
        auto& group = profile.groups.emplace_back();
        group.source = fields["source"];
        std::set<std::string> choiceNames;
        if (choices)
        {
            group.name = fields["name"];
            group.identity = fields["identity"];
            if (!names.insert(group.name).second) return false;
            choiceNames.insert(group.identity);
        }
        auto& outputs = choices ? choiceNames : names;
        if (!ReadMetadataNumbers(*item.value, group.numbers, outputs)) return false;
        for (const auto& nested : item.value->entries)
        {
            if (nested.key->text != "conditions") continue;
            std::map<std::string, std::string> condition;
            if (!group.conditionSource.empty()
                || !MetadataProperties(nested, condition, {"name", "source", "predicate"}, {"integer", "decimal"})
                || condition.size() != 3 || !outputs.insert(condition["name"]).second) return false;
            group.conditionSource = condition["source"];
            group.conditionList = condition["name"];
            group.predicate = condition["predicate"];
            std::set<std::string> conditionNames{group.predicate};
            if (!ReadMetadataNumbers(*nested.value, group.conditionNumbers, conditionNames)) return false;
        }
        if (group.numbers.empty() && group.conditionSource.empty()) return false;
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
        if (property.key && property.key->text == "metadata_body")
        {
            auto profile = std::make_shared<NativeMetadataProfile>();
            if (output.metadata || !ReadMetadataProfile(property, *profile))
            {
                diagnostics.Error("source_layout.invalid_metadata_profile",
                    "metadata_body requires distinct typed outputs, source groups and assigned fields",
                    ConvertSyntaxSpan(property.span));
                return false;
            }
            output.metadata = std::move(profile);
            continue;
        }
        if (property.key && property.key->text == "argument_roles")
        {
            if (!output.argumentRoles.empty() || !property.relation
                || *property.relation != syntax::RelationOperator::Assign
                || !property.value || property.value->kind != NodeKind::Block || property.value->entries.empty())
            {
                diagnostics.Error("source_layout.invalid_argument_roles", "argument_roles requires one nonempty token-to-role block",
                    ConvertSyntaxSpan(property.span));
                return false;
            }
            for (const auto& mapping : property.value->entries)
            {
                if (!mapping.key || !mapping.relation || *mapping.relation != syntax::RelationOperator::Assign
                    || !mapping.value || mapping.value->kind != NodeKind::Scalar
                    || mapping.key->text.empty() || ScalarText(*mapping.value).empty()
                    || !output.argumentRoles.emplace(std::string(mapping.key->text), ScalarText(*mapping.value)).second)
                {
                    diagnostics.Error("source_layout.invalid_argument_roles", "argument role tokens must be unique nonempty scalar assignments",
                        ConvertSyntaxSpan(mapping.span));
                    return false;
                }
            }
            continue;
        }
        if (property.key && property.key->text == "predicate_body")
        {
            if (output.predicateBody || !property.relation || *property.relation != syntax::RelationOperator::Assign
                || !property.value || property.value->kind != NodeKind::Block)
            {
                diagnostics.Error("source_layout.invalid_operator_body", "predicate body requires one assigned block", ConvertSyntaxSpan(property.span));
                return false;
            }
            output.predicateBody = property.value.get();
            continue;
        }
        if (property.key && property.key->text == "after_assembly")
        {
            if (output.afterAssembly || !property.relation || *property.relation != syntax::RelationOperator::Assign
                || !property.value || property.value->kind != NodeKind::Block)
            {
                diagnostics.Error("source_layout.invalid_assembly_after", "after_assembly requires one assigned Effect block", ConvertSyntaxSpan(property.span));
                return false;
            }
            output.afterAssembly = property.value.get();
            continue;
        }
        if (property.key && property.key->text == "body")
        {
            if (output.effectBody || !property.relation || *property.relation != syntax::RelationOperator::Assign
                || !property.value || property.value->kind != NodeKind::Block)
            {
                diagnostics.Error("source_layout.invalid_operator_body", "operator body requires one assigned block",
                    ConvertSyntaxSpan(property.span));
                return false;
            }
            output.effectBody = property.value.get();
            continue;
        }
        if (property.key && property.key->text == "path")
        {
            if (!property.relation || *property.relation != syntax::RelationOperator::Assign
                || !property.value || property.value->kind != NodeKind::Block
                || property.value->entries.empty())
            {
                diagnostics.Error("source_layout.invalid_operator_path", "operator path requires nonempty scope blocks",
                    ConvertSyntaxSpan(property.span));
                return false;
            }
            std::vector<const Node*> path;
            for (const auto& scope : property.value->entries)
            {
                if (!scope.key || scope.key->text != "scope" || !scope.relation
                    || *scope.relation != syntax::RelationOperator::Assign
                    || !scope.value || scope.value->kind != NodeKind::Block)
                {
                    diagnostics.Error("source_layout.invalid_operator_path", "operator path accepts only assigned scope blocks",
                        ConvertSyntaxSpan(scope.span));
                    return false;
                }
                path.push_back(scope.value.get());
            }
            output.scopePaths.push_back(std::move(path));
            continue;
        }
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

bool ReadSourceRepair(const Entry& entry, NativeSourceBinding& binding)
{
    if (!entry.value || entry.value->kind != NodeKind::Block
        || entry.relation != syntax::RelationOperator::Assign) return false;
    std::map<std::string, std::string> fields;
    for (const auto& field : entry.value->entries)
    {
        if (!field.key || !field.value || field.value->kind != NodeKind::Scalar
            || field.relation != syntax::RelationOperator::Assign
            || !fields.emplace(std::string(field.key->text), ScalarText(*field.value)).second) return false;
    }
    if (fields.size() != 4 || !fields.count("file") || !fields.count("line")
        || !fields.count("match") || !fields.count("replace")) return false;
    auto file = FileCatalog::NormalizeVirtualPath(fields.at("file"));
    const auto& numbers = fields.at("line");
    const auto& match = fields.at("match");
    const auto& replacement = fields.at("replace");
    if (numbers.empty() || file.empty() || match.empty()
        || match == replacement || match.find_first_of("\r\n") != std::string::npos
        || replacement.find_first_of("\r\n") != std::string::npos) return false;
    const auto end = numbers.data() + numbers.size();
    const char* cursor = numbers.data();
    for (;;)
    {
        std::size_t line = 0;
        const auto read = std::from_chars(cursor, end, line);
        if (read.ec != std::errc{} || !line || line > std::numeric_limits<std::uint32_t>::max()) return false;
        if (!binding.sourceRepairs[file].emplace(line, NativeSourceBinding::SourceRepair{
            match, replacement}).second) return false;
        if (read.ptr == end) return true;
        if (*read.ptr != ',') return false;
        cursor = read.ptr + 1;
    }
}

void ApplySourceRepairs(const std::map<std::size_t, NativeSourceBinding::SourceRepair>& repairs,
    const SourceBuffer& source, std::string& decoded, std::vector<std::size_t>& offsets, DiagnosticBag& diagnostics)
{
    const std::string_view text(decoded);
    std::vector<std::size_t> mapping;
    std::string result;
    std::size_t cursor = 0;
    std::size_t line = 1;
    std::size_t start = 0;
    const auto original = [&](std::size_t index) { return offsets.empty() ? index : offsets[index]; };
    const auto copy = [&](std::size_t stop) {
        result.append(text.substr(cursor, stop - cursor));
        while (cursor < stop) mapping.push_back(original(cursor++));
    };
    for (const auto& [number, correction] : repairs)
    {
        while (line < number && start < text.size())
        {
            const auto next = text.find_first_of("\r\n", start);
            if (next == std::string_view::npos) { start = text.size(); break; }
            start = next + 1;
            if (text[next] == '\r' && start < text.size() && text[start] == '\n') ++start;
            ++line;
        }
        const auto row = text.substr(start, text.find_first_of("\r\n", start) - start);
        const auto position = static_cast<std::uint32_t>(line);
        const SourceSpan fileSpan{{source.Id(), original(start), position, 1},
            {source.Id(), original(start + row.size()), position, static_cast<std::uint32_t>(row.size() + 1)}};
        const auto found = row.find(correction.match);
        if (line != number || found == std::string_view::npos
            || row.find(correction.match, found + 1) != std::string_view::npos)
        {
            diagnostics.Warning("native_source.repair_mismatch",
                "source_repair no longer matches exactly once; source left intact", fileSpan);
            continue;
        }
        copy(start + found);
        result.append(correction.replacement);
        for (std::size_t index = 0; index < correction.replacement.size(); ++index)
            mapping.push_back(original(cursor + std::min(index, correction.match.size() - 1)));
        cursor += correction.match.size();
        diagnostics.Note("native_source.repair_applied", "applied declared source_repair at line "
            + std::to_string(number), fileSpan);
    }
    if (cursor == 0) return;
    copy(text.size());
    mapping.push_back(original(cursor));
    decoded.swap(result);
    offsets.swap(mapping);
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
        if (property.key && property.key->text == "source_repair")
        {
            if (!ReadSourceRepair(property, binding))
            {
                diagnostics.Error("source_layout.invalid_repair",
                    "source_repair requires a file, unique positive line numbers, literal match and single-line replacement",
                    ConvertSyntaxSpan(property.span));
                return false;
            }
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
        if (property.key && property.key->text == "assembly")
        {
            if (binding.assembly)
            {
                diagnostics.Error("source_layout.duplicate_assembly", "assembly layout is declared twice", ConvertSyntaxSpan(property.span));
                return false;
            }
            binding.assembly.emplace();
            if (!ReadAssemblyLayout(property, *binding.assembly, diagnostics)) return false;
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
        if (binding.textEncoding != "UTF-8" && binding.textEncoding != "GBK"
            && binding.textEncoding != "UTF-8_or_GBK" && binding.textEncoding != "windows-1252")
        {
            diagnostics.Error("source_layout.invalid_text_encoding",
                "text_encoding must be UTF-8, GBK, UTF-8_or_GBK or windows-1252", binding.declarationSpan);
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
    if (const auto imported = properties.find("operators_from"); imported != properties.end())
    {
        binding.operatorsFrom = ScalarText(*imported->second);
        binding.operatorsFromSpan = ConvertSyntaxSpan(imported->second->span);
        if (binding.operatorsFrom.empty())
        {
            diagnostics.Error("source_layout.invalid_operator_source", "operators_from requires a binding name", binding.operatorsFromSpan);
            return false;
        }
    }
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
        else if (text == "delimited") binding.mode = NativeSourceMode::Delimited;
        else if (text != "document")
        {
            diagnostics.Error(
                "source_layout.invalid_mode",
                "source binding mode must be document, tokens, document_or_tokens or delimited",
                ConvertSyntaxSpan(mode->second->span)
            );
            return false;
        }
    }
    if (const auto value = properties.find("delimiter"); value != properties.end()) binding.delimiter = ScalarText(*value->second);
    if (const auto value = properties.find("end_row"); value != properties.end()) binding.endRow = ScalarText(*value->second);
    if ((binding.mode == NativeSourceMode::Delimited && (binding.delimiter.size() != 1
            || binding.delimiter.find_first_of("\r\n\"") != std::string::npos
            || !binding.interactions.empty() || binding.state || binding.assembly))
        || (binding.mode != NativeSourceMode::Delimited && (!binding.delimiter.empty() || !binding.endRow.empty())))
    {
        diagnostics.Error("source_layout.invalid_mode", "delimited Definition sources require one separator and no interaction/state extraction", binding.declarationSpan);
        return false;
    }
    if (const auto recovery = properties.find("brace_recovery"); recovery != properties.end())
    {
        if (binding.mode != NativeSourceMode::DocumentOrTokens || ScalarText(*recovery->second) != "boundaries")
        {
            diagnostics.Error("source_layout.invalid_brace_recovery",
                "brace_recovery = boundaries requires document_or_tokens mode", binding.declarationSpan);
            return false;
        }
        binding.recoverBlockBoundaries = true;
    }
    const auto unavailable = properties.find("unavailable_structure");
    if (unavailable != properties.end())
    {
        const auto policy = ScalarText(*unavailable->second);
        if ((policy != "error" && policy != "report")
            || (policy == "report" && (binding.mode != NativeSourceMode::DocumentOrTokens
                || !binding.interactions.empty() || binding.assembly)))
        {
            diagnostics.Error("source_layout.invalid_structure_policy", "structure reporting requires document_or_tokens state/Definition content, not executable interactions", binding.declarationSpan);
            return false;
        }
        binding.reportUnavailableStructure = policy == "report";
    }
    const auto unavailableInteraction = properties.find("unavailable_interaction");
    if (unavailableInteraction != properties.end())
    {
        const auto policy = ScalarText(*unavailableInteraction->second);
        if ((policy != "error" && policy != "report")
            || (policy == "report" && (binding.mode != NativeSourceMode::DocumentOrTokens
                || binding.interactions.empty() || binding.assembly || binding.state || !binding.definitions.empty())))
        {
            diagnostics.Error("source_layout.invalid_interaction_policy",
                "interaction reporting requires a document_or_tokens interaction binding", binding.declarationSpan);
            return false;
        }
        binding.reportUnavailableInteraction = policy == "report";
    }
    if (const auto repeated = properties.find("repeated_predicate_blocks"); repeated != properties.end())
    {
        if (binding.interactions.empty() || ScalarText(*repeated->second) != "append")
        {
            diagnostics.Error("source_layout.invalid_repeated_predicate_blocks",
                "repeated_predicate_blocks requires an interaction binding and append", ConvertSyntaxSpan(repeated->second->span));
            return false;
        }
        binding.appendPredicateBlocks = true;
    }
    if (const auto duplicates = properties.find("duplicate_interaction"); duplicates != properties.end())
    {
        if (!binding.reportUnavailableInteraction || ScalarText(*duplicates->second) != "preserve_first")
        {
            diagnostics.Error("source_layout.invalid_duplicate_interaction",
                "duplicate_interaction requires reporting mode and preserve_first", binding.declarationSpan);
            return false;
        }
        binding.preserveDuplicateInteractions = true;
    }
    if (!binding.sourceRepairs.empty() && binding.textEncoding.empty())
    {
        diagnostics.Error("source_layout.repair_encoding", "source_repair requires a text encoding", binding.declarationSpan);
        return false;
    }
    if (binding.assembly && (binding.state || !binding.interactions.empty() || !binding.definitions.empty()))
    {
        diagnostics.Error("source_layout.assembly_conflict", "assembly cannot also declare top-level state, interactions or definitions", binding.declarationSpan);
        return false;
    }
    if ((!binding.interactions.empty() || binding.state || binding.assembly)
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
    std::set<std::tuple<std::string, std::string, std::string>> operatorNames;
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
        const auto argumentPattern = declared.properties.find("argument_pattern");
        if (!operatorNames.emplace(family, std::move(operatorName),
                argumentPattern == declared.properties.end() ? "" : argumentPattern->second).second)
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
    else if ((!layout.logicalNot.empty() && KeyEquals(key, layout.logicalNot, layout.caseInsensitive))
        || (!layout.logicalNone.empty() && KeyEquals(key, layout.logicalNone, layout.caseInsensitive)))
    {
        predicate.kind = NativePredicateKind::Not;
        NativePredicate group;
        group.kind = KeyEquals(key, layout.logicalNone, layout.caseInsensitive)
            ? NativePredicateKind::Any : NativePredicateKind::All;
        group.entry = &entry;
        for (const Entry& child : entry.value->entries)
        {
            group.children.push_back(BuildPredicate(child, layout));
        }
        predicate.children.push_back(std::move(group));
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
    const NativeInteractionLayout& layout,
    std::size_t index
)
{
    NativeInteractionChoice choice;
    choice.entry = &entry;
    if (!entry.value || entry.value->kind != NodeKind::Block) return choice;
    std::size_t identityCount = 0;
    const auto identityKey = layout.ChoiceIdentityKey();
    for (const Entry& field : entry.value->entries)
    {
        const bool identity = field.key && !identityKey.empty()
            && KeyEquals(field.key->text, identityKey, layout.caseInsensitive);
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
    if (identityCount == 0 && layout.HasChoiceIndexFallback())
    {
        choice.identity = NativeInteractionLayout::IndexedChoiceIdentity(index);
        choice.identityValid = true;
    }
    else choice.identityValid = identityCount == 1 && !choice.identity.empty();
    return choice;
}

void ExtractInteractions(
    NativeSourceDocument& document,
    const NativeInteractionLayout& layout,
    bool appendPredicateBlocks,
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
            interaction.identity = entry->key->kind == syntax::TokenKind::QuotedString
                ? syntax::DecodeQuotedString(entry->key->text) : std::string(entry->key->text);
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
                if (appendPredicateBlocks && field.relation == syntax::RelationOperator::Assign
                    && boundField.predicate->kind == NativePredicateKind::All)
                {
                    const auto previous = std::find_if(interaction.fields.begin(), interaction.fields.end(),
                        [&](const auto& prior) {
                            return prior.predicate && prior.predicate->kind == NativePredicateKind::All
                                && prior.entry->relation == syntax::RelationOperator::Assign
                                && KeyEquals(prior.entry->key->text, field.key->text, layout.caseInsensitive);
                        });
                    if (previous != interaction.fields.end())
                    {
                        auto& children = previous->predicate->children;
                        for (auto& child : boundField.predicate->children) children.push_back(std::move(child));
                        continue;
                    }
                }
            }
            if (boundField.role == NativeInteractionFieldRole::Choice)
            {
                interaction.choices.push_back(ExtractChoice(field, layout, interaction.choices.size()));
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
    DiagnosticBag& diagnostics,
    const Entry* record = nullptr
)
{
    NativeStateTimeline state;
    const auto& root = record ? *record->value : document.syntax.root;
    state.sourceSpan = ConvertSyntaxSpan(record ? record->span : root.span);
    if (layout.identityFromKey)
    {
        if (!record || !record->key) return false;
        state.subjectKey = record->key->kind == syntax::TokenKind::QuotedString
            ? syntax::DecodeQuotedString(record->key->text) : std::string(record->key->text);
    }
    else if (!layout.identitySourceField.empty())
    {
        bool found = false;
        for (const Entry& entry : root.entries)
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
        const std::string_view path = document.source->PhysicalPath();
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
    state.layout = document.stateLayout;
    std::vector<const Entry*> entries;
    for (const auto& entry : root.entries)
    {
        if (!layout.timelineField.empty() && entry.key && entry.key->text == layout.timelineField)
        {
            if (!entry.relation || *entry.relation != syntax::RelationOperator::Assign
                || !entry.value || entry.value->kind != NodeKind::Block)
            {
                diagnostics.Error("native_source.state_timeline_block_required", "explicit timeline field requires an assigned block", ConvertSyntaxSpan(entry.span));
                return false;
            }
            for (const auto& nested : entry.value->entries) entries.push_back(&nested);
        }
        else entries.push_back(&entry);
    }
    for (const Entry* pointer : entries)
    {
        const auto& entry = *pointer;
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
                if (layout.reportInvalidDates)
                {
                    diagnostics.Warning("native_source.state_date_invalid", "invalid date retained as a gap; its assignments are not applied", ConvertSyntaxSpan(entry.key->span));
                    state.entries.push_back({&entry, std::nullopt, true});
                    continue;
                }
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
    if (record) document.stateRecords.push_back(std::move(state));
    else document.state = std::move(state);
    return true;
}

bool ExtractStates(NativeSourceDocument& document, const NativeStateLayout& layout, DiagnosticBag& diagnostics)
{
    if (layout.itemPath.empty()) return ExtractState(document, layout, diagnostics);
    const auto rejectStructure = [&](const std::string& code, const std::string& message, syntax::SourceSpan span)
    {
        if (!document.reportUnavailableStructure)
        {
            diagnostics.Error(code, message, ConvertSyntaxSpan(span));
            return false;
        }
        document.structured = false;
        document.stateRecords.clear();
        document.structuralIssues.push_back({code, message, span});
        diagnostics.Warning(code, message + "; entire source excluded from initialization", ConvertSyntaxSpan(span));
        return true;
    };
    std::vector<const Node*> containers{&document.syntax.root};
    std::string_view path = layout.itemPath == "." ? std::string_view{} : layout.itemPath;
    while (!path.empty())
    {
        const auto separator = path.find('/');
        const auto segment = path.substr(0, separator);
        if (segment.empty()) return false;
        std::vector<const Node*> next;
        for (const auto* container : containers)
            for (const auto& entry : container->entries)
                if (entry.key && (segment == "*" || entry.key->text == segment))
                {
                    if (!entry.relation || *entry.relation != syntax::RelationOperator::Assign
                        || !entry.value || entry.value->kind != NodeKind::Block)
                    {
                        return rejectStructure("native_source.state_record_container_invalid", "state record path must resolve to assigned blocks", entry.span);
                    }
                    next.push_back(entry.value.get());
                }
        containers = std::move(next);
        if (separator == std::string_view::npos) break;
        path.remove_prefix(separator + 1);
    }
    for (const auto* container : containers)
        for (const auto& entry : container->entries)
        {
            if (!entry.key || !entry.relation || *entry.relation != syntax::RelationOperator::Assign
                || !entry.value || entry.value->kind != NodeKind::Block)
            {
                return rejectStructure("native_source.state_record_invalid", "state records require named assigned blocks", entry.span);
            }
            if (!ExtractState(document, layout, diagnostics, &entry)) return false;
        }
    return true;
}

bool ParseSourceLayout(
    std::shared_ptr<const SourceBuffer> source,
    DiagnosticBag& diagnostics,
    ParseArtifact& artifact
)
{
    auto owner = std::make_shared<NativeLayoutSyntax>();
    owner->source = source;
    syntax::ParseResult parsed = syntax::ParseStructuredText(
        owner->source->Bytes(),owner->source->Id()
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
    owner->document = std::move(parsed.document);
    owner->document.tokens = std::vector<syntax::Token>{};
    const Node& root = owner->document.root;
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
        for (auto& declaration : binding.operators)
            if (!declaration.scopePaths.empty() || declaration.effectBody || declaration.predicateBody || declaration.afterAssembly) declaration.syntaxOwner = owner;
        bindings.push_back(std::move(binding));
    }
    artifact.value = std::move(bindings);
    return true;
}

bool ParseNativeSource(
    std::shared_ptr<const SourceBuffer> source,
    const NativeSourceBinding& binding,
    DiagnosticBag& diagnostics,
    ParseArtifact& artifact
)
{
    auto document = std::make_shared<NativeSourceDocument>();
    document->source = source;
    document->bindingName = binding.name;
    document->contentType = binding.contentType;
    document->stateLayout = binding.SharedStateLayout();
    document->assemblyLayout = binding.assembly;
    document->reportUnavailableStructure = binding.reportUnavailableStructure;
    document->definitionLayouts = binding.definitions;
    document->SetOperators(binding.SharedOperators());
    std::vector<std::size_t> originalOffsets;
    const bool fallback = binding.textEncoding == "UTF-8_or_GBK";
    if (!DecodeSourceText(document->source->Bytes(), fallback ? "UTF-8" : binding.textEncoding,
            document->decodedBytes, originalOffsets)
        && !(fallback && DecodeSourceText(document->source->Bytes(), "GBK", document->decodedBytes, originalOffsets)))
    {
        diagnostics.Error("native_source.text_decode_failed",
            "declared text encoding is invalid or unsupported on this platform",
            {{document->source->Id(), 0, 1, 1}, {document->source->Id(), 0, 1, 1}});
        diagnostics.Note("native_source.text_encoding_declaration",
            "text encoding is declared here", binding.declarationSpan);
        return false;
    }
    if (!binding.sourceRepairs.empty())
    {
        const auto selected = binding.sourceRepairs.find(FileCatalog::NormalizeVirtualPath(document->source->VirtualPath()));
        if (selected != binding.sourceRepairs.end())
            ApplySourceRepairs(selected->second, *document->source, document->decodedBytes, originalOffsets, diagnostics);
    }
    const std::string_view parseBytes = binding.textEncoding.empty()
        ? document->source->Bytes() : std::string_view(document->decodedBytes);
    if (binding.mode == NativeSourceMode::Delimited && (binding.delimiter.size() != 1
        || binding.delimiter.find_first_of("\r\n\"") != std::string::npos))
    {
        diagnostics.Error("native_source.delimited_invalid", "delimited source requires one non-quote separator", binding.declarationSpan);
        return false;
    }
    syntax::ParseResult parsed = binding.mode == NativeSourceMode::Delimited
        ? ParseDelimitedSource(parseBytes, document->source->Id(), binding.delimiter.front(), binding.endRow, document->delimitedStorage)
        : syntax::ParseStructuredText(
        parseBytes,
        document->source->Id(),
        binding.mode == NativeSourceMode::Tokens
            ? syntax::ParseMode::TokensOnly
            : syntax::ParseMode::Document
    );
    if (!parsed.Succeeded() && binding.recoverBlockBoundaries)
    {
        auto issues = parsed.diagnostics;
        if (syntax::RecoverBlockBoundaries(parsed))
            for (const auto& issue : issues)
                diagnostics.Warning("native_source.boundary_recovered",
                    std::string(document->source->VirtualPath()) + ": " + issue.message, ConvertSyntaxSpan(issue.span));
    }
    RestoreSourceLocations(parsed, document->source->Bytes(), originalOffsets);
    if (!parsed.Succeeded()
        && binding.mode == NativeSourceMode::DocumentOrTokens)
    {
        document->structuralIssues = std::move(parsed.diagnostics);
        parsed = syntax::ParseStructuredText(
            parseBytes,
            document->source->Id(),
            syntax::ParseMode::TokensOnly
        );
        RestoreSourceLocations(parsed, document->source->Bytes(), originalOffsets);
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
            ExtractInteractions(*document, layout, binding.appendPredicateBlocks, diagnostics);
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
            && !ExtractStates(*document, *binding.state, diagnostics))
        {
            return false;
        }
    }
    artifact.value = std::move(document);
    return true;
}

}

void NativeSourceBinding::FreezeOperators()
{
    sharedOperators_ = std::make_shared<const NativeOperatorTable>(operators);
}

const NativeOperatorTableRef& NativeSourceBinding::SharedOperators() const noexcept
{
    return sharedOperators_;
}

void NativeSourceBinding::FreezeStateLayout()
{
    sharedStateLayout_ = state ? std::make_shared<const NativeStateLayout>(*state) : nullptr;
}

const std::shared_ptr<const NativeStateLayout>& NativeSourceBinding::SharedStateLayout() const noexcept
{
    return sharedStateLayout_;
}

const NativeOperatorTable& NativeSourceDocument::Operators() const noexcept
{
    static const NativeOperatorTable empty;
    return operatorTable ? *operatorTable : empty;
}

const NativeOperatorTableRef& NativeSourceDocument::SharedOperators() const noexcept
{
    return operatorTable;
}

void NativeSourceDocument::SetOperators(NativeOperatorTableRef operators) noexcept
{
    operatorTable = std::move(operators);
}

bool ParseNativeStateDate(std::string_view text, NativeStateDate& output)
{
    NativeStateDate parsed;
    if (!ParseStateDate(text, parsed)) return false;
    output = parsed;
    return true;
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
        if (entry.invalidDate) continue;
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

bool ResolveNativeSourceOperators(
    std::vector<NativeSourceBinding>& bindings,
    DiagnosticBag& diagnostics
)
{
    auto resolved = bindings;
    std::map<std::string, std::size_t> names;
    for (std::size_t index = 0; index < resolved.size(); ++index)
    {
        if (!names.emplace(resolved[index].name, index).second)
        {
            diagnostics.Error("source_layout.binding_registration_failed",
                "duplicate source binding: " + resolved[index].name, resolved[index].declarationSpan);
            return false;
        }
    }
    std::vector<unsigned char> states(resolved.size());
    std::function<bool(std::size_t)> resolve = [&](std::size_t index)
    {
        auto& binding = resolved[index];
        if (states[index] == 2) return true;
        if (states[index] == 1)
        {
            diagnostics.Error("source_layout.operator_source_cycle", "cyclic operators_from: " + binding.name, binding.operatorsFromSpan);
            return false;
        }
        states[index] = 1;
        if (!binding.operatorsFrom.empty())
        {
            const auto source = names.find(binding.operatorsFrom);
            if (source == names.end())
            {
                diagnostics.Error("source_layout.operator_source_missing", "operator source is not loaded: " + binding.operatorsFrom, binding.operatorsFromSpan);
                return false;
            }
            if (!resolve(source->second)) return false;
            const auto& imported = resolved[source->second].operators;
            binding.operators.insert(binding.operators.begin(), imported.begin(), imported.end());
        }
        std::set<std::tuple<std::string, std::string, std::string>> operators;
        for (const auto& declared : binding.operators)
        {
            auto name = declared.name;
            std::transform(name.begin(), name.end(), name.begin(),
                [](unsigned char character) { return static_cast<char>(std::tolower(character)); });
            const auto family = declared.role == "predicate" || declared.role == "predicate_scope" ? "predicate" : "effect";
            const auto argumentPattern = declared.properties.find("argument_pattern");
            if (!operators.emplace(family, name,
                    argumentPattern == declared.properties.end() ? "" : argumentPattern->second).second)
            {
                diagnostics.Error("source_layout.duplicate_operator", "operator import conflicts with declaration: " + name, declared.declarationSpan);
                return false;
            }
        }
        binding.operatorsFrom.clear();
        states[index] = 2;
        return true;
    };
    for (std::size_t index = 0; index < resolved.size(); ++index)
        if (!resolve(index)) return false;
    auto libraries = std::make_shared<NativeOperatorLibraries>();
    for (const auto& binding : resolved)
        for (const auto& declaration : binding.operators)
            if (declaration.effectLibraries)
                for (const auto& library : declaration.effectLibraries->declarations)
                    libraries->declarations.emplace(library.first, library.second);
    for (const auto& binding : resolved)
        libraries->declarations.insert_or_assign(binding.name, binding.operators);
    for (auto& library : libraries->declarations)
        for (auto& declaration : library.second)
            declaration.effectLibraries.reset();
    for (auto& binding : resolved)
    {
        for (auto& declaration : binding.operators)
            declaration.effectLibraries = libraries;
        binding.FreezeOperators();
        binding.FreezeStateLayout();
    }
    bindings = std::move(resolved);
    return true;
}

bool RegisterNativeSourceBindings(
    const std::vector<NativeSourceBinding>& bindings,
    TemplateRegistry& templates,
    ParserRegistry& parsers,
    DiagnosticBag& diagnostics
)
{
    auto resolved = bindings;
    if (!ResolveNativeSourceOperators(resolved, diagnostics)) return false;
    for (const NativeSourceBinding& binding : resolved)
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
        descriptor.parseSource =
            [binding](
            std::shared_ptr<const SourceBuffer> source,
            DiagnosticBag& parseDiagnostics,
            ParseArtifact& artifact
            )
        {
            return ParseNativeSource(
                std::move(source),
                binding,
                parseDiagnostics,
                artifact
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
