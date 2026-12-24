#include "authoring_parser.hpp"
#include "algorithm_semantic_ir.hpp"
#include "native_semantic_binding.hpp"
#include "language_syntax.hpp"
#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cstdlib>
#include <functional>
#include <initializer_list>
#include <limits>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace dillen::authoring {

namespace {

using parser::ParserCursor;
using parser::SourceSpan;
using parser::Token;
using parser::TokenKind;
using frontend::SyntaxNode;
using frontend::ParsedRoot;
using frontend::BindNode;
using frontend::ParseRoot;
using frontend::IsKeyAllowed;
using frontend::RejectUnknown;
using frontend::FindAll;
using frontend::FindUnique;
using frontend::RequireScalar;
using frontend::ReadStringProperty;
using frontend::ParseUnsigned;
using frontend::ReadUInt32Property;
using frontend::ReadInt32Property;
using frontend::ParseBooleanToken;
using frontend::ReadBoolProperty;
using frontend::ParseDoubleToken;


template <typename Parse>
bool ParseWithSemanticDiagnostic(const SyntaxNode& node, ParserCursor& cursor,
    std::string_view form, Parse parse)
{
    const auto errors = cursor.Diagnostics().ErrorCount();
    if (parse()) return true;
    if (cursor.Diagnostics().ErrorCount() == errors)
        cursor.Diagnostics().Error("dillen.authoring.semantic_parse_failed",
            "Semantic " + std::string(form) + " was rejected at this node without a more specific diagnostic",
            node.span);
    return false;
}

syntax::Node CopyAlgorithmSyntax(const syntax::Node& source,std::deque<std::string>& text)
{
    const auto copyToken = [&](syntax::Token token)
    {
        text.emplace_back(token.text);
        token.text = text.back();
        return token;
    };

    const auto initialize = [&](
        const syntax::Node& from,
        syntax::Node& to)
    {
        to.kind = from.kind;
        to.span = from.span;
        to.scalar = copyToken(from.scalar);
    };

    syntax::Node output;
    initialize(source, output);

    struct Frame
    {
        const syntax::Node* from;
        syntax::Node* to;
        std::size_t next = 0;
    };

    std::vector<Frame> work;
    work.push_back({&source, &output});

    while (!work.empty())
    {
        Frame& frame = work.back();

        if (frame.next == frame.from->entries.size())
        {
            work.pop_back();
            continue;
        }

        const auto& entry =
            frame.from->entries[frame.next++];

        syntax::Entry copied;
        copied.span = entry.span;
        copied.relation = entry.relation;

        if (entry.key)
            copied.key = copyToken(*entry.key);

        syntax::Node* child = nullptr;

        if (entry.value)
        {
            copied.value =
                std::make_unique<syntax::Node>();

            child = copied.value.get();
            initialize(*entry.value, *child);
        }

        frame.to->entries.push_back(std::move(copied));

        if (child)
        {
            work.push_back({
                entry.value.get(),
                child
            });
        }
    }
    return output;
}


kernel::AlgorithmSourceSpan ToAlgorithmSourceSpan(SourceSpan source)
{
    return source;
}

std::optional<kernel::MechanismValueKind> ParseValueKind(
    const Token& token,
    ParserCursor& cursor
)
{
    if (token.text == "null") return kernel::MechanismValueKind::Null;
    if (token.text == "boolean") return kernel::MechanismValueKind::Boolean;
    if (token.text == "integer") return kernel::MechanismValueKind::Integer;
    if (token.text == "decimal") return kernel::MechanismValueKind::Decimal;
    if (token.text == "string") return kernel::MechanismValueKind::String;
    if (token.text == "reference") return kernel::MechanismValueKind::Reference;
    if (token.text == "list") return kernel::MechanismValueKind::List;
    if (token.text == "object") return kernel::MechanismValueKind::Object;
    cursor.Diagnostics().Error(
        "dillen.authoring.value_kind_unknown",
        "unknown mechanism value kind: " + std::string(token.text),
        token.span
    );
    return std::nullopt;
}

std::optional<kernel::MechanismReferenceKind> ParseReferenceKind(
    const Token& token,
    ParserCursor& cursor
)
{
    if (token.text == "entity") return kernel::MechanismReferenceKind::Entity;
    if (token.text == "mechanism_definition")
        return kernel::MechanismReferenceKind::MechanismDefinition;
    if (token.text == "mechanism_instance")
        return kernel::MechanismReferenceKind::MechanismInstance;
    if (token.text == "resource")
        return kernel::MechanismReferenceKind::Resource;
    if (token.text == "custom") return kernel::MechanismReferenceKind::Custom;
    if (token.text == "static_definition")
        return kernel::MechanismReferenceKind::StaticDefinition;
    if (token.text == "relation")
        return kernel::MechanismReferenceKind::Relation;
    cursor.Diagnostics().Error(
        "dillen.authoring.reference_kind_unknown",
        "unknown mechanism reference kind: " + std::string(token.text),
        token.span
    );
    return std::nullopt;
}

bool ParseTypedScalar(
    const Token& token,
    kernel::MechanismValueKind kind,
    kernel::MechanismValue& output,
    ParserCursor& cursor
)
{
    switch (kind)
    {
    case kernel::MechanismValueKind::Null:
        if (token.text == "null")
        {
            output = {};
            return true;
        }
        break;
    case kernel::MechanismValueKind::Boolean:
    {
        bool value = false;
        if (ParseBooleanToken(token, value, cursor))
        {
            output = kernel::MechanismValue(value);
            return true;
        }
        return false;
    }
    case kernel::MechanismValueKind::Integer:
    {
        std::string text(token.text);
        errno = 0;
        char* end = nullptr;
        const long long value = std::strtoll(text.c_str(), &end, 10);
        if (errno != ERANGE && end == text.c_str() + text.size())
        {
            output = kernel::MechanismValue(
                static_cast<std::int64_t>(value)
            );
            return true;
        }
        break;
    }
    case kernel::MechanismValueKind::Decimal:
    {
        double value = 0.0;
        if (ParseDoubleToken(token, value, cursor))
        {
            output = kernel::MechanismValue(value);
            return true;
        }
        return false;
    }
    case kernel::MechanismValueKind::String:
        output = kernel::MechanismValue(std::string(token.text));
        return true;
    case kernel::MechanismValueKind::Reference:
    case kernel::MechanismValueKind::List:
    case kernel::MechanismValueKind::Object:
        cursor.Diagnostics().Error(
            "dillen.authoring.complex_value_not_scalar",
            "complex values require a structured value block",
            token.span
        );
        return false;
    }
    cursor.Diagnostics().Error(
        "dillen.authoring.typed_value_invalid",
        "scalar value does not match the declared field kind",
        token.span
    );
    return false;
}

bool InferScalarValue(
    const Token& token,
    kernel::MechanismValue& output,
    ParserCursor& cursor
)
{
    if (token.kind == TokenKind::QuotedString)
    {
        output = kernel::MechanismValue(std::string(token.text));
        return true;
    }
    if (token.text == "yes" || token.text == "true"
        || token.text == "no" || token.text == "false")
    {
        bool value = false;
        return ParseBooleanToken(token, value, cursor)
            && (output = kernel::MechanismValue(value), true);
    }
    if (token.text == "null")
    {
        output = {};
        return true;
    }
    if (parser::ClassifyScalarToken(token) == parser::ScalarKind::Number)
    {
        if (token.text.find('.') != std::string_view::npos
            || token.text.find('e') != std::string_view::npos
            || token.text.find('E') != std::string_view::npos)
        {
            return ParseTypedScalar(
                token,
                kernel::MechanismValueKind::Decimal,
                output,
                cursor
            );
        }
        return ParseTypedScalar(
            token,
            kernel::MechanismValueKind::Integer,
            output,
            cursor
        );
    }
    output = kernel::MechanismValue(std::string(token.text));
    return true;
}

bool ParseStaticValue(
    const SyntaxNode& node,
    kernel::MechanismValue& output,
    ParserCursor& cursor,
    std::size_t depth = 0
)
{
    if (depth > 64)
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.static_value_too_deep",
            "static Definition value nesting exceeds the supported depth",
            node.span
        );
        return false;
    }
    if (!node.block)
    {
        return InferScalarValue(node.scalar, output, cursor);
    }
    if (!node.items.empty() || node.keys.size() != 1)
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.static_value_form_required",
            "complex static Definition values require exactly one of "
            "object, list, or reference",
            node.span
        );
        return false;
    }
    const std::string_view form = node.keys.front().text;
    const SyntaxNode& body = node.values.front();
    if (!body.block)
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.static_value_block_required",
            "complex static Definition value forms require a block",
            body.span
        );
        return false;
    }
    if (form == "list")
    {
        kernel::MechanismValue::List values;
        for (const Token& item : body.items)
        {
            kernel::MechanismValue value;
            if (!InferScalarValue(item, value, cursor))
            {
                return false;
            }
            values.push_back(std::move(value));
        }
        for (std::size_t index = 0; index < body.keys.size(); ++index)
        {
            if (body.keys[index].text != "item")
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.static_list_item_expected",
                    "static Definition lists only accept item entries",
                    body.keys[index].span
                );
                return false;
            }
            kernel::MechanismValue value;
            if (!ParseStaticValue(
                    body.values[index],
                    value,
                    cursor,
                    depth + 1))
            {
                return false;
            }
            values.push_back(std::move(value));
        }
        output = kernel::MechanismValue(std::move(values));
        return true;
    }
    if (form == "object")
    {
        if (!body.items.empty())
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.static_object_field_expected",
                "static Definition objects require named fields",
                body.items.front().span
            );
            return false;
        }
        kernel::MechanismValue::Object values;
        for (std::size_t index = 0; index < body.keys.size(); ++index)
        {
            kernel::MechanismValue value;
            if (!ParseStaticValue(
                    body.values[index],
                    value,
                    cursor,
                    depth + 1))
            {
                return false;
            }
            if (!values.emplace(
                    std::string(body.keys[index].text),
                    std::move(value)).second)
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.static_object_field_duplicate",
                    "static Definition object field appears more than once: "
                        + std::string(body.keys[index].text),
                    body.keys[index].span
                );
                return false;
            }
        }
        output = kernel::MechanismValue(std::move(values));
        return true;
    }
    if (form == "reference")
    {
        std::string typeName;
        std::string definitionName;
        if (!RejectUnknown(
                body,
                {"type", "name"},
                cursor,
                "static Definition reference")
            || !ReadStringProperty(body, "type", cursor, typeName)
            || !ReadStringProperty(body, "name", cursor, definitionName))
        {
            return false;
        }
        const kernel::StaticDefinitionTypeId type =
            kernel::StableStaticDefinitionTypeId(typeName);
        output = kernel::MechanismValue(kernel::MakeStaticDefinitionReference(
            type,
            kernel::StableStaticDefinitionId(type, definitionName)
        ));
        return true;
    }
    cursor.Diagnostics().Error(
        "dillen.authoring.static_value_form_unknown",
        "unknown static Definition value form: " + std::string(form),
        node.keys.front().span
    );
    return false;
}

bool ParseStaticDefinitionFieldSchema(
    const SyntaxNode& node,
    kernel::StaticDefinitionFieldSchema& output,
    ParserCursor& cursor,
    std::size_t depth
);

bool ParseStaticDefinitionValueSchema(
    const SyntaxNode& node,
    kernel::StaticDefinitionValueSchema& output,
    ParserCursor& cursor,
    bool field,
    std::size_t depth
)
{
    if (depth > 64 || !node.block)
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.static_schema_block_required",
            "static Definition value Schema requires a block",
            node.span
        );
        return false;
    }
    const bool known = field
        ? RejectUnknown(
            node,
            {
                "name", "kind", "required", "default",
                "minimum_number", "maximum_number",
                "minimum_size", "maximum_size",
                "allowed_values", "reference_type", "element", "fields"
            },
            cursor,
            "static Definition field Schema")
        : RejectUnknown(
            node,
            {
                "kind", "minimum_number", "maximum_number",
                "minimum_size", "maximum_size",
                "allowed_values", "reference_type", "element", "fields"
            },
            cursor,
            "static Definition value Schema");
    std::string kindName;
    if (!known || !ReadStringProperty(node, "kind", cursor, kindName))
    {
        return false;
    }
    Token kindToken;
    kindToken.text = kindName;
    kindToken.span = node.span;
    const auto kind = ParseValueKind(kindToken, cursor);
    if (!kind)
    {
        return false;
    }
    output.kind = *kind;
    const auto readOptionalDouble = [&](std::string_view key,
                                        std::optional<double>& target)
    {
        const SyntaxNode* value = FindUnique(node, key, cursor, false);
        if (value == nullptr)
        {
            return !cursor.Diagnostics().HasErrors();
        }
        Token token;
        double parsed = 0.0;
        if (!RequireScalar(value, cursor, key, token)
            || !ParseDoubleToken(token, parsed, cursor))
        {
            return false;
        }
        target = parsed;
        return true;
    };
    const auto readOptionalSize = [&](std::string_view key,
                                      std::optional<std::size_t>& target)
    {
        const SyntaxNode* value = FindUnique(node, key, cursor, false);
        if (value == nullptr)
        {
            return !cursor.Diagnostics().HasErrors();
        }
        Token token;
        std::uint64_t parsed = 0;
        if (!RequireScalar(value, cursor, key, token)
            || !ParseUnsigned(
                token,
                std::numeric_limits<std::size_t>::max(),
                parsed,
                cursor))
        {
            return false;
        }
        target = static_cast<std::size_t>(parsed);
        return true;
    };
    if (!readOptionalDouble("minimum_number", output.minimumNumber)
        || !readOptionalDouble("maximum_number", output.maximumNumber)
        || !readOptionalSize("minimum_size", output.minimumSize)
        || !readOptionalSize("maximum_size", output.maximumSize))
    {
        return false;
    }
    const SyntaxNode* allowedValues = FindUnique(
        node,
        "allowed_values",
        cursor,
        false
    );
    if (allowedValues != nullptr)
    {
        if (!allowedValues->block || !allowedValues->keys.empty())
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.static_schema_allowed_values_invalid",
                "allowed_values must be a list of scalar strings",
                allowedValues->span
            );
            return false;
        }
        for (const Token& value : allowedValues->items)
        {
            output.allowedValues.emplace_back(value.text);
        }
    }
    const SyntaxNode* referenceType = FindUnique(
        node,
        "reference_type",
        cursor,
        false
    );
    if (referenceType != nullptr)
    {
        Token token;
        if (!RequireScalar(referenceType, cursor, "reference_type", token))
        {
            return false;
        }
        output.referenceType = kernel::StableStaticDefinitionTypeId(
            token.text
        );
    }
    const SyntaxNode* element = FindUnique(node, "element", cursor, false);
    if (element != nullptr)
    {
        output.listElement =
            std::make_unique<kernel::StaticDefinitionValueSchema>();
        if (!ParseStaticDefinitionValueSchema(
                *element,
                *output.listElement,
                cursor,
                false,
                depth + 1))
        {
            return false;
        }
    }
    const SyntaxNode* fields = FindUnique(node, "fields", cursor, false);
    if (fields != nullptr)
    {
        if (!fields->block || !fields->items.empty())
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.static_schema_fields_invalid",
                "static Definition object fields require field entries",
                fields->span
            );
            return false;
        }
        for (std::size_t index : FindAll(*fields, "field"))
        {
            kernel::StaticDefinitionFieldSchema nested;
            if (!ParseStaticDefinitionFieldSchema(
                    fields->values[index],
                    nested,
                    cursor,
                    depth + 1))
            {
                return false;
            }
            output.objectFields.push_back(std::move(nested));
        }
        if (FindAll(*fields, "field").size() != fields->keys.size())
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.static_schema_field_expected",
                "static Definition fields blocks only accept field entries",
                fields->span
            );
            return false;
        }
    }
    return true;
}

bool ParseStaticDefinitionFieldSchema(
    const SyntaxNode& node,
    kernel::StaticDefinitionFieldSchema& output,
    ParserCursor& cursor,
    std::size_t depth
)
{
    if (!ParseStaticDefinitionValueSchema(
            node,
            output.value,
            cursor,
            true,
            depth)
        || !ReadStringProperty(node, "name", cursor, output.name))
    {
        return false;
    }
    if (FindUnique(node, "required", cursor, false) != nullptr
        && !ReadBoolProperty(node, "required", cursor, output.required))
    {
        return false;
    }
    const SyntaxNode* defaultValue = FindUnique(
        node,
        "default",
        cursor,
        false
    );
    if (defaultValue != nullptr)
    {
        kernel::MechanismValue value;
        if (!ParseStaticValue(*defaultValue, value, cursor))
        {
            return false;
        }
        output.defaultValue = std::move(value);
    }
    return true;
}

// Defined below, next to the role schema it mainly serves.
bool ParseReferenceType(
    const SyntaxNode& node,
    kernel::MechanismReferenceKind kind,
    std::optional<std::uint64_t>& output,
    ParserCursor& cursor
);

// Parses a `roles = { <slot> = { <target> ... } }` block.
//
// Two grammars need this and they differ in exactly one way: what a target may
// be. A Mechanism Definition is written before any instance exists, so it can
// only name Entities. A Spawn is the point where instances are created with
// deterministic ids, so it can also name a Mechanism Instance by
// (mechanism, definition, ordinal) -- the same triple StableMechanismInstanceId
// is built from, which is why the id is knowable at authoring time at all.
//
// `allowMechanismInstance` is the whole difference.
bool ParseRoleBindings(
    const SyntaxNode& roles,
    bool allowMechanismInstance,
    std::map<std::string, std::vector<kernel::MechanismReference>>& output,
    ParserCursor& cursor
)
{
    if (!roles.block)
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.role_entry_expected",
            "roles must be a block of role bindings",
            roles.span
        );
        return false;
    }
    for (std::size_t index = 0; index < roles.keys.size(); ++index)
    {
        const Token& roleName = roles.keys[index];
        const SyntaxNode& binding = roles.values[index];
        // RejectUnknown takes an initializer_list, which cannot be built
        // conditionally, so the two allowed sets are spelled out.
        const bool keysValid = binding.block
            && (allowMechanismInstance
                ? RejectUnknown(
                    binding,
                    {"entity", "mechanism_instance"},
                    cursor,
                    "role binding")
                : RejectUnknown(
                    binding,
                    {"entity"},
                    cursor,
                    "role binding"));
        if (!keysValid)
        {
            return false;
        }
        std::vector<kernel::MechanismReference> references;
        for (const std::size_t entry : FindAll(binding, "entity"))
        {
            const SyntaxNode& target = binding.values[entry];
            std::string entityType;
            std::string entityDefinition;
            if (!target.block
                || !RejectUnknown(
                    target,
                    {"entity_type", "definition"},
                    cursor,
                    "role entity binding")
                || !ReadStringProperty(
                    target,
                    "entity_type",
                    cursor,
                    entityType)
                || !ReadStringProperty(
                    target,
                    "definition",
                    cursor,
                    entityDefinition))
            {
                return false;
            }
            // Resolved the same way add_relation resolves its endpoints, so a
            // role and a Relation naming the same Entity agree.
            kernel::MechanismReference reference;
            reference.kind = kernel::MechanismReferenceKind::Entity;
            reference.type = kernel::StableEntityTypeId(entityType).value;
            reference.value = kernel::StableEntityId(
                kernel::StableEntityDefinitionId(
                    kernel::StableEntityTypeId(entityType),
                    entityDefinition
                )
            ).value;
            references.push_back(reference);
        }
        for (const std::size_t entry : FindAll(binding, "mechanism_instance"))
        {
            const SyntaxNode& target = binding.values[entry];
            std::string mechanism;
            std::string definition;
            std::uint32_t ordinal = 0;
            if (!target.block
                || !RejectUnknown(
                    target,
                    {"mechanism", "definition", "ordinal"},
                    cursor,
                    "role mechanism instance binding")
                || !ReadStringProperty(target, "mechanism", cursor, mechanism)
                || !ReadStringProperty(
                    target,
                    "definition",
                    cursor,
                    definition))
            {
                return false;
            }
            // `ordinal` is optional and defaults to 0, which is the only
            // instance a Spawn with count = 1 produces.
            if (FindUnique(target, "ordinal", cursor, false) != nullptr
                && !ReadUInt32Property(target, "ordinal", cursor, ordinal))
            {
                return false;
            }
            const kernel::MechanismTypeId type =
                kernel::StableMechanismTypeId(mechanism);
            kernel::MechanismReference reference;
            reference.kind =
                kernel::MechanismReferenceKind::MechanismInstance;
            // The role schema's `reference_type` for a Mechanism Instance is
            // hashed in the Mechanism Type domain (see ParseReferenceType), so
            // the binding has to agree or RoleBindingsValid rejects it.
            reference.type = type.value;
            reference.value = kernel::StableMechanismInstanceId(
                kernel::StableMechanismDefinitionId(type, definition),
                ordinal
            ).value;
            references.push_back(reference);
        }
        if (references.empty())
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.role_entry_expected",
                "role binding names no target",
                binding.span
            );
            return false;
        }
        // emplace() keeps the FIRST binding and silently drops the rest, so a
        // duplicated slot name meant the second block was quietly ignored --
        // the author sees their binding in the file and the engine never
        // applies it. Say so instead.
        if (!output.emplace(
                std::string(roleName.text),
                std::move(references)).second)
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.role_binding_duplicate",
                "role '" + std::string(roleName.text)
                    + "' is bound more than once",
                binding.span
            );
            return false;
        }
    }
    return true;
}

bool ParseFieldSchema(
    const SyntaxNode& node,
    kernel::MechanismFieldSchema& output,
    ParserCursor& cursor
)
{
    if (!node.block
        || !RejectUnknown(
            node,
            {
                "name", "kind", "required", "default",
                "minimum_number", "maximum_number",
                "minimum_size", "maximum_size",
                "list_element_kind", "reference_kind",
                "reference_type"
            },
            cursor,
            "field schema"))
    {
        return false;
    }
    std::string kindName;
    if (!ReadStringProperty(node, "name", cursor, output.name)
        || !ReadStringProperty(node, "kind", cursor, kindName))
    {
        return false;
    }
    Token kindToken;
    kindToken.text = kindName;
    kindToken.span = node.span;
    const auto kind = ParseValueKind(kindToken, cursor);
    if (!kind)
    {
        return false;
    }
    output.kind = *kind;
    if (FindUnique(node, "required", cursor, false) != nullptr
        && !ReadBoolProperty(
            node,
            "required",
            cursor,
            output.required))
    {
        return false;
    }
    const SyntaxNode* defaultNode = FindUnique(
        node,
        "default",
        cursor,
        false
    );
    if (defaultNode != nullptr)
    {
        kernel::MechanismValue value;
        if (defaultNode->block)
        {
            if (!ParseStaticValue(*defaultNode, value, cursor))
            {
                return false;
            }
            if (value.Kind() != output.kind)
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.typed_value_invalid",
                    "structured default does not match the declared field kind",
                    defaultNode->span
                );
                return false;
            }
        }
        else if (!ParseTypedScalar(
                defaultNode->scalar, output.kind, value, cursor))
        {
            return false;
        }
        output.defaultValue = std::move(value);
    }
    const auto readOptionalDouble = [&](std::string_view key,
                                        std::optional<double>& target)
    {
        const SyntaxNode* value = FindUnique(node, key, cursor, false);
        if (value == nullptr)
        {
            return !cursor.Diagnostics().HasErrors();
        }
        Token token;
        double parsed = 0.0;
        if (!RequireScalar(value, cursor, key, token)
            || !ParseDoubleToken(token, parsed, cursor))
        {
            return false;
        }
        target = parsed;
        return true;
    };
    if (!readOptionalDouble("minimum_number", output.minimumNumber)
        || !readOptionalDouble("maximum_number", output.maximumNumber))
    {
        return false;
    }
    const auto readOptionalSize = [&](std::string_view key,
                                      std::optional<std::size_t>& target)
    {
        const SyntaxNode* value = FindUnique(node, key, cursor, false);
        if (value == nullptr)
        {
            return !cursor.Diagnostics().HasErrors();
        }
        Token token;
        std::uint64_t parsed = 0;
        if (!RequireScalar(value, cursor, key, token)
            || !ParseUnsigned(
                token,
                std::numeric_limits<std::size_t>::max(),
                parsed,
                cursor))
        {
            return false;
        }
        target = static_cast<std::size_t>(parsed);
        return true;
    };
    if (!readOptionalSize("minimum_size", output.minimumSize)
        || !readOptionalSize("maximum_size", output.maximumSize))
    {
        return false;
    }
    const SyntaxNode* elementKind = FindUnique(
        node,
        "list_element_kind",
        cursor,
        false
    );
    if (elementKind != nullptr)
    {
        Token token;
        if (!RequireScalar(
                elementKind,
                cursor,
                "list_element_kind",
                token))
        {
            return false;
        }
        output.listElementKind = ParseValueKind(token, cursor);
        if (!output.listElementKind)
        {
            return false;
        }
    }
    const SyntaxNode* referenceKind = FindUnique(
        node,
        "reference_kind",
        cursor,
        false
    );
    if (referenceKind != nullptr)
    {
        Token token;
        if (!RequireScalar(
                referenceKind,
                cursor,
                "reference_kind",
                token))
        {
            return false;
        }
        output.referenceKind = ParseReferenceKind(token, cursor);
        if (!output.referenceKind)
        {
            return false;
        }
    }
    // A field's reference kind is optional; without one there is no domain to
    // hash a reference_type in, so it stays unparsed rather than guessing.
    if (!output.referenceKind)
    {
        return true;
    }
    return ParseReferenceType(
        node,
        *output.referenceKind,
        output.referenceType,
        cursor
    );
}

// `reference_type` narrows a reference to one target type. It used to accept
// only a bare 64-bit number -- the raw hash -- which no author would ever
// write, so the property was unusable in practice and nothing in the tree set
// it. It now takes the symbolic name and hashes it in the domain the
// reference kind implies, the same way every other name in the DSL is
// resolved.
//
// This matters beyond ergonomics: the Runtime Compiler needs the target type
// to resolve a `role -> mechanism field` read path against the right layout.
// Without it the field name was resolved against the *calling* mechanism's
// layout, which silently lands on a same-named field of the wrong type.
bool ParseReferenceType(
    const SyntaxNode& node,
    kernel::MechanismReferenceKind kind,
    std::optional<std::uint64_t>& output,
    ParserCursor& cursor
)
{
    const SyntaxNode* referenceType = FindUnique(
        node,
        "reference_type",
        cursor,
        false
    );
    if (referenceType == nullptr)
    {
        return true;
    }
    Token token;
    if (!RequireScalar(referenceType, cursor, "reference_type", token))
    {
        return false;
    }
    const std::string name(token.text);
    switch (kind)
    {
    case kernel::MechanismReferenceKind::Entity:
        output = kernel::StableEntityTypeId(name).value;
        return true;
    case kernel::MechanismReferenceKind::MechanismDefinition:
    case kernel::MechanismReferenceKind::MechanismInstance:
        output = kernel::StableMechanismTypeId(name).value;
        return true;
    case kernel::MechanismReferenceKind::StaticDefinition:
        output = kernel::StableStaticDefinitionTypeId(name).value;
        return true;
    case kernel::MechanismReferenceKind::Relation:
        output = kernel::StableRelationTypeId(name).value;
        return true;
    case kernel::MechanismReferenceKind::Resource:
    case kernel::MechanismReferenceKind::Custom:
    {
        char* end = nullptr;
        errno = 0;
        const unsigned long long legacy = std::strtoull(
            name.c_str(),
            &end,
            0
        );
        if (errno != ERANGE && end == name.c_str() + name.size())
        {
            output = static_cast<std::uint64_t>(legacy);
            return true;
        }
        if (!kernel::IsValidMechanismSymbol(name))
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.reference_type_invalid",
                "reference_type for resource/custom references must be a "
                "valid symbol or legacy unsigned number",
                referenceType->span
            );
            return false;
        }
        output = kernel::StableOpaqueReferenceTypeId(name);
        return true;
    }
    }
    return false;
}

bool ParseRoleSchema(
    const SyntaxNode& node,
    kernel::MechanismRoleSchema& output,
    ParserCursor& cursor
)
{
    if (!node.block
        || !RejectUnknown(
            node,
            {
                "name", "reference_kind", "reference_type",
                "minimum_count", "maximum_count"
            },
            cursor,
            "role schema"))
    {
        return false;
    }
    std::string referenceKind;
    if (!ReadStringProperty(node, "name", cursor, output.name)
        || !ReadStringProperty(
            node,
            "reference_kind",
            cursor,
            referenceKind))
    {
        return false;
    }
    Token kindToken;
    kindToken.text = referenceKind;
    kindToken.span = node.span;
    const auto parsedKind = ParseReferenceKind(kindToken, cursor);
    if (!parsedKind)
    {
        return false;
    }
    output.referenceKind = *parsedKind;
    std::uint32_t minimum = 0;
    if (FindUnique(node, "minimum_count", cursor, false) != nullptr)
    {
        if (!ReadUInt32Property(
                node,
                "minimum_count",
                cursor,
                minimum))
        {
            return false;
        }
        output.minimumCount = minimum;
    }
    if (FindUnique(node, "maximum_count", cursor, false) != nullptr)
    {
        std::uint32_t maximum = 0;
        if (!ReadUInt32Property(
                node,
                "maximum_count",
                cursor,
                maximum))
        {
            return false;
        }
        output.maximumCount = maximum;
    }
    return ParseReferenceType(
        node,
        output.referenceKind,
        output.referenceType,
        cursor
    );
}

bool ParseScalarFieldMap(
    const SyntaxNode& node,
    std::map<std::string, kernel::MechanismValue>& output,
    ParserCursor& cursor
)
{
    if (!node.block || !node.items.empty())
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.field_map_required",
            "fields must be a property block",
            node.span
        );
        return false;
    }
    for (std::size_t index = 0; index < node.keys.size(); ++index)
    {
        const SyntaxNode& valueNode = node.values[index];
        if (valueNode.block)
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.scalar_field_required",
                "initial field values are scalar in the current authoring format",
                valueNode.span
            );
            return false;
        }
        kernel::MechanismValue value;
        if (!InferScalarValue(valueNode.scalar, value, cursor)
            || !output.emplace(
                std::string(node.keys[index].text),
                std::move(value)).second)
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.duplicate_field",
                "initial field appears more than once",
                node.keys[index].span
            );
            return false;
        }
    }
    return true;
}

bool ParseStructuredFieldMap(
    const SyntaxNode& node,
    std::map<std::string, kernel::MechanismValue>& output,
    ParserCursor& cursor
)
{
    if (!node.block || !node.items.empty())
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.field_map_required",
            "fields must be a property block",
            node.span
        );
        return false;
    }
    for (std::size_t index = 0; index < node.keys.size(); ++index)
    {
        kernel::MechanismValue value;
        if (!ParseStaticValue(node.values[index], value, cursor))
        {
            return false;
        }
        if (!output.emplace(
                std::string(node.keys[index].text),
                std::move(value)).second)
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.duplicate_field",
                "initial field appears more than once",
                node.keys[index].span
            );
            return false;
        }
    }
    return true;
}

std::optional<kernel::AlgorithmBackend> ParseBackend(
    const Token& token,
    ParserCursor& cursor
)
{
    if (token.text == "declarative") return kernel::AlgorithmBackend::Declarative;
    if (token.text == "script") return kernel::AlgorithmBackend::Script;
    if (token.text == "native") return kernel::AlgorithmBackend::Native;
    cursor.Diagnostics().Error(
        "dillen.authoring.algorithm_backend_unknown",
        "unknown algorithm backend: " + std::string(token.text),
        token.span
    );
    return std::nullopt;
}

std::optional<kernel::AlgorithmFailurePolicy> ParseFailurePolicy(
    const Token& token,
    ParserCursor& cursor
)
{
    if (token.text == "isolate_instance")
        return kernel::AlgorithmFailurePolicy::IsolateInstance;
    if (token.text == "pause_instance")
        return kernel::AlgorithmFailurePolicy::PauseInstance;
    if (token.text == "fail_instance")
        return kernel::AlgorithmFailurePolicy::FailInstance;
    cursor.Diagnostics().Error(
        "dillen.authoring.algorithm_failure_policy_unknown",
        "unknown algorithm failure policy: " + std::string(token.text),
        token.span
    );
    return std::nullopt;
}

bool ParseAlgorithmExecutionPolicy(
    const SyntaxNode& node,
    kernel::AlgorithmExecutionPolicy& output,
    ParserCursor& cursor
)
{
    if (!node.block
        || !node.items.empty()
        || !RejectUnknown(
            node,
            {
                "instruction_budget",
                "script_slice_instruction_budget",
                "script_memory_limit_bytes",
                "tick_phase",
                "wall_clock_warning_microseconds",
                "timeout_microseconds", "failure_policy"
            },
            cursor,
            "algorithm execution policy"))
    {
        return false;
    }
    if (FindUnique(
            node,
            "instruction_budget",
            cursor,
            false) != nullptr
        && !ReadUInt32Property(
            node,
            "instruction_budget",
            cursor,
            output.instructionBudget))
    {
        return false;
    }
    if (FindUnique(node, "tick_phase", cursor, false) != nullptr
        && !ReadUInt32Property(node, "tick_phase", cursor, output.tickPhase))
    {
        return false;
    }
    if (FindUnique(
            node,
            "script_slice_instruction_budget",
            cursor,
            false) != nullptr
        && !ReadUInt32Property(
            node,
            "script_slice_instruction_budget",
            cursor,
            output.scriptSliceInstructionBudget))
    {
        return false;
    }
    if (FindUnique(
            node,
            "script_memory_limit_bytes",
            cursor,
            false) != nullptr
        && !ReadUInt32Property(
            node,
            "script_memory_limit_bytes",
            cursor,
            output.scriptMemoryLimitBytes))
    {
        return false;
    }
    const SyntaxNode* wallClockWarning = FindUnique(
        node,
        "wall_clock_warning_microseconds",
        cursor,
        false
    );
    const SyntaxNode* legacyTimeout = FindUnique(
        node,
        "timeout_microseconds",
        cursor,
        false
    );
    if (wallClockWarning != nullptr && legacyTimeout != nullptr)
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.algorithm_wall_clock_policy_conflict",
            "wall_clock_warning_microseconds and the legacy "
                "timeout_microseconds alias are mutually exclusive",
            node.span
        );
        return false;
    }
    if (wallClockWarning != nullptr
        && !ReadUInt32Property(
            node,
            "wall_clock_warning_microseconds",
            cursor,
            output.wallClockWarningMicroseconds))
    {
        return false;
    }
    if (legacyTimeout != nullptr
        && !ReadUInt32Property(
            node,
            "timeout_microseconds",
            cursor,
            output.wallClockWarningMicroseconds))
    {
        return false;
    }
    const SyntaxNode* failurePolicy = FindUnique(
        node,
        "failure_policy",
        cursor,
        false
    );
    if (failurePolicy != nullptr)
    {
        Token token;
        if (!RequireScalar(
                failurePolicy,
                cursor,
                "failure_policy",
                token))
        {
            return false;
        }
        const auto parsed = ParseFailurePolicy(token, cursor);
        if (!parsed)
        {
            return false;
        }
        output.failurePolicy = *parsed;
    }
    if (!kernel::IsValidAlgorithmExecutionPolicy(output))
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.algorithm_execution_policy_invalid",
            "algorithm instruction budget must be greater than zero",
            node.span
        );
        return false;
    }
    return true;
}

