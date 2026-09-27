#include "native_source_layout.hpp"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <map>
#include <set>
#include <string_view>
#include <utility>

#include "file_catalog.hpp"
#include "hash_primitive.hpp"
#include "token.hpp"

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
        if (key != "predicate" && key != "effect" && key != "choice")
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
        else
        {
            layout.choiceFields.push_back(value);
        }
    }
    if (itemPath.empty() || identity.empty())
    {
        diagnostics.Error(
            "source_layout.missing_interaction_property",
            "interaction requires item_path and identity",
            ConvertSyntaxSpan(entry.span)
        );
        return false;
    }
    for (const std::vector<std::string>* fields : {
        &layout.predicateFields, &layout.effectFields,
        &layout.choiceFields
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
        && key != "content_type" && key != "priority" && key != "mode")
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
    for (const Entry& property : entry.value->entries)
    {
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
        if (!ReadProperty(property, properties, diagnostics))
        {
            return false;
        }
    }
    const auto name = properties.find("name");
    const auto pattern = properties.find("pattern");
    const auto contentType = properties.find("content_type");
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
    if (!binding.interactions.empty()
        && binding.mode == NativeSourceMode::Tokens)
    {
        diagnostics.Error(
            "source_layout.interaction_requires_document",
            "interaction extraction requires document or document_or_tokens mode",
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
        return predicate;
    }
    for (const Entry& child : entry.value->entries)
    {
        predicate.children.push_back(BuildPredicate(child, layout));
    }
    return predicate;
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
    syntax::ParseResult parsed = syntax::ParseStructuredText(
        document->source.Bytes(),
        document->source.Id(),
        binding.mode == NativeSourceMode::Tokens
            ? syntax::ParseMode::TokensOnly
            : syntax::ParseMode::Document
    );
    if (!parsed.Succeeded()
        && binding.mode == NativeSourceMode::DocumentOrTokens)
    {
        document->structuralIssues = std::move(parsed.diagnostics);
        parsed = syntax::ParseStructuredText(
            document->source.Bytes(),
            document->source.Id(),
            syntax::ParseMode::TokensOnly
        );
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
    }
    artifact.value = std::move(document);
    return true;
}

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
    }
    return true;
}

}