std::optional<kernel::AlgorithmEntryPoint> ParseEntryPoint(
    const Token& token,
    ParserCursor& cursor
)
{
    if (token.text == "create") return kernel::AlgorithmEntryPoint::Create;
    if (token.text == "tick") return kernel::AlgorithmEntryPoint::Tick;
    if (token.text == "event") return kernel::AlgorithmEntryPoint::Event;
    if (token.text == "command") return kernel::AlgorithmEntryPoint::Command;
    if (token.text == "destroy") return kernel::AlgorithmEntryPoint::Destroy;
    cursor.Diagnostics().Error(
        "dillen.authoring.algorithm_entry_unknown",
        "unknown algorithm entry point: " + std::string(token.text),
        token.span
    );
    return std::nullopt;
}

std::optional<kernel::MechanismLifecycleState> ParseLifecycleState(
    const Token& token,
    ParserCursor& cursor
)
{
    if (token.text == "created")
        return kernel::MechanismLifecycleState::Created;
    if (token.text == "active")
        return kernel::MechanismLifecycleState::Active;
    if (token.text == "paused")
        return kernel::MechanismLifecycleState::Paused;
    if (token.text == "completed")
        return kernel::MechanismLifecycleState::Completed;
    if (token.text == "failed")
        return kernel::MechanismLifecycleState::Failed;
    cursor.Diagnostics().Error(
        "dillen.authoring.lifecycle_state_unknown",
        "unknown mechanism lifecycle state: " + std::string(token.text),
        token.span
    );
    return std::nullopt;
}

// Defined below; the condition grammar needs read paths and the read-path
// grammar is easier to read next to the instruction that uses it.
bool ParseReadPath(
    const SyntaxNode& node,
    kernel::AlgorithmReadPathDefinition& output,
    ParserCursor& cursor
);
bool ParseCompareOperator(
    const SyntaxNode& node,
    kernel::AlgorithmCompareOperator& output,
    ParserCursor& cursor
);

// Shared by the constant and the computed forms of a field instruction, and
// by every generic transaction instruction: one `when` block, one grammar.
bool ParseAlgorithmConditions(
    const SyntaxNode& node,
    std::vector<kernel::AlgorithmConditionDefinition>& conditions,
    ParserCursor& cursor
)
{
    const SyntaxNode* when = FindUnique(node, "when", cursor, false);
    if (when != nullptr)
    {
        if (!when->block || !when->items.empty())
        {
            return false;
        }
        for (std::size_t index = 0; index < when->keys.size(); ++index)
        {
            const Token& name = when->keys[index];
            const SyntaxNode& conditionNode = when->values[index];
            kernel::AlgorithmConditionDefinition condition;
            if (name.text == "compare")
            {
                // The general form. field_equals stays as its own kind so
                // existing content keeps lowering to exactly the same bytes.
                if (!conditionNode.block
                    || !RejectUnknown(
                        conditionNode,
                        {"left", "op", "right"},
                        cursor,
                        "compare condition"))
                {
                    return false;
                }
                const SyntaxNode* left =
                    FindUnique(conditionNode, "left", cursor, true);
                const SyntaxNode* right =
                    FindUnique(conditionNode, "right", cursor, true);
                condition.kind = kernel::AlgorithmConditionKind::Compare;
                if (left == nullptr
                    || right == nullptr
                    || !ParseReadPath(*left, condition.left, cursor)
                    || !ParseReadPath(*right, condition.right, cursor)
                    || !ParseCompareOperator(
                        conditionNode,
                        condition.compare,
                        cursor))
                {
                    return false;
                }
            }
            else if (name.text == "field_equals")
            {
                if (!conditionNode.block
                    || !RejectUnknown(
                        conditionNode,
                        {"field", "value"},
                        cursor,
                        "field condition"))
                {
                    return false;
                }
                const SyntaxNode* conditionValue = FindUnique(
                    conditionNode,
                    "value",
                    cursor,
                    true
                );
                Token token;
                condition.kind =
                    kernel::AlgorithmConditionKind::SelfFieldEquals;
                if (!ReadStringProperty(
                        conditionNode,
                        "field",
                        cursor,
                        condition.field)
                    || !RequireScalar(
                        conditionValue,
                        cursor,
                        "value",
                        token)
                    || !InferScalarValue(token, condition.value, cursor))
                {
                    return false;
                }
            }
            else if (name.text == "query_at_least")
            {
                if (!conditionNode.block
                    || !RejectUnknown(
                        conditionNode,
                        {"kind", "type", "count"},
                        cursor,
                        "query condition"))
                {
                    return false;
                }
                std::string queryKindName;
                std::string type;
                std::uint32_t count = 0;
                condition.kind =
                    kernel::AlgorithmConditionKind::QueryCountAtLeast;
                if (!ReadStringProperty(
                        conditionNode,
                        "kind",
                        cursor,
                        queryKindName)
                    || !ReadStringProperty(
                        conditionNode,
                        "type",
                        cursor,
                        type)
                    || !ReadUInt32Property(
                        conditionNode,
                        "count",
                        cursor,
                        count))
                {
                    return false;
                }
                condition.minimumCount = count;
                if (queryKindName == "entity")
                {
                    condition.queryKind = kernel::AlgorithmQueryKind::EntityType;
                    condition.queryType =
                        kernel::StableEntityTypeId(type).value;
                }
                else if (queryKindName == "component")
                {
                    condition.queryKind =
                        kernel::AlgorithmQueryKind::ComponentType;
                    condition.queryType =
                        kernel::StableComponentTypeId(type).value;
                }
                else if (queryKindName == "relation")
                {
                    condition.queryKind =
                        kernel::AlgorithmQueryKind::RelationType;
                    condition.queryType =
                        kernel::StableRelationTypeId(type).value;
                }
                else if (queryKindName == "mechanism")
                {
                    condition.queryKind =
                        kernel::AlgorithmQueryKind::MechanismType;
                    condition.queryType =
                        kernel::StableMechanismTypeId(type).value;
                }
                else
                {
                    cursor.Diagnostics().Error(
                        "dillen.authoring.query_kind_unknown",
                        "unknown declarative Query kind: " + queryKindName,
                        conditionNode.span
                    );
                    return false;
                }
            }
            else if (name.text == "scheduled_event")
            {
                Token token;
                if (!RequireScalar(
                        &conditionNode,
                        cursor,
                        "scheduled_event",
                        token))
                {
                    return false;
                }
                condition.kind = kernel::AlgorithmConditionKind::
                    ScheduledEventTypeEquals;
                condition.eventType = kernel::StableAlgorithmEventTypeId(
                    token.text
                );
            }
            else if (name.text == "capability_invoked")
            {
                Token token;
                if (!RequireScalar(
                        &conditionNode,
                        cursor,
                        "capability_invoked",
                        token))
                {
                    return false;
                }
                // Sugar over ScheduledEventTypeEquals: a Capability invocation
                // is delivered on its own derived inbox event type.
                condition.kind = kernel::AlgorithmConditionKind::
                    ScheduledEventTypeEquals;
                condition.eventType = kernel::CapabilityDeliveryEventType(
                    token.text
                );
            }
            else if (name.text == "rng_modulo")
            {
                if (!conditionNode.block
                    || !RejectUnknown(
                        conditionNode,
                        {"stream", "offset", "modulo", "equals"},
                        cursor,
                        "RNG condition"))
                {
                    return false;
                }
                std::string stream;
                std::uint32_t offset = 0;
                std::uint32_t modulo = 0;
                std::uint32_t equals = 0;
                condition.kind =
                    kernel::AlgorithmConditionKind::RngModuloEquals;
                if (!ReadStringProperty(
                        conditionNode,
                        "stream",
                        cursor,
                        stream)
                    || !ReadUInt32Property(
                        conditionNode,
                        "modulo",
                        cursor,
                        modulo)
                    || !ReadUInt32Property(
                        conditionNode,
                        "equals",
                        cursor,
                        equals))
                {
                    return false;
                }
                if (FindUnique(
                        conditionNode,
                        "offset",
                        cursor,
                        false) != nullptr
                    && !ReadUInt32Property(
                        conditionNode,
                        "offset",
                        cursor,
                        offset))
                {
                    return false;
                }
                condition.rngStream = kernel::StableRngStreamId(stream);
                condition.rngOffset = offset;
                condition.rngModulo = modulo;
                condition.rngEquals = equals;
            }
            else
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.algorithm_condition_unknown",
                    "unknown declarative condition: "
                        + std::string(name.text),
                    name.span
                );
                return false;
            }
            condition.sourceSpan = ToAlgorithmSourceSpan(conditionNode.span);
            conditions.push_back(std::move(condition));
        }
    }
    return true;
}

// A read path: where a run-time operand comes from.
//
//   { constant = 5 }
//   { event_payload = yes }
//   { self_field = ore_input }
//   { role = peer    field = counter }                     Mechanism field
//   { role = anchor  component = dillen.game.stock  field = amount }
//   { role = anchor  relation = { type = ...  direction = outgoing }
//     component = ...  field = ...  reduce = sum }
//
// One grammar covers the scalar and the aggregate case, because they are the
// same thing: a role slot holds a list, a Relation hop widens it again, and
// `reduce` says what a set of values means. Omitting `reduce` means
// require_one -- a path that reaches two values is an error rather than a
// silent "first one wins".
bool ParseReadPath(
    const SyntaxNode& node,
    kernel::AlgorithmReadPathDefinition& output,
    ParserCursor& cursor
)
{
    if (!node.block
        || !RejectUnknown(
            node,
            {
                "constant", "event_payload", "self_field", "role",
                "relation", "component", "field", "reduce"
            },
            cursor,
            "read path"))
    {
        return false;
    }

    const auto has = [&node, &cursor](std::string_view key)
    {
        return FindUnique(node, key, cursor, false) != nullptr;
    };

    int roots = 0;
    roots += has("constant") ? 1 : 0;
    roots += has("event_payload") ? 1 : 0;
    roots += has("self_field") ? 1 : 0;
    roots += has("role") ? 1 : 0;
    if (roots != 1)
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.read_path_root_invalid",
            "a read path needs exactly one of constant, event_payload, "
            "self_field or role",
            node.span
        );
        return false;
    }

    if (has("reduce"))
    {
        std::string reduce;
        if (!ReadStringProperty(node, "reduce", cursor, reduce))
        {
            return false;
        }
        if (reduce == "require_one")
        {
            output.reduce = kernel::AlgorithmReduce::RequireOne;
        }
        else if (reduce == "sum")
        {
            output.reduce = kernel::AlgorithmReduce::Sum;
        }
        else if (reduce == "count")
        {
            output.reduce = kernel::AlgorithmReduce::Count;
        }
        else if (reduce == "min")
        {
            output.reduce = kernel::AlgorithmReduce::Minimum;
        }
        else if (reduce == "max")
        {
            output.reduce = kernel::AlgorithmReduce::Maximum;
        }
        else
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.read_path_reduce_unknown",
                "unknown reducer: " + reduce,
                node.span
            );
            return false;
        }
    }

    if (has("constant"))
    {
        const SyntaxNode* value = FindUnique(node, "constant", cursor, true);
        Token token;
        if (!RequireScalar(value, cursor, "constant", token)
            || !InferScalarValue(token, output.constant, cursor))
        {
            return false;
        }
        output.root = kernel::AlgorithmReadRoot::Constant;
        output.terminal = kernel::AlgorithmReadTerminal::Value;
        return true;
    }
    if (has("event_payload"))
    {
        bool enabled = false;
        if (!ReadBoolProperty(node, "event_payload", cursor, enabled, false))
        {
            return false;
        }
        if (!enabled)
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.read_path_root_invalid",
                "event_payload must be enabled with yes",
                node.span
            );
            return false;
        }
        output.root = kernel::AlgorithmReadRoot::EventPayload;
        output.terminal = kernel::AlgorithmReadTerminal::Value;
        return true;
    }
    if (has("self_field"))
    {
        if (!ReadStringProperty(node, "self_field", cursor, output.selfField))
        {
            return false;
        }
        output.root = kernel::AlgorithmReadRoot::SelfField;
        output.terminal = kernel::AlgorithmReadTerminal::Value;
        return true;
    }

    // role
    if (!ReadStringProperty(node, "role", cursor, output.role))
    {
        return false;
    }
    output.root = kernel::AlgorithmReadRoot::RoleTarget;
    if (!has("field"))
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.read_path_terminal_missing",
            "a role read path must name the field it reads",
            node.span
        );
        return false;
    }

    if (has("relation"))
    {
        const SyntaxNode* relation = FindUnique(node, "relation", cursor, true);
        if (relation == nullptr
            || !relation->block
            || !RejectUnknown(
                *relation,
                {"type", "direction"},
                cursor,
                "read path relation"))
        {
            return false;
        }
        std::string type;
        if (!ReadStringProperty(*relation, "type", cursor, type))
        {
            return false;
        }
        output.traverseRelation = true;
        output.relationType = kernel::StableRelationTypeId(type);
        std::string direction = "outgoing";
        if (FindUnique(*relation, "direction", cursor, false) != nullptr
            && !ReadStringProperty(*relation, "direction", cursor, direction))
        {
            return false;
        }
        if (direction == "outgoing")
        {
            output.direction = kernel::AlgorithmRelationDirection::Outgoing;
        }
        else if (direction == "incoming")
        {
            output.direction = kernel::AlgorithmRelationDirection::Incoming;
        }
        else
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.read_path_direction_unknown",
                "relation direction must be outgoing or incoming",
                relation->span
            );
            return false;
        }
    }

    if (has("component"))
    {
        std::string component;
        if (!ReadStringProperty(node, "component", cursor, component)
            || !ReadStringProperty(
                node,
                "field",
                cursor,
                output.componentField))
        {
            return false;
        }
        output.component = kernel::StableComponentTypeId(component);
        output.terminal = kernel::AlgorithmReadTerminal::ComponentField;
        return true;
    }

    // No component: the role must reference Mechanism Instances, and a
    // Relation hop lands on an Entity, so the two cannot combine. The compiler
    // re-checks this against the role's declared reference kind.
    if (output.traverseRelation)
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.read_path_terminal_missing",
            "a Relation hop ends at an Entity, so it needs a component to read",
            node.span
        );
        return false;
    }
    if (!ReadStringProperty(node, "field", cursor, output.targetField))
    {
        return false;
    }
    output.terminal = kernel::AlgorithmReadTerminal::MechanismField;
    return true;
}

bool ParseBinaryOperator(
    const SyntaxNode& node,
    kernel::AlgorithmBinaryOperator& output,
    ParserCursor& cursor
)
{
    std::string op;
    if (!ReadStringProperty(node, "op", cursor, op))
    {
        return false;
    }
    if (op == "add") { output = kernel::AlgorithmBinaryOperator::Add; }
    else if (op == "sub") { output = kernel::AlgorithmBinaryOperator::Subtract; }
    else if (op == "mul") { output = kernel::AlgorithmBinaryOperator::Multiply; }
    else if (op == "div") { output = kernel::AlgorithmBinaryOperator::Divide; }
    else if (op == "min") { output = kernel::AlgorithmBinaryOperator::Minimum; }
    else if (op == "max") { output = kernel::AlgorithmBinaryOperator::Maximum; }
    else
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.binary_operator_unknown",
            "unknown operator: " + op,
            node.span
        );
        return false;
    }
    return true;
}

bool ParseCompareOperator(
    const SyntaxNode& node,
    kernel::AlgorithmCompareOperator& output,
    ParserCursor& cursor
)
{
    std::string op;
    if (!ReadStringProperty(node, "op", cursor, op))
    {
        return false;
    }
    if (op == "eq") { output = kernel::AlgorithmCompareOperator::Equal; }
    else if (op == "ne") { output = kernel::AlgorithmCompareOperator::NotEqual; }
    else if (op == "lt") { output = kernel::AlgorithmCompareOperator::Less; }
    else if (op == "lte")
    {
        output = kernel::AlgorithmCompareOperator::LessOrEqual;
    }
    else if (op == "gt") { output = kernel::AlgorithmCompareOperator::Greater; }
    else if (op == "gte")
    {
        output = kernel::AlgorithmCompareOperator::GreaterOrEqual;
    }
    else
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.compare_operator_unknown",
            "unknown comparison: " + op,
            node.span
        );
        return false;
    }
    return true;
}

void RebaseSemanticExpressionNode(
    kernel::AlgorithmSemanticExpressionNode& node,
    kernel::AlgorithmSemanticExpressionNodeId offset
)
{
    const auto rebase = [offset](
        kernel::AlgorithmSemanticExpressionNodeId& id)
    {
        if (id != kernel::kInvalidAlgorithmSemanticExpressionNode)
        {
            id += offset;
        }
    };
    rebase(node.left);
    rebase(node.right);
    rebase(node.target);
    for (kernel::AlgorithmSemanticExpressionNodeId& element : node.elements)
    {
        rebase(element);
    }
}

kernel::AlgorithmSemanticExpressionNodeId AppendSemanticExpression(
    kernel::AlgorithmSemanticExpression& output,
    kernel::AlgorithmSemanticExpression child
)
{
    const auto offset = static_cast<
        kernel::AlgorithmSemanticExpressionNodeId>(output.nodes.size());
    for (kernel::AlgorithmSemanticExpressionNode& node : child.nodes)
    {
        RebaseSemanticExpressionNode(node, offset);
        output.nodes.push_back(std::move(node));
    }
    return child.root + offset;
}

bool ParseSemanticScope(const SyntaxNode& node, kernel::AlgorithmSemanticScope& output,
    ParserCursor& cursor, std::size_t depth);

bool ParseSemanticExpression(
    const SyntaxNode& node,
    kernel::AlgorithmSemanticExpression& output,
    ParserCursor& cursor,
    std::size_t depth = 0
)
{
    return ParseWithSemanticDiagnostic(node, cursor, "expression", [&]() -> bool {
    if (depth > 64)
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.semantic_expression_too_deep",
            "Semantic expression nesting exceeds the supported depth: " + std::to_string(depth) + " > 64",
            node.span
        );
        return false;
    }
    if (!node.block)
    {
        kernel::AlgorithmSemanticExpressionNode value;
        value.kind = kernel::AlgorithmSemanticExpressionKind::Constant;
        value.sourceSpan = ToAlgorithmSourceSpan(node.span);
        if (!InferScalarValue(node.scalar, value.constant, cursor))
        {
            return false;
        }
        output.nodes.push_back(std::move(value));
        output.root = 0;
        return true;
    }
    if (!node.items.empty() || node.keys.size() != 1)
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.semantic_expression_form_required",
            "Semantic expression requires exactly one expression form",
            node.span
        );
        return false;
    }
    const std::string_view form = node.keys.front().text;
    const SyntaxNode& body = node.values.front();
    kernel::AlgorithmSemanticExpressionNode root;
    root.sourceSpan = ToAlgorithmSourceSpan(node.span);
    if (form == "constant")
    {
        root.kind = kernel::AlgorithmSemanticExpressionKind::Constant;
        if (!ParseStaticValue(body, root.constant, cursor)) return false;
    }
    else if (form == "calendar" || form == "calendar_date" || form == "calendar_decode")
    {
        const bool reading = form == "calendar";
        const bool decoding = form == "calendar_decode";
        if (!body.block || !RejectUnknown(body, reading
                ? std::initializer_list<std::string_view>{"part", "units_per_day", "units_per_tick", "month_lengths", "initialized", "origin_units", "origin_tick"}
                : decoding ? std::initializer_list<std::string_view>{"part", "units_per_day", "units_per_tick", "month_lengths", "value"}
                : std::initializer_list<std::string_view>{"units_per_day", "units_per_tick", "month_lengths", "value"}, cursor, "Semantic calendar expression")) return false;
        root.kind = reading || decoding ? kernel::AlgorithmSemanticExpressionKind::Calendar : kernel::AlgorithmSemanticExpressionKind::CalendarDate;
        if ((reading || decoding) && !ReadStringProperty(body, "part", cursor, root.calendarPart)) return false;
        const std::vector<std::string_view> fields = reading
            ? std::vector<std::string_view>{"units_per_day", "units_per_tick", "month_lengths", "initialized", "origin_units", "origin_tick"}
            : std::vector<std::string_view>{"units_per_day", "units_per_tick", "month_lengths", "value"};
        for (const auto field : fields)
        {
            const auto* value = FindUnique(body, field, cursor, true);
            kernel::AlgorithmSemanticExpression child;
            if (!value || !ParseSemanticExpression(*value, child, cursor, depth + 1)) return false;
            root.elements.push_back(AppendSemanticExpression(output, std::move(child)));
        }
    }
    else if (form == "event_payload")
    {
        bool enabled = false;
        if (body.block
            || !ParseBooleanToken(body.scalar, enabled, cursor)
            || !enabled)
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.semantic_event_payload_invalid",
                "event_payload must be enabled with yes",
                body.span
            );
            return false;
        }
        root.kind = kernel::AlgorithmSemanticExpressionKind::EventPayload;
    }
    else if (form == "scope_value" || form == "graph_distance")
    {
        root.kind = form == "graph_distance" ? kernel::AlgorithmSemanticExpressionKind::GraphDistance
            : kernel::AlgorithmSemanticExpressionKind::ScopeValue;
        if (!body.block)
        {
            if (body.scalar.text != "current")
            {
                root.contextName = std::string(body.scalar.text);
            }
        }
        else if (!RejectUnknown(
                body,
                {"context"},
                cursor,
                "Semantic Scope value"))
        {
            return false;
        }
        else if (FindUnique(body, "context", cursor, false) != nullptr
            && !ReadStringProperty(
                body, "context", cursor, root.contextName))
        {
            return false;
        }
    }
    else if (form == "read_path")
    {
        root.kind = kernel::AlgorithmSemanticExpressionKind::ReadPath;
        auto readPath = std::make_shared<kernel::AlgorithmReadPathDefinition>();
        if (!ParseReadPath(body, *readPath, cursor)) return false;
        root.readPath = std::move(readPath);
    }
    else if (form == "context_condition")
    {
        if (!body.block || !body.items.empty()
            || !RejectUnknown(body, {"namespace", "identity", "subject", "predicate", "roles", "inputs"},
                cursor, "Semantic Context condition")) return false;
        root.kind = kernel::AlgorithmSemanticExpressionKind::ContextCondition;
        if (!ReadStringProperty(body, "namespace", cursor, root.contextNamespace)) return false;
        const auto* predicateValue = FindUnique(body, "predicate", cursor, false);
        if (predicateValue && predicateValue->block)
        {
            kernel::AlgorithmSemanticExpression predicateExpression;
            if (!ParseSemanticExpression(*predicateValue, predicateExpression, cursor, depth + 1)) return false;
            root.right = AppendSemanticExpression(output, std::move(predicateExpression));
        }
        else if (predicateValue && (!ReadStringProperty(body, "predicate", cursor, root.contextPredicate)
                || root.contextPredicate.empty()))
        {
            cursor.Diagnostics().Error("dillen.authoring.context_condition_predicate_invalid",
                "Context condition predicate must be a nonempty name", body.span);
            return false;
        }
        const auto* identity = FindUnique(body, "identity", cursor, true);
        const auto* subject = FindUnique(body, "subject", cursor, true);
        kernel::AlgorithmSemanticExpression identityExpression;
        kernel::AlgorithmSemanticExpression subjectExpression;
        if (!identity || !subject
            || !ParseSemanticExpression(*identity, identityExpression, cursor, depth + 1)
            || !ParseSemanticExpression(*subject, subjectExpression, cursor, depth + 1)) return false;
        root.left = AppendSemanticExpression(output, std::move(identityExpression));
        root.target = AppendSemanticExpression(output, std::move(subjectExpression));
        if (const auto* roles = FindUnique(body, "roles", cursor, false))
        {
            if (!roles->block || !roles->items.empty())
            {
                cursor.Diagnostics().Error("dillen.authoring.context_condition_roles_invalid",
                    "Context condition roles require named expression assignments", roles->span);
                return false;
            }
            std::set<std::string> names;
            for (std::size_t index = 0; index < roles->keys.size(); ++index)
            {
                const std::string name(roles->keys[index].text);
                if (name.empty() || !names.insert(name).second)
                {
                    cursor.Diagnostics().Error("dillen.authoring.context_condition_role_duplicate",
                        "Context condition roles must have distinct nonempty names", roles->keys[index].span);
                    return false;
                }
                kernel::AlgorithmSemanticExpression role;
                if (!ParseSemanticExpression(roles->values[index], role, cursor, depth + 1)) return false;
                root.objectKeys.push_back(name);
                root.elements.push_back(AppendSemanticExpression(output, std::move(role)));
            }
        }
        if (const auto* inputs = FindUnique(body, "inputs", cursor, false))
        {
            if (!inputs->block || !inputs->items.empty()) return false;
            kernel::AlgorithmSemanticExpressionNode frame;
            frame.kind = kernel::AlgorithmSemanticExpressionKind::Object;
            frame.sourceSpan = ToAlgorithmSourceSpan(inputs->span);
            std::set<std::string> names;
            for (std::size_t index = 0; index < inputs->keys.size(); ++index)
            {
                std::string name(inputs->keys[index].text);
                if (name.empty() || !names.insert(name).second)
                {
                    cursor.Diagnostics().Error("dillen.authoring.context_condition_input_duplicate",
                        "Context condition inputs require distinct nonempty names", inputs->keys[index].span);
                    return false;
                }
                kernel::AlgorithmSemanticExpression value;
                if (!ParseSemanticExpression(inputs->values[index], value, cursor, depth + 1)) return false;
                frame.objectKeys.push_back(std::move(name));
                frame.elements.push_back(AppendSemanticExpression(output, std::move(value)));
            }
            root.elements.push_back(static_cast<kernel::AlgorithmSemanticExpressionNodeId>(output.nodes.size()));
            output.nodes.emplace_back(std::move(frame));
        }
    }
    else if (form == "definition_fields")
    {
        if (!body.block || !body.items.empty()
            || !RejectUnknown(body, {"target", "numeric", "key"}, cursor,
                "Semantic Definition fields expression")) return false;
        const auto* target = FindUnique(body, "target", cursor, true);
        kernel::AlgorithmSemanticExpression targetExpression;
        if (!target || !ParseSemanticExpression(
                *target, targetExpression, cursor, depth + 1)) return false;
        root.kind = kernel::AlgorithmSemanticExpressionKind::DefinitionFields;
        root.target = AppendSemanticExpression(output, std::move(targetExpression));
        if (const auto* key = FindUnique(body, "key", cursor, false))
        {
            kernel::AlgorithmSemanticExpression keyExpression;
            if (!ParseSemanticExpression(*key, keyExpression, cursor, depth + 1)) return false;
            root.left = AppendSemanticExpression(output, std::move(keyExpression));
        }
        if (FindUnique(body, "numeric", cursor, false))
        {
            std::string numeric;
            if (!ReadStringProperty(body, "numeric", cursor, numeric)) return false;
            if (numeric == "decimal")
                root.definitionNumeric = kernel::AlgorithmSemanticDefinitionNumeric::Decimal;
            else if (numeric != "preserve")
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.definition_fields_numeric_invalid",
                    "Definition fields numeric mode must be preserve or decimal",
                    body.span);
                return false;
            }
        }
    }
    else if (form == "field")
    {
        if (!body.block
            || !RejectUnknown(
                body,
                {"source", "context", "component", "name", "target"},
                cursor,
                "Semantic field expression"))
        {
            return false;
        }
        std::string source;
        if (!ReadStringProperty(body, "source", cursor, source)
            || !ReadStringProperty(body, "name", cursor, root.fieldName))
        {
            return false;
        }
        std::string context;
        if (FindUnique(body, "context", cursor, false) != nullptr
            && !ReadStringProperty(body, "context", cursor, context))
        {
            return false;
        }
        kernel::AlgorithmSemanticExpression target;
        kernel::AlgorithmSemanticExpressionNode targetNode;
        targetNode.kind =
            kernel::AlgorithmSemanticExpressionKind::ScopeValue;
        targetNode.contextName = std::move(context);
        targetNode.sourceSpan = ToAlgorithmSourceSpan(body.span);
        target.nodes.push_back(std::move(targetNode));
        target.root = 0;
        if (const auto* targetExpression = FindUnique(body, "target", cursor, false))
        {
            if (FindUnique(body, "context", cursor, false)) return false;
            target = {};
            if (!ParseSemanticExpression(*targetExpression, target, cursor, depth + 1)) return false;
        }
        root.kind = kernel::AlgorithmSemanticExpressionKind::Field;
        root.target = AppendSemanticExpression(output, std::move(target));
        if (source == "mechanism")
        {
            root.fieldKind = kernel::AlgorithmSemanticFieldKind::Mechanism;
        }
        else if (source == "component")
        {
            std::string component;
            if (!ReadStringProperty(
                    body, "component", cursor, component))
            {
                return false;
            }
            root.fieldKind = kernel::AlgorithmSemanticFieldKind::Component;
            root.component = kernel::StableComponentTypeId(component);
        }
        else if (source == "static_definition")
        {
            if (FindUnique(body, "component", cursor, false) != nullptr)
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.semantic_field_component_invalid",
                    "a static Definition field does not name a Component",
                    body.span
                );
                return false;
            }
            root.fieldKind =
                kernel::AlgorithmSemanticFieldKind::StaticDefinition;
        }
        else
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.semantic_field_source_unknown",
                "Semantic field source must be mechanism, component or "
                "static_definition",
                body.span
            );
            return false;
        }
    }
    else if (form == "input")
    {
        if (body.block || body.scalar.text.empty())
        {
            cursor.Diagnostics().Error("dillen.authoring.input_invalid", "input requires a declared parameter name", body.span);
            return false;
        }
        root.kind = kernel::AlgorithmSemanticExpressionKind::InputParameter;
        root.fieldName = std::string(body.scalar.text);
    }
    else if (form == "binary")
    {
        if (!body.block
            || !RejectUnknown(
                body,
                {"left", "op", "right"},
                cursor,
                "Semantic binary expression"))
        {
            return false;
        }
        const SyntaxNode* left = FindUnique(body, "left", cursor, true);
        const SyntaxNode* right = FindUnique(body, "right", cursor, true);
        kernel::AlgorithmSemanticExpression leftExpression;
        kernel::AlgorithmSemanticExpression rightExpression;
        root.kind = kernel::AlgorithmSemanticExpressionKind::Binary;
        if (left == nullptr
            || right == nullptr
            || !ParseSemanticExpression(
                *left, leftExpression, cursor, depth + 1)
            || !ParseSemanticExpression(
                *right, rightExpression, cursor, depth + 1)
            || !ParseBinaryOperator(body, root.binaryOperator, cursor))
        {
            return false;
        }
        root.left = AppendSemanticExpression(
            output, std::move(leftExpression));
        root.right = AppendSemanticExpression(
            output, std::move(rightExpression));
    }
    else if (form == "pending_contexts")
    {
        std::string type;
        if (!body.block || !body.items.empty()
            || !RejectUnknown(body, {"namespace", "subject_type"}, cursor, "Pending Context calls")
            || !ReadStringProperty(body, "namespace", cursor, root.contextNamespace)
            || !ReadStringProperty(body, "subject_type", cursor, type)
            || root.contextNamespace.empty() || root.contextNamespace.find("::") != std::string::npos
            || type.empty()) return false;
        root.kind = kernel::AlgorithmSemanticExpressionKind::PendingContexts;
        root.memberReferenceType = kernel::StableEntityTypeId(type).value;
    }
    else if (form == "context_data")
    {
        if (!body.block || !body.items.empty()
            || !RejectUnknown(body, {"namespace", "identity"}, cursor, "Semantic Context metadata")
            || !ReadStringProperty(body, "namespace", cursor, root.contextNamespace)) return false;
        const auto* identity = FindUnique(body, "identity", cursor, true);
        kernel::AlgorithmSemanticExpression identityExpression;
        if (!identity || !ParseSemanticExpression(*identity, identityExpression, cursor, depth + 1)) return false;
        root.kind = kernel::AlgorithmSemanticExpressionKind::ContextData;
        root.left = AppendSemanticExpression(output, std::move(identityExpression));
    }
    else if (form == "context_identities")
    {
        if (body.block || body.scalar.text.empty() || body.scalar.text.find("::") != std::string_view::npos)
        {
            cursor.Diagnostics().Error("dillen.authoring.context_namespace",
                "context_identities requires an unqualified namespace", body.span);
            return false;
        }
        root.kind = kernel::AlgorithmSemanticExpressionKind::ContextIdentities;
        root.contextNamespace = std::string(body.scalar.text);
    }
    else if (form == "script_call")
    {
        if (!body.block || !body.items.empty()
            || !RejectUnknown(body, {"entry", "returns", "argument", "map"}, cursor, "Semantic script call")
            || !ReadStringProperty(body, "entry", cursor, root.fieldName) || root.fieldName.empty()) return false;
        bool mapped = false;
        if (FindUnique(body, "map", cursor, false) && !ReadBoolProperty(body, "map", cursor, mapped)) return false;
        Token resultType;
        if (!RequireScalar(FindUnique(body, "returns", cursor, true), cursor, "returns", resultType)) return false;
        const auto kind = ParseValueKind(resultType, cursor);
        if (!kind || *kind == kernel::MechanismValueKind::Null || *kind == kernel::MechanismValueKind::Reference)
        {
            cursor.Diagnostics().Error("dillen.authoring.script_result", "Expected a script value type", body.span);
            return false;
        }
        const auto* argument = FindUnique(body, "argument", cursor, true);
        kernel::AlgorithmSemanticExpression input;
        if (!argument || !ParseSemanticExpression(*argument, input, cursor, depth + 1)) return false;
        root.kind = mapped ? kernel::AlgorithmSemanticExpressionKind::ScriptMap
                           : kernel::AlgorithmSemanticExpressionKind::ScriptCall;
        root.memberKind = *kind;
        root.left = AppendSemanticExpression(output, std::move(input));
    }
    else if (form == "seeded_step")
    {
        if (!body.block || !RejectUnknown(body, {"seed", "index", "spread", "round_scale", "trunc_scale"},
                cursor, "Semantic seeded step")) return false;
        const auto* rounded = FindUnique(body, "round_scale", cursor, false);
        const auto* truncated = FindUnique(body, "trunc_scale", cursor, false);
        Token token;
        std::uint64_t scale = 0;
        if ((rounded == nullptr) == (truncated == nullptr) || !RequireScalar(rounded ? rounded : truncated, cursor,
                rounded ? "round_scale" : "trunc_scale", token)
            || !ParseUnsigned(token, std::numeric_limits<std::int32_t>::max(), scale, cursor) || !scale)
        {
            cursor.Diagnostics().Error("dillen.authoring.seeded_step_scale",
                "seeded_step requires exactly one positive round_scale or trunc_scale", body.span);
            return false;
        }
        const auto* seed = FindUnique(body, "seed", cursor, true);
        const auto* index = FindUnique(body, "index", cursor, true);
        const auto* spread = FindUnique(body, "spread", cursor, true);
        kernel::AlgorithmSemanticExpression seedExpression, indexExpression, spreadExpression;
        if (!seed || !index || !spread || !ParseSemanticExpression(*seed, seedExpression, cursor, depth + 1)
            || !ParseSemanticExpression(*index, indexExpression, cursor, depth + 1)
            || !ParseSemanticExpression(*spread, spreadExpression, cursor, depth + 1)) return false;
        root.kind = rounded ? kernel::AlgorithmSemanticExpressionKind::SeededStepRounded
                            : kernel::AlgorithmSemanticExpressionKind::SeededStepTruncated;
        root.constant = kernel::MechanismValue(static_cast<std::int64_t>(scale));
        root.target = AppendSemanticExpression(output, std::move(seedExpression));
        root.left = AppendSemanticExpression(output, std::move(indexExpression));
        root.right = AppendSemanticExpression(output, std::move(spreadExpression));
    }
    else if (form == "fifo_partition_fold" || form == "decimal_member" || form == "integer_quotient")
    {
        const bool walk = form == "fifo_partition_fold";
        const bool quotient = form == "integer_quotient";
        const char* firstKey = walk ? "graph" : quotient ? "left" : "object";
        const char* secondKey = walk ? "parameters" : quotient ? "right" : "key";
        if (!body.block || !RejectUnknown(body, {firstKey, secondKey}, cursor, "Semantic value operation")) return false;
        const auto* first = FindUnique(body, firstKey, cursor, true);
        const auto* second = FindUnique(body, secondKey, cursor, true);
        kernel::AlgorithmSemanticExpression firstExpression, secondExpression;
        if (!first || !second || !ParseSemanticExpression(*first, firstExpression, cursor, depth + 1)
            || !ParseSemanticExpression(*second, secondExpression, cursor, depth + 1)) return false;
        root.kind = walk ? kernel::AlgorithmSemanticExpressionKind::FifoPartitionFold
                         : quotient ? kernel::AlgorithmSemanticExpressionKind::IntegerQuotient
                                    : kernel::AlgorithmSemanticExpressionKind::DecimalMember;
        root.left = AppendSemanticExpression(output, std::move(firstExpression));
        root.right = AppendSemanticExpression(output, std::move(secondExpression));
    }
    else if (form == "integer_range")
    {
        if (!body.block || !RejectUnknown(body, {"begin", "end"}, cursor, "Semantic Integer range")) return false;
        const auto* begin = FindUnique(body, "begin", cursor, true);
        const auto* end = FindUnique(body, "end", cursor, true);
        kernel::AlgorithmSemanticExpression beginExpression, endExpression;
        if (!begin || !end || !ParseSemanticExpression(*begin, beginExpression, cursor, depth + 1)
            || !ParseSemanticExpression(*end, endExpression, cursor, depth + 1)) return false;
        root.kind = kernel::AlgorithmSemanticExpressionKind::IntegerRange;
        root.left = AppendSemanticExpression(output, std::move(beginExpression));
        root.right = AppendSemanticExpression(output, std::move(endExpression));
    }
    else if (form == "list_append")
    {
        if (!body.block || !RejectUnknown(body, {"list", "value"}, cursor, "Semantic List append")) return false;
        const auto* list = FindUnique(body, "list", cursor, true);
        const auto* value = FindUnique(body, "value", cursor, true);
        kernel::AlgorithmSemanticExpression listExpression, valueExpression;
        if (!list || !value || !ParseSemanticExpression(*list, listExpression, cursor, depth + 1)
            || !ParseSemanticExpression(*value, valueExpression, cursor, depth + 1)) return false;
        root.kind = kernel::AlgorithmSemanticExpressionKind::ListAppend;
        root.left = AppendSemanticExpression(output, std::move(listExpression));
        root.right = AppendSemanticExpression(output, std::move(valueExpression));
    }
    else if (form == "aggregate")
    {
        if (!body.block || !RejectUnknown(body, {"scope", "value", "reduce", "missing"}, cursor, "Semantic aggregate")) return false;
        const auto* scope = FindUnique(body, "scope", cursor, true);
        const auto* value = FindUnique(body, "value", cursor, false);
        std::string reducer;
        std::string missing = "fault";
        if (!scope || !ReadStringProperty(body, "reduce", cursor, reducer)
            || (FindUnique(body, "missing", cursor, false) && !ReadStringProperty(body, "missing", cursor, missing))) return false;
        root.kind = kernel::AlgorithmSemanticExpressionKind::Aggregate;
        root.aggregate = std::make_shared<kernel::AlgorithmSemanticAggregate>();
        auto& aggregate = *root.aggregate;
        if (!ParseSemanticScope(*scope, aggregate.scope, cursor, depth + 1)) return false;
        if (reducer == "sum") aggregate.reducer = kernel::AlgorithmReduce::Sum;
        else if (reducer == "count") aggregate.reducer = kernel::AlgorithmReduce::Count;
        else if (reducer == "min") aggregate.reducer = kernel::AlgorithmReduce::Minimum;
        else if (reducer == "max") aggregate.reducer = kernel::AlgorithmReduce::Maximum;
        else if (reducer == "require_one") aggregate.reducer = kernel::AlgorithmReduce::RequireOne;
        else if (reducer == "collect") aggregate.reducer = kernel::AlgorithmReduce::Collect;
        else if (reducer == "collect_first") aggregate.reducer = kernel::AlgorithmReduce::CollectFirst;
        else if (reducer == "index") aggregate.reducer = kernel::AlgorithmReduce::Index;
        else
        {
            cursor.Diagnostics().Error("dillen.authoring.semantic_aggregate_invalid", "Unknown aggregate reducer", body.span);
            return false;
        }
        if (missing != "skip" && missing != "fault")
        {
            cursor.Diagnostics().Error("dillen.authoring.semantic_aggregate_invalid", "Aggregate missing policy must be skip or fault", body.span);
            return false;
        }
        aggregate.skipMissing = missing == "skip";
        if ((reducer == "count") == (value != nullptr))
        {
            cursor.Diagnostics().Error("dillen.authoring.semantic_aggregate_invalid", "Count has no value expression; other reducers require one", body.span);
            return false;
        }
        if (value && !ParseSemanticExpression(*value, aggregate.value, cursor, depth + 1)) return false;
    }
    else if (form == "sqrt" || form == "floor" || form == "reference_key")
    {
        kernel::AlgorithmSemanticExpression value;
        if (!ParseSemanticExpression(body, value, cursor, depth + 1)) return false;
        root.kind = form == "reference_key" ? kernel::AlgorithmSemanticExpressionKind::ReferenceKey
            : form == "floor" ? kernel::AlgorithmSemanticExpressionKind::Floor
            : kernel::AlgorithmSemanticExpressionKind::SquareRoot;
        root.left = AppendSemanticExpression(output, std::move(value));
    }
    else if (form == "object_filter")
    {
        if (!body.block || !RejectUnknown(body, {"object", "field", "op", "value"}, cursor, "Semantic Object filter")) return false;
        const auto* object = FindUnique(body, "object", cursor, true);
        const auto* value = FindUnique(body, "value", cursor, true);
        kernel::AlgorithmSemanticExpression objectExpression, valueExpression;
        if (!object || !value || !ReadStringProperty(body, "field", cursor, root.fieldName) || root.fieldName.empty()
            || !ParseCompareOperator(body, root.comparisonOperator, cursor)
            || !ParseSemanticExpression(*object, objectExpression, cursor, depth + 1)
            || !ParseSemanticExpression(*value, valueExpression, cursor, depth + 1)) return false;
        root.kind = kernel::AlgorithmSemanticExpressionKind::ObjectFilter;
        root.target = AppendSemanticExpression(output, std::move(objectExpression));
        root.left = AppendSemanticExpression(output, std::move(valueExpression));
    }
    else if (form == "object_contains" || form == "object_set" || form == "object_erase" || form == "object_get")
    {
        if (!body.block || !body.items.empty())
        {
            cursor.Diagnostics().Error("dillen.authoring.semantic_collection_block_required",
                "Object member expression requires named operands in a block", body.span);
            return false;
        }
        if (!RejectUnknown(body,
                form == "object_set" ? std::initializer_list<std::string_view>{"object", "key", "value"}
                    : form == "object_get" ? std::initializer_list<std::string_view>{"object", "key", "value_kind", "default", "reference_kind", "reference_type"}
                    : std::initializer_list<std::string_view>{"object", "key"},
                cursor, "Semantic Object member expression")) return false;
        const auto* object = FindUnique(body, "object", cursor, true);
        const auto* key = FindUnique(body, "key", cursor, true);
        kernel::AlgorithmSemanticExpression objectExpression;
        kernel::AlgorithmSemanticExpression keyExpression;
        if (!object || !key || !ParseSemanticExpression(*object, objectExpression, cursor, depth + 1)
            || !ParseSemanticExpression(*key, keyExpression, cursor, depth + 1)) return false;
        root.kind = form == "object_contains" ? kernel::AlgorithmSemanticExpressionKind::ObjectContains
            : form == "object_set" ? kernel::AlgorithmSemanticExpressionKind::ObjectSet
                : form == "object_get" ? kernel::AlgorithmSemanticExpressionKind::ObjectGet
                : kernel::AlgorithmSemanticExpressionKind::ObjectErase;
        root.target = AppendSemanticExpression(output, std::move(objectExpression));
        root.left = AppendSemanticExpression(output, std::move(keyExpression));
        if (form == "object_get")
        {
            std::string kindName;
            if (!ReadStringProperty(body, "value_kind", cursor, kindName)) return false;
            Token kindToken;
            kindToken.text = kindName;
            kindToken.span = body.span;
            const auto kind = ParseValueKind(kindToken, cursor);
            if (!kind) return false;
            root.memberKind = *kind;
            if (*kind == kernel::MechanismValueKind::Reference)
            {
                std::string referenceKind;
                if (!ReadStringProperty(body, "reference_kind", cursor, referenceKind)) return false;
                Token referenceToken;
                referenceToken.text = referenceKind;
                referenceToken.span = body.span;
                root.memberReferenceKind = ParseReferenceKind(referenceToken, cursor);
                if (!root.memberReferenceKind
                    || !ParseReferenceType(body, *root.memberReferenceKind, root.memberReferenceType, cursor)
                    || !root.memberReferenceType) return false;
            }
            else if (FindUnique(body, "reference_kind", cursor, false) || FindUnique(body, "reference_type", cursor, false))
                return false;
            const auto* fallback = FindUnique(body, "default", cursor, false);
            if (fallback)
            {
                kernel::AlgorithmSemanticExpression fallbackExpression;
                if (!ParseSemanticExpression(*fallback, fallbackExpression, cursor, depth + 1)) return false;
                root.right = AppendSemanticExpression(output, std::move(fallbackExpression));
            }
        }
        if (form == "object_set")
        {
            const auto* value = FindUnique(body, "value", cursor, true);
            kernel::AlgorithmSemanticExpression valueExpression;
            if (!value || !ParseSemanticExpression(*value, valueExpression, cursor, depth + 1)) return false;
            root.right = AppendSemanticExpression(output, std::move(valueExpression));
        }
    }
    else if (form == "list" || form == "object")
    {
        if (!body.block || !body.items.empty())
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.semantic_collection_block_required",
                "Semantic structured expressions require a property block",
                body.span
            );
            return false;
        }
        root.kind = form == "list"
            ? kernel::AlgorithmSemanticExpressionKind::List
            : kernel::AlgorithmSemanticExpressionKind::Object;
        std::set<std::string> objectKeys;
        for (std::size_t index = 0; index < body.keys.size(); ++index)
        {
            const SyntaxNode* value = &body.values[index];
            std::string objectKey;
            if (form == "list")
            {
                if (body.keys[index].text != "item")
                {
                    cursor.Diagnostics().Error(
                        "dillen.authoring.semantic_list_item_expected",
                        "Semantic lists only accept item entries",
                        body.keys[index].span
                    );
                    return false;
                }
            }
            else
            {
                if (body.keys[index].text != "field" || !value->block)
                {
                    cursor.Diagnostics().Error("dillen.authoring.semantic_object_field_expected",
                        "Semantic objects require field = { name = ... value = ... } entries", body.keys[index].span);
                    return false;
                }
                if (!RejectUnknown(
                        *value,
                        {"name", "value"},
                        cursor,
                        "Semantic object field")
                    || !ReadStringProperty(
                        *value, "name", cursor, objectKey))
                {
                    return false;
                }
                value = FindUnique(*value, "value", cursor, true);
                if (value == nullptr || !objectKeys.insert(objectKey).second)
                {
                    cursor.Diagnostics().Error(
                        "dillen.authoring.semantic_object_field_duplicate",
                        "Semantic object field appears more than once",
                        body.keys[index].span
                    );
                    return false;
                }
            }
            kernel::AlgorithmSemanticExpression child;
            if (!ParseSemanticExpression(
                    *value, child, cursor, depth + 1))
            {
                return false;
            }
            root.elements.push_back(AppendSemanticExpression(
                output, std::move(child)));
            if (form == "object")
            {
                root.objectKeys.push_back(std::move(objectKey));
            }
        }
    }
    else
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.semantic_expression_unknown",
            "unknown Semantic expression form: " + std::string(form),
            node.keys.front().span
        );
        return false;
    }
    output.nodes.push_back(std::move(root));
    output.root = static_cast<kernel::AlgorithmSemanticExpressionNodeId>(
        output.nodes.size() - 1);
    return true;
    });
}

bool ParseSemanticPredicate(
    const SyntaxNode& node,
    kernel::AlgorithmSemanticPredicate& output,
    ParserCursor& cursor,
    std::size_t depth = 0
);

bool ParseSemanticScope(
    const SyntaxNode& node,
    kernel::AlgorithmSemanticScope& output,
    ParserCursor& cursor,
    std::size_t graphDepth = 0
)
{
    return ParseWithSemanticDiagnostic(node, cursor, "Scope", [&]() -> bool {
    if (graphDepth > 64)
    {
        cursor.Diagnostics().Error("dillen.authoring.semantic_graph_too_deep",
            "Graph Scope nesting exceeds the supported depth: " + std::to_string(graphDepth) + " > 64", node.span);
        return false;
    }
    if (!node.block
        || !RejectUnknown(
            node,
            {
                "root", "name", "context", "role", "type",
                "definition_type", "definition", "steps", "filters", "where", "required_entity_type", "collection", "graph"
            },
            cursor,
            "Semantic Scope"))
    {
        return false;
    }
    std::string root;
    if (!ReadStringProperty(node, "root", cursor, root)) return false;
    if (FindUnique(node, "name", cursor, false) != nullptr
        && !ReadStringProperty(node, "name", cursor, output.name))
    {
        return false;
    }
    if (FindUnique(node, "required_entity_type", cursor, false) != nullptr)
    {
        std::string requiredType;
        if (!ReadStringProperty(node, "required_entity_type", cursor, requiredType)
            || requiredType.empty()) return false;
        output.requiredEntityType = kernel::StableEntityTypeId(requiredType);
    }
    if (root != "collection" && FindUnique(node, "collection", cursor, false)) return false;
    if (root != "graph" && FindUnique(node, "graph", cursor, false)) return false;
    if (root == "graph")
    {
        const auto* graph = FindUnique(node, "graph", cursor, true);
        if (!graph || !graph->block || !RejectUnknown(*graph,
                {"start", "goal", "cost", "neighbors", "from", "node_limit", "include_start", "order"},
                cursor, "Semantic graph")) return false;
        output.root = kernel::AlgorithmSemanticScopeRootKind::Graph;
        const auto* start = FindUnique(*graph, "start", cursor, true);
        const auto* neighbors = FindUnique(*graph, "neighbors", cursor, true);
        output.graphStart.emplace();
        output.graphNeighbors.emplace_back();
        if (!start || !neighbors
            || !ParseSemanticExpression(*start, *output.graphStart, cursor, graphDepth + 1)
            || !ParseSemanticScope(*neighbors, output.graphNeighbors.front(), cursor, graphDepth + 1)
            || !ReadStringProperty(*graph, "from", cursor, output.graphFrom)
            || output.graphFrom.empty()
            || !ReadUInt32Property(*graph, "node_limit", cursor, output.graphNodeLimit)
            || output.graphNodeLimit == 0) return false;
        if (const auto* goal = FindUnique(*graph, "goal", cursor, false))
        {
            output.graphGoal.emplace();
            if (!ParseSemanticExpression(*goal, *output.graphGoal, cursor, graphDepth + 1)) return false;
        }
        if (const auto* cost = FindUnique(*graph, "cost", cursor, false))
        {
            output.graphCost.emplace();
            if (!ParseSemanticExpression(*cost, *output.graphCost, cursor, graphDepth + 1)) return false;
        }
        if (FindUnique(*graph, "include_start", cursor, false)
            && !ReadBoolProperty(*graph, "include_start", cursor, output.graphIncludeStart)) return false;
        if (FindUnique(*graph, "order", cursor, false))
        {
            std::string order;
            if (!ReadStringProperty(*graph, "order", cursor, order)) return false;
            if (order == "default") output.graphOrder = kernel::AlgorithmSemanticGraphOrder::Default;
            else if (order == "distance_asc") output.graphOrder = kernel::AlgorithmSemanticGraphOrder::DistanceAscending;
            else if (order == "distance_desc") output.graphOrder = kernel::AlgorithmSemanticGraphOrder::DistanceDescending;
            else
            {
                cursor.Diagnostics().Error("dillen.authoring.semantic_graph_order_invalid",
                    "Graph order must be default, distance_asc or distance_desc", graph->span);
                return false;
            }
        }
    }
    else if (root == "collection")
    {
        const auto* collection = FindUnique(node, "collection", cursor, true);
        output.root = kernel::AlgorithmSemanticScopeRootKind::Collection;
        output.collection.emplace();
        if (!collection || !ParseSemanticExpression(*collection, *output.collection, cursor, graphDepth + 1)) return false;
    }
    else if (root == "invocation")
        output.root = kernel::AlgorithmSemanticScopeRootKind::Invocation;
    else if (root == "current")
        output.root = kernel::AlgorithmSemanticScopeRootKind::Current;
    else if (root == "named")
    {
        output.root = kernel::AlgorithmSemanticScopeRootKind::Named;
        if (!ReadStringProperty(
                node, "context", cursor, output.contextName)) return false;
    }
    else if (root == "role")
    {
        output.root = kernel::AlgorithmSemanticScopeRootKind::Role;
        if (!ReadStringProperty(node, "role", cursor, output.role))
            return false;
    }
    else if (root == "entity_type"
        || root == "component_owners"
        || root == "relation_type"
        || root == "mechanism_type")
    {
        std::string type;
        if (!ReadStringProperty(node, "type", cursor, type)) return false;
        if (root == "entity_type")
        {
            output.root = kernel::AlgorithmSemanticScopeRootKind::EntityType;
            output.queryType = kernel::StableEntityTypeId(type).value;
        }
        else if (root == "component_owners")
        {
            output.root =
                kernel::AlgorithmSemanticScopeRootKind::ComponentOwners;
            output.queryType = kernel::StableComponentTypeId(type).value;
        }
        else if (root == "relation_type")
        {
            output.root =
                kernel::AlgorithmSemanticScopeRootKind::RelationType;
            output.queryType = kernel::StableRelationTypeId(type).value;
        }
        else
        {
            output.root =
                kernel::AlgorithmSemanticScopeRootKind::MechanismType;
            output.queryType = kernel::StableMechanismTypeId(type).value;
        }
    }
    else if (root == "static_definition")
    {
        std::string type;
        std::string definition;
        if (!ReadStringProperty(node, "definition_type", cursor, type)
            || !ReadStringProperty(
                node, "definition", cursor, definition))
        {
            return false;
        }
        output.root =
            kernel::AlgorithmSemanticScopeRootKind::StaticDefinition;
        output.staticDefinition = kernel::StableStaticDefinitionId(
            kernel::StableStaticDefinitionTypeId(type),
            definition
        );
    }
    // Every Definition of one type. Names only the type, and refusing a
    // `definition` here is the point: a root that accepted both would read
    // as "this type, that one" and mean something else entirely.
    else if (root == "static_definition_type")
    {
        std::string type;
        if (!ReadStringProperty(node, "definition_type", cursor, type))
        {
            return false;
        }
        if (FindUnique(node, "definition", cursor, false) != nullptr)
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.semantic_scope_definition_unexpected",
                "a static_definition_type Scope names only definition_type",
                node.span
            );
            return false;
        }
        output.root =
            kernel::AlgorithmSemanticScopeRootKind::StaticDefinitionType;
        output.staticDefinitionType =
            kernel::StableStaticDefinitionTypeId(type);
    }
    // What a Query Binding was asked about. Parsed here rather than in a
    // Presentation-side reader so that `scope = { ... }` means one thing in
    // this project: an Algorithm and a Panel write the same text, and a
    // Package that moves a Scope from one to the other does not get a
    // different parser and a different set of diagnostics.
    //
    // Whether the root is LEGAL where it was written is not decided here.
    // `subject` in an Algorithm and `invocation` in a Query are both
    // syntactically fine and both rejected when the Scope resolves, with a
    // message that says which context it was in.
    else if (root == "subject")
    {
        output.root = kernel::AlgorithmSemanticScopeRootKind::Subject;
    }
    else
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.semantic_scope_root_unknown",
            "unknown Semantic Scope root: " + root,
            node.span
        );
        return false;
    }

    const SyntaxNode* steps = FindUnique(node, "steps", cursor, false);
    if (steps != nullptr)
    {
        if (!steps->block || !steps->items.empty()) return false;
        for (std::size_t index = 0; index < steps->keys.size(); ++index)
        {
            const std::string_view stepKind = steps->keys[index].text;
            const SyntaxNode& stepNode = steps->values[index];
            if (stepKind == "endpoint")
            {
                if (stepNode.block)
                {
                    cursor.Diagnostics().Error(
                        "dillen.authoring.semantic_scope_endpoint_invalid",
                        "Semantic relation endpoint must be source or target",
                        stepNode.span
                    );
                    return false;
                }
                kernel::AlgorithmSemanticScopeStep step;
                step.kind =
                    kernel::AlgorithmSemanticScopeStepKind::RelationEndpoint;
                step.sourceSpan = ToAlgorithmSourceSpan(stepNode.span);
                if (stepNode.scalar.text == "source")
                {
                    step.endpoint = kernel::AlgorithmSemanticRelationEndpoint
                        ::Source;
                }
                else if (stepNode.scalar.text == "target")
                {
                    step.endpoint = kernel::AlgorithmSemanticRelationEndpoint
                        ::Target;
                }
                else
                {
                    cursor.Diagnostics().Error(
                        "dillen.authoring.semantic_scope_endpoint_unknown",
                        "Semantic relation endpoint must be source or target",
                        stepNode.span
                    );
                    return false;
                }
                output.steps.push_back(std::move(step));
                continue;
            }
            if (stepKind != "relation")
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.semantic_scope_step_unknown",
                    "Semantic Scope steps only accept relation or endpoint "
                    "entries",
                    steps->keys[index].span
                );
                return false;
            }
            if (!stepNode.block
                || !RejectUnknown(
                    stepNode,
                    {"type", "types", "direction"},
                    cursor,
                    "Semantic Scope relation step"))
            {
                return false;
            }
            std::string type;
            std::string direction = "outgoing";
            const auto* types = FindUnique(stepNode, "types", cursor, false);
            std::vector<kernel::RelationTypeId> relationTypes;
            if (types)
            {
                if (!types->block || types->items.empty() == types->keys.empty()
                    || FindUnique(stepNode, "type", cursor, false))
                {
                    cursor.Diagnostics().Error("dillen.authoring.semantic_scope_step_unknown",
                        "Relation types requires a nonempty scalar list or type entries, mutually exclusive with type", stepNode.span);
                    return false;
                }
                std::set<kernel::RelationTypeId> unique;
                for (std::size_t alternative = 0; alternative < types->items.size() + types->keys.size(); ++alternative)
                {
                    if (!types->keys.empty() && (types->keys[alternative].text != "type" || types->values[alternative].block))
                    {
                        cursor.Diagnostics().Error("dillen.authoring.semantic_scope_step_unknown",
                            "Named relation alternatives require scalar type entries", types->keys[alternative].span);
                        return false;
                    }
                    const auto& item = types->keys.empty() ? types->items[alternative] : types->values[alternative].scalar;
                    const auto relation = kernel::StableRelationTypeId(item.text);
                    if (item.text.empty() || !unique.insert(relation).second)
                    {
                        cursor.Diagnostics().Error("dillen.authoring.semantic_scope_step_unknown",
                            "Relation alternatives must be nonempty and unique", item.span);
                        return false;
                    }
                    relationTypes.push_back(relation);
                }
            }
            else
            {
                if (!ReadStringProperty(stepNode, "type", cursor, type)) return false;
                relationTypes.push_back(kernel::StableRelationTypeId(type));
            }
            if ((FindUnique(
                        stepNode, "direction", cursor, false) != nullptr
                    && !ReadStringProperty(
                        stepNode, "direction", cursor, direction)))
            {
                return false;
            }
            kernel::AlgorithmSemanticScopeStep step;
            step.relationType = relationTypes.front();
            step.additionalRelations.assign(relationTypes.begin() + 1, relationTypes.end());
            step.sourceSpan = ToAlgorithmSourceSpan(stepNode.span);
            if (direction == "both")
                step.bidirectional = true;
            else if (direction == "outgoing")
                step.direction = kernel::AlgorithmRelationDirection::Outgoing;
            else if (direction == "incoming")
                step.direction = kernel::AlgorithmRelationDirection::Incoming;
            else
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.semantic_scope_direction_unknown",
                    "Semantic relation direction must be outgoing, incoming or both",
                    stepNode.span
                );
                return false;
            }
            output.steps.push_back(std::move(step));
        }
    }
    const SyntaxNode* filters = FindUnique(node, "filters", cursor, false);
    if (filters != nullptr)
    {
        if (!filters->block || !filters->items.empty()) return false;
        for (std::size_t index = 0; index < filters->keys.size(); ++index)
        {
            if (filters->keys[index].text != "compare")
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.semantic_scope_filter_unknown",
                    "Semantic Scope filters only accept compare entries",
                    filters->keys[index].span
                );
                return false;
            }
            const SyntaxNode& filterNode = filters->values[index];
            if (!filterNode.block
                || !RejectUnknown(
                    filterNode,
                    {"left", "op", "right"},
                    cursor,
                    "Semantic Scope filter"))
            {
                return false;
            }
            const SyntaxNode* left = FindUnique(
                filterNode, "left", cursor, true);
            const SyntaxNode* right = FindUnique(
                filterNode, "right", cursor, true);
            kernel::AlgorithmSemanticScopeFilter filter;
            filter.sourceSpan = ToAlgorithmSourceSpan(filterNode.span);
            if (left == nullptr
                || right == nullptr
                || !ParseSemanticExpression(
                    *left, filter.left, cursor)
                || !ParseSemanticExpression(
                    *right, filter.right, cursor)
                || !ParseCompareOperator(
                    filterNode, filter.compare, cursor))
            {
                return false;
            }
            output.filters.push_back(std::move(filter));
        }
    }
    if (const auto* where = FindUnique(node, "where", cursor, false))
    {
        output.predicates.emplace_back();
        if (!ParseSemanticPredicate(*where, output.predicates.back(), cursor, graphDepth + 1)) return false;
    }
    output.sourceSpan = ToAlgorithmSourceSpan(node.span);
    return true;
    });
}

bool ParseSemanticPredicate(
    const SyntaxNode& node,
    kernel::AlgorithmSemanticPredicate& output,
    ParserCursor& cursor,
    std::size_t depth
)
{
    return ParseWithSemanticDiagnostic(node, cursor, "Trigger", [&]() -> bool {
    if (depth > 64)
    {
        cursor.Diagnostics().Error("dillen.authoring.semantic_trigger_form_required",
            "Semantic Trigger nesting exceeds the supported depth: " + std::to_string(depth) + " > 64", node.span);
        return false;
    }
    if (!node.block
        || !node.items.empty()
        || node.keys.size() != 1)
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.semantic_trigger_form_required",
            "Semantic Trigger requires exactly one predicate form",
            node.span
        );
        return false;
    }
    const std::string_view form = node.keys.front().text;
    const SyntaxNode& body = node.values.front();
    output.sourceSpan = ToAlgorithmSourceSpan(node.span);
    if (form == "literal")
    {
        output.kind = kernel::AlgorithmSemanticPredicateKind::Literal;
        return !body.block
            && ParseBooleanToken(body.scalar, output.literal, cursor);
    }
    if (form == "compare")
    {
        if (!body.block
            || !RejectUnknown(
                body,
                {"left", "op", "right"},
                cursor,
                "Semantic comparison"))
        {
            return false;
        }
        const SyntaxNode* left = FindUnique(body, "left", cursor, true);
        const SyntaxNode* right = FindUnique(body, "right", cursor, true);
        output.kind = kernel::AlgorithmSemanticPredicateKind::Compare;
        return left != nullptr
            && right != nullptr
            && ParseSemanticExpression(*left, output.left, cursor, depth + 1)
            && ParseSemanticExpression(
                *right, output.right, cursor, depth + 1)
            && ParseCompareOperator(body, output.compare, cursor);
    }
    if (form == "and" || form == "or" || form == "not")
    {
        if (!body.block || !body.items.empty()) return false;
        output.kind = form == "and"
            ? kernel::AlgorithmSemanticPredicateKind::And
            : form == "or"
                ? kernel::AlgorithmSemanticPredicateKind::Or
                : kernel::AlgorithmSemanticPredicateKind::Not;
        for (std::size_t index = 0; index < body.keys.size(); ++index)
        {
            if (body.keys[index].text != "predicate")
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.semantic_trigger_child_expected",
                    "logical Triggers only accept predicate entries",
                    body.keys[index].span
                );
                return false;
            }
            kernel::AlgorithmSemanticPredicate child;
            if (!ParseSemanticPredicate(
                    body.values[index], child, cursor, depth + 1))
            {
                return false;
            }
            output.children.push_back(std::move(child));
        }
        return true;
    }
    if (form == "exists" || form == "all" || form == "count")
    {
        if (!body.block
            || !RejectUnknown(
                body,
                {"scope", "predicate", "minimum", "maximum"},
                cursor,
                "quantified Semantic Trigger"))
        {
            return false;
        }
        const SyntaxNode* scope = FindUnique(body, "scope", cursor, true);
        const SyntaxNode* predicate = FindUnique(
            body, "predicate", cursor, false);
        output.kind = form == "exists"
            ? kernel::AlgorithmSemanticPredicateKind::Exists
            : form == "all"
                ? kernel::AlgorithmSemanticPredicateKind::All
                : kernel::AlgorithmSemanticPredicateKind::Count;
        output.scope.emplace();
        if (scope == nullptr
            || !ParseSemanticScope(*scope, *output.scope, cursor, depth + 1))
        {
            return false;
        }
        if (predicate != nullptr)
        {
            kernel::AlgorithmSemanticPredicate child;
            if (!ParseSemanticPredicate(
                    *predicate, child, cursor, depth + 1))
            {
                return false;
            }
            output.children.push_back(std::move(child));
        }
        std::uint32_t minimum = 0;
        std::uint32_t maximum = 0;
        if (FindUnique(body, "minimum", cursor, false) != nullptr
            && !ReadUInt32Property(body, "minimum", cursor, minimum))
        {
            return false;
        }
        if (FindUnique(body, "maximum", cursor, false) != nullptr)
        {
            if (!ReadUInt32Property(body, "maximum", cursor, maximum))
                return false;
            output.maximumCount = maximum;
        }
        output.minimumCount = minimum;
        return true;
    }
    if (form == "scheduled_event")
    {
        if (!body.block
            || !RejectUnknown(
                body,
                {"type"},
                cursor,
                "scheduled Event Trigger"))
        {
            return false;
        }
        std::string type;
        if (!ReadStringProperty(body, "type", cursor, type)) return false;
        output.kind = kernel::AlgorithmSemanticPredicateKind::
            ScheduledEventTypeEquals;
        output.eventType = kernel::StableAlgorithmEventTypeId(type);
        return true;
    }
    // The same sugar the legacy `program` DSL has had all along.
    //
    // A Capability invocation is delivered on an inbox event type derived by
    // CapabilityDeliveryEventType, which lives in its own hash domain
    // precisely so an authored algorithm_event_type can never collide with
    // it. That domain is unreachable from `scheduled_event`, so without this
    // form `invoke_capability` is send-only in a semantic program: a Capability
    // could be raised and nothing written in the form that is supposed to be
    // the only one could answer it. The legacy DSL could. Parity, not a new
    // idea -- it lowers to exactly the same predicate.
    if (form == "capability_invoked")
    {
        if (!body.block
            || !RejectUnknown(
                body,
                {"capability"},
                cursor,
                "Capability invocation Trigger"))
        {
            return false;
        }
        std::string capability;
        if (!ReadStringProperty(body, "capability", cursor, capability))
        {
            return false;
        }
        output.kind = kernel::AlgorithmSemanticPredicateKind::
            ScheduledEventTypeEquals;
        output.eventType = kernel::CapabilityDeliveryEventType(capability);
        return true;
    }
    if (form == "rng_modulo")
    {
        if (!body.block
            || !RejectUnknown(
                body,
                {"stream", "offset", "modulo", "equals"},
                cursor,
                "RNG modulo Trigger"))
        {
            return false;
        }
        std::string stream;
        std::uint32_t offset = 0;
        std::uint32_t modulo = 0;
        std::uint32_t equals = 0;
        if (!ReadStringProperty(body, "stream", cursor, stream)
            || !ReadUInt32Property(body, "offset", cursor, offset)
            || !ReadUInt32Property(body, "modulo", cursor, modulo)
            || !ReadUInt32Property(body, "equals", cursor, equals))
        {
            return false;
        }
        if (modulo == 0 || equals >= modulo)
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.semantic_rng_modulo_invalid",
                "RNG modulo Trigger requires modulo > 0 and equals < modulo",
                body.span
            );
            return false;
        }
        output.kind =
            kernel::AlgorithmSemanticPredicateKind::RngModuloEquals;
        output.rngStream = kernel::StableRngStreamId(stream);
        output.rngOffset = offset;
        output.rngModulo = modulo;
        output.rngEquals = equals;
        return true;
    }
    cursor.Diagnostics().Error(
        "dillen.authoring.semantic_trigger_unknown",
        "unknown Semantic Trigger form: " + std::string(form),
        node.keys.front().span
    );
    return false;
    });
}

bool ParseSemanticEffect(
    std::string_view name,
    const SyntaxNode& node,
    kernel::AlgorithmSemanticEffect& output,
    ParserCursor& cursor
)
{
    return ParseWithSemanticDiagnostic(node, cursor, "Effect " + std::string(name), [&]() -> bool {
    output.sourceSpan = ToAlgorithmSourceSpan(node.span);
    if (name == "set_mechanism_field"
        || name == "add_mechanism_field"
        || name == "set_component_field")
    {
        if (!node.block
            || !RejectUnknown(
                node,
                {"target", "component", "field", "value"},
                cursor,
                "Semantic field Effect"))
        {
            return false;
        }
        if (FindUnique(node, "target", cursor, false) != nullptr
            && !ReadStringProperty(
                node, "target", cursor, output.targetContext))
        {
            return false;
        }
        if (!ReadStringProperty(node, "field", cursor, output.fieldName))
            return false;
        if (name == "set_component_field")
        {
            std::string component;
            if (!ReadStringProperty(
                    node, "component", cursor, component)) return false;
            output.kind =
                kernel::AlgorithmSemanticEffectKind::SetComponentField;
            output.component = kernel::StableComponentTypeId(component);
        }
        else
        {
            if (FindUnique(node, "component", cursor, false) != nullptr)
                return false;
            output.kind = name == "add_mechanism_field"
                ? kernel::AlgorithmSemanticEffectKind::AddMechanismField
                : kernel::AlgorithmSemanticEffectKind::SetMechanismField;
        }
        const SyntaxNode* value = FindUnique(node, "value", cursor, true);
        output.operand.emplace();
        return value != nullptr
            && ParseSemanticExpression(*value, *output.operand, cursor);
    }
    if (name == "transition_lifecycle")
    {
        if (!node.block
            || !RejectUnknown(
                node,
                {"target", "state"},
                cursor,
                "Semantic lifecycle Effect"))
        {
            return false;
        }
        if (FindUnique(node, "target", cursor, false) != nullptr
            && !ReadStringProperty(
                node, "target", cursor, output.targetContext))
        {
            return false;
        }
        const SyntaxNode* state = FindUnique(node, "state", cursor, true);
        Token token;
        if (!RequireScalar(state, cursor, "state", token)) return false;
        const auto lifecycle = ParseLifecycleState(token, cursor);
        if (!lifecycle) return false;
        output.kind =
            kernel::AlgorithmSemanticEffectKind::TransitionLifecycle;
        output.lifecycle = *lifecycle;
        return true;
    }
    if (name == "sample_integer")
    {
        if (!node.block || !RejectUnknown(node, {"stream", "upper", "bind"}, cursor,
                "Semantic integer sampling Effect")) return false;
        std::string stream;
        if (!ReadStringProperty(node, "stream", cursor, stream)
            || !ReadStringProperty(node, "bind", cursor, output.resultContext)) return false;
        const auto* upper = FindUnique(node, "upper", cursor, true);
        output.operand.emplace();
        if (!upper || !ParseSemanticExpression(*upper, *output.operand, cursor)) return false;
        output.kind = kernel::AlgorithmSemanticEffectKind::SampleInteger;
        output.rngStream = kernel::StableRngStreamId(stream);
        return true;
    }
    if (name == "instantiate_entity")
    {
        if (!node.block || !RejectUnknown(node, {"entity_type", "definition", "ordinal", "bind"},
                cursor, "Semantic instantiate Entity Effect")) return false;
        std::string type, definition;
        if (!ReadStringProperty(node, "entity_type", cursor, type)
            || !ReadStringProperty(node, "definition", cursor, definition)
            || !ReadStringProperty(node, "bind", cursor, output.resultContext)) return false;
        const auto* ordinal = FindUnique(node, "ordinal", cursor, true);
        output.operand.emplace();
        if (!ordinal || !ParseSemanticExpression(*ordinal, *output.operand, cursor)) return false;
        output.kind = kernel::AlgorithmSemanticEffectKind::InstantiateEntity;
        output.entityDefinition = kernel::StableEntityDefinitionId(kernel::StableEntityTypeId(type), definition);
        return true;
    }
    if (name == "create_entity")
    {
        if (!node.block
            || !RejectUnknown(
                node,
                {"entity_type", "definition"},
                cursor,
                "Semantic create Entity Effect"))
        {
            return false;
        }
        std::string type;
        std::string definition;
        if (!ReadStringProperty(node, "entity_type", cursor, type)
            || !ReadStringProperty(node, "definition", cursor, definition))
        {
            return false;
        }
        output.kind = kernel::AlgorithmSemanticEffectKind::CreateEntity;
        output.entityDefinition = kernel::StableEntityDefinitionId(
            kernel::StableEntityTypeId(type),
            definition
        );
        return true;
    }
    if (name == "add_relation" || (name == "remove_relation" && FindUnique(node, "relation", cursor, false)))
    {
        if (!node.block
            || !RejectUnknown(
                node,
                {"relation", "source", "target"},
                cursor,
                "Semantic add Relation Effect"))
        {
            return false;
        }
        std::string relation;
        if (!ReadStringProperty(node, "relation", cursor, relation)
            || !ReadStringProperty(
                node, "source", cursor, output.sourceContext)
            || !ReadStringProperty(
                node, "target", cursor, output.targetContext))
        {
            return false;
        }
        output.kind = name == "add_relation" ? kernel::AlgorithmSemanticEffectKind::AddRelation
            : kernel::AlgorithmSemanticEffectKind::RemoveRelation;
        output.relationType = kernel::StableRelationTypeId(relation);
        return true;
    }
    if (name == "spawn_mechanism")
    {
        if (!node.block
            || !RejectUnknown(
                node,
                {"mechanism", "definition", "spawn"},
                cursor,
                "Semantic spawn Mechanism Effect"))
        {
            return false;
        }
        std::string mechanism;
        std::string definition;
        std::string spawn;
        if (!ReadStringProperty(node, "mechanism", cursor, mechanism)
            || !ReadStringProperty(node, "definition", cursor, definition)
            || !ReadStringProperty(node, "spawn", cursor, spawn))
        {
            return false;
        }
        output.kind = kernel::AlgorithmSemanticEffectKind::SpawnMechanism;
        output.spawn = kernel::StableMechanismSpawnDefinitionId(
            kernel::StableMechanismDefinitionId(
                kernel::StableMechanismTypeId(mechanism),
                definition
            ),
            spawn
        );
        return true;
    }
    if (name == "invoke_context")
    {
        if (!node.block || !node.items.empty()
            || !RejectUnknown(node, {"target", "namespace", "identity", "entry", "roles", "inputs",
                "if_eligible", "defer", "pending"}, cursor, "Semantic Context invocation")) return false;
        if (!ReadStringProperty(node, "namespace", cursor, output.contextNamespace)) return false;
        if (FindUnique(node, "target", cursor, false)
            && !ReadStringProperty(node, "target", cursor, output.targetContext)) return false;
        if (FindUnique(node, "if_eligible", cursor, false)
            && !ReadBoolProperty(node, "if_eligible", cursor, output.callIfEligible)) return false;
        if (FindUnique(node, "defer", cursor, false)
            && !ReadBoolProperty(node, "defer", cursor, output.deferInvocation)) return false;
        const auto* pending = FindUnique(node, "pending", cursor, false);
        const auto* entry = FindUnique(node, "entry", cursor, false);
        if ((pending && (output.deferInvocation || !output.targetContext.empty()
                || FindUnique(node, "roles", cursor, false) || FindUnique(node, "inputs", cursor, false)))
            || (output.deferInvocation && entry))
        {
            cursor.Diagnostics().Error("dillen.authoring.invocation_mode_invalid",
                "Pending calls retain their subject, roles and inputs; deferred calls cannot select an entry", node.span);
            return false;
        }
        using Argument = kernel::AlgorithmSemanticEffect::InvocationArgument;
        if (pending)
        {
            output.invocationArguments.push_back({{}, {}, Argument::Purpose::Pending});
            if (!ParseSemanticExpression(*pending, output.invocationArguments.back().expression, cursor)) return false;
        }
        if (entry && entry->block)
        {
            output.invocationArguments.push_back({{}, {}, Argument::Purpose::Entry});
            if (!ParseSemanticExpression(*entry, output.invocationArguments.back().expression, cursor)) return false;
        }
        else if (entry && (!ReadStringProperty(node, "entry", cursor, output.invocationEntry)
            || output.invocationEntry.empty())) return false;
        const auto* identity = FindUnique(node, "identity", cursor, true);
        output.operand.emplace();
        if (!identity || !ParseSemanticExpression(*identity, *output.operand, cursor)) return false;
        if (const auto* roles = FindUnique(node, "roles", cursor, false))
        {
            if (!roles->block || !roles->items.empty()) return false;
            for (std::size_t index = 0; index < roles->keys.size(); ++index)
            {
                kernel::AlgorithmSemanticExpression expression;
                if (!ParseSemanticExpression(roles->values[index], expression, cursor)
                    || !output.invocationRoles.emplace(std::string(roles->keys[index].text), std::move(expression)).second) return false;
            }
        }
        if (const auto* inputs = FindUnique(node, "inputs", cursor, false))
        {
            if (!inputs->block || !inputs->items.empty()) return false;
            std::set<std::string> seen;
            for (std::size_t index = 0; index < inputs->keys.size(); ++index)
            {
                std::string key(inputs->keys[index].text);
                if (key.empty() || !seen.insert(key).second)
                {
                    cursor.Diagnostics().Error("dillen.authoring.invocation_input_invalid",
                        "Context input names must be nonempty and unique", inputs->keys[index].span);
                    return false;
                }
                kernel::AlgorithmSemanticExpression expression;
                if (!ParseSemanticExpression(inputs->values[index], expression, cursor)) return false;
                output.invocationArguments.push_back({std::move(key), std::move(expression)});
            }
        }
        output.kind = kernel::AlgorithmSemanticEffectKind::InvokeContext;
        return true;
    }
    if (name == "call_context")
    {
        if (!node.block || !RejectUnknown(node, {"target", "namespace", "identity", "delay", "roles", "if_eligible", "if_defined", "if_subject_matches"}, cursor, "Semantic context call")) return false;
        if (!ReadStringProperty(node, "namespace", cursor, output.contextNamespace)) return false;
        if (FindUnique(node, "if_eligible", cursor, false) && !ReadBoolProperty(node, "if_eligible", cursor, output.callIfEligible)) return false;
        if (FindUnique(node, "target", cursor, false)
            && !ReadStringProperty(node, "target", cursor, output.targetContext)) return false;
        std::uint32_t delay = 0;
        if (FindUnique(node, "delay", cursor, false) && !ReadUInt32Property(node, "delay", cursor, delay)) return false;
        const auto* identity = FindUnique(node, "identity", cursor, true);
        output.operand.emplace();
        if (!identity || !ParseSemanticExpression(*identity, *output.operand, cursor)) return false;
        if (FindUnique(node, "if_defined", cursor, false) && !ReadBoolProperty(node, "if_defined", cursor, output.callIfDefined)) return false;
        if (FindUnique(node, "if_subject_matches", cursor, false)
            && !ReadBoolProperty(node, "if_subject_matches", cursor, output.callIfSubjectMatches)) return false;
        if (const auto* roles = FindUnique(node, "roles", cursor, false))
        {
            if (!roles->block) return false;
            for (const auto& role : roles->keys)
            {
                std::string source;
                if (!ReadStringProperty(*roles, role.text, cursor, source)
                    || !output.callRoles.emplace(std::string(role.text), source).second) return false;
            }
        }
        output.kind = kernel::AlgorithmSemanticEffectKind::CallContext;
        output.dueTickOffset = delay;
        return true;
    }
    if (name == "schedule_event")
    {
        if (!node.block
            || !RejectUnknown(
                node,
                {"target", "type", "delay", "priority", "payload"},
                cursor,
                "Semantic schedule Event Effect"))
        {
            return false;
        }
        std::string type;
        std::uint32_t delay = 0;
        if (FindUnique(node, "target", cursor, false) != nullptr
            && !ReadStringProperty(
                node, "target", cursor, output.targetContext))
        {
            return false;
        }
        if (!ReadStringProperty(node, "type", cursor, type)
            || !ReadUInt32Property(node, "delay", cursor, delay))
        {
            return false;
        }
        if (FindUnique(node, "priority", cursor, false) != nullptr
            && !ReadInt32Property(
                node, "priority", cursor, output.priority))
        {
            return false;
        }
        const SyntaxNode* payload = FindUnique(node, "payload", cursor, true);
        output.operand.emplace();
        if (payload == nullptr
            || !ParseSemanticExpression(*payload, *output.operand, cursor))
        {
            return false;
        }
        output.kind = kernel::AlgorithmSemanticEffectKind::ScheduleEvent;
        output.eventType = kernel::StableAlgorithmEventTypeId(type);
        output.dueTickOffset = delay;
        return true;
    }
    if (name == "cancel_events")
    {
        if (!node.block
            || !RejectUnknown(
                node,
                {"target", "type"},
                cursor,
                "Semantic cancel Events Effect"))
        {
            return false;
        }
        std::string type;
        if (FindUnique(node, "target", cursor, false) != nullptr
            && !ReadStringProperty(
                node, "target", cursor, output.targetContext))
        {
            return false;
        }
        if (!ReadStringProperty(node, "type", cursor, type)) return false;
        output.kind =
            kernel::AlgorithmSemanticEffectKind::CancelEventsByType;
        output.eventType = kernel::StableAlgorithmEventTypeId(type);
        return true;
    }
    if (name == "create_rng" || name == "advance_rng")
    {
        const bool create = name == "create_rng";
        if (!node.block
            || !RejectUnknown(
                node,
                create
                    ? std::initializer_list<std::string_view>{"stream", "seed"}
                    : std::initializer_list<std::string_view>{"stream", "count"},
                cursor,
                "Semantic RNG Effect"))
        {
            return false;
        }
        std::string stream;
        std::uint32_t value = 0;
        if (!ReadStringProperty(node, "stream", cursor, stream)
            || !ReadUInt32Property(
                node, create ? "seed" : "count", cursor, value))
        {
            return false;
        }
        output.kind = create
            ? kernel::AlgorithmSemanticEffectKind::CreateRngStream
            : kernel::AlgorithmSemanticEffectKind::AdvanceRngStream;
        output.rngStream = kernel::StableRngStreamId(stream);
        if (create) output.rngSeed = value;
        else output.rngCount = value;
        return true;
    }
    if (name == "invoke_capability")
    {
        if (!node.block
            || !RejectUnknown(
                node,
                {"target", "capability", "version", "delay", "priority",
                 "payload"},
                cursor,
                "Semantic invoke Capability Effect"))
        {
            return false;
        }
        const SyntaxNode* target = FindUnique(node, "target", cursor, false);
        output.broadcastTarget = target == nullptr;
        if (target != nullptr
            && !ReadStringProperty(
                node, "target", cursor, output.targetContext))
        {
            return false;
        }
        std::uint32_t delay = 0;
        if (!ReadStringProperty(
                node, "capability", cursor, output.capabilityName)
            || !ReadUInt32Property(node, "delay", cursor, delay))
        {
            return false;
        }
        if (FindUnique(node, "version", cursor, false) != nullptr)
        {
            std::uint32_t version = 0;
            if (!ReadUInt32Property(node, "version", cursor, version)
                || version == 0
                || version == std::numeric_limits<std::uint32_t>::max())
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.invoke_capability_version_invalid",
                    "invoke_capability version must be a positive bounded integer",
                    node.span
                );
                return false;
            }
            output.capabilityVersions.minimumInclusive = version;
            output.capabilityVersions.maximumExclusive = version + 1;
        }
        if (FindUnique(node, "priority", cursor, false) != nullptr
            && !ReadInt32Property(
                node, "priority", cursor, output.priority))
        {
            return false;
        }
        const SyntaxNode* payload = FindUnique(node, "payload", cursor, true);
        output.operand.emplace();
        if (payload == nullptr
            || !ParseSemanticExpression(*payload, *output.operand, cursor))
        {
            return false;
        }
        output.kind = kernel::AlgorithmSemanticEffectKind::InvokeCapability;
        output.dueTickOffset = delay;
        return true;
    }
    if (name == "remove_relation"
        || name == "destroy_mechanism"
        || name == "destroy_entity")
    {
        if (!node.block
            || !RejectUnknown(
                node,
                {"target"},
                cursor,
                "Semantic removal Effect"))
        {
            return false;
        }
        if (FindUnique(node, "target", cursor, false) != nullptr
            && !ReadStringProperty(
                node, "target", cursor, output.targetContext))
        {
            return false;
        }
        output.kind = name == "remove_relation"
            ? kernel::AlgorithmSemanticEffectKind::RemoveRelation
            : name == "destroy_mechanism"
                ? kernel::AlgorithmSemanticEffectKind::DestroyMechanism
                : kernel::AlgorithmSemanticEffectKind::DestroyEntity;
        return true;
    }
    cursor.Diagnostics().Error(
        "dillen.authoring.semantic_effect_unknown",
        "unknown Semantic Effect: " + std::string(name),
        node.span
    );
    return false;
    });
}


bool ParseSemanticEffectBlock(
    const SyntaxNode& node,
    kernel::AlgorithmSemanticEffectBlock& output,
    ParserCursor& cursor,
    std::size_t depth = 0,
    const SemanticTemplateCalls* calls = nullptr
)
{
    constexpr std::size_t kMaxBlockDepth = 1024;
    using Block = kernel::AlgorithmSemanticEffectBlock;
    using StepKind = Block::StepKind;

    enum class Phase
    {
        Enter,
        Sequence,
        Effects,
        Blocks,
        Finish
    };

    struct Frame
    {
        const SyntaxNode* node;
        Block* target;
        std::size_t depth;

        Phase phase = Phase::Enter;
        std::size_t index = 0;
        std::size_t errorsOnEntry = 0;

        const SyntaxNode* sequence = nullptr;
        const SyntaxNode* effects = nullptr;
        const SyntaxNode* blocks = nullptr;
    };

    std::vector<Frame> work;
    work.reserve(64);
    work.push_back({&node, &output, depth});

    while (!work.empty())
    {
        Frame& frame = work.back();
        const SyntaxNode& current = *frame.node;
        Block& result = *frame.target;
        const auto fail = [&]() -> bool
        {
            if (cursor.Diagnostics().ErrorCount()
                == frame.errorsOnEntry)
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.semantic_parse_failed",
                    "Semantic Effect Block was rejected at this "
                    "node without a more specific diagnostic",
                    current.span
                );
            }
            return false;
        };

        switch (frame.phase)
        {
        case Phase::Enter:
        {
            frame.errorsOnEntry =
                cursor.Diagnostics().ErrorCount();

            if (frame.depth > kMaxBlockDepth)
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.semantic_effect_block_too_deep",
                    "Semantic Effect Block nesting exceeds the "
                    "supported depth: "
                        + std::to_string(frame.depth)
                        + " > "
                        + std::to_string(kMaxBlockDepth),
                    current.span
                );
                return false;
            }

            if (!current.block || !RejectUnknown(
                    current,
                    {
                        "scope", "trigger", "require_trigger",
                        "effects", "blocks", "sequence",
                        "rng_stream", "weights",
                        "minimum_matches", "maximum_matches"
                    },
                    cursor,
                    "Semantic Effect Block"))
            {
                return fail();
            }

            const SyntaxNode* scope =
                FindUnique(current, "scope", cursor, true);

            if (FindUnique(
                    current, "minimum_matches", cursor, false)
                && !ReadUInt32Property(
                    current, "minimum_matches",
                    cursor, result.minimumMatches))
            {
                return fail();
            }

            if (FindUnique(
                    current, "maximum_matches", cursor, false))
            {
                std::uint32_t maximum = 0;
                if (!ReadUInt32Property(
                        current, "maximum_matches",
                        cursor, maximum))
                {
                    return fail();
                }
                result.maximumMatches = maximum;
            }

            if (!scope
                || !ParseSemanticScope(
                    *scope, result.scope, cursor))
            {
                return fail();
            }

            const auto* weights =
                FindUnique(current, "weights", cursor, false);
            const auto* stream =
                FindUnique(current, "rng_stream", cursor, false);

            if (weights || stream)
            {
                std::string streamName;

                if (!weights || !stream
                    || !weights->block
                    || !weights->keys.empty()
                    || weights->items.empty()
                    || !ReadStringProperty(
                        current, "rng_stream",
                        cursor, streamName)
                    || streamName.empty())
                {
                    cursor.Diagnostics().Error(
                        "dillen.authoring.weighted_selection_invalid",
                        "weighted selection requires rng_stream "
                        "and a nonempty list of unsigned integer weights",
                        current.span
                    );
                    return false;
                }

                result.selectionStream =
                    kernel::StableRngStreamId(streamName);

                for (const auto& token : weights->items)
                {
                    std::uint64_t weight = 0;
                    const auto parsed = std::from_chars(
                        token.text.data(),
                        token.text.data() + token.text.size(),
                        weight
                    );

                    if (parsed.ec != std::errc{}
                        || parsed.ptr != token.text.data()
                            + token.text.size())
                    {
                        cursor.Diagnostics().Error(
                            "dillen.authoring.weight_invalid",
                            "selection weights must be unsigned integers",
                            token.span
                        );
                        return false;
                    }

                    result.weights.push_back(weight);
                }
            }

            const SyntaxNode* trigger =
                FindUnique(current, "trigger", cursor, false);
            const SyntaxNode* requireTrigger =
                FindUnique(current, "require_trigger", cursor, false);

            if (requireTrigger
                && !ReadBoolProperty(
                    current, "require_trigger",
                    cursor, result.requireTrigger))
            {
                return fail();
            }

            if (result.requireTrigger && !trigger)
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.required_property_missing",
                    "Semantic Effect Block with "
                    "require_trigger = yes requires a trigger "
                    "property in the same block",
                    requireTrigger
                        ? requireTrigger->span : current.span
                );
                return false;
            }

            if (trigger)
            {
                result.trigger.emplace();
                if (!ParseSemanticPredicate(
                    *trigger, *result.trigger, cursor, 0))
                {
                    return fail();
                }
            }

            frame.sequence =
                FindUnique(current, "sequence", cursor, false);
            frame.effects =
                FindUnique(current, "effects", cursor, false);
            frame.blocks =
                FindUnique(current, "blocks", cursor, false);

            if (frame.sequence
                && (frame.effects || frame.blocks))
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.semantic_effect_sequence_conflict",
                    "Semantic Effect Block sequence cannot be "
                    "combined with effects or blocks",
                    current.span
                );
                return false;
            }
            std::size_t childCount = 0;

            if (frame.sequence)
            {
                for (const auto& key : frame.sequence->keys)
                {
                    if (key.text == "effect_block"
                        || key.text == "instantiate_graph")
                    {
                        ++childCount;
                    }
                }
            }
            else if (frame.blocks)
            {
                childCount = frame.blocks->keys.size();
            }

            result.blocks.reserve(
                result.blocks.size() + childCount
            );

            frame.phase = Phase::Sequence;
            break;
        }

        case Phase::Sequence:
        {
            const SyntaxNode* sequence = frame.sequence;

            if (!sequence)
            {
                frame.phase = Phase::Effects;
                frame.index = 0;
                break;
            }

            if (!sequence->block || !sequence->items.empty())
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.semantic_effect_block_expected",
                    "Semantic sequence requires assigned "
                    "Effect or effect_block entries",
                    sequence->items.empty()
                        ? sequence->span
                        : sequence->items.front().span
                );
                return false;
            }

            if (frame.index >= sequence->keys.size())
            {
                frame.phase = Phase::Effects;
                frame.index = 0;
                break;
            }

            const std::size_t index = frame.index++;
            const std::string_view name =
                sequence->keys[index].text;

            if (name == "instantiate_graph")
            {
                const auto& graph = sequence->values[index];

                if (!graph.block
                    || !RejectUnknown(
                        graph, {"nodes", "body"},
                        cursor, "Semantic graph instantiation"))
                {
                    return fail();
                }

                const auto* nodes =
                    FindUnique(graph, "nodes", cursor, true);
                const auto* body =
                    FindUnique(graph, "body", cursor, true);

                if (!nodes || !nodes->block
                    || !nodes->items.empty()
                    || nodes->keys.empty()
                    || nodes->keys.size() > 4096
                    || !body)
                {
                    cursor.Diagnostics().Error(
                        "dillen.authoring.semantic_graph_nodes_invalid",
                        "graph requires 1 to 4096 explicit "
                        "nodes and a body",
                        graph.span
                    );
                    return false;
                }

                Block child;
                child.scope.root =
                    kernel::AlgorithmSemanticScopeRootKind::Current;
                child.scope.sourceSpan =
                    ToAlgorithmSourceSpan(graph.span);
                child.sourceSpan =
                    ToAlgorithmSourceSpan(graph.span);
                child.minimumMatches = 1;
                child.maximumMatches = 1;

                std::set<std::string> names;

                for (std::size_t member = 0;
                     member < nodes->keys.size();
                     ++member)
                {
                    kernel::AlgorithmSemanticEffect instance;

                    if (nodes->keys[member].text != "node"
                        || !ParseSemanticEffect(
                            "instantiate_entity",
                            nodes->values[member],
                            instance, cursor))
                    {
                        return fail();
                    }

                    if (instance.resultContext.empty()
                        || !names.insert(
                            instance.resultContext).second)
                    {
                        cursor.Diagnostics().Error(
                            "dillen.authoring.semantic_graph_binding_duplicate",
                            "graph node bindings must be "
                            "nonempty and unique",
                            nodes->values[member].span
                        );
                        return false;
                    }

                    child.sequence.push_back({
                        StepKind::Effect,
                        child.effects.size()
                    });
                    child.effects.push_back(std::move(instance));
                }
                child.sequence.push_back({
                    StepKind::Block, 0
                });
                child.blocks.emplace_back();

                result.sequence.push_back({
                    StepKind::Block,
                    result.blocks.size()
                });

                result.blocks.push_back(std::move(child));

                Block* bodyTarget =
                    &result.blocks.back().blocks.front();
                work.push_back({
                    body,
                    bodyTarget,
                    frame.depth + 1
                });
                break;
            }

            if (name == "effect_block")
            {
                result.sequence.push_back({
                    StepKind::Block,
                    result.blocks.size()
                });

                result.blocks.emplace_back();

                Block* childTarget = &result.blocks.back();

                work.push_back({
                    &sequence->values[index],
                    childTarget,
                    frame.depth + 1
                });
                break;
            }

            kernel::AlgorithmSemanticEffect effect;

            if (!ParseSemanticEffect(
                name, sequence->values[index], effect, cursor))
            {
                return fail();
            }

            result.sequence.push_back({
                StepKind::Effect,
                result.effects.size()
            });

            result.effects.push_back(std::move(effect));
            break;
        }

        case Phase::Effects:
        {
            const SyntaxNode* effects = frame.effects;

            if (!effects)
            {
                frame.phase = Phase::Blocks;
                frame.index = 0;
                break;
            }

            if (!effects->block || !effects->items.empty())
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.semantic_effect_block_expected",
                    "Semantic effects requires assigned Effect entries",
                    effects->items.empty()
                        ? effects->span
                        : effects->items.front().span
                );
                return false;
            }

            if (frame.index >= effects->keys.size())
            {
                frame.phase = Phase::Blocks;
                frame.index = 0;
                break;
            }

            const std::size_t index = frame.index++;
            kernel::AlgorithmSemanticEffect effect;

            if (!ParseSemanticEffect(
                effects->keys[index].text,
                effects->values[index],
                effect, cursor))
            {
                return fail();
            }

            result.effects.push_back(std::move(effect));
            break;
        }

        case Phase::Blocks:
        {
            const SyntaxNode* blocks = frame.blocks;

            if (!blocks)
            {
                frame.phase = Phase::Finish;
                break;
            }

            if (!blocks->block || !blocks->items.empty())
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.semantic_effect_block_expected",
                    "Semantic blocks requires assigned "
                    "effect_block entries",
                    blocks->items.empty()
                        ? blocks->span
                        : blocks->items.front().span
                );
                return false;
            }

            if (frame.index >= blocks->keys.size())
            {
                frame.phase = Phase::Finish;
                break;
            }
            const std::size_t index = frame.index++;
            if (blocks->keys[index].text != "effect_block")
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.semantic_effect_block_expected",
                    "nested Semantic blocks only accept "
                    "effect_block entries",
                    blocks->keys[index].span
                );
                return false;
            }
            result.blocks.emplace_back();
            Block* childTarget = &result.blocks.back();
            work.push_back({
                &blocks->values[index],
                childTarget,
                frame.depth + 1
            });
            break;
        }

        case Phase::Finish:
        {
            if (calls)
            {
                const auto call = calls->find(result.scope.name);

                if (call != calls->end())
                {
                    result.templateCall = call->second;
                    result.scope.name.clear();
                }
            }

            if (result.effects.empty()
                && result.blocks.empty()
                && !result.templateCall
                && !(result.requireTrigger && result.trigger))
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.semantic_effect_block_empty",
                    "Semantic Effect Block has no Effects "
                    "or nested blocks",
                    current.span
                );
                return false;
            }

            result.sourceSpan =
                ToAlgorithmSourceSpan(current.span);

            work.pop_back();
            break;
        }
        }
    }
    return true;
}


bool ParseSemanticProgram(
    const SyntaxNode& node,
    kernel::AlgorithmSemanticProgram& output,
    ParserCursor& cursor,
    const SemanticTemplateCalls* calls = nullptr
)
{
    return ParseWithSemanticDiagnostic(node, cursor, "program", [&]() -> bool {
    if (!node.block || !node.items.empty()) return false;
    output.backend = kernel::AlgorithmSemanticBackend::Declarative;
    if (!ReadBoolProperty(node, "read_own_writes", cursor, output.readOwnWrites, false)) return false;
    for (std::size_t stageIndex = 0;
        stageIndex < node.keys.size();
        ++stageIndex)
    {
        if (node.keys[stageIndex].text == "read_own_writes") continue;
        const auto entryPoint = ParseEntryPoint(node.keys[stageIndex], cursor);
        const SyntaxNode& stageNode = node.values[stageIndex];
        if (!entryPoint) return false;
        if (!stageNode.block || !stageNode.items.empty())
        {
            cursor.Diagnostics().Error("dillen.authoring.semantic_effect_block_expected",
                "Semantic stage requires assigned effect_block entries",
                stageNode.items.empty() ? stageNode.span : stageNode.items.front().span);
            return false;
        }
        std::vector<kernel::AlgorithmSemanticStatement> statements;
        for (std::size_t blockIndex = 0;
            blockIndex < stageNode.keys.size();
            ++blockIndex)
        {
            if (stageNode.keys[blockIndex].text != "effect_block")
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.semantic_effect_block_expected",
                    "Semantic stages only accept effect_block entries",
                    stageNode.keys[blockIndex].span
                );
                return false;
            }
            kernel::AlgorithmSemanticStatement statement;
            statement.kind = kernel::AlgorithmSemanticStatementKind::Effect;
            statement.sourceSpan = ToAlgorithmSourceSpan(
                stageNode.values[blockIndex].span);
            if (!ParseSemanticEffectBlock(
                    stageNode.values[blockIndex],
                    statement.effectBlock,
                    cursor, 0, calls))
            {
                return false;
            }
            statements.push_back(std::move(statement));
        }
        if (statements.empty()
            || !output.stages.emplace(
                *entryPoint, std::move(statements)).second)
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.algorithm_stage_duplicate",
                "Semantic program stage is empty or appears more than once",
                stageNode.span
            );
            return false;
        }
    }
    return !output.stages.empty();
    });
}

bool ParseAlgorithmFieldInstruction(
    const SyntaxNode& node,
    kernel::AlgorithmInstructionKind kind,
    kernel::AlgorithmInstructionDefinition& output,
    ParserCursor& cursor
)
{
    if (!node.block
        || !RejectUnknown(
            node,
            {"field", "value", "from_payload", "when", "op", "left", "right"},
            cursor,
            "algorithm field instruction"))
    {
        return false;
    }
    std::string field;
    bool fromPayload = false;
    if (!ReadStringProperty(node, "field", cursor, field)
        || !ReadBoolProperty(node, "from_payload", cursor, fromPayload, false))
    {
        return false;
    }

    // A `left` block turns this into a computed assignment. The constant form
    // is untouched and still lowers to the *Constant opcodes, which is what
    // keeps every existing Package compiling to exactly the same bytes.
    const SyntaxNode* left = FindUnique(node, "left", cursor, false);
    if (left != nullptr)
    {
        if (fromPayload || FindUnique(node, "value", cursor, false) != nullptr)
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.field_instruction_operand_conflict",
                "a computed field instruction cannot also set value or "
                "from_payload",
                node.span
            );
            return false;
        }
        output = kernel::AlgorithmInstructionDefinition{};
        output.kind = kind == kernel::AlgorithmInstructionKind::SetField
            ? kernel::AlgorithmInstructionKind::SetFieldComputed
            : kernel::AlgorithmInstructionKind::AddFieldComputed;
        output.field = std::move(field);
        if (!ParseReadPath(*left, output.left, cursor))
        {
            return false;
        }
        const SyntaxNode* right = FindUnique(node, "right", cursor, false);
        const bool hasOperator =
            FindUnique(node, "op", cursor, false) != nullptr;
        if ((right == nullptr) != !hasOperator)
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.field_instruction_operand_conflict",
                "a computed field instruction needs op and right together, "
                "or neither",
                node.span
            );
            return false;
        }
        if (right != nullptr)
        {
            output.hasRight = true;
            if (!ParseReadPath(*right, output.right, cursor)
                || !ParseBinaryOperator(node, output.binaryOperator, cursor))
            {
                return false;
            }
        }
        return ParseAlgorithmConditions(node, output.conditions, cursor);
    }
    if (FindUnique(node, "op", cursor, false) != nullptr
        || FindUnique(node, "right", cursor, false) != nullptr)
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.field_instruction_operand_conflict",
            "op and right require a left read path",
            node.span
        );
        return false;
    }

    kernel::MechanismValue value;
    if (!fromPayload)
    {
        const SyntaxNode* valueNode = FindUnique(node, "value", cursor, true);
        Token valueToken;
        if (!RequireScalar(valueNode, cursor, "value", valueToken)
            || !InferScalarValue(valueToken, value, cursor))
        {
            return false;
        }
    }
    else if (FindUnique(node, "value", cursor, false) != nullptr)
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.field_instruction_payload_conflict",
            "field instruction cannot set both value and from_payload",
            node.span
        );
        return false;
    }
    output = kind == kernel::AlgorithmInstructionKind::SetField
        ? kernel::AlgorithmInstructionDefinition::SetField(
            std::move(field),
            std::move(value)
        )
        : kernel::AlgorithmInstructionDefinition::AddField(
            std::move(field),
            std::move(value)
        );
    output.operandFromPayload = fromPayload;
    return ParseAlgorithmConditions(node, output.conditions, cursor);
    return true;
}

bool ParseGenericAlgorithmInstruction(
    std::string_view name,
    const SyntaxNode& node,
    kernel::AlgorithmInstructionDefinition& output,
    ParserCursor& cursor
)
{
    if (!node.block || !node.items.empty())
    {
        return false;
    }
    const auto scalarValue = [&node, &cursor](
        std::string_view property,
        kernel::MechanismValue& value)
    {
        const SyntaxNode* valueNode = FindUnique(
            node,
            property,
            cursor,
            true
        );
        Token token;
        return RequireScalar(valueNode, cursor, property, token)
            && InferScalarValue(token, value, cursor);
    };
    if (name == "create_entity")
    {
        if (!RejectUnknown(
                node,
                {"entity_type", "definition"},
                cursor,
                "create entity instruction")) return false;
        std::string type;
        std::string definition;
        output.kind = kernel::AlgorithmInstructionKind::CreateEntity;
        if (!ReadStringProperty(node, "entity_type", cursor, type)
            || !ReadStringProperty(
                node,
                "definition",
                cursor,
                definition)) return false;
        output.entityDefinition = kernel::StableEntityDefinitionId(
            kernel::StableEntityTypeId(type),
            definition
        );
        return true;
    }
    if (name == "set_component_field")
    {
        if (!RejectUnknown(
                node,
                {
                    "owner_entity_type", "owner_definition", "role",
                    "component", "field", "value", "left", "op", "right"
                },
                cursor,
                "set component field instruction")) return false;
        std::string ownerType;
        std::string ownerDefinition;
        std::string component;
        // Two ways to say which Entity. `role` names a role slot on the
        // writing Mechanism and resolves at run time; the owner_* pair names
        // one concrete Entity Definition and resolves at compile time.
        //
        // A Mechanism Package should use `role`. Naming a Definition ties a
        // reusable mechanism to one specific world -- see the Package boundary
        // check, which rejects exactly that.
        const bool byRole = FindUnique(node, "role", cursor, false) != nullptr;
        const bool byOwner =
            FindUnique(node, "owner_entity_type", cursor, false) != nullptr
            || FindUnique(node, "owner_definition", cursor, false) != nullptr;
        if (byRole == byOwner)
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.component_owner_ambiguous",
                "set_component_field needs either role, or "
                "owner_entity_type with owner_definition -- not both and not "
                "neither",
                node.span
            );
            return false;
        }
        // A `left` block turns this into a computed write, exactly as it does
        // for set_field. The literal form is untouched and keeps lowering to
        // SetComponentFieldConstant, so existing Packages compile to the same
        // bytes.
        const SyntaxNode* left = FindUnique(node, "left", cursor, false);
        if (byRole)
        {
            output.kind = left == nullptr
                ? kernel::AlgorithmInstructionKind::SetComponentFieldByRole
                : kernel::AlgorithmInstructionKind::
                    SetComponentFieldByRoleComputed;
        }
        else
        {
            output.kind = left == nullptr
                ? kernel::AlgorithmInstructionKind::SetComponentField
                : kernel::AlgorithmInstructionKind::SetComponentFieldComputed;
        }
        if (byRole)
        {
            if (!ReadStringProperty(
                    node,
                    "role",
                    cursor,
                    output.targetRoleName)) return false;
        }
        else if (!ReadStringProperty(
                node,
                "owner_entity_type",
                cursor,
                ownerType)
            || !ReadStringProperty(
                node,
                "owner_definition",
                cursor,
                ownerDefinition)) return false;
        if (!ReadStringProperty(node, "component", cursor, component)
            || !ReadStringProperty(
                node,
                "field",
                cursor,
                output.componentField)) return false;
        if (left == nullptr)
        {
            if (FindUnique(node, "op", cursor, false) != nullptr
                || FindUnique(node, "right", cursor, false) != nullptr)
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.field_instruction_operand_conflict",
                    "op and right require a left read path",
                    node.span
                );
                return false;
            }
            if (!scalarValue("value", output.operand)) return false;
        }
        else
        {
            if (FindUnique(node, "value", cursor, false) != nullptr)
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.field_instruction_operand_conflict",
                    "a computed field instruction cannot also set value or "
                    "from_payload",
                    node.span
                );
                return false;
            }
            if (!ParseReadPath(*left, output.left, cursor))
            {
                return false;
            }
            const SyntaxNode* right = FindUnique(node, "right", cursor, false);
            const bool hasOperator =
                FindUnique(node, "op", cursor, false) != nullptr;
            if ((right == nullptr) != !hasOperator)
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.field_instruction_operand_conflict",
                    "a computed field instruction needs op and right together, "
                    "or neither",
                    node.span
                );
                return false;
            }
            if (right != nullptr)
            {
                output.hasRight = true;
                if (!ParseReadPath(*right, output.right, cursor)
                    || !ParseBinaryOperator(node, output.binaryOperator, cursor))
                {
                    return false;
                }
            }
        }
        if (!byRole)
        {
            output.entity = kernel::StableEntityId(
                kernel::StableEntityDefinitionId(
                    kernel::StableEntityTypeId(ownerType),
                    ownerDefinition
                )
            );
        }
        output.component = kernel::StableComponentTypeId(component);
        return true;
    }
    if (name == "add_relation")
    {
        if (!RejectUnknown(
                node,
                {
                    "relation", "source_entity_type",
                    "source_definition", "target_entity_type",
                    "target_definition"
                },
                cursor,
                "add relation instruction")) return false;
        std::string relation;
        std::string sourceType;
        std::string sourceDefinition;
        std::string targetType;
        std::string targetDefinition;
        output.kind = kernel::AlgorithmInstructionKind::AddRelation;
        if (!ReadStringProperty(node, "relation", cursor, relation)
            || !ReadStringProperty(
                node,
                "source_entity_type",
                cursor,
                sourceType)
            || !ReadStringProperty(
                node,
                "source_definition",
                cursor,
                sourceDefinition)
            || !ReadStringProperty(
                node,
                "target_entity_type",
                cursor,
                targetType)
            || !ReadStringProperty(
                node,
                "target_definition",
                cursor,
                targetDefinition)) return false;
        output.relationType = kernel::StableRelationTypeId(relation);
        output.sourceEntity = kernel::StableEntityId(
            kernel::StableEntityDefinitionId(
                kernel::StableEntityTypeId(sourceType),
                sourceDefinition
            )
        );
        output.targetEntity = kernel::StableEntityId(
            kernel::StableEntityDefinitionId(
                kernel::StableEntityTypeId(targetType),
                targetDefinition
            )
        );
        return true;
    }
    // Mirrors add_relation exactly: the same five keys identify the same edge,
    // and StableRelationId over the resolved endpoints reproduces the id that
    // add_relation's edge was stored under. Authoring had no way to remove a
    // Relation at all until now, even though the instruction kind, the opcode,
    // the compiler lowering and the VM have all existed and been covered by the
    // frozen save-format asserts -- only the DSL entry point was missing.
    if (name == "remove_relation")
    {
        if (!RejectUnknown(
                node,
                {
                    "relation", "source_entity_type",
                    "source_definition", "target_entity_type",
                    "target_definition"
                },
                cursor,
                "remove relation instruction")) return false;
        std::string relation;
        std::string sourceType;
        std::string sourceDefinition;
        std::string targetType;
        std::string targetDefinition;
        output.kind = kernel::AlgorithmInstructionKind::RemoveRelation;
        if (!ReadStringProperty(node, "relation", cursor, relation)
            || !ReadStringProperty(
                node,
                "source_entity_type",
                cursor,
                sourceType)
            || !ReadStringProperty(
                node,
                "source_definition",
                cursor,
                sourceDefinition)
            || !ReadStringProperty(
                node,
                "target_entity_type",
                cursor,
                targetType)
            || !ReadStringProperty(
                node,
                "target_definition",
                cursor,
                targetDefinition)) return false;
        output.relationType = kernel::StableRelationTypeId(relation);
        output.sourceEntity = kernel::StableEntityId(
            kernel::StableEntityDefinitionId(
                kernel::StableEntityTypeId(sourceType),
                sourceDefinition
            )
        );
        output.targetEntity = kernel::StableEntityId(
            kernel::StableEntityDefinitionId(
                kernel::StableEntityTypeId(targetType),
                targetDefinition
            )
        );
        output.relation = kernel::StableRelationId(
            output.relationType,
            output.sourceEntity,
            output.targetEntity
        );
        return true;
    }
    if (name == "cancel_events")
    {
        if (!RejectUnknown(node, {"type"}, cursor, "cancel events instruction"))
        {
            return false;
        }
        std::string eventType;
        if (!ReadStringProperty(node, "type", cursor, eventType))
        {
            return false;
        }
        output.kind = kernel::AlgorithmInstructionKind::CancelEventsByType;
        output.eventType = kernel::StableAlgorithmEventTypeId(eventType);
        return true;
    }
    if (name == "spawn_mechanism")
    {
        if (!RejectUnknown(
                node,
                {"mechanism", "definition", "spawn"},
                cursor,
                "spawn mechanism instruction")) return false;
        std::string mechanism;
        std::string definition;
        std::string spawn;
        output.kind = kernel::AlgorithmInstructionKind::SpawnMechanism;
        if (!ReadStringProperty(node, "mechanism", cursor, mechanism)
            || !ReadStringProperty(node, "definition", cursor, definition)
            || !ReadStringProperty(node, "spawn", cursor, spawn))
        {
            return false;
        }
        output.spawn = kernel::StableMechanismSpawnDefinitionId(
            kernel::StableMechanismDefinitionId(
                kernel::StableMechanismTypeId(mechanism),
                definition
            ),
            spawn
        );
        return true;
    }
    if (name == "schedule_event")
    {
        if (!RejectUnknown(
                node,
                {"type", "delay", "priority", "payload"},
                cursor,
                "schedule event instruction")) return false;
        std::string eventType;
        std::uint32_t delay = 0;
        output.kind = kernel::AlgorithmInstructionKind::ScheduleEvent;
        if (!ReadStringProperty(node, "type", cursor, eventType)
            || !ReadUInt32Property(node, "delay", cursor, delay)
            || !scalarValue("payload", output.payload)) return false;
        if (FindUnique(node, "priority", cursor, false) != nullptr
            && !ReadInt32Property(
                node,
                "priority",
                cursor,
                output.priority)) return false;
        output.eventType = kernel::StableAlgorithmEventTypeId(eventType);
        output.dueTickOffset = delay;
        return true;
    }
    if (name == "invoke_capability")
    {
        if (!RejectUnknown(
                node,
                {"capability", "delay", "priority", "payload",
                 "payload_from", "target_role", "version", "when"},
                cursor,
                "invoke capability instruction")) return false;
        std::uint32_t delay = 0;
        output.kind = kernel::AlgorithmInstructionKind::InvokeCapability;
        const SyntaxNode* payload = FindUnique(
            node,
            "payload",
            cursor,
            false
        );
        const SyntaxNode* payloadFrom = FindUnique(
            node,
            "payload_from",
            cursor,
            false
        );
        if ((payload == nullptr) == (payloadFrom == nullptr))
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.invoke_capability_payload_invalid",
                "invoke_capability requires exactly one of payload or "
                "payload_from",
                node.span
            );
            return false;
        }
        if (!ReadStringProperty(
                node, "capability", cursor, output.capabilityName)
            || !ReadUInt32Property(node, "delay", cursor, delay))
        {
            return false;
        }
        if (payload != nullptr)
        {
            if (!scalarValue("payload", output.payload)) return false;
        }
        else
        {
            output.payloadComputed = true;
            if (!ParseReadPath(*payloadFrom, output.payloadSource, cursor))
            {
                return false;
            }
        }
        if (FindUnique(node, "priority", cursor, false) != nullptr
            && !ReadInt32Property(
                node,
                "priority",
                cursor,
                output.priority)) return false;
        if (FindUnique(node, "target_role", cursor, false) != nullptr
            && !ReadStringProperty(
                node,
                "target_role",
                cursor,
                output.targetRoleName)) return false;
        if (FindUnique(node, "version", cursor, false) != nullptr)
        {
            std::uint32_t version = 0;
            if (!ReadUInt32Property(node, "version", cursor, version)
                || version == 0)
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.invoke_capability_version_invalid",
                    "invoke_capability version must be a positive integer",
                    node.span
                );
                return false;
            }
            output.capabilityVersions.minimumInclusive = version;
            output.capabilityVersions.maximumExclusive = version + 1;
        }
        output.dueTickOffset = delay;
        return ParseAlgorithmConditions(node, output.conditions, cursor);
    }
    if (name == "create_rng" || name == "advance_rng")
    {
        const bool create = name == "create_rng";
        if (!RejectUnknown(
                node,
                create
                    ? std::initializer_list<std::string_view>{"stream", "seed"}
                    : std::initializer_list<std::string_view>{"stream", "count"},
                cursor,
                create ? "create RNG instruction" : "advance RNG instruction"))
        {
            return false;
        }
        std::string stream;
        std::uint32_t value = 0;
        output.kind = create
            ? kernel::AlgorithmInstructionKind::CreateRngStream
            : kernel::AlgorithmInstructionKind::AdvanceRngStream;
        if (!ReadStringProperty(node, "stream", cursor, stream)
            || !ReadUInt32Property(
                node,
                create ? "seed" : "count",
                cursor,
                value)) return false;
        output.rngStream = kernel::StableRngStreamId(stream);
        if (create) output.rngSeed = value;
        else output.rngCount = value;
        return true;
    }
    return false;
}

bool ParseAlgorithmProgram(
    const SyntaxNode& node,
    kernel::AlgorithmProgramDefinition& output,
    ParserCursor& cursor
)
{
    if (!node.block || !node.items.empty())
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.algorithm_program_block_required",
            "algorithm program must be a property block",
            node.span
        );
        return false;
    }
    for (std::size_t stageIndex = 0;
        stageIndex < node.keys.size();
        ++stageIndex)
    {
        const auto entryPoint = ParseEntryPoint(
            node.keys[stageIndex],
            cursor
        );
        const SyntaxNode& stageNode = node.values[stageIndex];
        if (!entryPoint)
        {
            return false;
        }
        if (!stageNode.block || !stageNode.items.empty())
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.algorithm_stage_block_required",
                "algorithm stage must be an instruction block",
                stageNode.span
            );
            return false;
        }
        std::vector<kernel::AlgorithmInstructionDefinition> instructions;
        for (std::size_t instructionIndex = 0;
            instructionIndex < stageNode.keys.size();
            ++instructionIndex)
        {
            const Token& instructionName =
                stageNode.keys[instructionIndex];
            const SyntaxNode& instructionNode =
                stageNode.values[instructionIndex];
            kernel::AlgorithmInstructionDefinition instruction;
            if (instructionName.text == "set_field")
            {
                if (!ParseAlgorithmFieldInstruction(
                        instructionNode,
                        kernel::AlgorithmInstructionKind::SetField,
                        instruction,
                        cursor))
                {
                    return false;
                }
            }
            else if (instructionName.text == "add_field")
            {
                if (!ParseAlgorithmFieldInstruction(
                        instructionNode,
                        kernel::AlgorithmInstructionKind::AddField,
                        instruction,
                        cursor))
                {
                    return false;
                }
            }
            else if (instructionName.text == "transition_lifecycle")
            {
                Token lifecycleToken;
                if (!RequireScalar(
                        &instructionNode,
                        cursor,
                        "transition_lifecycle",
                        lifecycleToken))
                {
                    return false;
                }
                const auto lifecycle = ParseLifecycleState(
                    lifecycleToken,
                    cursor
                );
                if (!lifecycle)
                {
                    return false;
                }
                instruction = kernel::AlgorithmInstructionDefinition::
                    TransitionLifecycle(*lifecycle);
            }
            else if (instructionName.text == "create_entity"
                || instructionName.text == "set_component_field"
                || instructionName.text == "add_relation"
                || instructionName.text == "remove_relation"
                || instructionName.text == "cancel_events"
                || instructionName.text == "spawn_mechanism"
                || instructionName.text == "schedule_event"
                || instructionName.text == "invoke_capability"
                || instructionName.text == "create_rng"
                || instructionName.text == "advance_rng")
            {
                if (!ParseGenericAlgorithmInstruction(
                        instructionName.text,
                        instructionNode,
                        instruction,
                        cursor))
                {
                    return false;
                }
            }
            else
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.algorithm_instruction_unknown",
                    "unknown declarative algorithm instruction: "
                        + std::string(instructionName.text),
                    instructionName.span
                );
                return false;
            }
            instruction.sourceSpan = ToAlgorithmSourceSpan(
                instructionNode.span
            );
            instructions.push_back(std::move(instruction));
        }
        if (!output.stages.emplace(
                *entryPoint,
                std::move(instructions)).second)
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.algorithm_stage_duplicate",
                "algorithm program stage appears more than once",
                node.keys[stageIndex].span
            );
            return false;
        }
    }
    return true;
}

bool ParseControlledScriptInstruction(
    std::string_view name,
    const SyntaxNode& node,
    kernel::ControlledScriptInstructionDefinition& output,
    ParserCursor& cursor
)
{
    const auto scalarValue = [&node, &cursor](
        std::string_view property,
        kernel::MechanismValue& value)
    {
        const SyntaxNode* propertyNode = FindUnique(
            node,
            property,
            cursor,
            true
        );
        Token token;
        return propertyNode != nullptr
            && RequireScalar(propertyNode, cursor, property, token)
            && InferScalarValue(token, value, cursor);
    };
    if (name == "set_state" || name == "add_state")
    {
        if (!RejectUnknown(node, {"state", "value"}, cursor, name))
            return false;
        output.kind = name == "set_state"
            ? kernel::ControlledScriptInstructionKind::SetState
            : kernel::ControlledScriptInstructionKind::AddState;
        return ReadStringProperty(node, "state", cursor, output.state)
            && scalarValue("value", output.operand);
    }
    if (name == "set_field" || name == "add_field")
    {
        const kernel::AlgorithmInstructionKind fieldKind =
            name == "set_field"
                ? kernel::AlgorithmInstructionKind::SetField
                : kernel::AlgorithmInstructionKind::AddField;
        // A `when` block (or `from_payload`) means the controlled script needs
        // the same conditional field mutation the declarative backend has, so
        // route it through the shared declarative lowering as a Transact.
        if (FindUnique(node, "when", cursor, false) != nullptr
            || FindUnique(node, "from_payload", cursor, false) != nullptr)
        {
            kernel::AlgorithmInstructionDefinition action;
            if (!ParseAlgorithmFieldInstruction(
                    node, fieldKind, action, cursor))
            {
                return false;
            }
            output.kind = kernel::ControlledScriptInstructionKind::Transact;
            output.action = std::move(action);
            return true;
        }
        if (!RejectUnknown(node, {"field", "value"}, cursor, name))
            return false;
        output.kind = name == "set_field"
            ? kernel::ControlledScriptInstructionKind::SetField
            : kernel::ControlledScriptInstructionKind::AddField;
        return ReadStringProperty(node, "field", cursor, output.field)
            && scalarValue("value", output.operand);
    }
    if (name == "transition_lifecycle")
    {
        Token token;
        if (!RequireScalar(
                &node,
                cursor,
                "transition_lifecycle",
                token)) return false;
        const auto lifecycle = ParseLifecycleState(token, cursor);
        if (!lifecycle) return false;
        output.kind = kernel::ControlledScriptInstructionKind::
            TransitionLifecycle;
        output.lifecycle = *lifecycle;
        return true;
    }
    if (name == "jump")
    {
        Token token;
        std::uint64_t target = 0;
        if (!RequireScalar(&node, cursor, "jump", token)
            || !ParseUnsigned(
                token,
                std::numeric_limits<std::uint32_t>::max(),
                target,
                cursor)) return false;
        output.kind = kernel::ControlledScriptInstructionKind::Jump;
        output.targetInstruction = static_cast<std::uint32_t>(target);
        return true;
    }
    if (name == "jump_if_state_equals")
    {
        if (!RejectUnknown(
                node,
                {"state", "value", "target_instruction"},
                cursor,
                name)) return false;
        output.kind = kernel::ControlledScriptInstructionKind::
            JumpIfStateEquals;
        return ReadStringProperty(node, "state", cursor, output.state)
            && scalarValue("value", output.operand)
            && ReadUInt32Property(
                node,
                "target_instruction",
                cursor,
                output.targetInstruction);
    }
    if (name == "yield" || name == "halt")
    {
        Token token;
        bool enabled = false;
        if (!RequireScalar(&node, cursor, name, token)
            || !ParseBooleanToken(token, enabled, cursor)
            || !enabled)
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.controlled_script_terminator_invalid",
                "yield and halt instructions must be enabled with yes",
                node.span
            );
            return false;
        }
        output.kind = name == "yield"
            ? kernel::ControlledScriptInstructionKind::Yield
            : kernel::ControlledScriptInstructionKind::Halt;
        return true;
    }
    // Any other name: a declarative transaction instruction (entity /
    // component / add_relation / remove_relation / spawn / schedule_event /
    // rng / invoke_capability). Parse it with the declarative grammar and wrap
    // it as a Transact so it lowers and executes through the shared code path.
    //
    // cancel_event is deliberately NOT in that list, here or in the declarative
    // grammar. The instruction kind, the opcode, the lowering and the VM all
    // exist, but CancelEvent carries a scheduled-event *sequence number*, which
    // is assigned at run time. A literal sequence written in source would name
    // whatever event happened to get that number, so the construct cannot be
    // authored correctly until an operand can be read at run time. Adding a
    // syntax that can only be used wrongly is worse than leaving the gap
    // visible -- it waits for the read-operand work.
    kernel::AlgorithmInstructionDefinition action;
    if (ParseGenericAlgorithmInstruction(name, node, action, cursor))
    {
        output.kind = kernel::ControlledScriptInstructionKind::Transact;
        output.action = std::move(action);
        return true;
    }
    return false;
}

bool ParseControlledScriptProgram(
    const SyntaxNode& node,
    kernel::ControlledScriptProgramDefinition& output,
    ParserCursor& cursor
)
{
    if (!node.block || !node.items.empty())
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.controlled_script_block_required",
            "script must be a property block",
            node.span
        );
        return false;
    }
    bool stateSeen = false;
    for (std::size_t index = 0; index < node.keys.size(); ++index)
    {
        const Token& key = node.keys[index];
        const SyntaxNode& value = node.values[index];
        if (key.text == "state")
        {
            if (stateSeen)
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.controlled_script_state_duplicate",
                    "script state appears more than once",
                    key.span
                );
                return false;
            }
            stateSeen = true;
            std::map<std::string, kernel::MechanismValue> state;
            if (!ParseScalarFieldMap(value, state, cursor)) return false;
            for (auto& entry : state)
            {
                output.state.push_back({
                    std::move(entry.first),
                    std::move(entry.second)
                });
            }
            continue;
        }
        const auto entryPoint = ParseEntryPoint(key, cursor);
        if (!entryPoint) return false;
        if (!value.block || !value.items.empty())
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.controlled_script_stage_block_required",
                "script stage must be an instruction block",
                value.span
            );
            return false;
        }
        std::vector<kernel::ControlledScriptInstructionDefinition>
            instructions;
        for (std::size_t instructionIndex = 0;
            instructionIndex < value.keys.size();
            ++instructionIndex)
        {
            kernel::ControlledScriptInstructionDefinition instruction;
            if (!ParseControlledScriptInstruction(
                    value.keys[instructionIndex].text,
                    value.values[instructionIndex],
                    instruction,
                    cursor))
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.controlled_script_instruction_unknown",
                    "unknown or invalid Controlled Script instruction: "
                        + std::string(value.keys[instructionIndex].text),
                    value.keys[instructionIndex].span
                );
                return false;
            }
            instruction.sourceSpan = ToAlgorithmSourceSpan(
                value.values[instructionIndex].span
            );
            if (instruction.kind
                == kernel::ControlledScriptInstructionKind::Transact)
            {
                instruction.action.sourceSpan = instruction.sourceSpan;
            }
            instructions.push_back(std::move(instruction));
        }
        if (!output.stages.emplace(
                *entryPoint,
                std::move(instructions)).second)
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.controlled_script_stage_duplicate",
                "script stage appears more than once",
                key.span
            );
            return false;
        }
    }
    return true;
}

std::optional<kernel::RulesetContractKind> ParseContractKind(
    const Token& token,
    ParserCursor& cursor
)
{
    if (token.text == "package") return kernel::RulesetContractKind::Package;
    if (token.text == "mechanism_schema")
        return kernel::RulesetContractKind::MechanismSchema;
    if (token.text == "component_schema")
        return kernel::RulesetContractKind::ComponentSchema;
    if (token.text == "relation_schema")
        return kernel::RulesetContractKind::RelationSchema;
    if (token.text == "mechanism_definition")
        return kernel::RulesetContractKind::MechanismDefinition;
    if (token.text == "entity_definition")
        return kernel::RulesetContractKind::EntityDefinition;
    if (token.text == "relation_definition")
        return kernel::RulesetContractKind::RelationDefinition;
    if (token.text == "static_definition")
        return kernel::RulesetContractKind::StaticDefinition;
    if (token.text == "context_program")
        return kernel::RulesetContractKind::ContextProgram;
    if (token.text == "mechanism_spawn")
        return kernel::RulesetContractKind::MechanismSpawn;
    if (token.text == "algorithm")
        return kernel::RulesetContractKind::Algorithm;
    if (token.text == "capability")
        return kernel::RulesetContractKind::Capability;
    cursor.Diagnostics().Error(
        "dillen.authoring.ruleset_contract_kind_unknown",
        "unknown Ruleset contract kind: " + std::string(token.text),
        token.span
    );
    return std::nullopt;
}

bool ParseVersionedNameMap(
    const SyntaxNode& node,
    ParserCursor& cursor,
    const std::function<void(std::string, std::uint32_t)>& append
)
{
    if (!node.block || !node.items.empty())
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.versioned_map_required",
            "requirement list must be a name-to-version block",
            node.span
        );
        return false;
    }
    std::set<std::string> names;
    for (std::size_t index = 0; index < node.keys.size(); ++index)
    {
        Token token;
        std::uint64_t version = 0;
        if (!RequireScalar(
                &node.values[index],
                cursor,
                node.keys[index].text,
                token)
            || !ParseUnsigned(
                token,
                std::numeric_limits<std::uint32_t>::max(),
                version,
                cursor)
            || version == 0)
        {
            return false;
        }
        std::string name(node.keys[index].text);
        if (!names.emplace(name).second)
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.duplicate_requirement",
                "requirement appears more than once: " + name,
                node.keys[index].span
            );
            return false;
        }
        append(std::move(name), static_cast<std::uint32_t>(version));
    }
    return true;
}

bool ParseDefinitionRequirements(
    const SyntaxNode& node,
    std::vector<kernel::MechanismDefinitionId>& output,
    ParserCursor& cursor
)
{
    if (!node.block || !node.items.empty())
    {
        return false;
    }
    for (std::size_t index : FindAll(node, "requirement"))
    {
        const SyntaxNode& requirement = node.values[index];
        if (!requirement.block
            || !RejectUnknown(
                requirement,
                {"mechanism", "name"},
                cursor,
                "definition requirement"))
        {
            return false;
        }
        std::string mechanism;
        std::string name;
        if (!ReadStringProperty(
                requirement,
                "mechanism",
                cursor,
                mechanism)
            || !ReadStringProperty(
                requirement,
                "name",
                cursor,
                name))
        {
            return false;
        }
        output.push_back(kernel::StableMechanismDefinitionId(
            kernel::StableMechanismTypeId(mechanism),
            name
        ));
    }
    if (FindAll(node, "requirement").size() != node.keys.size())
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.definition_requirement_expected",
            "definition requirement block only accepts 'requirement' entries",
            node.span
        );
        return false;
    }
    return true;
}

bool ParseSpawnRequirements(
    const SyntaxNode& node,
    std::vector<kernel::MechanismSpawnDefinitionId>& output,
    ParserCursor& cursor
)
{
    if (!node.block || !node.items.empty())
    {
        return false;
    }
    for (std::size_t index : FindAll(node, "requirement"))
    {
        const SyntaxNode& requirement = node.values[index];
        if (!requirement.block
            || !RejectUnknown(
                requirement,
                {"mechanism", "definition", "name"},
                cursor,
                "spawn requirement"))
        {
            return false;
        }
        std::string mechanism;
        std::string definitionName;
        std::string name;
        if (!ReadStringProperty(
                requirement,
                "mechanism",
                cursor,
                mechanism)
            || !ReadStringProperty(
                requirement,
                "definition",
                cursor,
                definitionName)
            || !ReadStringProperty(
                requirement,
                "name",
                cursor,
                name))
        {
            return false;
        }
        const kernel::MechanismDefinitionId definition =
            kernel::StableMechanismDefinitionId(
                kernel::StableMechanismTypeId(mechanism),
                definitionName
            );
        output.push_back(kernel::StableMechanismSpawnDefinitionId(
            definition,
            name
        ));
    }
    if (FindAll(node, "requirement").size() != node.keys.size())
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.spawn_requirement_expected",
            "spawn requirement block only accepts 'requirement' entries",
            node.span
        );
        return false;
    }
    return true;
}

bool ParseStaticDefinitionRequirements(
    const SyntaxNode& node,
    std::vector<kernel::StaticDefinitionId>& output,
    ParserCursor& cursor
)
{
    if (!node.block || !node.items.empty())
    {
        return false;
    }
    const auto* all = FindUnique(node, "all", cursor, false);
    if (all != nullptr)
    {
        bool enabled = false;
        if (!ReadBoolProperty(node, "all", cursor, enabled) || !enabled)
            return false;
    }
    for (std::size_t index : FindAll(node, "requirement"))
    {
        const SyntaxNode& requirement = node.values[index];
        std::string typeName;
        std::string definitionName;
        if (!requirement.block
            || !RejectUnknown(
                requirement,
                {"type", "name"},
                cursor,
                "static Definition requirement")
            || !ReadStringProperty(
                requirement,
                "type",
                cursor,
                typeName)
            || !ReadStringProperty(
                requirement,
                "name",
                cursor,
                definitionName))
        {
            return false;
        }
        const kernel::StaticDefinitionTypeId type =
            kernel::StableStaticDefinitionTypeId(typeName);
        output.push_back(kernel::StableStaticDefinitionId(
            type,
            definitionName
        ));
    }
    if (FindAll(node, "requirement").size() + (all != nullptr ? 1u : 0u) != node.keys.size())
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.definition_requirement_expected",
            "static Definition requirement block only accepts requirement entries and all = yes",
            node.span
        );
        return false;
    }
    return true;
}

bool ParseCapabilityRequirements(
    const SyntaxNode& node,
    std::vector<kernel::CapabilityRequirement>& output,
    ParserCursor& cursor
)
{
    if (!node.block || !node.items.empty())
    {
        return false;
    }
    for (std::size_t index : FindAll(node, "requirement"))
    {
        const SyntaxNode& requirement = node.values[index];
        if (!requirement.block
            || !RejectUnknown(
                requirement,
                {"name", "minimum_version", "maximum_version"},
                cursor,
                "capability requirement"))
        {
            return false;
        }
        kernel::CapabilityRequirement value;
        if (!ReadStringProperty(
                requirement,
                "name",
                cursor,
                value.canonicalName)
            || !ReadUInt32Property(
                requirement,
                "minimum_version",
                cursor,
                value.versions.minimumInclusive))
        {
            return false;
        }
        value.capability = kernel::StableCapabilityId(value.canonicalName);
        if (FindUnique(
                requirement,
                "maximum_version",
                cursor,
                false) != nullptr)
        {
            std::uint32_t maximum = 0;
            if (!ReadUInt32Property(
                    requirement,
                    "maximum_version",
                    cursor,
                    maximum))
            {
                return false;
            }
            value.versions.maximumExclusive = maximum;
        }
        output.push_back(std::move(value));
    }
    if (FindAll(node, "requirement").size() != node.keys.size())
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.capability_requirement_expected",
            "capability block only accepts 'requirement' entries",
            node.span
        );
        return false;
    }
    return true;
}

bool ParseRulesetRequirements(
    const SyntaxNode& body,
    kernel::RulesetRequirementSet& output,
    ParserCursor& cursor
)
{
    const SyntaxNode* packages = FindUnique(
        body,
        "required_packages",
        cursor,
        false
    );
    if (packages != nullptr)
    {
        if (!packages->block || !packages->items.empty())
        {
            return false;
        }
        for (std::size_t index : FindAll(*packages, "requirement"))
        {
            const SyntaxNode& node = packages->values[index];
            if (!node.block
                || !RejectUnknown(
                    node,
                    {
                        "name", "minimum_major", "minimum_minor",
                        "minimum_patch", "maximum_major",
                        "maximum_minor", "maximum_patch"
                    },
                    cursor,
                    "package requirement"))
            {
                return false;
            }
            kernel::RulesetPackageRequirement requirement;
            kernel::PackageVersion minimum;
            if (!ReadStringProperty(
                    node,
                    "name",
                    cursor,
                    requirement.canonicalName)
                || !ReadUInt32Property(
                    node,
                    "minimum_major",
                    cursor,
                    minimum.major)
                || !ReadUInt32Property(
                    node,
                    "minimum_minor",
                    cursor,
                    minimum.minor)
                || !ReadUInt32Property(
                    node,
                    "minimum_patch",
                    cursor,
                    minimum.patch))
            {
                return false;
            }
            requirement.package = kernel::StablePackageId(
                requirement.canonicalName
            );
            requirement.versions.minimumInclusive = minimum;
            if (FindUnique(
                    node,
                    "maximum_major",
                    cursor,
                    false) != nullptr)
            {
                kernel::PackageVersion maximum;
                if (!ReadUInt32Property(
                        node,
                        "maximum_major",
                        cursor,
                        maximum.major)
                    || !ReadUInt32Property(
                        node,
                        "maximum_minor",
                        cursor,
                        maximum.minor)
                    || !ReadUInt32Property(
                        node,
                        "maximum_patch",
                        cursor,
                        maximum.patch))
                {
                    return false;
                }
                requirement.versions.maximumExclusive = maximum;
            }
            output.packages.push_back(std::move(requirement));
        }
        if (FindAll(*packages, "requirement").size()
            != packages->keys.size())
        {
            return false;
        }
    }
    const SyntaxNode* schemas = FindUnique(
        body,
        "required_schemas",
        cursor,
        false
    );
    if (schemas != nullptr
        && !ParseVersionedNameMap(
            *schemas,
            cursor,
            [&output](std::string name, std::uint32_t version)
            {
                output.requiredSchemas.push_back({
                    kernel::StableMechanismTypeId(name),
                    version
                });
            }))
    {
        return false;
    }
    const SyntaxNode* components = FindUnique(
        body,
        "required_components",
        cursor,
        false
    );
    if (components != nullptr
        && !ParseVersionedNameMap(
            *components,
            cursor,
            [&output](std::string name, std::uint32_t version)
            {
                output.requiredComponents.push_back({
                    kernel::StableComponentTypeId(name),
                    version
                });
            }))
    {
        return false;
    }
    const SyntaxNode* relations = FindUnique(
        body,
        "required_relations",
        cursor,
        false
    );
    if (relations != nullptr
        && !ParseVersionedNameMap(
            *relations,
            cursor,
            [&output](std::string name, std::uint32_t version)
            {
                output.requiredRelations.push_back({
                    kernel::StableRelationTypeId(name),
                    version
                });
            }))
    {
        return false;
    }
    const SyntaxNode* contextPrograms = FindUnique(body, "required_context_programs", cursor, false);
    if (contextPrograms)
    {
        if (!contextPrograms->block || !contextPrograms->keys.empty())
        {
            cursor.Diagnostics().Error("dillen.authoring.context_program_list_required",
                "required_context_programs must be a list of qualified names", contextPrograms->span);
            return false;
        }
        for (const auto& token : contextPrograms->items)
        {
            const auto name = token.kind == TokenKind::QuotedString
                ? syntax::DecodeQuotedString(token.text) : std::string(token.text);
            if (name.empty())
            {
                cursor.Diagnostics().Error("dillen.authoring.context_program_name_required",
                    "context program name cannot be empty", token.span);
                return false;
            }
            output.requiredContextPrograms.push_back(kernel::StableContextProgramId(name));
        }
    }
    const SyntaxNode* algorithms = FindUnique(
        body,
        "required_algorithms",
        cursor,
        false
    );
    if (algorithms != nullptr
        && !ParseVersionedNameMap(
            *algorithms,
            cursor,
            [&output](std::string name, std::uint32_t version)
            {
                output.requiredAlgorithms.push_back({
                    kernel::StableAlgorithmId(name),
                    version
                });
            }))
    {
        return false;
    }
    const SyntaxNode* definitions = FindUnique(
        body,
        "required_definitions",
        cursor,
        false
    );
    if (definitions != nullptr
        && !ParseDefinitionRequirements(
            *definitions,
            output.requiredDefinitions,
            cursor))
    {
        return false;
    }
    const SyntaxNode* entityDefinitions = FindUnique(
        body,
        "required_entity_definitions",
        cursor,
        false
    );
    if (entityDefinitions != nullptr)
    {
        if (!entityDefinitions->block)
        {
            return false;
        }
        // `all = yes` takes every Entity Definition the locked Packages
        // declared. See RulesetDefinition for why naming them one at a time
        // stops working at map scale.
        if (FindUnique(*entityDefinitions, "all", cursor, false) != nullptr
            && !ReadBoolProperty(
                *entityDefinitions,
                "all",
                cursor,
                output.requireAllEntityDefinitions,
                false))
        {
            return false;
        }
        if (!entityDefinitions->items.empty())
        {
            return false;
        }
        for (std::size_t index
            : FindAll(*entityDefinitions, "requirement"))
        {
            const SyntaxNode& node = entityDefinitions->values[index];
            std::string type;
            std::string name;
            if (!node.block
                || !RejectUnknown(
                    node,
                    {"entity_type", "name"},
                    cursor,
                    "entity definition requirement")
                || !ReadStringProperty(
                    node,
                    "entity_type",
                    cursor,
                    type)
                || !ReadStringProperty(node, "name", cursor, name))
            {
                return false;
            }
            output.requiredEntityDefinitions.push_back(
                kernel::StableEntityDefinitionId(
                    kernel::StableEntityTypeId(type),
                    name
                )
            );
        }
        if (FindAll(*entityDefinitions, "requirement").size()
                + (output.requireAllEntityDefinitions ? 1u : 0u)
            != entityDefinitions->keys.size())
        {
            return false;
        }
    }
    const SyntaxNode* staticDefinitions = FindUnique(
        body,
        "required_static_definitions",
        cursor,
        false
    );
    if (staticDefinitions != nullptr
        && !ParseStaticDefinitionRequirements(
            *staticDefinitions,
            output.requiredStaticDefinitions,
            cursor))
    {
        return false;
    }
    const SyntaxNode* relationDefinitions = FindUnique(
        body,
        "required_relation_definitions",
        cursor,
        false
    );
    if (relationDefinitions != nullptr)
    {
        if (!relationDefinitions->block)
        {
            return false;
        }
        if (FindUnique(*relationDefinitions, "all", cursor, false) != nullptr
            && !ReadBoolProperty(
                *relationDefinitions,
                "all",
                cursor,
                output.requireAllRelationDefinitions,
                false))
        {
            return false;
        }
        if (!relationDefinitions->items.empty())
        {
            return false;
        }
        for (std::size_t index
            : FindAll(*relationDefinitions, "requirement"))
        {
            const SyntaxNode& node = relationDefinitions->values[index];
            std::string type;
            std::string name;
            if (!node.block
                || !RejectUnknown(
                    node,
                    {"relation", "name"},
                    cursor,
                    "relation definition requirement")
                || !ReadStringProperty(node, "relation", cursor, type)
                || !ReadStringProperty(node, "name", cursor, name))
            {
                return false;
            }
            output.requiredRelationDefinitions.push_back(
                kernel::StableRelationDefinitionId(
                    kernel::StableRelationTypeId(type),
                    name
                )
            );
        }
        if (FindAll(*relationDefinitions, "requirement").size()
                + (output.requireAllRelationDefinitions ? 1u : 0u)
            != relationDefinitions->keys.size())
        {
            return false;
        }
    }
    const SyntaxNode* spawns = FindUnique(
        body,
        "required_spawns",
        cursor,
        false
    );
    if (spawns != nullptr)
    {
        // `all = yes` takes every Spawn the locked Packages declared. See
        // RulesetDefinition for why naming them one at a time stops working
        // at map scale.
        if (FindUnique(*spawns, "all", cursor, false) != nullptr)
        {
            if (!ReadBoolProperty(
                    *spawns,
                    "all",
                    cursor,
                    output.requireAllMechanismSpawns,
                    false))
            {
                return false;
            }
        }
        else if (!ParseSpawnRequirements(
            *spawns,
            output.requiredMechanismSpawns,
            cursor))
        {
            return false;
        }
    }
    const SyntaxNode* capabilities = FindUnique(
        body,
        "required_capabilities",
        cursor,
        false
    );
    return capabilities == nullptr
        || ParseCapabilityRequirements(
            *capabilities,
            output.requiredCapabilities,
            cursor
        );
}

}

bool ParseStaticDefinitionSchema(
    ParserCursor& cursor,
    parser::ParseArtifact& artifact
)
{
    ParsedRoot root;
    if (!ParseRoot(cursor, root)
        || root.keyword.text != "static_definition_schema"
        || !RejectUnknown(
            root.body,
            {"name", "version", "fields"},
            cursor,
            "static Definition Schema"))
    {
        return false;
    }
    StaticDefinitionSchemaDocument document;
    document.declarationSpan = root.body.span;
    if (!ReadStringProperty(
            root.body,
            "name",
            cursor,
            document.value.canonicalName)
        || !ReadUInt32Property(
            root.body,
            "version",
            cursor,
            document.value.version))
    {
        return false;
    }
    document.value.type = kernel::StableStaticDefinitionTypeId(
        document.value.canonicalName
    );
    const SyntaxNode* fields = FindUnique(
        root.body,
        "fields",
        cursor,
        false
    );
    if (fields != nullptr)
    {
        if (!fields->block || !fields->items.empty())
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.static_schema_fields_invalid",
                "static Definition Schema fields require field entries",
                fields->span
            );
            return false;
        }
        for (std::size_t index : FindAll(*fields, "field"))
        {
            kernel::StaticDefinitionFieldSchema field;
            if (!ParseStaticDefinitionFieldSchema(
                    fields->values[index],
                    field,
                    cursor,
                    0))
            {
                return false;
            }
            document.value.fields.push_back(std::move(field));
        }
        if (FindAll(*fields, "field").size() != fields->keys.size())
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.static_schema_field_expected",
                "static Definition Schema fields only accept field entries",
                fields->span
            );
            return false;
        }
    }
    artifact.value = std::move(document);
    return true;
}

bool ParseStaticDefinition(
    ParserCursor& cursor,
    parser::ParseArtifact& artifact
)
{
    ParsedRoot root;
    if (!ParseRoot(cursor, root)
        || root.keyword.text != "static_definition"
        || !RejectUnknown(
            root.body,
            {
                "name", "type", "schema_version",
                "extends", "abstract", "fields"
            },
            cursor,
            "static Definition"))
    {
        return false;
    }
    StaticDefinitionDocument document;
    document.declarationSpan = root.body.span;
    std::string typeName;
    if (!ReadStringProperty(
            root.body,
            "name",
            cursor,
            document.value.definition.canonicalName)
        || !ReadStringProperty(root.body, "type", cursor, typeName)
        || !ReadUInt32Property(
            root.body,
            "schema_version",
            cursor,
            document.value.definition.schemaVersion))
    {
        return false;
    }
    document.value.definition.type =
        kernel::StableStaticDefinitionTypeId(typeName);
    document.value.definition.id = kernel::StableStaticDefinitionId(
        document.value.definition.type,
        document.value.definition.canonicalName
    );
    // `extends` names a Definition of this same type: composition never
    // crosses a Schema, so the base is addressed by name alone.
    std::string baseName;
    if (!ReadStringProperty(root.body, "extends", cursor, baseName, false)
        || !ReadBoolProperty(
            root.body,
            "abstract",
            cursor,
            document.value.abstractTemplate,
            false))
    {
        return false;
    }
    if (!baseName.empty())
    {
        document.value.base = kernel::StableStaticDefinitionId(
            document.value.definition.type,
            baseName
        );
    }
    const SyntaxNode* fields = FindUnique(
        root.body,
        "fields",
        cursor,
        false
    );
    if (fields != nullptr)
    {
        if (!fields->block || !fields->items.empty())
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.static_definition_fields_invalid",
                "static Definition fields require named values",
                fields->span
            );
            return false;
        }
        for (std::size_t index = 0; index < fields->keys.size(); ++index)
        {
            kernel::MechanismValue value;
            if (!ParseStaticValue(
                    fields->values[index],
                    value,
                    cursor))
            {
                return false;
            }
            if (!document.value.definition.fields.emplace(
                    std::string(fields->keys[index].text),
                    std::move(value)).second)
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.static_definition_field_duplicate",
                    "static Definition field appears more than once: "
                        + std::string(fields->keys[index].text),
                    fields->keys[index].span
                );
                return false;
            }
        }
    }
    artifact.value = std::move(document);
    return true;
}

bool ParseComponentSchema(
    ParserCursor& cursor,
    parser::ParseArtifact& artifact
)
{
    ParsedRoot root;
    if (!ParseRoot(cursor, root)
        || root.keyword.text != "component_schema"
        || !RejectUnknown(
            root.body,
            {"name", "version", "fields"},
            cursor,
            "component schema"))
    {
        return false;
    }
    ComponentSchemaDocument document;
    document.declarationSpan = root.body.span;
    if (!ReadStringProperty(
            root.body,
            "name",
            cursor,
            document.value.canonicalName)
        || !ReadUInt32Property(
            root.body,
            "version",
            cursor,
            document.value.version))
    {
        return false;
    }
    document.value.type = kernel::StableComponentTypeId(
        document.value.canonicalName
    );
    const SyntaxNode* fields = FindUnique(
        root.body,
        "fields",
        cursor,
        false
    );
    if (fields != nullptr)
    {
        if (!fields->block || !fields->items.empty())
        {
            return false;
        }
        for (std::size_t index : FindAll(*fields, "field"))
        {
            kernel::MechanismFieldSchema field;
            if (!ParseFieldSchema(fields->values[index], field, cursor))
            {
                return false;
            }
            document.value.fields.push_back(std::move(field));
        }
        if (FindAll(*fields, "field").size() != fields->keys.size())
        {
            return false;
        }
    }
    artifact.value = std::move(document);
    return true;
}

bool ParseEntityDefinition(
    ParserCursor& cursor,
    parser::ParseArtifact& artifact
)
{
    ParsedRoot root;
    if (!ParseRoot(cursor, root)
        || root.keyword.text != "entity_definition"
        || !RejectUnknown(
            root.body,
            {"name", "entity_type", "components", "instantiate_initially"},
            cursor,
            "entity definition"))
    {
        return false;
    }
    EntityDefinitionDocument document;
    document.declarationSpan = root.body.span;
    if (!ReadBoolProperty(root.body, "instantiate_initially", cursor,
            document.value.instantiateInitially, false)) return false;
    std::string entityType;
    if (!ReadStringProperty(
            root.body,
            "name",
            cursor,
            document.value.canonicalName)
        || !ReadStringProperty(
            root.body,
            "entity_type",
            cursor,
            entityType))
    {
        return false;
    }
    document.value.type = kernel::StableEntityTypeId(entityType);
    document.value.id = kernel::StableEntityDefinitionId(
        document.value.type,
        document.value.canonicalName
    );
    const SyntaxNode* components = FindUnique(
        root.body,
        "components",
        cursor,
        false
    );
    if (components != nullptr)
    {
        if (!components->block || !components->items.empty())
        {
            return false;
        }
        for (std::size_t index : FindAll(*components, "component"))
        {
            const SyntaxNode& node = components->values[index];
            if (!node.block
                || !RejectUnknown(
                    node,
                    {"type", "schema_version", "fields"},
                    cursor,
                    "entity component"))
            {
                return false;
            }
            kernel::EntityComponentDefinition component;
            std::string type;
            if (!ReadStringProperty(node, "type", cursor, type)
                || !ReadUInt32Property(
                    node,
                    "schema_version",
                    cursor,
                    component.schemaVersion))
            {
                return false;
            }
            component.type = kernel::StableComponentTypeId(type);
            const SyntaxNode* fields = FindUnique(
                node,
                "fields",
                cursor,
                false
            );
            if (fields != nullptr
                && !ParseStructuredFieldMap(
                    *fields, component.fields, cursor))
            {
                return false;
            }
            document.value.components.push_back(std::move(component));
        }
        if (FindAll(*components, "component").size()
            != components->keys.size())
        {
            return false;
        }
    }
    artifact.value = std::move(document);
    return true;
}

bool ParseRelationSchema(
    ParserCursor& cursor,
    parser::ParseArtifact& artifact
)
{
    ParsedRoot root;
    if (!ParseRoot(cursor, root)
        || root.keyword.text != "relation_schema"
        || !RejectUnknown(
            root.body,
            {
                "name", "version", "source_type", "target_type",
                "allow_self"
            },
            cursor,
            "relation schema"))
    {
        return false;
    }
    RelationSchemaDocument document;
    document.declarationSpan = root.body.span;
    if (!ReadStringProperty(
            root.body,
            "name",
            cursor,
            document.value.canonicalName)
        || !ReadUInt32Property(
            root.body,
            "version",
            cursor,
            document.value.version))
    {
        return false;
    }
    document.value.type = kernel::StableRelationTypeId(
        document.value.canonicalName
    );
    std::string type;
    if (FindUnique(root.body, "source_type", cursor, false) != nullptr)
    {
        if (!ReadStringProperty(root.body, "source_type", cursor, type))
        {
            return false;
        }
        document.value.sourceType = kernel::StableEntityTypeId(type);
    }
    if (FindUnique(root.body, "target_type", cursor, false) != nullptr)
    {
        if (!ReadStringProperty(root.body, "target_type", cursor, type))
        {
            return false;
        }
        document.value.targetType = kernel::StableEntityTypeId(type);
    }
    if (FindUnique(root.body, "allow_self", cursor, false) != nullptr
        && !ReadBoolProperty(
            root.body,
            "allow_self",
            cursor,
            document.value.allowSelf))
    {
        return false;
    }
    artifact.value = std::move(document);
    return true;
}

// ---------------------------------------------------------------------------
// Bulk tables
//
// A generated world is thousands of Entities and tens of thousands of
// Relations that all share one shape and are only ever regenerated together.
// Expressing that as one file each is not a matter of taste: the Source Lock
// would carry an entry per file, every entry is hashed into the Ruleset
// Fingerprint, and the Package content digest is taken over every file. The
// table forms collapse that to a handful of sources without changing what
// reaches the Kernel -- a table produces exactly the same EntityDefinition and
// RelationDefinition objects the single forms do.
//
// Rows are `row = { ... }` rather than a flat item stream so that a bad row has
// a span of its own. Generated content is exactly the content whose errors are
// hardest to read, so per-row diagnostics are worth the extra tokens.
// ---------------------------------------------------------------------------

bool ReadTableRows(
    const SyntaxNode& body,
    ParserCursor& cursor,
    std::string_view context,
    std::size_t stride,
    std::vector<const SyntaxNode*>& output
)
{
    const SyntaxNode* rows = FindUnique(body, "rows", cursor, true);
    if (rows == nullptr || !rows->block)
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.table_rows_invalid",
            std::string(context) + " needs a rows block",
            body.span
        );
        return false;
    }
    if (!RejectUnknown(*rows, {"row"}, cursor, context))
    {
        return false;
    }
    output.reserve(rows->values.size());
    for (std::size_t index = 0; index < rows->keys.size(); ++index)
    {
        const SyntaxNode& row = rows->values[index];
        if (!row.block || !row.keys.empty() || row.items.size() != stride)
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.table_row_arity",
                std::string(context) + " row must hold exactly "
                    + std::to_string(stride) + " values",
                row.span
            );
            return false;
        }
        output.push_back(&row);
    }
    return true;
}

// The bulk form of static_definition, in the shape the other table documents
// already use: a shared header, then one row per object.
//
// This is a file-format compaction and nothing more. Every row still produces
// its own Definition with its own StaticDefinitionId, so Ruleset selection and
// the Runtime Compiler's reachability closure keep working at exactly the
// granularity they had -- a table of ten thousand rows does not force ten
// thousand Definitions into a build that asked for three.
//
// Rows carry scalars, because a row item is a bare token with nowhere to hang
// the `object`/`list`/`reference` tag the single form uses. That is a real
// limit and it is the reason `base` exists here: the shared structure lives in
// one abstract Definition the whole table extends, and the table supplies only
// what actually differs per row. A column may still name a reference type, so
// the common bulk case -- each row pointing at one other Definition -- does
// not need a hand-written file per row.
bool ParseStaticDefinitionTable(
    ParserCursor& cursor,
    parser::ParseArtifact& artifact
)
{
    ParsedRoot root;
    if (!ParseRoot(cursor, root))
    {
        return false;
    }
    if (root.keyword.text != "static_definition_table")
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.static_table_root_expected",
            "static Definition table source must begin with "
            "static_definition_table",
            root.keyword.span
        );
        return false;
    }
    if (!RejectUnknown(
            root.body,
            {
                "type", "schema_version", "name_prefix",
                "base", "columns", "rows"
            },
            cursor,
            "static Definition table"))
    {
        return false;
    }

    std::string typeName;
    std::string namePrefix;
    std::string baseName;
    std::uint32_t schemaVersion = 0;
    if (!ReadStringProperty(root.body, "type", cursor, typeName)
        || !ReadUInt32Property(
            root.body,
            "schema_version",
            cursor,
            schemaVersion)
        || !ReadStringProperty(root.body, "name_prefix", cursor, namePrefix)
        || !ReadStringProperty(root.body, "base", cursor, baseName, false))
    {
        return false;
    }
    const kernel::StaticDefinitionTypeId type =
        kernel::StableStaticDefinitionTypeId(typeName);

    struct TableColumn
    {
        std::string field;
        bool reference = false;
        kernel::StaticDefinitionTypeId referenceType;
        std::string referencePrefix;
        // 0 means one scalar cell. Any other value makes this column consume
        // that many consecutive row items and assemble them into a list.
        //
        // Fixed arity, declared in the header rather than inferred per row:
        // the whole reason rows are positional is that every row has the same
        // shape, and a variable-length cell would take that away -- a row
        // could no longer be checked for arity at all, and a missing value
        // would silently shift every column after it.
        std::uint32_t listSize = 0;
    };
    std::vector<TableColumn> columns;
    const SyntaxNode* columnBlock = FindUnique(
        root.body,
        "columns",
        cursor,
        true
    );
    if (columnBlock == nullptr
        || !columnBlock->block
        || !columnBlock->items.empty()
        || !RejectUnknown(
            *columnBlock,
            {"column"},
            cursor,
            "static Definition table"))
    {
        if (columnBlock != nullptr && !cursor.Diagnostics().HasErrors())
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.static_table_columns_invalid",
                "static Definition table columns require column entries",
                columnBlock->span
            );
        }
        return false;
    }
    for (std::size_t index : FindAll(*columnBlock, "column"))
    {
        const SyntaxNode& entry = columnBlock->values[index];
        if (!entry.block
            || !RejectUnknown(
                entry,
                {"name", "reference_type", "reference_prefix", "list_size"},
                cursor,
                "static Definition table column"))
        {
            if (!cursor.Diagnostics().HasErrors())
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.static_table_column_invalid",
                    "static Definition table column requires a block",
                    entry.span
                );
            }
            return false;
        }
        TableColumn column;
        std::string referenceTypeName;
        if (!ReadStringProperty(entry, "name", cursor, column.field)
            || !ReadStringProperty(
                entry,
                "reference_type",
                cursor,
                referenceTypeName,
                false)
            || !ReadStringProperty(
                entry,
                "reference_prefix",
                cursor,
                column.referencePrefix,
                false))
        {
            return false;
        }
        if (!referenceTypeName.empty())
        {
            column.reference = true;
            column.referenceType = kernel::StableStaticDefinitionTypeId(
                referenceTypeName
            );
        }
        else if (!column.referencePrefix.empty())
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.static_table_column_prefix_unused",
                "static Definition table column reference_prefix needs a "
                "reference_type: " + column.field,
                entry.span
            );
            return false;
        }
        if (FindUnique(entry, "list_size", cursor, false) != nullptr)
        {
            if (!ReadUInt32Property(
                    entry,
                    "list_size",
                    cursor,
                    column.listSize))
            {
                return false;
            }
            // Zero would be a column that consumes nothing and produces an
            // empty list on every row -- writable, meaningless, and a silent
            // arity trap for whoever adds the next column. A column that is
            // meant to hold one value simply omits list_size.
            if (column.listSize == 0u)
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.static_table_column_list_size_invalid",
                    "static Definition table column list_size must be at "
                    "least 1, or absent for a single value: " + column.field,
                    entry.span
                );
                return false;
            }
        }
        columns.push_back(std::move(column));
    }
    if (columns.empty())
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.static_table_columns_empty",
            "static Definition table needs at least one column",
            columnBlock->span
        );
        return false;
    }

    // One name suffix, then each column's values in order -- one item for a
    // scalar column, list_size of them for a list column.
    std::size_t rowWidth = 1u;
    for (const TableColumn& column : columns)
    {
        rowWidth += column.listSize == 0u
            ? 1u
            : static_cast<std::size_t>(column.listSize);
    }
    std::vector<const SyntaxNode*> rows;
    if (!ReadTableRows(
            root.body,
            cursor,
            "static Definition table",
            rowWidth,
            rows))
    {
        return false;
    }

    StaticDefinitionTableDocument document;
    document.declarationSpan = root.body.span;
    document.value.reserve(rows.size());
    for (const SyntaxNode* row : rows)
    {
        kernel::StaticDefinitionDraft draft;
        draft.definition.canonicalName =
            namePrefix + std::string(row->items[0].text);
        draft.definition.type = type;
        draft.definition.schemaVersion = schemaVersion;
        draft.definition.id = kernel::StableStaticDefinitionId(
            type,
            draft.definition.canonicalName
        );
        if (!baseName.empty())
        {
            draft.base = kernel::StableStaticDefinitionId(type, baseName);
        }
        // Item 0 is the name suffix; the rest are consumed in column order,
        // each column taking as many as it declared.
        std::size_t item = 1u;
        const auto readCell = [&](
            const TableColumn& column,
            const Token& cell,
            kernel::MechanismValue& value)
        {
            if (column.reference)
            {
                value = kernel::MechanismValue(
                    kernel::MakeStaticDefinitionReference(
                        column.referenceType,
                        kernel::StableStaticDefinitionId(
                            column.referenceType,
                            column.referencePrefix + std::string(cell.text)
                        )
                    )
                );
                return true;
            }
            return InferScalarValue(cell, value, cursor);
        };
        for (const TableColumn& column : columns)
        {
            kernel::MechanismValue value;
            if (column.listSize == 0u)
            {
                if (!readCell(column, row->items[item], value))
                {
                    return false;
                }
                ++item;
            }
            else
            {
                kernel::MechanismValue::List elements;
                elements.reserve(column.listSize);
                for (std::uint32_t taken = 0; taken < column.listSize;
                     ++taken)
                {
                    kernel::MechanismValue element;
                    if (!readCell(column, row->items[item], element))
                    {
                        return false;
                    }
                    elements.push_back(std::move(element));
                    ++item;
                }
                value = kernel::MechanismValue(std::move(elements));
            }
            if (!draft.definition.fields.emplace(
                    column.field,
                    std::move(value)).second)
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.static_table_column_duplicate",
                    "static Definition table column appears more than once: "
                        + column.field,
                    row->span
                );
                return false;
            }
        }
        document.value.push_back(std::move(draft));
    }
    artifact.type = kStaticDefinitionTableDocumentType;
    artifact.value = std::move(document);
    return true;
}

// ---------------------------------------------------------------------------
// Presentation assets
//
// The first artifact a Presentation Package may own, and deliberately generic:
// a name, a kind, a payload file, a digest for it, and free-form properties
// the kind defines. Nothing here knows what a map raster is -- presentation
// reads `kind` and decides.
//
// The payload is NOT an authoring source. A map index raster is 24 MB of
// binary and there is no sane text form for it, so it is left unclassified by
// the file catalog: the pipeline never tries to parse it, and it never enters
// the Package content digest. `asset_digest` is what stands in, and it is why
// the declaration and the payload cannot drift apart unnoticed.
// ---------------------------------------------------------------------------
// One Spawn per row, each binding one Entity into one role.
//
// This is the form a per-instance world needs. A Spawn's role bindings are
// merged over its Definition's, so a single Definition plus N Spawns is how
// N instances of one mechanism are told apart -- 14187 provinces, each with
// its own production mechanism, is exactly that shape. `count` stays 1 per
// row: a Spawn with count > 1 gives every instance the same bindings, which
// is the opposite of what this is for.
bool ParseSpawnTable(
    ParserCursor& cursor,
    parser::ParseArtifact& artifact
)
{
    ParsedRoot root;
    if (!ParseRoot(cursor, root))
    {
        return false;
    }
    if (root.keyword.text != "spawn_table")
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.spawn_table_root_expected",
            "spawn table source must begin with spawn_table",
            root.keyword.span
        );
        return false;
    }
    if (!RejectUnknown(
            root.body,
            {
                "mechanism", "definition", "name_prefix",
                "role", "target_entity_type", "target_prefix", "rows"
            },
            cursor,
            "spawn table"))
    {
        return false;
    }

    std::string mechanismName;
    std::string definitionName;
    std::string namePrefix;
    std::string roleName;
    std::string targetTypeName;
    std::string targetPrefix;
    if (!ReadStringProperty(root.body, "mechanism", cursor, mechanismName)
        || !ReadStringProperty(root.body, "definition", cursor, definitionName)
        || !ReadStringProperty(root.body, "name_prefix", cursor, namePrefix)
        || !ReadStringProperty(root.body, "role", cursor, roleName)
        || !ReadStringProperty(
            root.body,
            "target_entity_type",
            cursor,
            targetTypeName)
        || !ReadStringProperty(
            root.body,
            "target_prefix",
            cursor,
            targetPrefix))
    {
        return false;
    }

    // Each row is `{ name_suffix  target_suffix }`.
    std::vector<const SyntaxNode*> rows;
    if (!ReadTableRows(root.body, cursor, "spawn table", 2, rows))
    {
        return false;
    }

    const kernel::MechanismTypeId mechanismType =
        kernel::StableMechanismTypeId(mechanismName);
    const kernel::MechanismDefinitionId definition =
        kernel::StableMechanismDefinitionId(mechanismType, definitionName);
    const kernel::EntityTypeId targetType =
        kernel::StableEntityTypeId(targetTypeName);

    SpawnTableDocument document;
    document.declarationSpan = root.body.span;
    document.value.reserve(rows.size());
    for (const SyntaxNode* row : rows)
    {
        kernel::MechanismSpawnDefinition spawn;
        spawn.canonicalName = namePrefix + std::string(row->items[0].text);
        spawn.definition = definition;
        spawn.count = 1;
        spawn.id = kernel::StableMechanismSpawnDefinitionId(
            definition,
            spawn.canonicalName
        );
        kernel::MechanismReference reference;
        reference.kind = kernel::MechanismReferenceKind::Entity;
        reference.type = targetType.value;
        reference.value = kernel::StableEntityId(
            kernel::StableEntityDefinitionId(
                targetType,
                targetPrefix + std::string(row->items[1].text)
            )
        ).value;
        spawn.initialRoles[roleName] = {reference};
        document.value.push_back(std::move(spawn));
    }
    artifact.type = kSpawnTableDocumentType;
    artifact.value = std::move(document);
    return true;
}

// Copies a syntax block into the Kernel's untyped node tree.
//
// Every key is legal and every nesting is legal; the only thing rejected is a
// bare list (`{ a b c }`), because the Kernel's node has no place to put items
// that are not `key = value`. Nothing is validated against a vocabulary here on
// purpose -- whichever asset kind reads this tree is the only thing that knows
// what the keys mean, and putting a whitelist here would drag that vocabulary
// into the parser and the Kernel with it.
//
// Depth is bounded so a hand-written or generated source cannot recurse the
// parser into the stack. The limit is far above anything a real layout needs.
bool ReadPresentationContent(
    const SyntaxNode& block,
    ParserCursor& cursor,
    std::size_t depth,
    std::vector<presentation_contract::PresentationAssetNode>& output
)
{
    constexpr std::size_t kMaxDepth = 1024;
    constexpr std::size_t kMaxNodes = 1048576;
    struct Frame
    {
        const SyntaxNode* source;
        std::vector<presentation_contract::PresentationAssetNode>* target;
        std::size_t depth;
        std::size_t next = 0;
    };
    std::vector<Frame> work{{&block, &output, depth}};
    std::size_t nodes = 0;
    while (!work.empty())
    {
        auto& frame = work.back();
        const auto& source = *frame.source;
        if (frame.next == 0)
        {
            if (frame.depth > kMaxDepth || source.keys.size() > kMaxNodes - nodes)
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.presentation_asset_content_invalid",
                    frame.depth > kMaxDepth ? "content is nested deeper than 1024 levels"
                        : "content exceeds the 1048576 node limit",
                    source.span);
                return false;
            }
            if (!source.items.empty())
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.presentation_asset_content_invalid",
                    "content holds key = value entries, not bare items",
                    source.span);
                return false;
            }
            nodes += source.keys.size();
            frame.target->reserve(frame.target->size() + source.keys.size());
        }
        if (frame.next == source.keys.size())
        {
            work.pop_back();
            continue;
        }
        const auto index = frame.next++;
        const SyntaxNode& value = source.values[index];
        frame.target->emplace_back();
        auto& node = frame.target->back();
        node.key = std::string(source.keys[index].text);
        node.span = source.keys[index].span;
        node.block = value.block;
        if (value.block)
            work.push_back({&value, &node.children, frame.depth + 1});
        else
            node.value = std::string(value.scalar.text);
    }
    return true;
}

// One `query = { ... }` entry inside a Presentation Asset's `queries` block.
//
// The `scope = { ... }` inside it is handed to ParseSemanticScope -- the same
// function that reads an Algorithm's Scopes, not a Presentation copy of it.
// That is the whole reason this is a parser change rather than a new reader
// in src/presentation: two parsers for one syntax agree on the day they are
// written and drift forever after, and nothing would compare them.
//
// What is NOT decided here is whether the Scope is legal. `root = invocation`
// parses fine and is rejected when the binding resolves, with a message that
// names the context. Syntax and meaning are different passes on purpose: a
// Scope cut from an Algorithm and pasted into a panel should fail with "a
// Query Binding has a subject instead", not "unknown root".
bool ParsePresentationAssetQuery(
    const SyntaxNode& node,
    ParserCursor& cursor,
    presentation_contract::PresentationAssetQuery& output
)
{
    if (!node.block
        || !RejectUnknown(
            node,
            {
                "name", "subject", "subject_type", "result", "cardinality", "missing",
                "scope", "scopes", "expression",
                "component", "component_field", "component_version",
                "relation", "relation_direction",
                "relation_type",
                "mechanism", "mechanism_version", "definition",
                "definition_type", "field", "context_role", "context_input"
            },
            cursor,
            "presentation asset query"))
    {
        return false;
    }
    if (!ReadStringProperty(node, "name", cursor, output.name)) return false;
    output.binding.declaration = node.span;
    for (const auto index : FindAll(node, "context_input"))
    {
        const auto* declaration = &node.values[index];
        kernel::MechanismFieldSchema input;
        input.required = true;
        if (!ParseFieldSchema(*declaration, input, cursor) || !input.required || input.defaultValue)
            return false;
        output.binding.inputs.push_back(std::move(input));
    }
    for (const auto index : FindAll(node, "context_role"))
    {
        const auto* declaration = &node.values[index];
        kernel::AlgorithmSemanticContextRole role;
        role.sourceSpan = declaration->span;
        if (!ParseRoleSchema(*declaration, role.schema, cursor)) return false;
        role.missing = role.schema.minimumCount == 0
            ? kernel::AlgorithmSemanticRoleMissingPolicy::Empty
            : kernel::AlgorithmSemanticRoleMissingPolicy::Fault;
        output.binding.roles.push_back(std::move(role));
    }

    std::string subject;
    if (!ReadStringProperty(node, "subject", cursor, subject)) return false;
    if (subject == "entity")
    {
        output.binding.subject = kernel::QuerySubjectKind::Entity;
    }
    else if (subject == "mechanism_instance")
    {
        output.binding.subject = kernel::QuerySubjectKind::MechanismInstance;
    }
    else if (subject == "static_definition")
    {
        output.binding.subject = kernel::QuerySubjectKind::StaticDefinition;
    }
    else if (subject == "relation")
    {
        output.binding.subject = kernel::QuerySubjectKind::Relation;
        std::string relationType;
        if (!ReadStringProperty(
                node, "relation_type", cursor, relationType))
        {
            return false;
        }
        output.binding.relationType =
            kernel::StableRelationTypeId(relationType);
    }
    else if (subject == "world")
    {
        output.binding.subject = kernel::QuerySubjectKind::World;
    }
    else
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.presentation_query_subject_unknown",
            "unknown Query subject: " + subject,
            node.span
        );
        return false;
    }

    if (FindUnique(node, "subject_type", cursor, false) != nullptr)
    {
        std::string type;
        if (subject != "entity" || !ReadStringProperty(node, "subject_type", cursor, type) || type.empty())
        {
            cursor.Diagnostics().Error("dillen.authoring.presentation_query_subject_type",
                "subject_type requires subject=entity and a nonempty Entity type", node.span);
            return false;
        }
        output.binding.subjectEntityType = kernel::StableEntityTypeId(type);
    }
    std::string result = subject;
    if (FindUnique(node, "result", cursor, false) != nullptr
        && !ReadStringProperty(node, "result", cursor, result))
    {
        return false;
    }
    if (result == "expression")
        output.binding.terminal = kernel::QueryTerminalKind::Expression;
    else if (result == "entity")
        output.binding.terminal = kernel::QueryTerminalKind::EntityField;
    else if (result == "mechanism_instance")
        output.binding.terminal = kernel::QueryTerminalKind::MechanismField;
    else if (result == "static_definition")
        output.binding.terminal =
            kernel::QueryTerminalKind::StaticDefinitionField;
    else if (result == "scope_value")
        output.binding.terminal = kernel::QueryTerminalKind::ScopeValue;
    else if (result == "graph_distance")
        output.binding.terminal = kernel::QueryTerminalKind::GraphDistance;
    else if (result == "relation")
        output.binding.terminal = kernel::QueryTerminalKind::ScopeValue;
    else
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.presentation_query_result_unknown",
            "Query result must be entity, mechanism_instance, "
            "static_definition, relation, scope_value, graph_distance or expression",
            node.span);
        return false;
    }

    // Absent means exactly one, which is what every binding written before
    // Scopes existed meant and could not say.
    std::string cardinality = "exactly_one";
    if (FindUnique(node, "cardinality", cursor, false) != nullptr
        && !ReadStringProperty(node, "cardinality", cursor, cardinality))
    {
        return false;
    }
    if (cardinality == "exactly_one")
    {
        output.binding.cardinality = kernel::QueryCardinality::ExactlyOne;
    }
    else if (cardinality == "zero_or_one")
    {
        output.binding.cardinality = kernel::QueryCardinality::ZeroOrOne;
    }
    else if (cardinality == "many")
    {
        output.binding.cardinality = kernel::QueryCardinality::Many;
    }
    else
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.presentation_query_cardinality_unknown",
            "Query cardinality must be exactly_one, zero_or_one or many",
            node.span
        );
        return false;
    }

    std::string missing = "skip";
    if (FindUnique(node, "missing", cursor, false) != nullptr
        && !ReadStringProperty(node, "missing", cursor, missing))
    {
        return false;
    }
    if (missing == "skip")
        output.binding.missing = kernel::QueryMissingPolicy::Skip;
    else if (missing == "empty")
        output.binding.missing = kernel::QueryMissingPolicy::Empty;
    else if (missing == "fault")
        output.binding.missing = kernel::QueryMissingPolicy::Fault;
    else
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.presentation_query_missing_unknown",
            "Query missing policy must be skip, empty or fault",
            node.span);
        return false;
    }

    const SyntaxNode* scope = FindUnique(node, "scope", cursor, false);
    if (scope != nullptr)
    {
        kernel::AlgorithmSemanticScope parsed;
        if (!ParseSemanticScope(*scope, parsed, cursor)) return false;
        output.binding.scopes.push_back(std::move(parsed));
    }
    const SyntaxNode* scopes = FindUnique(node, "scopes", cursor, false);
    if (scopes != nullptr)
    {
        if (scope != nullptr || !scopes->block || !scopes->items.empty())
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.presentation_query_scopes_invalid",
                "Query uses either scope or scopes, and scopes contains only scope entries",
                scopes->span);
            return false;
        }
        for (std::size_t index = 0; index < scopes->keys.size(); ++index)
        {
            if (scopes->keys[index].text != "scope")
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.presentation_query_scope_entry_unknown",
                    "Query scopes only accepts scope entries",
                    scopes->keys[index].span);
                return false;
            }
            kernel::AlgorithmSemanticScope parsed;
            if (!ParseSemanticScope(scopes->values[index], parsed, cursor))
                return false;
            output.binding.scopes.push_back(std::move(parsed));
        }
        if (output.binding.scopes.empty())
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.presentation_query_scopes_empty",
                "Query scopes must contain at least one scope",
                scopes->span);
            return false;
        }
    }

    const auto* queryExpression = FindUnique(node, "expression", cursor, false);
    if (output.binding.terminal == kernel::QueryTerminalKind::Expression)
    {
        if (!queryExpression)
        {
            cursor.Diagnostics().Error("dillen.authoring.semantic_aggregate_invalid", "Expression Query requires expression", node.span);
            return false;
        }
        for (const auto* property : {"component", "component_field", "component_version", "relation", "relation_direction", "field"})
            if (FindUnique(node, property, cursor, false))
            {
                cursor.Diagnostics().Error("dillen.authoring.semantic_aggregate_invalid", "Expression Query cannot combine a field terminal", node.span);
                return false;
            }
        output.binding.expression.emplace();
        if (output.binding.subject == kernel::QuerySubjectKind::StaticDefinition)
        {
            std::string type, definition;
            if (!ReadStringProperty(node, "definition_type", cursor, type)
                || !ReadStringProperty(node, "definition", cursor, definition)) return false;
            output.binding.staticDefinitionType = kernel::StableStaticDefinitionTypeId(type);
            output.binding.staticDefinition = kernel::StableStaticDefinitionId(output.binding.staticDefinitionType, definition);
        }
        if (output.binding.subject == kernel::QuerySubjectKind::MechanismInstance)
        {
            std::string mechanism, definition;
            if (!ReadStringProperty(node, "mechanism", cursor, mechanism)
                || !ReadStringProperty(node, "definition", cursor, definition)) return false;
            output.binding.mechanismType = kernel::StableMechanismTypeId(mechanism);
            output.binding.mechanismDefinition = kernel::StableMechanismDefinitionId(output.binding.mechanismType, definition);
        }
        return ParseSemanticExpression(*queryExpression, *output.binding.expression, cursor)
            && ReadPresentationContent(node, cursor, 0, output.source);
    }
    if (queryExpression)
    {
        cursor.Diagnostics().Error("dillen.authoring.semantic_aggregate_invalid", "Query expression requires result=expression", node.span);
        return false;
    }
    switch (output.binding.terminal)
    {
    case kernel::QueryTerminalKind::EntityField:
    {
        std::string component;
        std::uint32_t version = 0;
        if (!ReadStringProperty(node, "component", cursor, component)
            || !ReadStringProperty(
                node,
                "component_field",
                cursor,
                output.binding.entityPath.componentField)
            || !ReadUInt32Property(
                node, "component_version", cursor, version))
        {
            return false;
        }
        output.binding.entityPath.root = kernel::AlgorithmReadRoot::
            SubjectEntity;
        output.binding.entityPath.terminal =
            kernel::AlgorithmReadTerminal::ComponentField;
        output.binding.entityPath.component =
            kernel::StableComponentTypeId(component);
        output.binding.componentVersion = version;
        // The single relation hop a binding could always express. Still
        // accepted, and still the right thing for "the owner's colour" --
        // a Scope is what you reach for when one hop is not enough.
        const SyntaxNode* relation = FindUnique(
            node, "relation", cursor, false);
        if (relation != nullptr)
        {
            std::string type;
            std::string direction = "outgoing";
            if (!ReadStringProperty(node, "relation", cursor, type)
                || (FindUnique(node, "relation_direction", cursor, false)
                        != nullptr
                    && !ReadStringProperty(
                        node, "relation_direction", cursor, direction)))
            {
                return false;
            }
            if (direction != "outgoing" && direction != "incoming")
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.presentation_query_direction_unknown",
                    "relation_direction must be outgoing or incoming",
                    node.span
                );
                return false;
            }
            output.binding.entityPath.traverseRelation = true;
            output.binding.entityPath.relationType =
                kernel::StableRelationTypeId(type);
            output.binding.entityPath.direction = direction == "outgoing"
                ? kernel::AlgorithmRelationDirection::Outgoing
                : kernel::AlgorithmRelationDirection::Incoming;
        }
        break;
    }
    case kernel::QueryTerminalKind::MechanismField:
    {
        std::string mechanism;
        std::string definition;
        if (!ReadStringProperty(node, "mechanism", cursor, mechanism)
            || !ReadStringProperty(
                node, "field", cursor, output.binding.field))
        {
            return false;
        }
        output.binding.mechanismType =
            kernel::StableMechanismTypeId(mechanism);
        if (FindUnique(node, "definition", cursor, false) != nullptr)
        {
            if (!ReadStringProperty(node, "definition", cursor, definition))
                return false;
            output.binding.mechanismDefinition =
                kernel::StableMechanismDefinitionId(
                    output.binding.mechanismType, definition);
        }
        if (FindUnique(node, "mechanism_version", cursor, false) != nullptr
            && !ReadUInt32Property(
                node,
                "mechanism_version",
                cursor,
                output.binding.mechanismVersion))
        {
            return false;
        }
        if (!output.binding.mechanismDefinition
            && output.binding.mechanismVersion == 0)
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.presentation_query_mechanism_layout_missing",
                "Mechanism Query terminal needs definition or mechanism_version",
                node.span);
            return false;
        }
        break;
    }
    case kernel::QueryTerminalKind::StaticDefinitionField:
    {
        std::string type;
        std::string definition;
        if (!ReadStringProperty(node, "definition_type", cursor, type)
            || !ReadStringProperty(
                node, "field", cursor, output.binding.field))
        {
            return false;
        }
        output.binding.staticDefinitionType =
            kernel::StableStaticDefinitionTypeId(type);
        if (FindUnique(node, "definition", cursor, false) != nullptr)
        {
            if (!ReadStringProperty(node, "definition", cursor, definition))
                return false;
            output.binding.staticDefinition = kernel::StableStaticDefinitionId(
                output.binding.staticDefinitionType, definition);
        }
        if (!output.binding.staticDefinition
            && output.binding.scopes.empty())
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.presentation_query_definition_missing",
                "Unscoped Static Definition Query needs definition",
                node.span);
            return false;
        }
        break;
    }
    case kernel::QueryTerminalKind::GraphDistance:
    case kernel::QueryTerminalKind::ScopeValue:
        if (output.binding.scopes.empty()
            && (output.binding.subject == kernel::QuerySubjectKind::World
                || output.binding.terminal == kernel::QueryTerminalKind::GraphDistance))
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.presentation_query_scope_value_unscoped",
                "This Query result requires scope or scopes",
                node.span);
            return false;
        }
        break;
    case kernel::QueryTerminalKind::Expression:
    case kernel::QueryTerminalKind::Automatic:
        return false;
    }
    // Kept verbatim for the fingerprint. See PresentationAssetQuery::source.
    return ReadPresentationContent(node, cursor, 0, output.source);
}

bool ParsePresentationAsset(
    ParserCursor& cursor,
    parser::ParseArtifact& artifact
)
{
    ParsedRoot root;
    if (!ParseRoot(cursor, root))
    {
        return false;
    }
    if (root.keyword.text != "presentation_asset")
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.presentation_asset_root_expected",
            "presentation asset source must begin with presentation_asset",
            root.keyword.span
        );
        return false;
    }
    if (!RejectUnknown(
            root.body,
            {
                "name", "kind", "asset", "asset_digest", "properties",
                "requires", "queries", "content"
            },
            cursor,
            "presentation asset"))
    {
        return false;
    }

    PresentationAssetDocument document;
    document.declarationSpan = root.body.span;
    if (!ReadStringProperty(
            root.body,
            "name",
            cursor,
            document.value.canonicalName)
        || !ReadStringProperty(root.body, "kind", cursor, document.value.kind))
    {
        return false;
    }
    // A payload is optional. A binding can be a pure declaration -- it says
    // which fields a panel reads and nothing else -- and requiring an empty
    // file to go with it would be ceremony.
    const bool hasPayload =
        FindUnique(root.body, "asset", cursor, false) != nullptr;
    if (hasPayload)
    {
        if (!ReadStringProperty(
                root.body,
                "asset",
                cursor,
                document.value.assetPath)
            || !ReadStringProperty(
                root.body,
                "asset_digest",
                cursor,
                document.value.assetDigest))
        {
            return false;
        }
        // A payload path that climbs out of its Package would let a skin
        // claim bytes from anywhere on the machine. Assets resolve against the
        // directory of the source that declared them and may not leave it.
        //
        // The checks are written against WINDOWS' rules as well as POSIX',
        // because this parser runs on both and the platform that accepts a
        // path is not the platform that authored it. A backslash is a
        // separator here; `C:` is a drive; `\\host\share` is a UNC root; and a
        // segment of `..` climbs out whichever slash it is written with. A
        // check that only knew about '/' would pass `..\..\secrets` on the
        // system where it actually resolves.
        //
        // Segments are examined rather than the whole string, so a legitimate
        // name that merely CONTAINS two dots -- `world..v2.bin` -- is not
        // refused for looking like a climb.
        const std::string& assetPath = document.value.assetPath;
        bool pathValid = !assetPath.empty()
            && assetPath.front() != '/'
            && assetPath.front() != '\\'
            && assetPath.find(':') == std::string::npos;
        if (pathValid)
        {
            std::size_t begin = 0;
            while (begin <= assetPath.size())
            {
                std::size_t end = begin;
                while (end < assetPath.size()
                    && assetPath[end] != '/'
                    && assetPath[end] != '\\')
                {
                    ++end;
                }
                const std::string segment =
                    assetPath.substr(begin, end - begin);
                // An empty segment is a doubled separator or a trailing one;
                // `.` is a no-op that only exists to pad a path out.
                if (segment.empty() || segment == "." || segment == "..")
                {
                    pathValid = false;
                    break;
                }
                if (end >= assetPath.size())
                {
                    break;
                }
                begin = end + 1;
            }
        }
        if (!pathValid)
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.presentation_asset_path_invalid",
                "asset must be a relative path inside its own Package, with "
                "no drive, no leading separator and no '.' or '..' segment",
                root.body.span
            );
            return false;
        }

        // Sixty-four characters is not a digest; sixty-four HEX characters is.
        //
        // Length alone accepted anything of the right size, so a declaration
        // could carry a sentence and fail only later, at the comparison,
        // where the message is about bytes not matching rather than about the
        // declaration being malformed. Lower case only, because that is the
        // one form ComputeContentDigest emits: accepting upper case would
        // mean two spellings of one digest and a comparison that has to
        // normalise.
        bool digestValid = document.value.assetDigest.size() == 64;
        for (const char character : document.value.assetDigest)
        {
            if (!((character >= '0' && character <= '9')
                || (character >= 'a' && character <= 'f')))
            {
                digestValid = false;
                break;
            }
        }
        if (!digestValid)
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.presentation_asset_digest_invalid",
                "asset_digest must be 64 lower-case hexadecimal characters",
                root.body.span
            );
            return false;
        }
    }
    else if (FindUnique(root.body, "asset_digest", cursor, false) != nullptr)
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.presentation_asset_digest_invalid",
            "asset_digest was given without an asset to digest",
            root.body.span
        );
        return false;
    }

    // What this asset claims about the Ruleset.
    //
    // Typed, unlike `kind` and `properties`, because these are the parts the
    // Kernel can check: a panel that reads a field which does not exist is a
    // load-time error, and finding it here is the difference between a refused
    // Package and a widget that silently shows nothing.
    const SyntaxNode* requires = FindUnique(
        root.body,
        "requires",
        cursor,
        false
    );
    if (requires != nullptr)
    {
        if (!requires->block
            || !requires->items.empty()
            || !RejectUnknown(
                *requires,
                {"mechanism_field", "component_field", "capability"},
                cursor,
                "presentation asset requirement"))
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.presentation_asset_requires_invalid",
                "requires must be a block of typed references",
                requires->span
            );
            return false;
        }
        for (std::size_t index = 0; index < requires->keys.size(); ++index)
        {
            const std::string_view key = requires->keys[index].text;
            const SyntaxNode& node = requires->values[index];
            presentation_contract::PresentationAssetRequirement requirement;
            bool parsed = false;
            if (key == "mechanism_field")
            {
                requirement.kind = presentation_contract::PresentationAssetRequirement::
                    Kind::MechanismField;
                parsed = node.block
                    && RejectUnknown(
                        node,
                        {"mechanism", "definition", "field"},
                        cursor,
                        "mechanism field requirement")
                    && ReadStringProperty(
                        node,
                        "mechanism",
                        cursor,
                        requirement.primaryName)
                    && ReadStringProperty(
                        node,
                        "definition",
                        cursor,
                        requirement.secondaryName)
                    && ReadStringProperty(
                        node,
                        "field",
                        cursor,
                        requirement.fieldName);
            }
            else if (key == "component_field")
            {
                requirement.kind = presentation_contract::PresentationAssetRequirement::
                    Kind::ComponentField;
                parsed = node.block
                    && RejectUnknown(
                        node,
                        {"component", "version", "field"},
                        cursor,
                        "component field requirement")
                    && ReadStringProperty(
                        node,
                        "component",
                        cursor,
                        requirement.primaryName)
                    && ReadUInt32Property(
                        node,
                        "version",
                        cursor,
                        requirement.version)
                    && ReadStringProperty(
                        node,
                        "field",
                        cursor,
                        requirement.fieldName);
            }
            else if (key == "capability")
            {
                requirement.kind = presentation_contract::PresentationAssetRequirement::
                    Kind::Capability;
                parsed = node.block
                    && RejectUnknown(
                        node,
                        {"name", "version"},
                        cursor,
                        "capability requirement")
                    && ReadStringProperty(
                        node,
                        "name",
                        cursor,
                        requirement.primaryName)
                    && ReadUInt32Property(
                        node,
                        "version",
                        cursor,
                        requirement.version);
            }
            if (!parsed)
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.presentation_asset_requires_invalid",
                    "malformed " + std::string(key) + " requirement",
                    node.span
                );
                return false;
            }
            document.value.requirements.push_back(std::move(requirement));
        }
    }

    const SyntaxNode* queries = FindUnique(
        root.body,
        "queries",
        cursor,
        false
    );
    if (queries != nullptr)
    {
        if (!queries->block
            || !queries->items.empty()
            || !RejectUnknown(
                *queries,
                {"query"},
                cursor,
                "presentation asset queries"))
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.presentation_asset_queries_invalid",
                "queries must be a block of query entries",
                queries->span
            );
            return false;
        }
        for (std::size_t index = 0; index < queries->keys.size(); ++index)
        {
            presentation_contract::PresentationAssetQuery query;
            if (!ParsePresentationAssetQuery(
                    queries->values[index],
                    cursor,
                    query))
            {
                return false;
            }
            // Names are how a layout addresses a Query, so a duplicate is not
            // a harmless override -- it is two controls silently reading the
            // same thing while their author believes otherwise.
            for (const presentation_contract::PresentationAssetQuery& seen
                : document.value.queries)
            {
                if (seen.name == query.name)
                {
                    cursor.Diagnostics().Error(
                        "dillen.authoring.presentation_asset_queries_invalid",
                        "query '" + query.name + "' is declared more than once",
                        queries->values[index].span
                    );
                    return false;
                }
            }
            document.value.queries.push_back(std::move(query));
        }
    }

    const SyntaxNode* properties = FindUnique(
        root.body,
        "properties",
        cursor,
        false
    );
    if (properties != nullptr)
    {
        if (!properties->block || !properties->items.empty())
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.presentation_asset_properties_invalid",
                "properties must be a block of key = value pairs",
                properties->span
            );
            return false;
        }
        for (std::size_t index = 0; index < properties->keys.size(); ++index)
        {
            const SyntaxNode& value = properties->values[index];
            if (value.block)
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.presentation_asset_properties_invalid",
                    "property values are scalars, not blocks",
                    value.span
                );
                return false;
            }
            // Kept as text. The Kernel does not know what any of these mean,
            // and typing them here would be guessing on behalf of a kind that
            // has not been written yet.
            if (!document.value.properties.emplace(
                    std::string(properties->keys[index].text),
                    std::string(value.scalar.text)).second)
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.presentation_asset_properties_invalid",
                    "property '"
                        + std::string(properties->keys[index].text)
                        + "' is set more than once",
                    value.span
                );
                return false;
            }
        }
    }

    const SyntaxNode* content = FindUnique(root.body, "content", cursor, false);
    if (content != nullptr)
    {
        if (!content->block)
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.presentation_asset_content_invalid",
                "content must be a block",
                content->span
            );
            return false;
        }
        if (!ReadPresentationContent(
                *content,
                cursor,
                0,
                document.value.content))
        {
            return false;
        }
    }

    artifact.type = kPresentationAssetDocumentType;
    artifact.value = std::move(document);
    return true;
}

bool ParseEntityTable(
    ParserCursor& cursor,
    parser::ParseArtifact& artifact
)
{
    ParsedRoot root;
    if (!ParseRoot(cursor, root))
    {
        return false;
    }
    if (root.keyword.text != "entity_table")
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.entity_table_root_expected",
            "entity table source must begin with entity_table",
            root.keyword.span
        );
        return false;
    }
    if (!FindAll(root.body, "source_static_type").empty())
    {
        if (!root.body.items.empty() || !RejectUnknown(root.body,
                {"entity_type", "name_prefix", "source_static_type", "source_static_package",
                  "source_schema_version", "identity_field", "match_field", "match_value", "component", "identity_encoding"}, cursor, "static Entity table")) return false;
        EntityTableDocument document;
        document.declarationSpan = root.body.span;
        document.staticSource.emplace();
        auto& binding = *document.staticSource;
        binding.sourceSpan = root.body.span;
        if (!ReadStringProperty(root.body, "entity_type", cursor, binding.entityTypeName)
            || !ReadStringProperty(root.body, "name_prefix", cursor, binding.namePrefix)
            || !ReadStringProperty(root.body, "source_static_type", cursor, binding.staticTypeName)
            || !ReadStringProperty(root.body, "source_static_package", cursor, binding.staticPackageName)
            || !ReadUInt32Property(root.body, "source_schema_version", cursor, binding.staticSchemaVersion)
            || !ReadStringProperty(root.body, "identity_field", cursor, binding.identityField)) return false;
        if (FindUnique(root.body, "identity_encoding", cursor, false)
            && !ReadStringProperty(root.body, "identity_encoding", cursor, binding.identityEncoding)) return false;
        if (!FindAll(root.body, "match_field").empty() || !FindAll(root.body, "match_value").empty())
            if (!ReadStringProperty(root.body, "match_field", cursor, binding.matchField)
                || !ReadStringProperty(root.body, "match_value", cursor, binding.matchValue)) return false;
        for (const auto index : FindAll(root.body, "component"))
        {
            const auto& node = root.body.values[index];
            if (!node.block || !node.items.empty()
                || !RejectUnknown(node, {"type", "schema_version", "field"}, cursor, "static Entity Component")) return false;
            StaticEntityComponentBinding component;
            component.sourceSpan = node.span;
            if (!ReadStringProperty(node, "type", cursor, component.typeName)
                || !ReadUInt32Property(node, "schema_version", cursor, component.schemaVersion)) return false;
            for (const auto fieldIndex : FindAll(node, "field"))
            {
                const auto& fieldNode = node.values[fieldIndex];
                if (!fieldNode.block || !fieldNode.items.empty()
                    || !RejectUnknown(fieldNode, {"target", "source_field", "source_definition", "packed_bits", "missing"}, cursor, "static Entity field")) return false;
                StaticEntityFieldBinding field;
                field.sourceSpan = fieldNode.span;
                if (!ReadStringProperty(fieldNode, "target", cursor, field.target)
                    || !ReadStringProperty(fieldNode, "source_field", cursor, field.sourceField, false)
                    || !ReadBoolProperty(fieldNode, "source_definition", cursor, field.sourceDefinition, false)) return false;
                if (field.sourceDefinition == !field.sourceField.empty())
                {
                    cursor.Diagnostics().Error("dillen.authoring.static_entity_invalid", "static Entity field requires exactly one source_field or source_definition=yes", fieldNode.span);
                    return false;
                }
                if (!FindAll(fieldNode, "packed_bits").empty()
                    && (!ReadUInt32Property(fieldNode, "packed_bits", cursor, field.packedBits) || field.packedBits == 0))
                    return false;
                if (!FindAll(fieldNode, "missing").empty())
                {
                    std::string missing;
                    if (!ReadStringProperty(fieldNode, "missing", cursor, missing)
                        || (missing != "error" && missing != "omit")) return false;
                    field.omitMissing = missing == "omit";
                }
                if (field.sourceDefinition && (field.packedBits || field.omitMissing))
                {
                    cursor.Diagnostics().Error("dillen.authoring.static_entity_invalid", "source Definition references cannot be packed or omitted", fieldNode.span);
                    return false;
                }
                component.fields.push_back(std::move(field));
            }
            binding.components.push_back(std::move(component));
        }
        if (binding.components.empty())
        {
            cursor.Diagnostics().Error("dillen.authoring.static_entity_invalid", "static Entity table requires a Component", root.body.span);
            return false;
        }
        artifact.type = kEntityTableDocumentType;
        artifact.value = std::move(document);
        return true;
    }
    if (!RejectUnknown(
            root.body,
            {"entity_type", "name_prefix", "component", "rows"},
            cursor,
            "entity table"))
    {
        return false;
    }

    std::string entityTypeName;
    std::string namePrefix;
    if (!ReadStringProperty(root.body, "entity_type", cursor, entityTypeName)
        || !ReadStringProperty(root.body, "name_prefix", cursor, namePrefix))
    {
        return false;
    }
    const kernel::EntityTypeId entityType =
        kernel::StableEntityTypeId(entityTypeName);

    // Every row shares one component layout, declared once. `columns` names the
    // fields in the order the row values appear.
    struct ColumnBlock
    {
        kernel::ComponentTypeId type;
        std::uint32_t schemaVersion = 1;
        std::vector<std::string> columns;
    };
    std::vector<ColumnBlock> components;
    std::size_t stride = 1;
    for (const std::size_t entry : FindAll(root.body, "component"))
    {
        const SyntaxNode& node = root.body.values[entry];
        if (!node.block
            || !RejectUnknown(
                node,
                {"type", "schema_version", "columns"},
                cursor,
                "entity table component"))
        {
            return false;
        }
        ColumnBlock block;
        std::string typeName;
        if (!ReadStringProperty(node, "type", cursor, typeName)
            || !ReadUInt32Property(
                node,
                "schema_version",
                cursor,
                block.schemaVersion))
        {
            return false;
        }
        block.type = kernel::StableComponentTypeId(typeName);
        const SyntaxNode* columns = FindUnique(node, "columns", cursor, true);
        if (columns == nullptr || !columns->block
            || !columns->keys.empty())
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.table_columns_invalid",
                "entity table component columns must be a scalar list",
                node.span
            );
            return false;
        }
        for (const Token& column : columns->items)
        {
            block.columns.emplace_back(column.text);
        }
        stride += block.columns.size();
        components.push_back(std::move(block));
    }
    if (components.empty())
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.table_columns_invalid",
            "entity table declares no component",
            root.body.span
        );
        return false;
    }

    std::vector<const SyntaxNode*> rows;
    if (!ReadTableRows(root.body, cursor, "entity table", stride, rows))
    {
        return false;
    }

    EntityTableDocument document;
    document.declarationSpan = root.body.span;
    document.value.reserve(rows.size());
    for (const SyntaxNode* row : rows)
    {
        kernel::EntityDefinition entity;
        // The first value is the row's own suffix; the definition name is the
        // shared prefix plus it. Names stay content-authored rather than
        // generated from an index, so a row keeps its identity if the table is
        // ever reordered.
        entity.canonicalName = namePrefix + std::string(row->items[0].text);
        entity.type = entityType;
        entity.id = kernel::StableEntityDefinitionId(
            entityType,
            entity.canonicalName
        );
        std::size_t cursorColumn = 1;
        for (const ColumnBlock& block : components)
        {
            kernel::EntityComponentDefinition component;
            component.type = block.type;
            component.schemaVersion = block.schemaVersion;
            for (const std::string& column : block.columns)
            {
                kernel::MechanismValue value;
                if (!InferScalarValue(
                        row->items[cursorColumn],
                        value,
                        cursor))
                {
                    return false;
                }
                component.fields[column] = std::move(value);
                ++cursorColumn;
            }
            entity.components.push_back(std::move(component));
        }
        document.value.push_back(std::move(entity));
    }
    artifact.type = kEntityTableDocumentType;
    artifact.value = std::move(document);
    return true;
}

bool ParseRelationTable(
    ParserCursor& cursor,
    parser::ParseArtifact& artifact
)
{
    ParsedRoot root;
    if (!ParseRoot(cursor, root))
    {
        return false;
    }
    if (root.keyword.text != "relation_table")
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.relation_table_root_expected",
            "relation table source must begin with relation_table",
            root.keyword.span
        );
        return false;
    }
    if (!RejectUnknown(
            root.body,
            {
                "relation", "schema_version", "name_prefix",
                "source_entity_type", "target_entity_type",
                "source_prefix", "target_prefix", "rows",
                "source_static_type", "source_static_package", "source_schema_version", "identity_field", "members_field", "source_identity_encoding",
                "repeated_sources", "match_field", "match_value"
            },
            cursor,
            "relation table"))
    {
        return false;
    }

    std::string relationName;
    std::string namePrefix;
    std::string sourceTypeName;
    std::string targetTypeName;
    std::string sourcePrefix;
    std::string targetPrefix;
    std::uint32_t schemaVersion = 1;
    if (!ReadStringProperty(root.body, "relation", cursor, relationName)
        || !ReadUInt32Property(
            root.body,
            "schema_version",
            cursor,
            schemaVersion)
        || !ReadStringProperty(root.body, "name_prefix", cursor, namePrefix)
        || !ReadStringProperty(
            root.body,
            "source_entity_type",
            cursor,
            sourceTypeName)
        || !ReadStringProperty(
            root.body,
            "target_entity_type",
            cursor,
            targetTypeName)
        || !ReadStringProperty(
            root.body,
            "source_prefix",
            cursor,
            sourcePrefix)
        || !ReadStringProperty(
            root.body,
            "target_prefix",
            cursor,
            targetPrefix))
    {
        return false;
    }

    if (FindUnique(root.body, "source_static_type", cursor, false))
    {
        RelationTableDocument document;
        document.declarationSpan = root.body.span;
        document.staticSource.emplace();
        auto& binding = *document.staticSource;
        binding.sourceSpan = root.body.span;
        binding.relationName = relationName;
        binding.schemaVersion = schemaVersion;
        binding.namePrefix = namePrefix;
        binding.sourceTypeName = sourceTypeName;
        binding.targetTypeName = targetTypeName;
        binding.sourcePrefix = sourcePrefix;
        binding.targetPrefix = targetPrefix;
        if (FindUnique(root.body, "source_identity_encoding", cursor, false)
            && !ReadStringProperty(root.body, "source_identity_encoding", cursor, binding.sourceIdentityEncoding)) return false;
        if (FindUnique(root.body, "repeated_sources", cursor, false)
            && !ReadStringProperty(root.body, "repeated_sources", cursor, binding.repeatedSources)) return false;
        if (FindUnique(root.body, "match_field", cursor, false) || FindUnique(root.body, "match_value", cursor, false))
            if (!ReadStringProperty(root.body, "match_field", cursor, binding.matchField)
                || !ReadStringProperty(root.body, "match_value", cursor, binding.matchValue)) return false;
        if (FindUnique(root.body, "rows", cursor, false)
            || !ReadStringProperty(root.body, "source_static_type", cursor, binding.staticTypeName)
            || !ReadStringProperty(root.body, "source_static_package", cursor, binding.staticPackageName)
            || !ReadUInt32Property(root.body, "source_schema_version", cursor, binding.staticSchemaVersion)
            || !ReadStringProperty(root.body, "identity_field", cursor, binding.identityField)
            || !ReadStringProperty(root.body, "members_field", cursor, binding.membersField))
        {
            cursor.Diagnostics().Error("dillen.authoring.static_relation_invalid",
                "static Relation table requires explicit source fields and cannot also contain rows", root.body.span);
            return false;
        }
        artifact.type = kRelationTableDocumentType;
        artifact.value = std::move(document);
        return true;
    }
    for (const auto* property : {"source_static_package", "source_schema_version", "identity_field", "members_field", "source_identity_encoding",
            "repeated_sources", "match_field", "match_value"})
        if (FindUnique(root.body, property, cursor, false))
        {
            cursor.Diagnostics().Error("dillen.authoring.static_relation_invalid",
                "static Relation properties require source_static_type", root.body.span);
            return false;
        }

    // Each row is `{ name_suffix  source_suffix  target_suffix }`.
    std::vector<const SyntaxNode*> rows;
    if (!ReadTableRows(root.body, cursor, "relation table", 3, rows))
    {
        return false;
    }

    const kernel::RelationTypeId relationType =
        kernel::StableRelationTypeId(relationName);
    const kernel::EntityTypeId sourceType =
        kernel::StableEntityTypeId(sourceTypeName);
    const kernel::EntityTypeId targetType =
        kernel::StableEntityTypeId(targetTypeName);

    RelationTableDocument document;
    document.declarationSpan = root.body.span;
    document.value.reserve(rows.size());
    for (const SyntaxNode* row : rows)
    {
        kernel::RelationDefinition relation;
        relation.canonicalName =
            namePrefix + std::string(row->items[0].text);
        relation.type = relationType;
        relation.schemaVersion = schemaVersion;
        relation.source = kernel::StableEntityDefinitionId(
            sourceType,
            sourcePrefix + std::string(row->items[1].text)
        );
        relation.target = kernel::StableEntityDefinitionId(
            targetType,
            targetPrefix + std::string(row->items[2].text)
        );
        relation.id = kernel::StableRelationDefinitionId(
            relationType,
            relation.canonicalName
        );
        document.value.push_back(std::move(relation));
    }
    artifact.type = kRelationTableDocumentType;
    artifact.value = std::move(document);
    return true;
}

bool ParseRelationDefinition(
    ParserCursor& cursor,
    parser::ParseArtifact& artifact
)
{
    ParsedRoot root;
    if (!ParseRoot(cursor, root)
        || root.keyword.text != "relation_definition"
        || !RejectUnknown(
            root.body,
            {
                "name", "relation", "schema_version",
                "source_entity_type", "source_definition",
                "target_entity_type", "target_definition"
            },
            cursor,
            "relation definition"))
    {
        return false;
    }
    RelationDefinitionDocument document;
    document.declarationSpan = root.body.span;
    std::string relation;
    std::string sourceType;
    std::string sourceDefinition;
    std::string targetType;
    std::string targetDefinition;
    if (!ReadStringProperty(
            root.body,
            "name",
            cursor,
            document.value.canonicalName)
        || !ReadStringProperty(root.body, "relation", cursor, relation)
        || !ReadUInt32Property(
            root.body,
            "schema_version",
            cursor,
            document.value.schemaVersion)
        || !ReadStringProperty(
            root.body,
            "source_entity_type",
            cursor,
            sourceType)
        || !ReadStringProperty(
            root.body,
            "source_definition",
            cursor,
            sourceDefinition)
        || !ReadStringProperty(
            root.body,
            "target_entity_type",
            cursor,
            targetType)
        || !ReadStringProperty(
            root.body,
            "target_definition",
            cursor,
            targetDefinition))
    {
        return false;
    }
    document.value.type = kernel::StableRelationTypeId(relation);
    document.value.id = kernel::StableRelationDefinitionId(
        document.value.type,
        document.value.canonicalName
    );
    document.value.source = kernel::StableEntityDefinitionId(
        kernel::StableEntityTypeId(sourceType),
        sourceDefinition
    );
    document.value.target = kernel::StableEntityDefinitionId(
        kernel::StableEntityTypeId(targetType),
        targetDefinition
    );
    artifact.value = std::move(document);
    return true;
}

bool ParsePackageManifest(
    ParserCursor& cursor,
    parser::ParseArtifact& artifact
)
{
    ParsedRoot root;
    if (!ParseRoot(cursor, root)
        || root.keyword.text != "package_manifest"
        || !RejectUnknown(
            root.body,
            {
                "name", "version_major", "version_minor",
                "version_patch", "content_digest", "load_priority",
                "role", "dependencies", "provides"
            },
            cursor,
            "package manifest"))
    {
        return false;
    }
    PackageManifestDocument document;
    document.declarationSpan = root.body.span;
    if (!ReadStringProperty(
            root.body,
            "name",
            cursor,
            document.value.canonicalName)
        || !ReadUInt32Property(
            root.body,
            "version_major",
            cursor,
            document.value.version.major)
        || !ReadUInt32Property(
            root.body,
            "version_minor",
            cursor,
            document.value.version.minor)
        || !ReadUInt32Property(
            root.body,
            "version_patch",
            cursor,
            document.value.version.patch)
        || !ReadStringProperty(
            root.body,
            "content_digest",
            cursor,
            document.value.contentDigest))
    {
        return false;
    }
    document.value.id = kernel::StablePackageId(
        document.value.canonicalName
    );
    if (const SyntaxNode* role = FindUnique(
            root.body,
            "role",
            cursor,
            false))
    {
        Token token;
        if (!RequireScalar(role, cursor, "role", token))
        {
            return false;
        }
        if (token.text == "contract")
        {
            document.role = PackageRole::Contract;
        }
        else if (token.text == "mechanism")
        {
            document.role = PackageRole::Mechanism;
        }
        else if (token.text == "content")
        {
            document.role = PackageRole::Content;
        }
        else if (token.text == "presentation")
        {
            document.role = PackageRole::Presentation;
        }
        else
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.package_role_invalid",
                "package role must be contract, mechanism, content or "
                "presentation",
                token.span
            );
            return false;
        }
    }
    if (FindUnique(root.body, "load_priority", cursor, false) != nullptr
        && !ReadInt32Property(
            root.body,
            "load_priority",
            cursor,
            document.value.loadPriority))
    {
        return false;
    }
    const SyntaxNode* dependencies = FindUnique(
        root.body,
        "dependencies",
        cursor,
        false
    );
    if (dependencies != nullptr)
    {
        if (!dependencies->block || !dependencies->items.empty())
        {
            return false;
        }
        for (std::size_t index
            : FindAll(*dependencies, "dependency"))
        {
            const SyntaxNode& node = dependencies->values[index];
            if (!node.block
                || !RejectUnknown(
                    node,
                    {
                        "name", "minimum_major", "minimum_minor",
                        "minimum_patch", "maximum_major",
                        "maximum_minor", "maximum_patch", "required"
                    },
                    cursor,
                    "package dependency"))
            {
                return false;
            }
            kernel::PackageDependency dependency;
            kernel::PackageVersion minimum;
            if (!ReadStringProperty(
                    node,
                    "name",
                    cursor,
                    dependency.canonicalName)
                || !ReadUInt32Property(
                    node,
                    "minimum_major",
                    cursor,
                    minimum.major)
                || !ReadUInt32Property(
                    node,
                    "minimum_minor",
                    cursor,
                    minimum.minor)
                || !ReadUInt32Property(
                    node,
                    "minimum_patch",
                    cursor,
                    minimum.patch))
            {
                return false;
            }
            dependency.package = kernel::StablePackageId(
                dependency.canonicalName
            );
            dependency.versions.minimumInclusive = minimum;
            if (FindUnique(node, "required", cursor, false) != nullptr
                && !ReadBoolProperty(
                    node,
                    "required",
                    cursor,
                    dependency.required))
            {
                return false;
            }
            if (FindUnique(
                    node,
                    "maximum_major",
                    cursor,
                    false) != nullptr)
            {
                kernel::PackageVersion maximum;
                if (!ReadUInt32Property(
                        node,
                        "maximum_major",
                        cursor,
                        maximum.major)
                    || !ReadUInt32Property(
                        node,
                        "maximum_minor",
                        cursor,
                        maximum.minor)
                    || !ReadUInt32Property(
                        node,
                        "maximum_patch",
                        cursor,
                        maximum.patch))
                {
                    return false;
                }
                dependency.versions.maximumExclusive = maximum;
            }
            document.value.dependencies.push_back(std::move(dependency));
        }
        if (FindAll(*dependencies, "dependency").size()
            != dependencies->keys.size())
        {
            return false;
        }
    }
    const SyntaxNode* provides = FindUnique(
        root.body,
        "provides",
        cursor,
        false
    );
    if (provides != nullptr)
    {
        if (!provides->block || !provides->items.empty())
        {
            return false;
        }
        for (std::size_t index : FindAll(*provides, "capability"))
        {
            const SyntaxNode& node = provides->values[index];
            if (!node.block
                || !RejectUnknown(
                    node,
                    {"name", "version"},
                    cursor,
                    "provided capability"))
            {
                return false;
            }
            kernel::CapabilityProvision provision;
            if (!ReadStringProperty(
                    node,
                    "name",
                    cursor,
                    provision.canonicalName)
                || !ReadUInt32Property(
                    node,
                    "version",
                    cursor,
                    provision.version))
            {
                return false;
            }
            provision.capability = kernel::StableCapabilityId(
                provision.canonicalName
            );
            document.value.providedCapabilities.push_back(
                std::move(provision)
            );
        }
        if (FindAll(*provides, "capability").size()
            != provides->keys.size())
        {
            return false;
        }
    }
    artifact.value = std::move(document);
    return true;
}

bool ParseCapabilityContract(
    ParserCursor& cursor,
    parser::ParseArtifact& artifact
)
{
    ParsedRoot root;
    if (!ParseRoot(cursor, root)
        || root.keyword.text != "capability_contract"
        || !RejectUnknown(
            root.body,
            {"name", "version", "deterministic", "operations"},
            cursor,
            "capability contract"))
    {
        return false;
    }
    CapabilityContractDocument document;
    document.declarationSpan = root.body.span;
    if (!ReadStringProperty(
            root.body,
            "name",
            cursor,
            document.value.canonicalName)
        || !ReadUInt32Property(
            root.body,
            "version",
            cursor,
            document.value.version))
    {
        return false;
    }
    document.value.id = kernel::StableCapabilityId(
        document.value.canonicalName
    );
    if (FindUnique(root.body, "deterministic", cursor, false) != nullptr
        && !ReadBoolProperty(
            root.body,
            "deterministic",
            cursor,
            document.value.deterministic))
    {
        return false;
    }
    const SyntaxNode* operations = FindUnique(
        root.body,
        "operations",
        cursor,
        false
    );
    if (operations != nullptr)
    {
        if (!operations->block || !operations->keys.empty())
        {
            return false;
        }
        for (const Token& item : operations->items)
        {
            document.value.operations.emplace_back(item.text);
        }
    }
    artifact.value = std::move(document);
    return true;
}

bool ParseSemanticScopeNode(
    const syntax::Node& node,
    kernel::AlgorithmSemanticScope& output,
    parser::DiagnosticBag& diagnostics
)
{
    ParserCursor cursor(syntax::Document{}, diagnostics);
    SyntaxNode bound;
    return BindNode(node, bound, cursor) && ParseSemanticScope(bound, output, cursor);
}

bool ParseSemanticPredicateNode(const syntax::Node& node, kernel::AlgorithmSemanticPredicate& output,
    parser::DiagnosticBag& diagnostics)
{
    ParserCursor cursor(syntax::Document{}, diagnostics);
    SyntaxNode bound;
    return BindNode(node, bound, cursor) && ParseSemanticPredicate(bound, output, cursor);
}

bool ParseSemanticEffectBlockNode(
    const syntax::Node& node,
    kernel::AlgorithmSemanticEffectBlock& output,
    parser::DiagnosticBag& diagnostics,
    const SemanticTemplateCalls* calls
)
{
    ParserCursor cursor(syntax::Document{}, diagnostics);
    SyntaxNode bound;
    return BindNode(node, bound, cursor) && ParseSemanticEffectBlock(bound, output, cursor, 0, calls);
}

bool ParseSemanticProgramNode(const syntax::Node& node, kernel::AlgorithmSemanticProgram& output,
    parser::DiagnosticBag& diagnostics, const SemanticTemplateCalls* calls)
{
    ParserCursor cursor(syntax::Document{}, diagnostics);
    SyntaxNode bound;
    return BindNode(node, bound, cursor) && ParseSemanticProgram(bound, output, cursor, calls);
}

bool ParseMechanismTemplate(
    ParserCursor& cursor,
    parser::ParseArtifact& artifact
)
{
    ParsedRoot root;
    if (!ParseRoot(cursor, root)
        || root.keyword.text != "mechanism_template")
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.mechanism_root_expected",
            "mechanism source must begin with mechanism_template",
            root.keyword.span
        );
        return false;
    }
    if (!RejectUnknown(
            root.body,
            {"name", "version", "fields", "roles"},
            cursor,
            "mechanism template"))
    {
        return false;
    }
    MechanismTemplateDocument document;
    document.declarationSpan = root.body.span;
    if (!ReadStringProperty(
            root.body,
            "name",
            cursor,
            document.value.canonicalName)
        || !ReadUInt32Property(
            root.body,
            "version",
            cursor,
            document.value.version))
    {
        return false;
    }
    document.value.type = kernel::StableMechanismTypeId(
        document.value.canonicalName
    );
    const SyntaxNode* fields = FindUnique(
        root.body,
        "fields",
        cursor,
        false
    );
    if (fields != nullptr)
    {
        if (!fields->block || !fields->items.empty())
        {
            return false;
        }
        for (std::size_t index : FindAll(*fields, "field"))
        {
            kernel::MechanismFieldSchema field;
            if (!ParseFieldSchema(fields->values[index], field, cursor))
            {
                return false;
            }
            document.value.fields.push_back(std::move(field));
        }
        if (FindAll(*fields, "field").size() != fields->keys.size())
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.field_entry_expected",
                "fields block only accepts 'field' entries",
                fields->span
            );
            return false;
        }
    }
    const SyntaxNode* roles = FindUnique(
        root.body,
        "roles",
        cursor,
        false
    );
    if (roles != nullptr)
    {
        if (!roles->block || !roles->items.empty())
        {
            return false;
        }
        for (std::size_t index : FindAll(*roles, "role"))
        {
            kernel::MechanismRoleSchema role;
            if (!ParseRoleSchema(roles->values[index], role, cursor))
            {
                return false;
            }
            document.value.roles.push_back(std::move(role));
        }
        if (FindAll(*roles, "role").size() != roles->keys.size())
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.role_entry_expected",
                "roles block only accepts 'role' entries",
                roles->span
            );
            return false;
        }
    }
    artifact.value = std::move(document);
    return true;
}

bool ParseAlgorithmDescriptor(
    ParserCursor& cursor,
    parser::ParseArtifact& artifact
)
{
    ParsedRoot root;
    if (!ParseRoot(cursor, root)
        || root.keyword.text != "algorithm_descriptor")
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.algorithm_root_expected",
            "algorithm source must begin with algorithm_descriptor",
            root.keyword.span
        );
        return false;
    }
    if (!RejectUnknown(
            root.body,
            {
                "name", "version", "backend", "entry_points",
                "deterministic", "execution_policy",
                "required_capabilities", "program", "semantic_program",
                "script"
            },
            cursor,
            "algorithm descriptor"))
    {
        return false;
    }
    AlgorithmDescriptorDocument document;
    document.declarationSpan = root.body.span;
    std::string backend;
    if (!ReadStringProperty(
            root.body,
            "name",
            cursor,
            document.value.canonicalName)
        || !ReadUInt32Property(
            root.body,
            "version",
            cursor,
            document.value.version)
        || !ReadStringProperty(
            root.body,
            "backend",
            cursor,
            backend))
    {
        return false;
    }
    document.value.id = kernel::StableAlgorithmId(
        document.value.canonicalName
    );
    Token backendToken;
    backendToken.text = backend;
    backendToken.span = root.body.span;
    const auto parsedBackend = ParseBackend(backendToken, cursor);
    if (!parsedBackend)
    {
        return false;
    }
    document.value.backend = *parsedBackend;
    if (FindUnique(
            root.body,
            "deterministic",
            cursor,
            false) != nullptr
        && !ReadBoolProperty(
            root.body,
            "deterministic",
            cursor,
            document.value.deterministic))
    {
        return false;
    }
    const SyntaxNode* executionPolicy = FindUnique(
        root.body,
        "execution_policy",
        cursor,
        false
    );
    if (executionPolicy != nullptr
        && !ParseAlgorithmExecutionPolicy(
            *executionPolicy,
            document.value.executionPolicy,
            cursor))
    {
        return false;
    }
    const SyntaxNode* entries = FindUnique(
        root.body,
        "entry_points",
        cursor,
        true
    );
    if (entries == nullptr || !entries->block || !entries->keys.empty())
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.entry_point_list_required",
            "entry_points must be a list block",
            entries == nullptr ? root.body.span : entries->span
        );
        return false;
    }
    for (const Token& item : entries->items)
    {
        const auto entry = ParseEntryPoint(item, cursor);
        if (!entry)
        {
            return false;
        }
        document.value.entryPoints = document.value.entryPoints | *entry;
    }
    const SyntaxNode* capabilities = FindUnique(
        root.body,
        "required_capabilities",
        cursor,
        false
    );
    if (capabilities != nullptr
        && !ParseCapabilityRequirements(
            *capabilities,
            document.value.requiredCapabilities,
            cursor))
    {
        return false;
    }
    const bool declarative = document.value.backend
        == kernel::AlgorithmBackend::Declarative;
    const bool controlledScript = document.value.backend
        == kernel::AlgorithmBackend::Script;
    const SyntaxNode* program = FindUnique(
        root.body,
        "program",
        cursor,
        false
    );
    const SyntaxNode* semanticProgram = FindUnique(
        root.body,
        "semantic_program",
        cursor,
        false
    );
    const bool hasLegacyProgram = program != nullptr;
    const bool hasSemanticProgram = semanticProgram != nullptr;
    if ((declarative && hasLegacyProgram == hasSemanticProgram)
        || (!declarative && (hasLegacyProgram || hasSemanticProgram)))
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.algorithm_program_form_invalid",
            "a declarative algorithm requires exactly one of program or "
            "semantic_program",
            root.body.span
        );
        return false;
    }
    if (program != nullptr
        && (!declarative
            || !ParseAlgorithmProgram(
                *program,
                document.value.program,
                cursor)))
    {
        if (!declarative && !cursor.Diagnostics().HasErrors())
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.algorithm_program_backend_invalid",
                "only declarative algorithms may define a program",
                program->span
            );
        }
        return false;
    }
    if (semanticProgram != nullptr)
    {
        if (!declarative)
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.semantic_program_backend_invalid",
                "only declarative algorithms may define a semantic_program",
                semanticProgram->span
            );
            return false;
        }
        const syntax::Node* semanticSyntax = nullptr;
        for (const auto& entry : cursor.SyntaxDocument().root.entries.front().value->entries)
            if (entry.key && entry.key->text == "semantic_program") semanticSyntax = entry.value.get();
        bool containsCall = false;
        if (!semanticSyntax || !ContainsNativeEffectCalls(*semanticSyntax, containsCall, cursor.Diagnostics()))
        {
            return false;
        }
        if (containsCall)
        {
            auto deferred = std::make_shared<DeferredAlgorithmSemanticProgram>();
            deferred->node = CopyAlgorithmSyntax(*semanticSyntax, deferred->text);
            document.deferredSemanticProgram = std::move(deferred);
        }
        else
        {
            document.value.semanticProgram = std::make_shared<kernel::AlgorithmSemanticProgram>();
            if (!ParseSemanticProgram(*semanticProgram, *document.value.semanticProgram, cursor)) return false;
            document.value.semanticProgram->entryPoints = document.value.entryPoints;
        }
    }
    const SyntaxNode* script = FindUnique(
        root.body,
        "script",
        cursor,
        controlledScript
    );
    if (script != nullptr
        && (!controlledScript
            || !ParseControlledScriptProgram(
                *script,
                document.value.script,
                cursor)))
    {
        if (!controlledScript && !cursor.Diagnostics().HasErrors())
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.controlled_script_backend_invalid",
                "only script algorithms may define a script program",
                script->span
            );
        }
        return false;
    }
    if (declarative && program != nullptr
        && !kernel::IsValidAlgorithmProgram(
            document.value.program,
            document.value.entryPoints))
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.algorithm_program_entry_mismatch",
            "declarative program stages must exactly match entry_points",
            program == nullptr ? root.body.span : program->span
        );
        return false;
    }
    if (document.value.semanticProgram)
    {
        std::uint32_t declared = 0;
        for (const auto& stage : document.value.semanticProgram->stages)
        {
            declared |= static_cast<std::uint32_t>(stage.first);
        }
        if (declared != static_cast<std::uint32_t>(
                document.value.entryPoints))
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.algorithm_program_entry_mismatch",
                "semantic_program stages must exactly match entry_points",
                semanticProgram->span
            );
            return false;
        }
    }
    if (controlledScript
        && !kernel::IsValidControlledScriptProgram(
            document.value.script,
            document.value.entryPoints))
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.controlled_script_entry_mismatch",
            "script stages must exactly match entry_points",
            script == nullptr ? root.body.span : script->span
        );
        return false;
    }
    artifact.value = std::move(document);
    return true;
}

bool ParseMechanismDefinition(
    ParserCursor& cursor,
    parser::ParseArtifact& artifact
)
{
    ParsedRoot root;
    if (!ParseRoot(cursor, root)
        || root.keyword.text != "mechanism_definition")
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.definition_root_expected",
            "definition source must begin with mechanism_definition",
            root.keyword.span
        );
        return false;
    }
    if (!RejectUnknown(
            root.body,
            {
                "name", "mechanism", "schema_version", "algorithm",
                "algorithm_version", "fields", "roles",
                "provides_capabilities"
            },
            cursor,
            "mechanism definition"))
    {
        return false;
    }
    MechanismDefinitionDocument document;
    document.declarationSpan = root.body.span;
    std::string mechanism;
    std::string algorithm;
    if (!ReadStringProperty(
            root.body,
            "name",
            cursor,
            document.value.canonicalName)
        || !ReadStringProperty(
            root.body,
            "mechanism",
            cursor,
            mechanism)
        || !ReadUInt32Property(
            root.body,
            "schema_version",
            cursor,
            document.value.schemaVersion))
    {
        return false;
    }
    document.value.type = kernel::StableMechanismTypeId(mechanism);
    document.value.id = kernel::StableMechanismDefinitionId(
        document.value.type,
        document.value.canonicalName
    );
    const SyntaxNode* algorithmNode = FindUnique(
        root.body,
        "algorithm",
        cursor,
        false
    );
    if (algorithmNode != nullptr)
    {
        Token token;
        if (!RequireScalar(
                algorithmNode,
                cursor,
                "algorithm",
                token)
            || !ReadUInt32Property(
                root.body,
                "algorithm_version",
                cursor,
                document.value.algorithmVersion))
        {
            return false;
        }
        document.value.algorithm = kernel::StableAlgorithmId(token.text);
    }
    else if (FindUnique(
        root.body,
        "algorithm_version",
        cursor,
        false) != nullptr)
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.algorithm_name_missing",
            "algorithm_version requires an algorithm name",
            root.body.span
        );
        return false;
    }
    const SyntaxNode* fields = FindUnique(
        root.body,
        "fields",
        cursor,
        false
    );
    if (fields != nullptr
        && !ParseScalarFieldMap(
            *fields,
            document.value.fields,
            cursor))
    {
        return false;
    }
    // Role bindings. The schema could declare role slots and the compiler
    // could lower them, but the Definition grammar had no way to fill one, so
    // every role slot was necessarily empty in anything authored externally.
    // That made the whole reference side of the data model unreachable from a
    // Package -- and, once read paths arrived, made `role = ...` unresolvable
    // by construction.
    //
    //   roles = {
    //       home = {
    //           entity = { entity_type = dillen.eco.place
    //                      definition  = dillen.eco.capital }
    //       }
    //   }
    //
    // Entity references only. The other reference kinds a role slot may
    // declare -- Mechanism Instance in particular -- name things that do not
    // exist when a Definition is written, so binding them is a run-time
    // concern and is deliberately not expressible here.
    const SyntaxNode* roles = FindUnique(root.body, "roles", cursor, false);
    if (roles != nullptr
        && !ParseRoleBindings(*roles, false, document.value.roles, cursor))
    {
        return false;
    }
    const SyntaxNode* provides = FindUnique(
        root.body,
        "provides_capabilities",
        cursor,
        false
    );
    if (provides != nullptr)
    {
        if (!provides->block)
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.provides_capabilities_invalid",
                "provides_capabilities must be a list of Capability names "
                "and/or 'requirement' blocks",
                provides->span
            );
            return false;
        }
        for (const Token& item : provides->items)
        {
            kernel::CapabilityProvisionDeclaration declaration;
            declaration.capabilityName = item.text;
            document.value.providedCapabilities.push_back(
                std::move(declaration)
            );
        }
        for (std::size_t index : FindAll(*provides, "requirement"))
        {
            const SyntaxNode& requirement = provides->values[index];
            if (!requirement.block
                || !RejectUnknown(
                    requirement,
                    {"name", "minimum_version", "maximum_version"},
                    cursor,
                    "provided capability requirement"))
            {
                return false;
            }
            kernel::CapabilityProvisionDeclaration declaration;
            if (!ReadStringProperty(
                    requirement, "name", cursor, declaration.capabilityName)
                || !ReadUInt32Property(
                    requirement,
                    "minimum_version",
                    cursor,
                    declaration.versions.minimumInclusive))
            {
                return false;
            }
            if (FindUnique(
                    requirement, "maximum_version", cursor, false) != nullptr)
            {
                std::uint32_t maximum = 0;
                if (!ReadUInt32Property(
                        requirement, "maximum_version", cursor, maximum))
                {
                    return false;
                }
                declaration.versions.maximumExclusive = maximum;
            }
            document.value.providedCapabilities.push_back(
                std::move(declaration)
            );
        }
        if (FindAll(*provides, "requirement").size() != provides->keys.size())
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.provides_capabilities_invalid",
                "provides_capabilities blocks only accept 'requirement' keys",
                provides->span
            );
            return false;
        }
    }
    artifact.value = std::move(document);
    return true;
}

bool ParseMechanismSpawn(
    ParserCursor& cursor,
    parser::ParseArtifact& artifact
)
{
    ParsedRoot root;
    if (!ParseRoot(cursor, root)
        || root.keyword.text != "mechanism_spawn")
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.spawn_root_expected",
            "spawn source must begin with mechanism_spawn",
            root.keyword.span
        );
        return false;
    }
    if (!RejectUnknown(
            root.body,
            {"name", "mechanism", "definition", "count", "fields", "roles"},
            cursor,
            "mechanism spawn"))
    {
        return false;
    }
    MechanismSpawnDocument document;
    document.declarationSpan = root.body.span;
    std::string mechanism;
    std::string definition;
    if (!ReadStringProperty(
            root.body,
            "name",
            cursor,
            document.value.canonicalName)
        || !ReadStringProperty(
            root.body,
            "mechanism",
            cursor,
            mechanism)
        || !ReadStringProperty(
            root.body,
            "definition",
            cursor,
            definition))
    {
        return false;
    }
    if (FindUnique(root.body, "count", cursor, false) != nullptr
        && !ReadUInt32Property(
            root.body,
            "count",
            cursor,
            document.value.count))
    {
        return false;
    }
    document.value.definition = kernel::StableMechanismDefinitionId(
        kernel::StableMechanismTypeId(mechanism),
        definition
    );
    document.value.id = kernel::StableMechanismSpawnDefinitionId(
        document.value.definition,
        document.value.canonicalName
    );
    const SyntaxNode* fields = FindUnique(
        root.body,
        "fields",
        cursor,
        false
    );
    if (fields != nullptr
        && !ParseScalarFieldMap(
            *fields,
            document.value.initialFields,
            cursor))
    {
        return false;
    }
    // Role bindings, the run-time half of what a Definition can only say
    // statically. A Spawn is where instances come into being with ids derived
    // from (definition, ordinal), so this is the first point in the authoring
    // grammar where naming a Mechanism Instance is meaningful -- and the
    // reason `reference_kind = mechanism_instance` role slots could never be
    // filled before: the schema could declare them, the registry could
    // validate them, the compiler could lower them and the read paths could
    // resolve them, but nothing could write one.
    const SyntaxNode* spawnRoles = FindUnique(
        root.body,
        "roles",
        cursor,
        false
    );
    if (spawnRoles != nullptr
        && !ParseRoleBindings(
            *spawnRoles,
            true,
            document.value.initialRoles,
            cursor))
    {
        return false;
    }
    artifact.value = std::move(document);
    return true;
}

bool ParseRuleset(
    ParserCursor& cursor,
    parser::ParseArtifact& artifact
)
{
    ParsedRoot root;
    if (!ParseRoot(cursor, root))
    {
        return false;
    }
    const bool isRoot = root.keyword.text == "root_ruleset";
    const bool isExtension = root.keyword.text == "extension_ruleset";
    if (!isRoot && !isExtension)
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.ruleset_root_expected",
            "ruleset source must begin with root_ruleset or extension_ruleset",
            root.keyword.span
        );
        return false;
    }
    if (!root.body.items.empty())
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.unexpected_bare_value",
            "bare values are not allowed in a Ruleset document",
            root.body.items.front().span
        );
        return false;
    }
    const auto commonKeys = {
        std::string_view("name"),
        std::string_view("version"),
        std::string_view("required_packages"),
        std::string_view("required_schemas"),
        std::string_view("required_components"),
        std::string_view("required_relations"),
        std::string_view("required_definitions"),
        std::string_view("required_entity_definitions"),
        std::string_view("required_relation_definitions"),
        std::string_view("required_static_definitions"),
        std::string_view("required_spawns"),
        std::string_view("required_algorithms"),
        std::string_view("required_context_programs"),
        std::string_view("required_capabilities")
    };
    for (const Token& key : root.body.keys)
    {
        const bool common = std::find(
            commonKeys.begin(),
            commonKeys.end(),
            key.text
        ) != commonKeys.end();
        const bool rootOnly = key.text == "allow_additions"
            || key.text == "protected_contracts" || key.text == "initial_world_programs"
            || key.text == "initial_entity_components" || key.text == "required_context_namespaces";
        const bool extensionOnly = key.text == "priority"
            || key.text == "target_root"
            || key.text == "target_minimum_version"
            || key.text == "target_maximum_version";
        if (!common
            && !(isRoot && rootOnly)
            && !(isExtension && extensionOnly))
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.unknown_property",
                "unknown ruleset property: " + std::string(key.text),
                key.span
            );
            return false;
        }
    }

    RulesetDocument document;
    document.declarationSpan = root.body.span;
    if (const auto* attachments = FindUnique(root.body, "initial_entity_components", cursor, false))
    {
        if (!attachments->block || !attachments->items.empty()
            || !RejectUnknown(*attachments, {"attach"}, cursor, "initial entity components")) return false;
        std::set<std::tuple<std::string, std::string, std::string>> seen;
        for (const auto index : FindAll(*attachments, "attach"))
        {
            const auto& node = attachments->values[index];
            if (!node.block || !node.items.empty()
                || !RejectUnknown(node, {"source_package", "entity_type", "component", "schema_version"}, cursor, "initial entity component")) return false;
            InitialEntityComponent attachment;
            attachment.sourceSpan = node.span;
            if (!ReadStringProperty(node, "source_package", cursor, attachment.sourcePackageName)
                || !ReadStringProperty(node, "entity_type", cursor, attachment.entityTypeName)
                || !ReadStringProperty(node, "component", cursor, attachment.componentName)
                || !ReadUInt32Property(node, "schema_version", cursor, attachment.schemaVersion)) return false;
            if (!kernel::IsValidMechanismSymbol(attachment.sourcePackageName)
                || !kernel::IsValidMechanismSymbol(attachment.entityTypeName)
                || !kernel::IsValidMechanismSymbol(attachment.componentName) || attachment.schemaVersion == 0
                || !seen.emplace(attachment.sourcePackageName, attachment.entityTypeName, attachment.componentName).second)
            {
                cursor.Diagnostics().Error("dillen.authoring.initial_entity_component_invalid", "initial component attachment must have unique, explicit identities", node.span);
                return false;
            }
            document.initialEntityComponents.push_back(std::move(attachment));
        }
    }
    if (const auto* initializers = FindUnique(root.body, "initial_world_programs", cursor, false))
    {
        if (!initializers->block || !initializers->items.empty()
            || !RejectUnknown(*initializers, {"program"}, cursor, "initial world programs")) return false;
        std::set<std::pair<std::string, std::string>> seen;
        for (const auto index : FindAll(*initializers, "program"))
        {
            const auto& node = initializers->values[index];
            if (!node.block || !node.items.empty()
                || !RejectUnknown(node, {"name", "entity_type", "instruction_budget", "while_eligible_limit"}, cursor, "initial world program")) return false;
            InitialWorldProgram initializer;
            initializer.sourceSpan = node.span;
            if (!ReadStringProperty(node, "name", cursor, initializer.programName)
                || !ReadStringProperty(node, "entity_type", cursor, initializer.entityTypeName)
                || !ReadUInt32Property(node, "instruction_budget", cursor, initializer.instructionBudget)) return false;
            if (FindUnique(node, "while_eligible_limit", cursor, false))
            {
                if (!ReadUInt32Property(node, "while_eligible_limit", cursor, initializer.whileEligibleLimit)) return false;
                if (initializer.whileEligibleLimit == 0)
                {
                    cursor.Diagnostics().Error("dillen.authoring.initial_world_program_invalid",
                        "while_eligible_limit must be positive", node.span);
                    return false;
                }
            }
            if (initializer.programName.empty() || !kernel::IsValidMechanismSymbol(initializer.entityTypeName)
                || initializer.instructionBudget == 0
                || !seen.emplace(initializer.programName, initializer.entityTypeName).second)
            {
                cursor.Diagnostics().Error("dillen.authoring.initial_world_program_invalid", "initial world program must be unique and have a positive budget", node.span);
                return false;
            }
            document.initialWorldPrograms.push_back(std::move(initializer));
        }
    }
    const auto* staticRequirements = FindUnique(root.body, "required_static_definitions", cursor, false);
    if (staticRequirements && FindUnique(*staticRequirements, "all", cursor, false)
        && !ReadBoolProperty(*staticRequirements, "all", cursor, document.requireAllStaticDefinitions))
        return false;
    if (isExtension && document.requireAllStaticDefinitions)
    {
        cursor.Diagnostics().Error("dillen.authoring.static_selection_invalid",
            "all static Definitions may only be selected by a Root Ruleset", staticRequirements->span);
        return false;
    }
    if (isRoot)
    {
        kernel::RootRulesetDefinition value;
        if (!ReadStringProperty(
                root.body,
                "name",
                cursor,
                value.ruleset.canonicalName)
            || !ReadUInt32Property(
                root.body,
                "version",
                cursor,
                value.ruleset.version)
            || !ParseRulesetRequirements(
                root.body,
                value.ruleset,
                cursor))
        {
            return false;
        }
        value.ruleset.id = kernel::StableRulesetId(
            value.ruleset.canonicalName
        );
        if (const auto* namespaces = FindUnique(root.body, "required_context_namespaces", cursor, false))
        {
            if (!namespaces->block || !namespaces->keys.empty() || namespaces->items.empty())
            {
                cursor.Diagnostics().Error("dillen.authoring.context_namespace_list_required",
                    "required_context_namespaces must be a nonempty list of namespace names", namespaces->span);
                return false;
            }
            std::set<std::string> seen;
            for (const auto& token : namespaces->items)
            {
                const auto name = token.kind == TokenKind::QuotedString
                    ? syntax::DecodeQuotedString(token.text) : std::string(token.text);
                if (!kernel::IsValidMechanismSymbol(name) || name.find("::") != std::string::npos)
                {
                    cursor.Diagnostics().Error("dillen.authoring.context_namespace_invalid",
                        "Context namespace must be a nonempty canonical symbol without '::'", token.span);
                    return false;
                }
                if (!seen.insert(name).second)
                {
                    cursor.Diagnostics().Error("dillen.authoring.context_namespace_duplicate",
                        "Context namespace is declared more than once: " + name, token.span);
                    return false;
                }
                value.ruleset.requiredContextNamespaces.push_back(name);
            }
        }
        const SyntaxNode* additions = FindUnique(
            root.body,
            "allow_additions",
            cursor,
            false
        );
        if (additions != nullptr)
        {
            if (!additions->block || !additions->keys.empty())
            {
                return false;
            }
            for (const Token& item : additions->items)
            {
                const auto kind = ParseContractKind(item, cursor);
                if (!kind)
                {
                    return false;
                }
                value.extensionPolicy.allowedAdditions.push_back(*kind);
            }
        }
        const SyntaxNode* protectedContracts = FindUnique(
            root.body,
            "protected_contracts",
            cursor,
            false
        );
        if (protectedContracts != nullptr)
        {
            if (!protectedContracts->block
                || !protectedContracts->items.empty())
            {
                return false;
            }
            for (std::size_t index
                : FindAll(*protectedContracts, "contract"))
            {
                const SyntaxNode& contract =
                    protectedContracts->values[index];
                if (!contract.block
                    || !RejectUnknown(
                        contract,
                        {"kind", "id", "version"},
                        cursor,
                        "protected contract"))
                {
                    return false;
                }
                std::string kindName;
                if (!ReadStringProperty(
                        contract,
                        "kind",
                        cursor,
                        kindName))
                {
                    return false;
                }
                Token kindToken;
                kindToken.text = kindName;
                kindToken.span = contract.span;
                const auto kind = ParseContractKind(kindToken, cursor);
                const SyntaxNode* idNode = FindUnique(
                    contract,
                    "id",
                    cursor,
                    true
                );
                Token idToken;
                std::uint64_t id = 0;
                if (!kind
                    || !RequireScalar(idNode, cursor, "id", idToken)
                    || !ParseUnsigned(
                        idToken,
                        std::numeric_limits<std::uint64_t>::max(),
                        id,
                        cursor))
                {
                    return false;
                }
                kernel::RulesetContractKey key;
                key.kind = *kind;
                key.id = id;
                if (FindUnique(contract, "version", cursor, false)
                    != nullptr
                    && !ReadUInt32Property(
                        contract,
                        "version",
                        cursor,
                        key.version))
                {
                    return false;
                }
                value.extensionPolicy.protectedContracts.push_back(key);
            }
            if (FindAll(*protectedContracts, "contract").size()
                != protectedContracts->keys.size())
            {
                return false;
            }
        }
        document.value = std::move(value);
    }
    else
    {
        kernel::ExtensionRulesetDefinition value;
        if (!ReadStringProperty(
                root.body,
                "name",
                cursor,
                value.canonicalName)
            || !ReadUInt32Property(
                root.body,
                "version",
                cursor,
                value.version)
            || !ReadStringProperty(
                root.body,
                "target_root",
                cursor,
                value.targetRootCanonicalName)
            || !ReadUInt32Property(
                root.body,
                "target_minimum_version",
                cursor,
                value.targetVersions.minimumInclusive)
            || !ParseRulesetRequirements(root.body, value, cursor))
        {
            return false;
        }
        value.id = kernel::StableRulesetId(value.canonicalName);
        value.targetRoot = kernel::StableRulesetId(
            value.targetRootCanonicalName
        );
        if (FindUnique(root.body, "priority", cursor, false) != nullptr
            && !ReadInt32Property(
                root.body,
                "priority",
                cursor,
                value.priority))
        {
            return false;
        }
        if (FindUnique(
                root.body,
                "target_maximum_version",
                cursor,
                false) != nullptr)
        {
            std::uint32_t maximum = 0;
            if (!ReadUInt32Property(
                    root.body,
                    "target_maximum_version",
                    cursor,
                    maximum))
            {
                return false;
            }
            value.targetVersions.maximumExclusive = maximum;
        }
        document.value = std::move(value);
    }
    artifact.value = std::move(document);
    return true;
}

}
