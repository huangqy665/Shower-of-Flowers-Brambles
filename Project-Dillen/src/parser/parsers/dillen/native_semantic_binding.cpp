#include "native_semantic_binding.hpp"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <cmath>
#include <limits>
#include <set>
#include <string_view>
#include <utility>

#include "diagnostic.hpp"
#include "mechanism_ids.hpp"

namespace dillen::authoring {

namespace {

using parser::NativeOperatorDeclaration;
using syntax::Entry;
using syntax::Node;
using syntax::NodeKind;
using kernel::AlgorithmSemanticEffectBlock;
using kernel::AlgorithmSemanticPredicate;

bool KeyEquals(std::string_view left, std::string_view right, bool insensitive)
{
    if (left.size() != right.size()) return false;
    for (std::size_t index = 0; index < left.size(); ++index)
    {
        unsigned char first = static_cast<unsigned char>(left[index]);
        unsigned char second = static_cast<unsigned char>(right[index]);
        if (insensitive)
        {
            first = static_cast<unsigned char>(std::tolower(first));
            second = static_cast<unsigned char>(std::tolower(second));
        }
        if (first != second) return false;
    }
    return true;
}

bool Error(
    parser::DiagnosticBag& diagnostics,
    std::string code,
    std::string message,
    syntax::SourceSpan span
)
{
    diagnostics.Error(
        std::move(code), std::move(message), parser::ConvertSyntaxSpan(span)
    );
    return false;
}

bool Error(
    parser::DiagnosticBag& diagnostics,
    std::string code,
    std::string message,
    parser::SourceSpan span
)
{
    diagnostics.Error(std::move(code), std::move(message), span);
    return false;
}

std::string Property(
    const NativeOperatorDeclaration& declaration,
    std::string_view name
)
{
    const auto found = declaration.properties.find(std::string(name));
    return found == declaration.properties.end() ? std::string{} : found->second;
}

bool ParseScalarValue(const std::string& value, const std::string& kind, kernel::MechanismValue& output)
{
    if (kind == "string") { output = kernel::MechanismValue(value); return true; }
    if (kind == "boolean")
    {
        if (value == "yes" || value == "true") { output = kernel::MechanismValue(true); return true; }
        if (value == "no" || value == "false") { output = kernel::MechanismValue(false); return true; }
    }
    std::string_view numeric = value;
    if (!numeric.empty() && numeric.front() == '+')
    {
        numeric.remove_prefix(1);
        if (!numeric.empty() && numeric.front() == '-') return false;
    }
    if (kind == "integer")
    {
        std::int64_t parsed = 0;
        const auto result = std::from_chars(numeric.data(), numeric.data() + numeric.size(), parsed);
        if (result.ec == std::errc{} && result.ptr == numeric.data() + numeric.size())
        { output = kernel::MechanismValue(parsed); return true; }
    }
    if (kind == "decimal" && !numeric.empty())
    {
        double parsed = 0.0;
        const auto result = std::from_chars(numeric.data(), numeric.data() + numeric.size(), parsed);
        if (result.ec == std::errc{} && result.ptr == numeric.data() + numeric.size() && std::isfinite(parsed))
        { output = kernel::MechanismValue(parsed); return true; }
    }
    return false;
}

bool ValidateDeclaration(
    const NativeOperatorDeclaration& declaration,
    parser::DiagnosticBag& diagnostics
)
{
    const std::string& role = declaration.role;
    if (role != "predicate" && role != "predicate_scope"
        && role != "effect" && role != "effect_scope"
        && role != "effect_filter" && role != "effect_choice")
    {
        diagnostics.Error(
            "native_binding.operator_role_unknown",
            "unknown native operator role: " + role,
            declaration.declarationSpan
        );
        return false;
    }
    const std::set<std::string> common = {"name", "role", "scope_type"};
    const std::set<std::string> predicateProperties = {
        "argument_type", "argument_field", "value_field", "value_type", "decimal_places", "field_source", "component", "field", "compare", "assignment_compare", "operation", "scope_role", "relation", "direction", "member_key", "guard_component", "guard_field"
    };
    const std::set<std::string> effectProperties = {
        "argument_type", "argument_field", "value_field", "value_type", "decimal_places", "operation", "component", "field", "target", "scope_role", "member_type", "member_value", "missing_member_value"
    };
    const std::set<std::string> scopeProperties = {
        "root", "role_name", "relation", "direction", "filter_component", "filter_field"
    };
    const std::set<std::string> choiceProperties = {"rng_stream", "weight_type"};
    for (const auto& property : declaration.properties)
    {
        if (common.find(property.first) != common.end()
            || (role == "predicate"
                && predicateProperties.find(property.first)
                    != predicateProperties.end())
            || (role == "effect"
                && effectProperties.find(property.first)
                    != effectProperties.end())
            || (role == "effect_choice" && choiceProperties.count(property.first))
            || ((role == "predicate_scope" || role == "effect_scope")
                && scopeProperties.find(property.first)
                    != scopeProperties.end())
            || (role == "predicate_scope"
                && (property.first == "quantifier"
                    || property.first == "minimum"
                    || property.first == "maximum")))
        {
            continue;
        }
        diagnostics.Error(
            "native_binding.operator_property_unknown",
            "unknown property for native operator '" + declaration.name
                + "': " + property.first,
            declaration.declarationSpan
        );
        return false;
    }
    if (declaration.properties.count("scope_type")
        && (Property(declaration, "scope_type").empty()
            || role == "effect_filter"
            || !Property(declaration, "target").empty()))
    {
        diagnostics.Error("native_binding.scope_type_invalid",
            "scope_type requires a nonempty Entity type and cannot be combined with target or effect_filter",
            declaration.declarationSpan);
        return false;
    }
    if (role == "effect_choice"
        && (Property(declaration, "rng_stream").empty() || Property(declaration, "weight_type") != "integer"))
    {
        diagnostics.Error("native_binding.choice_contract_invalid",
            "weighted Effect choice requires an explicit rng_stream and weight_type = integer", declaration.declarationSpan);
        return false;
    }
    if (role == "predicate" || role == "effect")
    {
        const auto argumentField = Property(declaration, "argument_field");
        const auto valueField = Property(declaration, "value_field");
        const auto valueType = Property(declaration, "value_type");
        if ((declaration.properties.count("argument_field") && argumentField.empty())
            || (declaration.properties.count("value_field")
                && (valueField.empty() || argumentField.empty() || valueField == argumentField))
            || (declaration.properties.count("value_type") != declaration.properties.count("value_field"))
            || (!valueField.empty() && valueType != "string" && valueType != "boolean"
                && valueType != "integer" && valueType != "decimal"))
        {
            diagnostics.Error("native_binding.structured_argument_invalid",
                "structured arguments require a distinct argument_field and a typed value_field",
                declaration.declarationSpan);
            return false;
        }
        if (declaration.properties.count("decimal_places"))
        {
            const auto text = Property(declaration, "decimal_places");
            std::uint32_t places = 0;
            const auto parsed = std::from_chars(text.data(), text.data() + text.size(), places);
            if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size()
                || (Property(declaration, "argument_type") != "decimal" && valueType != "decimal"))
            {
                diagnostics.Error("native_binding.decimal_places_invalid",
                    "decimal_places requires a Decimal argument and a nonnegative integer precision",
                    declaration.declarationSpan);
                return false;
            }
        }
        if (declaration.properties.count("scope_role")
            && Property(declaration, "scope_role").empty())
        {
            diagnostics.Error("native_binding.scope_role_missing",
                "scope_role must name an explicitly declared context role",
                declaration.declarationSpan);
            return false;
        }
        const std::string argumentType = Property(
            declaration, "argument_type");
        if (argumentType != "string" && argumentType != "boolean"
            && argumentType != "integer" && argumentType != "decimal")
        {
            diagnostics.Error(
                "native_binding.argument_type_unknown",
                "scalar operator requires string, boolean, integer or decimal argument_type",
                declaration.declarationSpan
            );
            return false;
        }
        if (Property(declaration, "field").empty())
        {
            diagnostics.Error(
                "native_binding.operator_field_missing",
                "scalar operator requires a field",
                declaration.declarationSpan
            );
            return false;
        }
    }
    if (role == "predicate")
    {
        if (Property(declaration, "guard_component").empty() != Property(declaration, "guard_field").empty())
        {
            diagnostics.Error("native_binding.guard_invalid", "predicate guard requires a Component/field pair", declaration.declarationSpan);
            return false;
        }
        const std::string source = Property(declaration, "field_source");
        const std::string compare = Property(declaration, "compare");
        const std::string assignmentCompare = Property(declaration, "assignment_compare");
        const std::string operation = Property(declaration, "operation");
        if (declaration.properties.count("assignment_compare")
            && (compare != "source"
                || (assignmentCompare != "eq" && assignmentCompare != "ne"
                    && assignmentCompare != "lt" && assignmentCompare != "le"
                    && assignmentCompare != "gt" && assignmentCompare != "ge")))
        {
            diagnostics.Error("native_binding.assignment_compare_invalid",
                "assignment_compare requires compare = source and eq, ne, lt, le, gt or ge",
                declaration.declarationSpan);
            return false;
        }
        if ((!operation.empty() && operation != "object_contains" && operation != "related_field" && operation != "object_member")
            || (operation == "object_contains"
                && (Property(declaration, "argument_type") != "string" || !compare.empty())))
        {
            diagnostics.Error("native_binding.predicate_contract_invalid",
                "object_contains requires a String key and does not accept compare", declaration.declarationSpan);
            return false;
        }
        const auto valueField = Property(declaration, "value_field");
        const auto valueType = Property(declaration, "value_type");
        const auto memberKey = Property(declaration, "member_key");
        const bool fixedMember = declaration.properties.count("member_key") != 0;
        const auto comparedType = fixedMember ? Property(declaration, "argument_type") : valueType;
        if ((operation == "object_member"
                && ((comparedType != "integer" && comparedType != "decimal")
                    || (fixedMember && (memberKey.empty() || !valueField.empty()))
                    || (!fixedMember && (Property(declaration, "argument_type") != "string" || valueField.empty()))))
            || (operation != "object_member" && (!valueField.empty() || fixedMember)))
        {
            diagnostics.Error("native_binding.predicate_contract_invalid",
                "object_member requires either a String key with numeric value_field or a fixed member_key with numeric argument; other predicates cannot declare them",
                declaration.declarationSpan);
            return false;
        }
        const std::string relation = Property(declaration, "relation");
        const std::string direction = Property(declaration, "direction");
        if ((operation == "related_field"
                && (relation.empty() || (direction != "outgoing" && direction != "incoming")))
            || (operation != "related_field"
                && (declaration.properties.count("relation") || declaration.properties.count("direction"))))
        {
            diagnostics.Error("native_binding.related_field_contract_invalid",
                "related_field requires a relation and explicit outgoing or incoming direction; other field predicates cannot declare them",
                declaration.declarationSpan);
            return false;
        }
        if ((source != "mechanism" && source != "component"
                && source != "static_definition")
            || (source == "component"
                && Property(declaration, "component").empty())
            || (source != "component"
                && !Property(declaration, "component").empty()))
        {
            diagnostics.Error(
                "native_binding.predicate_contract_invalid",
                "predicate needs field_source and any required component",
                declaration.declarationSpan
            );
            return false;
        }
        if (!compare.empty() && compare != "source" && compare != "eq"
            && compare != "ne" && compare != "lt" && compare != "le"
            && compare != "gt" && compare != "ge")
        {
            diagnostics.Error(
                "native_binding.compare_unknown",
                "unknown predicate comparison: " + compare,
                declaration.declarationSpan
            );
            return false;
        }
    }
    if (role == "effect")
    {
        const std::string operation = Property(declaration, "operation");
        const bool objectUpdate = operation == "set_component_object_member"
            || operation == "erase_component_object_member" || operation == "add_component_object_member";
        if (operation != "set_mechanism_field"
            && operation != "add_mechanism_field"
            && operation != "set_component_field"
            && operation != "add_component_field" && !objectUpdate)
        {
            diagnostics.Error(
                "native_binding.effect_operation_unknown",
                "effect requires a supported operation",
                declaration.declarationSpan
            );
            return false;
        }
        const bool componentOperation = operation == "set_component_field"
            || operation == "add_component_field" || objectUpdate;
        kernel::MechanismValue member;
        const bool memberProperties = declaration.properties.count("member_type")
            || declaration.properties.count("member_value");
        const bool dynamicMember = !Property(declaration, "value_field").empty();
        if ((objectUpdate && Property(declaration, "argument_type") != "string")
            || (operation == "set_component_object_member"
                && !dynamicMember && (!declaration.properties.count("member_value")
                    || !ParseScalarValue(Property(declaration, "member_value"),
                        Property(declaration, "member_type"), member)))
            || (operation != "set_component_object_member" && memberProperties)
            || (dynamicMember && ((operation != "set_component_object_member"
                    && operation != "add_component_object_member") || memberProperties))
            || (!Property(declaration, "scope_role").empty() && !Property(declaration, "target").empty()))
        {
            diagnostics.Error("native_binding.effect_contract_invalid",
                "Object updates require a String key; set requires either a typed fixed member or a typed value_field; scope_role and target cannot be combined",
                declaration.declarationSpan);
            return false;
        }
        const bool memberAddition = operation == "add_component_object_member";
        const auto valueType = Property(declaration, "value_type");
        const bool hasFallback = declaration.properties.count("missing_member_value") != 0;
        kernel::MechanismValue fallback;
        if ((memberAddition && (!dynamicMember || (valueType != "integer" && valueType != "decimal")))
            || (hasFallback && (!memberAddition
                || !ParseScalarValue(Property(declaration, "missing_member_value"), valueType, fallback))))
        {
            diagnostics.Error("native_binding.effect_contract_invalid",
                "Object member addition requires a numeric value_field; an optional missing_member_value must have that type",
                declaration.declarationSpan);
            return false;
        }
        if (componentOperation
            && Property(declaration, "component").empty())
        {
            diagnostics.Error(
                "native_binding.effect_contract_invalid",
                "component field Effect requires component",
                declaration.declarationSpan
            );
            return false;
        }
        if (!componentOperation
            && !Property(declaration, "component").empty())
        {
            diagnostics.Error(
                "native_binding.effect_contract_invalid",
                "mechanism field Effect cannot declare a component",
                declaration.declarationSpan
            );
            return false;
        }
        if ((operation == "add_mechanism_field" || operation == "add_component_field")
            && Property(declaration, "argument_type") != "integer"
            && Property(declaration, "argument_type") != "decimal")
        {
            diagnostics.Error(
                "native_binding.effect_contract_invalid",
                "field addition requires an integer or decimal argument",
                declaration.declarationSpan
            );
            return false;
        }
    }
    if (role == "predicate_scope" || role == "effect_scope")
    {
        const std::string root = Property(declaration, "root");
        if (root != "current" && root != "subject" && root != "role")
        {
            diagnostics.Error(
                "native_binding.scope_root_unknown",
                "Scope root must be current, subject or role",
                declaration.declarationSpan
            );
            return false;
        }
        if (root == "role" && Property(declaration, "role_name").empty())
        {
            diagnostics.Error(
                "native_binding.scope_role_missing",
                "role Scope requires role_name",
                declaration.declarationSpan
            );
            return false;
        }
        const std::string relation = Property(declaration, "relation");
        const std::string direction = Property(declaration, "direction");
        if ((root != "role"
                && !Property(declaration, "role_name").empty())
            || (relation.empty() && !direction.empty())
            || (!direction.empty() && direction != "outgoing"
                && direction != "incoming"))
        {
            diagnostics.Error(
                "native_binding.scope_contract_invalid",
                "Scope declaration has an unused role_name or invalid relation direction",
                declaration.declarationSpan
            );
            return false;
        }
        if (role == "predicate_scope")
        {
            const std::string quantifier = Property(
                declaration, "quantifier");
            if (!quantifier.empty() && quantifier != "exists"
                && quantifier != "all" && quantifier != "count")
            {
                diagnostics.Error(
                    "native_binding.quantifier_unknown",
                    "predicate Scope quantifier must be exists, all or count",
                    declaration.declarationSpan
                );
                return false;
            }
            if (quantifier != "count"
                && (!Property(declaration, "minimum").empty()
                    || !Property(declaration, "maximum").empty()))
            {
                diagnostics.Error(
                    "native_binding.count_bounds_invalid",
                    "minimum and maximum require count quantifier",
                    declaration.declarationSpan
                );
                return false;
            }
        }
    }
    return true;
}

const NativeOperatorDeclaration* FindOperator(
    const parser::NativeSourceDocument& document,
    std::string_view name,
    std::string_view firstRole,
    std::string_view secondRole,
    bool insensitive
)
{
    for (const NativeOperatorDeclaration& declaration : document.operators)
    {
        if ((declaration.role == firstRole
                || declaration.role == secondRole)
            && KeyEquals(name, declaration.name, insensitive))
        {
            return &declaration;
        }
    }
    return nullptr;
}

bool DecimalPrecision(std::string_view text, std::uint32_t maximum)
{
    if (!text.empty() && (text.front() == '+' || text.front() == '-')) text.remove_prefix(1);
    const auto exponentPosition = text.find_first_of("eE");
    std::int64_t exponent = 0;
    if (exponentPosition != std::string_view::npos)
    {
        auto exponentText = text.substr(exponentPosition + 1);
        if (!exponentText.empty() && exponentText.front() == '+') exponentText.remove_prefix(1);
        const auto parsed = std::from_chars(exponentText.data(), exponentText.data() + exponentText.size(), exponent);
        if (parsed.ec != std::errc{} || parsed.ptr != exponentText.data() + exponentText.size()) return false;
        text = text.substr(0, exponentPosition);
    }
    std::uint64_t fractional = 0;
    std::uint64_t trailingZeros = 0;
    bool afterPoint = false;
    bool nonzero = false;
    bool hasDigit = false;
    for (const char digit : text)
    {
        if (digit == '.' && !afterPoint) { afterPoint = true; continue; }
        if (digit < '0' || digit > '9') return false;
        hasDigit = true;
        if (afterPoint) ++fractional;
        if (digit == '0') ++trailingZeros;
        else { trailingZeros = 0; nonzero = true; }
    }
    if (!hasDigit) return false;
    if (!nonzero) return true;
    const auto places = static_cast<std::int64_t>(fractional) - static_cast<std::int64_t>(trailingZeros);
    if (exponent >= 0) return places <= exponent || places - exponent <= maximum;
    if (exponent == std::numeric_limits<std::int64_t>::min()) return false;
    return places <= static_cast<std::int64_t>(maximum) + exponent;
}

bool ScalarArgument(
    const Entry& entry,
    const NativeOperatorDeclaration& declaration,
    kernel::MechanismValue& output,
    parser::DiagnosticBag& diagnostics,
    bool allowComparison = false
)
{
    if (!entry.relation || (!allowComparison
            && *entry.relation != syntax::RelationOperator::Assign)
        || !entry.value || entry.value->kind != NodeKind::Scalar)
    {
        return Error(
            diagnostics, "native_binding.scalar_argument_required",
            "operator requires an assigned scalar argument: "
                + declaration.name,
            entry.span
        );
    }
    const syntax::Token& token = entry.value->scalar;
    const std::string value = token.kind == syntax::TokenKind::QuotedString
        ? syntax::DecodeQuotedString(token.text)
        : std::string(token.text);
    const std::string kind = Property(declaration, "argument_type");
    if (ParseScalarValue(value, kind, output))
    {
        const auto precision = Property(declaration, "decimal_places");
        if (kind == "decimal" && !precision.empty())
        {
            std::uint32_t places = 0;
            const auto parsed = std::from_chars(precision.data(), precision.data() + precision.size(), places);
            if (parsed.ec != std::errc{} || parsed.ptr != precision.data() + precision.size()
                || !DecimalPrecision(value, places))
                return Error(diagnostics, "native_binding.argument_precision_mismatch",
                    "numeric argument exceeds the declared decimal precision: " + declaration.name, token.span);
        }
        return true;
    }
    return Error(
        diagnostics, "native_binding.argument_type_mismatch",
        "argument does not satisfy declared type for operator: "
            + declaration.name,
        token.span
    );
}

struct NativeArguments
{
    kernel::MechanismValue argument;
    std::optional<kernel::MechanismValue> value;
    const Entry* argumentSource = nullptr;
    const Entry* comparisonSource = nullptr;
};

bool ReadArguments(
    const Entry& entry,
    const NativeOperatorDeclaration& declaration,
    bool insensitive,
    NativeArguments& output,
    parser::DiagnosticBag& diagnostics,
    bool allowComparison = false
)
{
    output.argumentSource = &entry;
    output.comparisonSource = &entry;
    const auto argumentField = Property(declaration, "argument_field");
    const auto valueField = Property(declaration, "value_field");
    if (argumentField.empty())
        return ScalarArgument(entry, declaration, output.argument, diagnostics, allowComparison);
    if (!entry.relation || *entry.relation != syntax::RelationOperator::Assign
        || !entry.value || entry.value->kind != NodeKind::Block)
        return Error(diagnostics, "native_binding.structured_argument_required",
            "operator requires a declared parameter block: " + declaration.name, entry.span);
    if (!valueField.empty() && KeyEquals(argumentField, valueField, insensitive))
        return Error(diagnostics, "native_binding.structured_argument_invalid",
            "parameter names overlap under the layout's case matching rule", declaration.declarationSpan);
    const Entry* argument = nullptr;
    const Entry* value = nullptr;
    for (const auto& member : entry.value->entries)
    {
        const bool isArgument = member.key && KeyEquals(member.key->text, argumentField, insensitive);
        const bool isValue = member.key && !valueField.empty() && KeyEquals(member.key->text, valueField, insensitive);
        if (!isArgument && !isValue)
            return Error(diagnostics, "native_binding.parameter_undefined",
                "operator parameter is not declared: " + declaration.name, member.span);
        auto& selected = isArgument ? argument : value;
        if (selected)
            return Error(diagnostics, "native_binding.parameter_duplicate",
                "operator parameter is assigned more than once: " + declaration.name, member.span);
        selected = &member;
    }
    if (!argument || (!valueField.empty() && !value))
        return Error(diagnostics, "native_binding.parameter_missing",
            "operator is missing a declared parameter: " + declaration.name, entry.span);
    output.argumentSource = argument;
    output.comparisonSource = value ? value : argument;
    if (!ScalarArgument(*argument, declaration, output.argument, diagnostics,
            allowComparison && !value)) return false;
    if (value)
    {
        auto valueDeclaration = declaration;
        valueDeclaration.properties["argument_type"] = Property(declaration, "value_type");
        output.value.emplace();
        if (!ScalarArgument(*value, valueDeclaration, *output.value, diagnostics, allowComparison)) return false;
    }
    return true;
}

kernel::AlgorithmSemanticExpression Constant(
    kernel::MechanismValue value,
    syntax::SourceSpan span
)
{
    kernel::AlgorithmSemanticExpression expression;
    kernel::AlgorithmSemanticExpressionNode node;
    node.kind = kernel::AlgorithmSemanticExpressionKind::Constant;
    node.constant = std::move(value);
    node.sourceSpan = parser::ConvertSyntaxSpan(span);
    expression.nodes.push_back(std::move(node));
    expression.root = 0;
    return expression;
}

kernel::AlgorithmSemanticExpression Field(
    const NativeOperatorDeclaration& declaration,
    syntax::SourceSpan span,
    bool componentTarget = false
)
{
    kernel::AlgorithmSemanticExpression expression;
    kernel::AlgorithmSemanticExpressionNode current;
    current.kind = kernel::AlgorithmSemanticExpressionKind::ScopeValue;
    current.contextName = Property(declaration, "target");
    current.sourceSpan = parser::ConvertSyntaxSpan(span);
    expression.nodes.push_back(std::move(current));
    kernel::AlgorithmSemanticExpressionNode field;
    field.kind = kernel::AlgorithmSemanticExpressionKind::Field;
    field.target = 0;
    field.sourceSpan = parser::ConvertSyntaxSpan(span);
    field.fieldName = Property(declaration, "field");
    const std::string source = componentTarget ? "component" : Property(declaration, "field_source");
    if (source == "component")
    {
        field.fieldKind = kernel::AlgorithmSemanticFieldKind::Component;
        field.component = kernel::StableComponentTypeId(
            Property(declaration, "component")
        );
    }
    else if (source == "static_definition")
    {
        field.fieldKind = kernel::AlgorithmSemanticFieldKind::StaticDefinition;
    }
    else
    {
        field.fieldKind = kernel::AlgorithmSemanticFieldKind::Mechanism;
    }
    expression.nodes.push_back(std::move(field));
    expression.root = 1;
    return expression;
}

kernel::AlgorithmSemanticExpression ComponentIncrement(
    const NativeOperatorDeclaration& declaration,
    kernel::MechanismValue argument,
    syntax::SourceSpan span
)
{
    kernel::AlgorithmSemanticExpression expression;
    const auto sourceSpan = parser::ConvertSyntaxSpan(span);
    kernel::AlgorithmSemanticExpressionNode target;
    target.kind = kernel::AlgorithmSemanticExpressionKind::ScopeValue;
    target.contextName = Property(declaration, "target");
    target.sourceSpan = sourceSpan;
    expression.nodes.push_back(std::move(target));
    kernel::AlgorithmSemanticExpressionNode field;
    field.kind = kernel::AlgorithmSemanticExpressionKind::Field;
    field.target = 0;
    field.fieldKind = kernel::AlgorithmSemanticFieldKind::Component;
    field.component = kernel::StableComponentTypeId(Property(declaration, "component"));
    field.fieldName = Property(declaration, "field");
    field.sourceSpan = sourceSpan;
    expression.nodes.push_back(std::move(field));
    kernel::AlgorithmSemanticExpressionNode delta;
    delta.kind = kernel::AlgorithmSemanticExpressionKind::Constant;
    delta.constant = std::move(argument);
    delta.sourceSpan = sourceSpan;
    expression.nodes.push_back(std::move(delta));
    kernel::AlgorithmSemanticExpressionNode sum;
    sum.kind = kernel::AlgorithmSemanticExpressionKind::Binary;
    sum.binaryOperator = kernel::AlgorithmBinaryOperator::Add;
    sum.left = 1;
    sum.right = 2;
    sum.sourceSpan = sourceSpan;
    expression.nodes.push_back(std::move(sum));
    expression.root = 3;
    return expression;
}

kernel::AlgorithmSemanticExpression ObjectOperation(
    const NativeOperatorDeclaration& declaration,
    kernel::AlgorithmSemanticExpressionKind kind,
    kernel::MechanismValue key,
    syntax::SourceSpan span,
    std::optional<kernel::MechanismValue> member = std::nullopt
)
{
    const bool read = kind == kernel::AlgorithmSemanticExpressionKind::ObjectContains
        || kind == kernel::AlgorithmSemanticExpressionKind::ObjectGet;
    auto expression = Field(declaration, span, !read);
    kernel::AlgorithmSemanticExpressionNode operation;
    operation.kind = kind;
    if (kind == kernel::AlgorithmSemanticExpressionKind::ObjectGet)
        operation.memberKind = (declaration.properties.count("member_key")
            ? Property(declaration, "argument_type") : Property(declaration, "value_type")) == "integer"
            ? kernel::MechanismValueKind::Integer : kernel::MechanismValueKind::Decimal;
    operation.target = expression.root;
    operation.sourceSpan = parser::ConvertSyntaxSpan(span);
    operation.left = static_cast<kernel::AlgorithmSemanticExpressionNodeId>(expression.nodes.size());
    expression.nodes.push_back(Constant(std::move(key), span).nodes.front());
    if (member)
    {
        operation.right = static_cast<kernel::AlgorithmSemanticExpressionNodeId>(expression.nodes.size());
        expression.nodes.push_back(Constant(std::move(*member), span).nodes.front());
    }
    expression.root = static_cast<kernel::AlgorithmSemanticExpressionNodeId>(expression.nodes.size());
    expression.nodes.push_back(std::move(operation));
    return expression;
}

kernel::AlgorithmSemanticExpression ObjectIncrement(
    const NativeOperatorDeclaration& declaration,
    NativeArguments arguments,
    syntax::SourceSpan span
)
{
    auto expression = Field(declaration, span, true);
    const auto field = expression.root;
    const auto append = [&](kernel::AlgorithmSemanticExpressionNode node)
    {
        const auto index = static_cast<kernel::AlgorithmSemanticExpressionNodeId>(expression.nodes.size());
        expression.nodes.push_back(std::move(node));
        return index;
    };
    const auto key = append(Constant(std::move(arguments.argument), arguments.argumentSource->span).nodes.front());
    kernel::AlgorithmSemanticExpressionNode read;
    read.kind = kernel::AlgorithmSemanticExpressionKind::ObjectGet;
    read.memberKind = Property(declaration, "value_type") == "integer"
        ? kernel::MechanismValueKind::Integer : kernel::MechanismValueKind::Decimal;
    read.target = field;
    read.left = key;
    read.sourceSpan = parser::ConvertSyntaxSpan(span);
    if (declaration.properties.count("missing_member_value"))
    {
        kernel::MechanismValue fallback;
        ParseScalarValue(Property(declaration, "missing_member_value"), Property(declaration, "value_type"), fallback);
        auto fallbackNode = Constant(std::move(fallback), span).nodes.front();
        fallbackNode.sourceSpan = declaration.declarationSpan;
        read.right = append(std::move(fallbackNode));
    }
    const auto previous = append(std::move(read));
    const auto delta = append(Constant(std::move(*arguments.value), arguments.comparisonSource->span).nodes.front());
    kernel::AlgorithmSemanticExpressionNode sum;
    sum.kind = kernel::AlgorithmSemanticExpressionKind::Binary;
    sum.binaryOperator = kernel::AlgorithmBinaryOperator::Add;
    sum.left = previous;
    sum.right = delta;
    sum.sourceSpan = parser::ConvertSyntaxSpan(span);
    const auto total = append(std::move(sum));
    kernel::AlgorithmSemanticExpressionNode update;
    update.kind = kernel::AlgorithmSemanticExpressionKind::ObjectSet;
    update.target = field;
    update.left = key;
    update.right = total;
    update.sourceSpan = parser::ConvertSyntaxSpan(span);
    expression.root = append(std::move(update));
    return expression;
}

bool CompareOperator(
    const NativeOperatorDeclaration& declaration,
    const Entry& entry,
    kernel::AlgorithmCompareOperator& output,
    parser::DiagnosticBag& diagnostics
)
{
    std::string compare = Property(declaration, "compare");
    if (compare == "source")
    {
        if (!entry.relation) return false;
        switch (*entry.relation)
        {
        case syntax::RelationOperator::Assign:
            compare = Property(declaration, "assignment_compare"); break;
        case syntax::RelationOperator::NotEqual:
            output = kernel::AlgorithmCompareOperator::NotEqual; return true;
        case syntax::RelationOperator::Less:
            output = kernel::AlgorithmCompareOperator::Less; return true;
        case syntax::RelationOperator::LessEqual:
            output = kernel::AlgorithmCompareOperator::LessOrEqual; return true;
        case syntax::RelationOperator::Greater:
            output = kernel::AlgorithmCompareOperator::Greater; return true;
        case syntax::RelationOperator::GreaterEqual:
            output = kernel::AlgorithmCompareOperator::GreaterOrEqual; return true;
        }
    }
    if (compare.empty() || compare == "eq")
        output = kernel::AlgorithmCompareOperator::Equal;
    else if (compare == "ne")
        output = kernel::AlgorithmCompareOperator::NotEqual;
    else if (compare == "lt")
        output = kernel::AlgorithmCompareOperator::Less;
    else if (compare == "le")
        output = kernel::AlgorithmCompareOperator::LessOrEqual;
    else if (compare == "gt")
        output = kernel::AlgorithmCompareOperator::Greater;
    else if (compare == "ge")
        output = kernel::AlgorithmCompareOperator::GreaterOrEqual;
    else
    {
        diagnostics.Error(
            "native_binding.compare_unknown",
            "unknown comparison in operator: " + declaration.name,
            declaration.declarationSpan
        );
        return false;
    }
    return true;
}

bool Scope(
    const NativeOperatorDeclaration& declaration,
    kernel::AlgorithmSemanticScope& output,
    parser::DiagnosticBag& diagnostics
)
{
    const std::string requiredType = Property(declaration, "scope_type");
    if (!requiredType.empty())
        output.requiredEntityType = kernel::StableEntityTypeId(requiredType);
    const std::string root = Property(declaration, "root");
    if (root.empty() || root == "current")
        output.root = kernel::AlgorithmSemanticScopeRootKind::Current;
    else if (root == "subject")
        output.root = kernel::AlgorithmSemanticScopeRootKind::Subject;
    else if (root == "role")
    {
        output.root = kernel::AlgorithmSemanticScopeRootKind::Role;
        output.role = Property(declaration, "role_name");
        if (output.role.empty())
        {
            diagnostics.Error(
                "native_binding.scope_role_missing",
                "role Scope requires role_name",
                declaration.declarationSpan
            );
            return false;
        }
    }
    else
    {
        diagnostics.Error(
            "native_binding.scope_root_unknown",
            "unsupported native operator Scope root: " + root,
            declaration.declarationSpan
        );
        return false;
    }
    const std::string relation = Property(declaration, "relation");
    if (!relation.empty())
    {
        kernel::AlgorithmSemanticScopeStep step;
        step.kind = kernel::AlgorithmSemanticScopeStepKind::Relation;
        step.relationType = kernel::StableRelationTypeId(relation);
        step.sourceSpan = declaration.declarationSpan;
        const std::string direction = Property(declaration, "direction");
        if (direction == "incoming")
            step.direction = kernel::AlgorithmRelationDirection::Incoming;
        else if (!direction.empty() && direction != "outgoing")
        {
            diagnostics.Error(
                "native_binding.scope_direction_unknown",
                "Scope direction must be outgoing or incoming",
                declaration.declarationSpan
            );
            return false;
        }
        output.steps.push_back(step);
    }
    output.sourceSpan = declaration.declarationSpan;
    const auto filterComponent = Property(declaration, "filter_component");
    const auto filterField = Property(declaration, "filter_field");
    if (filterComponent.empty() != filterField.empty())
    {
        diagnostics.Error("native_binding.guard_invalid", "Scope filter requires a Component/field pair", declaration.declarationSpan);
        return false;
    }
    if (!filterComponent.empty())
    {
        NativeOperatorDeclaration filter;
        filter.properties = {{"field_source", "component"}, {"component", filterComponent}, {"field", filterField}};
        const auto span = declaration.declarationSpan;
        const syntax::SourceSpan sourceSpan{
            {span.begin.source, span.begin.offset, span.begin.line, span.begin.column},
            {span.end.source, span.end.offset, span.end.line, span.end.column}};
        output.filters.push_back({Field(filter, sourceSpan), Constant(kernel::MechanismValue(true), sourceSpan),
            kernel::AlgorithmCompareOperator::Equal, span});
    }
    return true;
}

void GuardPredicate(AlgorithmSemanticPredicate& predicate, const std::string& component,
    const std::string& field, parser::SourceSpan span)
{
    if (component.empty()) return;
    NativeOperatorDeclaration declaration;
    declaration.properties = {{"field_source", "component"}, {"component", component}, {"field", field}};
    AlgorithmSemanticPredicate guard;
    guard.kind = kernel::AlgorithmSemanticPredicateKind::Compare;
    guard.sourceSpan = span;
    const syntax::SourceSpan sourceSpan{
        {span.begin.source, span.begin.offset, span.begin.line, span.begin.column},
        {span.end.source, span.end.offset, span.end.line, span.end.column}};
    guard.left = Field(declaration, sourceSpan);
    guard.right = Constant(kernel::MechanismValue(true), sourceSpan);
    AlgorithmSemanticPredicate combined;
    combined.kind = kernel::AlgorithmSemanticPredicateKind::And;
    combined.sourceSpan = predicate.sourceSpan;
    combined.children.push_back(std::move(guard));
    combined.children.push_back(std::move(predicate));
    predicate = std::move(combined);
}

bool BindPredicate(
    const parser::NativePredicate& source,
    const parser::NativeSourceDocument& document,
    const parser::NativeInteractionLayout& layout,
    AlgorithmSemanticPredicate& output,
    parser::DiagnosticBag& diagnostics,
    std::size_t depth = 0
)
{
    if (source.entry == nullptr) return false;
    if (depth > 64)
    {
        return Error(
            diagnostics, "native_binding.predicate_too_deep",
            "native predicate nesting exceeds 64 levels",
            source.entry->span
        );
    }
    output.sourceSpan = parser::ConvertSyntaxSpan(source.entry->span);
    if (source.kind != parser::NativePredicateKind::Atom)
    {
        if (!source.entry->relation
            || *source.entry->relation != syntax::RelationOperator::Assign)
        {
            return Error(
                diagnostics, "native_binding.block_assignment_required",
                "logical predicate block must use assignment",
                source.entry->span
            );
        }
        if (depth == 0 && source.kind == parser::NativePredicateKind::All && source.children.empty()
            && source.entry->key && source.entry->value && source.entry->value->kind == NodeKind::Block
            && source.entry->value->entries.empty()
            && std::any_of(layout.emptyPredicateTrueFields.begin(), layout.emptyPredicateTrueFields.end(),
                [&](const auto& name) { return KeyEquals(source.entry->key->text, name, layout.caseInsensitive); }))
        {
            output.kind = kernel::AlgorithmSemanticPredicateKind::Literal;
            output.literal = true;
            return true;
        }
        output.kind = source.kind == parser::NativePredicateKind::All
            ? kernel::AlgorithmSemanticPredicateKind::And
            : source.kind == parser::NativePredicateKind::Any
                ? kernel::AlgorithmSemanticPredicateKind::Or
                : kernel::AlgorithmSemanticPredicateKind::Not;
        bool success = true;
        for (const parser::NativePredicate& child : source.children)
        {
            AlgorithmSemanticPredicate bound;
            success = BindPredicate(
                child, document, layout, bound, diagnostics, depth + 1
            ) && success;
            if (success) output.children.push_back(std::move(bound));
        }
        return success;
    }
    if (!source.entry->key)
    {
        return Error(
            diagnostics, "native_binding.predicate_key_missing",
            "predicate leaf needs an operator name", source.entry->span
        );
    }
    const std::string_view name = source.entry->key->text;
    const NativeOperatorDeclaration* declaration = FindOperator(
        document, name, "predicate", "predicate_scope", layout.caseInsensitive
    );
    if (declaration == nullptr)
    {
        return Error(
            diagnostics, "native_binding.predicate_undefined",
            "predicate operator is not declared: " + std::string(name),
            source.entry->key->span
        );
    }
    if (declaration->role == "predicate_scope")
    {
        if (!source.entry->relation
            || *source.entry->relation != syntax::RelationOperator::Assign
            || !source.entry->value
            || source.entry->value->kind != NodeKind::Block)
        {
            return Error(
                diagnostics, "native_binding.predicate_scope_block_required",
                "predicate Scope requires a block: " + declaration->name,
                source.entry->span
            );
        }
        const std::string quantifier = Property(*declaration, "quantifier");
        if (quantifier.empty() || quantifier == "exists")
            output.kind = kernel::AlgorithmSemanticPredicateKind::Exists;
        else if (quantifier == "all")
            output.kind = kernel::AlgorithmSemanticPredicateKind::All;
        else if (quantifier == "count")
            output.kind = kernel::AlgorithmSemanticPredicateKind::Count;
        else
        {
            return Error(
                diagnostics, "native_binding.quantifier_unknown",
                "unknown predicate Scope quantifier: " + quantifier,
                source.entry->span
            );
        }
        output.scope.emplace();
        if (!Scope(*declaration, *output.scope, diagnostics)) return false;
        output.scope->sourceSpan = output.sourceSpan;
        for (auto& step : output.scope->steps) step.sourceSpan = output.sourceSpan;
        if (output.kind == kernel::AlgorithmSemanticPredicateKind::Count)
        {
            const auto parseBound = [declaration, &diagnostics](
                std::string_view name,
                std::uint64_t& value)
            {
                const std::string text = Property(*declaration, name);
                if (text.empty()) return true;
                const auto parsed = std::from_chars(
                    text.data(), text.data() + text.size(), value
                );
                if (parsed.ec == std::errc{}
                    && parsed.ptr == text.data() + text.size()) return true;
                diagnostics.Error(
                    "native_binding.count_bounds_invalid",
                    "count bound must be a nonnegative integer: "
                        + std::string(name),
                    declaration->declarationSpan
                );
                return false;
            };
            if (!parseBound("minimum", output.minimumCount)) return false;
            const std::string maximum = Property(*declaration, "maximum");
            if (!maximum.empty())
            {
                output.maximumCount.emplace();
                if (!parseBound("maximum", *output.maximumCount)) return false;
                if (*output.maximumCount < output.minimumCount)
                {
                    return Error(
                        diagnostics, "native_binding.count_bounds_invalid",
                        "count maximum cannot be below minimum",
                        declaration->declarationSpan
                    );
                }
            }
        }
        AlgorithmSemanticPredicate body;
        body.kind = kernel::AlgorithmSemanticPredicateKind::And;
        body.sourceSpan = output.sourceSpan;
        bool success = true;
        for (const parser::NativePredicate& child : source.children)
        {
            AlgorithmSemanticPredicate bound;
            const bool childSuccess = BindPredicate(
                child, document, layout, bound, diagnostics, depth + 1
            );
            success = childSuccess && success;
            if (childSuccess) body.children.push_back(std::move(bound));
        }
        if (success)
        {
            if (body.children.empty()) body.kind = kernel::AlgorithmSemanticPredicateKind::Literal;
            output.children.push_back(std::move(body));
        }
        return success;
    }
    const std::string field = Property(*declaration, "field");
    const std::string fieldSource = Property(*declaration, "field_source");
    if (field.empty() || (fieldSource != "mechanism"
        && fieldSource != "component"
        && fieldSource != "static_definition")
        || (fieldSource == "component"
            && Property(*declaration, "component").empty()))
    {
        return Error(
            diagnostics, "native_binding.predicate_contract_invalid",
            "predicate contract needs a typed field source and field",
            source.entry->span
        );
    }
    NativeArguments arguments;
    if (Property(*declaration, "compare") != "source"
        && source.entry->relation
        && *source.entry->relation != syntax::RelationOperator::Assign)
    {
        return Error(
            diagnostics, "native_binding.comparison_mismatch",
            "source comparison requires compare = source in the operator declaration",
            source.entry->span
        );
    }
    if (!ReadArguments(
            *source.entry, *declaration, layout.caseInsensitive, arguments, diagnostics,
            Property(*declaration, "compare") == "source")
        || !CompareOperator(
            *declaration, *arguments.comparisonSource, output.compare, diagnostics))
    {
        return false;
    }
    output.kind = kernel::AlgorithmSemanticPredicateKind::Compare;
    if (Property(*declaration, "operation") == "object_contains")
    {
        output.left = ObjectOperation(*declaration, kernel::AlgorithmSemanticExpressionKind::ObjectContains,
            std::move(arguments.argument), source.entry->span);
        output.right = Constant(kernel::MechanismValue(true), source.entry->span);
    }
    else if (Property(*declaration, "operation") == "object_member")
    {
        if (declaration->properties.count("member_key"))
        {
            arguments.value = std::move(arguments.argument);
            arguments.argument = kernel::MechanismValue(Property(*declaration, "member_key"));
        }
        output.left = ObjectOperation(*declaration, kernel::AlgorithmSemanticExpressionKind::ObjectGet,
            arguments.argument, source.entry->span);
        output.right = Constant(std::move(*arguments.value), arguments.comparisonSource->span);
        AlgorithmSemanticPredicate present;
        present.kind = kernel::AlgorithmSemanticPredicateKind::Compare;
        present.sourceSpan = output.sourceSpan;
        present.left = ObjectOperation(*declaration, kernel::AlgorithmSemanticExpressionKind::ObjectContains,
            std::move(arguments.argument), source.entry->span);
        present.right = Constant(kernel::MechanismValue(true), source.entry->span);
        AlgorithmSemanticPredicate checked;
        checked.kind = kernel::AlgorithmSemanticPredicateKind::And;
        checked.sourceSpan = output.sourceSpan;
        checked.children.push_back(std::move(present));
        checked.children.push_back(std::move(output));
        output = std::move(checked);
    }
    else
    {
        output.left = Field(*declaration, source.entry->span);
        output.right = Constant(std::move(arguments.argument), arguments.argumentSource->span);
    }
    const auto scopeType = Property(*declaration, "scope_type");
    if (!scopeType.empty())
    {
        AlgorithmSemanticPredicate typed;
        typed.kind = kernel::AlgorithmSemanticPredicateKind::Exists;
        typed.sourceSpan = output.sourceSpan;
        typed.scope.emplace();
        typed.scope->root = kernel::AlgorithmSemanticScopeRootKind::Current;
        typed.scope->requiredEntityType = kernel::StableEntityTypeId(scopeType);
        typed.scope->sourceSpan = output.sourceSpan;
        typed.children.push_back(std::move(output));
        output = std::move(typed);
    }
    if (Property(*declaration, "operation") == "related_field")
    {
        AlgorithmSemanticPredicate related;
        related.kind = kernel::AlgorithmSemanticPredicateKind::Exists;
        related.sourceSpan = output.sourceSpan;
        related.scope.emplace();
        if (!Scope(*declaration, *related.scope, diagnostics)) return false;
        related.scope->requiredEntityType = {};
        related.scope->sourceSpan = output.sourceSpan;
        for (auto& step : related.scope->steps) step.sourceSpan = output.sourceSpan;
        related.children.push_back(std::move(output));
        output = std::move(related);
    }
    const auto scopeRole = Property(*declaration, "scope_role");
    GuardPredicate(output, Property(*declaration, "guard_component"), Property(*declaration, "guard_field"), output.sourceSpan);
    if (!scopeRole.empty())
    {
        AlgorithmSemanticPredicate scoped;
        scoped.kind = kernel::AlgorithmSemanticPredicateKind::Exists;
        scoped.sourceSpan = output.sourceSpan;
        scoped.scope.emplace();
        scoped.scope->root = kernel::AlgorithmSemanticScopeRootKind::Role;
        scoped.scope->role = scopeRole;
        scoped.scope->sourceSpan = output.sourceSpan;
        scoped.children.push_back(std::move(output));
        output = std::move(scoped);
    }
    return true;
}

bool ReadChoiceIdentity(
    const Entry& source,
    const parser::NativeInteractionLayout& layout,
    std::string& identity,
    parser::DiagnosticBag& diagnostics
)
{
    if (layout.choiceIdentityField.empty())
        return Error(diagnostics, "native_binding.choice_identity_required",
            "executable choices require an explicit choice_identity declaration", source.span);
    if (!source.value || source.value->kind != NodeKind::Block)
        return Error(diagnostics, "native_binding.choice_identity_invalid",
            "choice identity requires a structured choice block", source.span);
    const Entry* found = nullptr;
    for (const auto& entry : source.value->entries)
    {
        if (!entry.key || !KeyEquals(entry.key->text, layout.choiceIdentityField,
                layout.caseInsensitive)) continue;
        if (found || !entry.relation || *entry.relation != syntax::RelationOperator::Assign
            || !entry.value || entry.value->kind != NodeKind::Scalar)
            return Error(diagnostics, "native_binding.choice_identity_invalid",
                "choice identity must occur once as an assigned scalar", entry.span);
        found = &entry;
    }
    if (!found)
        return Error(diagnostics, "native_binding.choice_identity_required",
            "choice is missing its declared identity field: " + layout.choiceIdentityField, source.span);
    const auto& token = found->value->scalar;
    identity = token.kind == syntax::TokenKind::QuotedString
        ? syntax::DecodeQuotedString(token.text) : std::string(token.text);
    if (identity.empty())
        return Error(diagnostics, "native_binding.choice_identity_invalid",
            "choice identity cannot be empty", found->span);
    return true;
}

bool ValidateChoiceIdentities(
    const BoundNativeInteraction& interaction,
    parser::DiagnosticBag& diagnostics
)
{
    std::set<std::string> identities;
    for (const auto& field : interaction.fields)
    {
        if (field.role != parser::NativeInteractionFieldRole::Choice) continue;
        const auto span = field.source ? parser::ConvertSyntaxSpan(field.source->span)
            : kernel::AlgorithmSourceSpan{};
        if (field.identity.empty())
            return Error(diagnostics, "native_binding.choice_identity_required",
                "executable choice has no declared identity", span);
        if (!identities.insert(field.identity).second)
            return Error(diagnostics, "native_binding.duplicate_choice_identity",
                "choice identity is duplicated within the interaction: " + field.identity, span);
    }
    return true;
}

bool BindEffects(
    const Node& source,
    const parser::NativeSourceDocument& document,
    const parser::NativeInteractionLayout& layout,
    AlgorithmSemanticEffectBlock& output,
    parser::DiagnosticBag& diagnostics,
    const std::vector<std::string>* ignored = nullptr,
    std::size_t depth = 0
)
{
    if (source.kind != NodeKind::Block)
    {
        return Error(
            diagnostics, "native_binding.effect_block_required",
            "Effect field requires a block", source.span
        );
    }
    if (depth > 64)
    {
        return Error(
            diagnostics, "native_binding.effect_too_deep",
            "native Effect nesting exceeds 64 levels",
            source.span
        );
    }
    bool success = true;
    for (const Entry& entry : source.entries)
    {
        if (!entry.key)
        {
            success = Error(
                diagnostics, "native_binding.effect_key_missing",
                "Effect entry needs an operator name", entry.span
            ) && success;
            continue;
        }
        const std::string_view name = entry.key->text;
        if (ignored != nullptr && std::any_of(
                ignored->begin(), ignored->end(),
                [name, &layout](const std::string& value)
                {
                    return KeyEquals(name, value, layout.caseInsensitive);
                }))
        {
            continue;
        }
        const NativeOperatorDeclaration* declaration = FindOperator(
            document, name, "effect", "effect_scope", layout.caseInsensitive
        );
        if (declaration == nullptr)
        {
            declaration = FindOperator(
                document, name, "effect_filter", "effect_choice", layout.caseInsensitive
            );
        }
        if (declaration == nullptr)
        {
            success = Error(
                diagnostics, "native_binding.effect_undefined",
                "Effect operator is not declared: " + std::string(name),
                entry.key->span
            ) && success;
            continue;
        }
        if (declaration->role == "effect_choice")
        {
            if (!entry.relation || *entry.relation != syntax::RelationOperator::Assign
                || !entry.value || entry.value->kind != NodeKind::Block || entry.value->entries.empty())
            {
                success = Error(diagnostics, "native_binding.choice_block_required",
                    "weighted Effect choice requires a nonempty block", entry.span) && success;
                continue;
            }
            AlgorithmSemanticEffectBlock choice;
            choice.scope.root = kernel::AlgorithmSemanticScopeRootKind::Current;
            choice.scope.sourceSpan = parser::ConvertSyntaxSpan(entry.span);
            choice.sourceSpan = choice.scope.sourceSpan;
            choice.selectionStream = kernel::StableRngStreamId(Property(*declaration, "rng_stream"));
            const auto requiredType = Property(*declaration, "scope_type");
            if (!requiredType.empty()) choice.scope.requiredEntityType = kernel::StableEntityTypeId(requiredType);
            std::uint64_t total = 0;
            bool choiceSuccess = true;
            for (const auto& branch : entry.value->entries)
            {
                std::uint64_t weight = 0;
                const auto text = branch.key ? branch.key->text : std::string_view{""};
                const auto parsed = std::from_chars(text.data(), text.data() + text.size(), weight);
                if (text.empty() || parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size()
                    || !branch.relation || *branch.relation != syntax::RelationOperator::Assign
                    || !branch.value || branch.value->kind != NodeKind::Block)
                {
                    choiceSuccess = Error(diagnostics, "native_binding.choice_weight_invalid",
                        "weighted branches require unsigned integer keys and assigned Effect blocks", branch.span) && choiceSuccess;
                    continue;
                }
                if (weight > std::numeric_limits<std::uint64_t>::max() - total)
                {
                    choiceSuccess = Error(diagnostics, "native_binding.choice_weight_overflow",
                        "weighted Effect choice total overflows", branch.key->span) && choiceSuccess;
                    continue;
                }
                total += weight;
                AlgorithmSemanticEffectBlock body;
                body.scope.root = kernel::AlgorithmSemanticScopeRootKind::Current;
                body.scope.sourceSpan = parser::ConvertSyntaxSpan(branch.span);
                body.sourceSpan = body.scope.sourceSpan;
                const auto bodySuccess = BindEffects(*branch.value, document, layout, body, diagnostics, nullptr, depth + 1);
                choiceSuccess = bodySuccess && choiceSuccess;
                choice.weights.push_back(weight);
                choice.blocks.push_back(std::move(body));
            }
            if (choiceSuccess && total == 0)
                choiceSuccess = Error(diagnostics, "native_binding.choice_weight_empty",
                    "weighted Effect choice total must be positive", entry.span);
            success = choiceSuccess && success;
            if (choiceSuccess)
            {
                output.sequence.push_back({AlgorithmSemanticEffectBlock::StepKind::Block, output.blocks.size()});
                output.blocks.push_back(std::move(choice));
            }
            continue;
        }
        if (declaration->role == "effect_filter")
        {
            if (output.trigger || !entry.relation
                || *entry.relation != syntax::RelationOperator::Assign
                || !entry.value
                || entry.value->kind != NodeKind::Block)
            {
                success = Error(
                    diagnostics, "native_binding.effect_filter_invalid",
                    "Effect filter must be a unique block", entry.span
                ) && success;
                continue;
            }
            output.trigger.emplace();
            output.trigger->kind = kernel::AlgorithmSemanticPredicateKind::And;
            output.trigger->sourceSpan = parser::ConvertSyntaxSpan(entry.span);
            for (const Entry& child : entry.value->entries)
            {
                AlgorithmSemanticPredicate bound;
                const bool childSuccess = BindPredicate(
                    parser::BuildNativePredicate(child, layout),
                    document, layout, bound, diagnostics, depth + 1
                );
                success = childSuccess && success;
                if (childSuccess)
                    output.trigger->children.push_back(std::move(bound));
            }
            continue;
        }
        if (declaration->role == "effect_scope")
        {
            if (!entry.relation
                || *entry.relation != syntax::RelationOperator::Assign
                || !entry.value || entry.value->kind != NodeKind::Block)
            {
                success = Error(
                    diagnostics, "native_binding.effect_scope_block_required",
                    "Effect Scope requires a block", entry.span
                ) && success;
                continue;
            }
            AlgorithmSemanticEffectBlock nested;
            nested.sourceSpan = parser::ConvertSyntaxSpan(entry.span);
            const bool scopeSuccess = Scope(
                *declaration, nested.scope, diagnostics
            );
            nested.scope.sourceSpan = nested.sourceSpan;
            for (auto& step : nested.scope.steps) step.sourceSpan = nested.sourceSpan;
            const bool bodySuccess = BindEffects(
                *entry.value, document, layout, nested, diagnostics,
                nullptr, depth + 1
            );
            success = scopeSuccess && bodySuccess && success;
            if (scopeSuccess && bodySuccess)
            {
                output.sequence.push_back({
                    AlgorithmSemanticEffectBlock::StepKind::Block,
                    output.blocks.size()
                });
                output.blocks.push_back(std::move(nested));
            }
            continue;
        }
        NativeArguments arguments;
        if (!ReadArguments(entry, *declaration, layout.caseInsensitive, arguments, diagnostics))
        {
            success = false;
            continue;
        }
        kernel::AlgorithmSemanticEffect effect;
        const std::string operation = Property(*declaration, "operation");
        if (operation == "set_mechanism_field")
            effect.kind = kernel::AlgorithmSemanticEffectKind::SetMechanismField;
        else if (operation == "add_mechanism_field")
            effect.kind = kernel::AlgorithmSemanticEffectKind::AddMechanismField;
        else if (operation == "set_component_field" || operation == "add_component_field"
            || operation == "set_component_object_member" || operation == "erase_component_object_member"
            || operation == "add_component_object_member")
        {
            effect.kind = kernel::AlgorithmSemanticEffectKind::SetComponentField;
            effect.component = kernel::StableComponentTypeId(
                Property(*declaration, "component")
            );
        }
        else
        {
            success = Error(
                diagnostics, "native_binding.effect_operation_unknown",
                "unknown Effect operation: " + operation,
                declaration->declarationSpan
            ) && success;
            continue;
        }
        effect.fieldName = Property(*declaration, "field");
        effect.targetContext = Property(*declaration, "target");
        if (effect.fieldName.empty()
            || (effect.kind
                    == kernel::AlgorithmSemanticEffectKind::SetComponentField
                && Property(*declaration, "component").empty()))
        {
            success = Error(
                diagnostics, "native_binding.effect_contract_invalid",
                "field Effect contract is missing a field or component",
                declaration->declarationSpan
            ) && success;
            continue;
        }
        if (operation == "add_component_object_member")
            effect.operand = ObjectIncrement(*declaration, std::move(arguments), entry.span);
        else if (operation == "set_component_object_member")
        {
            kernel::MechanismValue member;
            if (arguments.value) member = std::move(*arguments.value);
            else if (!ParseScalarValue(Property(*declaration, "member_value"), Property(*declaration, "member_type"), member))
            {
                success = Error(diagnostics, "native_binding.effect_contract_invalid",
                    "Object member value does not match its declared type", declaration->declarationSpan) && success;
                continue;
            }
            effect.operand = ObjectOperation(*declaration, kernel::AlgorithmSemanticExpressionKind::ObjectSet,
                std::move(arguments.argument), entry.span, std::move(member));
        }
        else if (operation == "erase_component_object_member")
            effect.operand = ObjectOperation(*declaration, kernel::AlgorithmSemanticExpressionKind::ObjectErase,
                std::move(arguments.argument), entry.span);
        else effect.operand = operation == "add_component_field"
                ? ComponentIncrement(*declaration, std::move(arguments.argument), entry.span)
                : Constant(std::move(arguments.argument), entry.span);
        effect.sourceSpan = parser::ConvertSyntaxSpan(entry.span);
        const auto scopeRole = Property(*declaration, "scope_role");
        const auto scopeType = Property(*declaration, "scope_type");
        if (!scopeRole.empty() || !scopeType.empty())
        {
            AlgorithmSemanticEffectBlock scoped;
            scoped.scope.root = scopeRole.empty()
                ? kernel::AlgorithmSemanticScopeRootKind::Current
                : kernel::AlgorithmSemanticScopeRootKind::Role;
            scoped.scope.role = scopeRole;
            if (!scopeType.empty())
                scoped.scope.requiredEntityType = kernel::StableEntityTypeId(scopeType);
            scoped.scope.sourceSpan = effect.sourceSpan;
            scoped.sourceSpan = effect.sourceSpan;
            scoped.effects.push_back(std::move(effect));
            output.sequence.push_back({AlgorithmSemanticEffectBlock::StepKind::Block, output.blocks.size()});
            output.blocks.push_back(std::move(scoped));
            continue;
        }
        output.sequence.push_back({
            AlgorithmSemanticEffectBlock::StepKind::Effect,
            output.effects.size()
        });
        output.effects.push_back(std::move(effect));
    }
    return success;
}

}

bool BindNativeSourceDocument(
    const parser::NativeSourceDocument& document,
    std::vector<BoundNativeInteraction>& output,
    parser::DiagnosticBag& diagnostics
)
{
    output.clear();
    if (!document.structured)
    {
        const syntax::SourceSpan sourceSpan = document.syntax.tokens.empty()
            ? syntax::SourceSpan{}
            : document.syntax.tokens.front().span;
        Error(
            diagnostics,
            "native_binding.structure_unavailable",
            "native source cannot be semantically bound without a complete syntax tree",
            sourceSpan
        );
        return false;
    }
    bool success = true;
    for (const NativeOperatorDeclaration& declaration : document.operators)
    {
        success = ValidateDeclaration(declaration, diagnostics) && success;
    }
    if (!success) return false;
    std::vector<BoundNativeInteraction> bound;
    for (const parser::NativeInteraction& interaction : document.interactions)
    {
        BoundNativeInteraction item;
        item.identity = interaction.identity;
        item.identityNamespace = interaction.layout.identityNamespace;
        item.source = interaction.entry;
        if (!item.identityNamespace.empty())
        {
            std::size_t identityFields = 0;
            if (interaction.layout.identityFromKey)
            {
                const auto& key = *interaction.entry->key;
                item.identity = key.kind == syntax::TokenKind::QuotedString
                    ? syntax::DecodeQuotedString(key.text) : std::string(key.text);
                identityFields = 1;
            }
            else
            {
                for (const auto& field : interaction.entry->value->entries)
                    if (field.key && KeyEquals(field.key->text, interaction.layout.identityField,
                            interaction.layout.caseInsensitive)) ++identityFields;
            }
            if (identityFields != 1 || item.identity.empty())
            {
                success = Error(diagnostics, "native_binding.interaction_identity_invalid",
                    "registered interaction requires exactly one nonempty identity", interaction.entry->span);
                continue;
            }
        }
        if (!interaction.layout.subjectEntityType.empty())
        {
            item.subject.emplace();
            item.subject->kind =
                kernel::AlgorithmSemanticScopeSubjectKind::Entity;
            item.subject->referenceKind =
                kernel::MechanismReferenceKind::Entity;
            item.subject->referenceType = kernel::StableEntityTypeId(
                interaction.layout.subjectEntityType
            ).value;
            for (const auto& declaration : interaction.layout.contextRoles)
            {
                kernel::AlgorithmSemanticContextRole role;
                role.schema.name = declaration.name;
                role.schema.referenceKind = kernel::MechanismReferenceKind::Entity;
                role.schema.referenceType = kernel::StableEntityTypeId(declaration.entityType).value;
                role.schema.minimumCount = declaration.cardinality == "exactly_one" ? 1 : 0;
                if (declaration.cardinality == "many") role.schema.maximumCount.reset();
                role.missing = declaration.missing == "missing"
                    ? kernel::AlgorithmSemanticRoleMissingPolicy::Missing
                    : declaration.missing == "empty"
                        ? kernel::AlgorithmSemanticRoleMissingPolicy::Empty
                        : kernel::AlgorithmSemanticRoleMissingPolicy::Fault;
                role.sourceSpan = declaration.sourceSpan;
                item.subject->roles.push_back(std::move(role));
            }
        }
        for (const parser::NativeInteractionField& field : interaction.fields)
        {
            BoundNativeField result;
            result.role = field.role;
            result.source = field.entry;
            bool fieldSuccess = true;
            if (field.role == parser::NativeInteractionFieldRole::Predicate)
            {
                for (const auto& name : interaction.layout.predicateFields)
                {
                    if (field.entry->key && KeyEquals(field.entry->key->text, name,
                            interaction.layout.caseInsensitive))
                    {
                        result.identity = name;
                        break;
                    }
                }
                result.predicate.emplace();
                fieldSuccess = field.predicate
                    ? BindPredicate(
                        *field.predicate, document, interaction.layout,
                        *result.predicate, diagnostics
                    )
                    : Error(
                        diagnostics, "native_binding.predicate_missing",
                        "declared predicate field has no syntax",
                        field.entry->span
                    );
            }
            else if (field.role == parser::NativeInteractionFieldRole::Effect
                || field.role == parser::NativeInteractionFieldRole::Choice)
            {
                auto choiceData = interaction.choiceDataFields;
                if (field.role == parser::NativeInteractionFieldRole::Choice)
                {
                    fieldSuccess = ReadChoiceIdentity(*field.entry, interaction.layout,
                        result.identity, diagnostics);
                    choiceData.push_back(interaction.layout.choiceIdentityField);
                }
                result.effect.emplace();
                result.effect->scope.root =
                    kernel::AlgorithmSemanticScopeRootKind::Subject;
                result.effect->sourceSpan =
                    parser::ConvertSyntaxSpan(field.entry->span);
                fieldSuccess = fieldSuccess && (field.entry->relation
                    && *field.entry->relation
                        == syntax::RelationOperator::Assign
                    && field.entry->value
                    ? BindEffects(
                        *field.entry->value, document, interaction.layout,
                        *result.effect, diagnostics,
                        field.role == parser::NativeInteractionFieldRole::Choice
                            ? &choiceData : nullptr
                    )
                    : Error(
                        diagnostics, "native_binding.effect_missing",
                        "declared Effect field requires an assigned block",
                        field.entry->span
                    ));
            }
            if (field.entry->key && std::any_of(interaction.layout.commitPredicateFields.begin(),
                    interaction.layout.commitPredicateFields.end(), [&](const auto& name) {
                        return KeyEquals(field.entry->key->text, name, interaction.layout.caseInsensitive);
                    }))
            {
                if (!result.predicate || std::any_of(item.commitPredicateIndices.begin(), item.commitPredicateIndices.end(),
                        [&](std::size_t index) { return KeyEquals(item.fields[index].identity, result.identity, interaction.layout.caseInsensitive); }))
                    fieldSuccess = Error(diagnostics, "native_binding.commit_predicate_invalid",
                        "each commit_predicate must name exactly one declared predicate field", field.entry->span);
                else item.commitPredicateIndices.push_back(item.fields.size());
            }
            if (fieldSuccess && result.predicate)
                GuardPredicate(*result.predicate, interaction.layout.subjectGuardComponent,
                    interaction.layout.subjectGuardField, parser::ConvertSyntaxSpan(interaction.entry->span));
            success = fieldSuccess && success;
            item.fields.push_back(std::move(result));
        }
        if (!interaction.layout.unguardedInvocationField.empty())
        {
            const Entry* marker = nullptr;
            bool validMarker = true;
            for (const auto& field : interaction.fields)
            {
                if (!field.entry->key || !KeyEquals(field.entry->key->text,
                        interaction.layout.unguardedInvocationField, interaction.layout.caseInsensitive)) continue;
                if (marker || field.role != parser::NativeInteractionFieldRole::Data
                    || !field.entry->relation || *field.entry->relation != syntax::RelationOperator::Assign
                    || !field.entry->value || field.entry->value->kind != NodeKind::Scalar)
                {
                    validMarker = false;
                    success = Error(diagnostics, "native_binding.invocation_marker_invalid",
                        "invocation marker must be a unique assigned scalar data field", field.entry->span) && success;
                }
                marker = field.entry;
            }
            if (validMarker && marker && item.commitPredicateIndices.empty()
                && interaction.layout.commitPredicateFields.size() == 1)
            {
                const auto& token = marker->value->scalar;
                const std::string value = token.kind == syntax::TokenKind::QuotedString
                    ? syntax::DecodeQuotedString(token.text) : std::string(token.text);
                if (value == interaction.layout.unguardedInvocationValue)
                {
                    item.unguardedInvocation.emplace();
                    item.unguardedInvocation->kind = kernel::AlgorithmSemanticPredicateKind::Literal;
                    item.unguardedInvocation->literal = true;
                    item.unguardedInvocation->sourceSpan = parser::ConvertSyntaxSpan(marker->span);
                }
            }
        }
        if (item.commitPredicateIndices.size() != interaction.layout.commitPredicateFields.size()
            && !item.unguardedInvocation)
            success = Error(diagnostics, "native_binding.commit_predicate_missing",
                "declared commit_predicate field is absent from the interaction", interaction.entry->span);
        success = ValidateChoiceIdentities(item, diagnostics) && success;
        bound.push_back(std::move(item));
    }
    if (success) output = std::move(bound);
    return success;
}

bool ResolveNativeInteractionPredicates(
    std::vector<BoundNativeInteraction>& interactions,
    const kernel::FrozenRuntimeCatalog& catalog,
    parser::DiagnosticBag& diagnostics
)
{
    for (auto& interaction : interactions)
        for (auto& field : interaction.fields)
            field.resolvedPredicate.reset();
    auto resolved = interactions;
    bool success = true;
    for (auto& interaction : resolved)
    {
        for (auto& field : interaction.fields)
        {
            if (!field.predicate) continue;
            if (!interaction.subject)
            {
                diagnostics.Error("native_binding.subject_required",
                    "native predicate requires an explicitly declared subject type",
                    field.predicate->sourceSpan);
                success = false;
                continue;
            }
            kernel::AlgorithmSemanticBuildReport report;
            field.resolvedPredicate.emplace();
            if (!kernel::ResolveQuerySemanticPredicate(
                    *field.predicate, *interaction.subject, catalog,
                    *field.resolvedPredicate, report))
            {
                for (const auto& issue : report.issues)
                    diagnostics.Error("native_binding.predicate_resolution_failed",
                        issue.message, issue.sourceSpan);
                success = false;
            }
        }
    }
    if (success) interactions = std::move(resolved);
    return success;
}

bool ResolveNativeInteractionEffects(
    std::vector<BoundNativeInteraction>& interactions,
    const kernel::FrozenRuntimeCatalog& catalog,
    parser::DiagnosticBag& diagnostics
)
{
    for (auto& interaction : interactions)
        for (auto& field : interaction.fields)
            field.resolvedEffect.reset();
    auto resolved = interactions;
    bool success = true;
    for (auto& interaction : resolved)
    {
        if (!ValidateChoiceIdentities(interaction, diagnostics))
        {
            success = false;
            continue;
        }
        for (auto& field : interaction.fields)
        {
            if (!field.effect) continue;
            if (!interaction.subject)
            {
                diagnostics.Error("native_binding.subject_required",
                    "native Effect requires an explicitly declared subject type",
                    field.effect->sourceSpan);
                success = false;
                continue;
            }
            kernel::AlgorithmSemanticBuildReport report;
            field.resolvedEffect.emplace();
            if (!kernel::ResolveContextSemanticEffects(*field.effect,
                    *interaction.subject, catalog, *field.resolvedEffect, report))
            {
                for (const auto& issue : report.issues)
                    diagnostics.Error("native_binding.effect_resolution_failed",
                        issue.message, issue.sourceSpan);
                success = false;
            }
        }
    }
    if (success) interactions = std::move(resolved);
    return success;
}

std::optional<kernel::AlgorithmSemanticPredicate> NativeCommitPredicate(const BoundNativeInteraction& interaction)
{
    if (!interaction.commitPredicateIndices.empty())
    {
        if (interaction.unguardedInvocation) return std::nullopt;
        kernel::AlgorithmSemanticPredicate predicate;
        predicate.kind = kernel::AlgorithmSemanticPredicateKind::And;
        if (interaction.source) predicate.sourceSpan = parser::ConvertSyntaxSpan(interaction.source->span);
        std::set<std::size_t> indices;
        for (const auto index : interaction.commitPredicateIndices)
        {
            if (index >= interaction.fields.size() || !indices.insert(index).second) return std::nullopt;
            const auto& field = interaction.fields[index];
            if (field.role != parser::NativeInteractionFieldRole::Predicate || !field.predicate) return std::nullopt;
            predicate.children.push_back(*field.predicate);
        }
        if (predicate.children.size() == 1) return predicate.children.front();
        return predicate;
    }
    return interaction.unguardedInvocation;
}

bool ResolveNativeInteractionTransaction(
    const BoundNativeInteraction& interaction,
    std::optional<std::string_view> selectedChoice,
    const kernel::FrozenRuntimeCatalog& catalog,
    kernel::AlgorithmSemanticContextTransaction& output,
    parser::DiagnosticBag& diagnostics
)
{
    output = {};
    if (interaction.commitPredicateIndices.empty() && !interaction.unguardedInvocation)
    {
        diagnostics.Error("native_binding.commit_predicate_required",
            "executable interaction requires an explicitly selected commit_predicate",
            interaction.source ? parser::ConvertSyntaxSpan(interaction.source->span)
                : kernel::AlgorithmSourceSpan{});
        return false;
    }
    const auto predicate = NativeCommitPredicate(interaction);
    if (!predicate)
    {
        diagnostics.Error("native_binding.commit_predicate_invalid",
            "selected commit_predicate must reference an existing predicate field",
            interaction.source ? parser::ConvertSyntaxSpan(interaction.source->span)
                : kernel::AlgorithmSourceSpan{});
        return false;
    }
    kernel::AlgorithmSemanticContextEffects effects;
    if (!ResolveNativeInteractionEffectSequence(interaction, selectedChoice, catalog, effects, diagnostics))
        return false;
    kernel::AlgorithmSemanticBuildReport report;
    if (!kernel::ResolveContextSemanticTransaction(
            *predicate, effects.block,
            effects.subject, catalog, output, report))
    {
        for (const auto& issue : report.issues)
            diagnostics.Error("native_binding.transaction_resolution_failed", issue.message, issue.sourceSpan);
        return false;
    }
    return true;
}

bool BuildNativeInteractionEffectSequence(
    const BoundNativeInteraction& interaction,
    std::optional<std::string_view> selectedChoice,
    kernel::AlgorithmSemanticEffectBlock& output,
    parser::DiagnosticBag& diagnostics
)
{
    output = {};
    if (!ValidateChoiceIdentities(interaction, diagnostics)) return false;
    kernel::AlgorithmSemanticEffectBlock sequence;
    sequence.scope.root = kernel::AlgorithmSemanticScopeRootKind::Subject;
    if (interaction.source)
        sequence.sourceSpan = parser::ConvertSyntaxSpan(interaction.source->span);
    if (!interaction.subject)
    {
        diagnostics.Error("native_binding.subject_required",
            "native Effect sequence requires an explicitly declared subject type",
            sequence.sourceSpan);
        return false;
    }
    const bool hasChoices = std::any_of(interaction.fields.begin(), interaction.fields.end(),
        [](const BoundNativeField& field) {
            return field.role == parser::NativeInteractionFieldRole::Choice;
        });
    const auto selected = std::find_if(interaction.fields.begin(), interaction.fields.end(),
        [&selectedChoice](const BoundNativeField& field) {
            return selectedChoice && field.role == parser::NativeInteractionFieldRole::Choice
                && field.identity == *selectedChoice;
        });
    if ((!selectedChoice && hasChoices)
        || (selectedChoice && selected == interaction.fields.end()))
    {
        diagnostics.Error("native_binding.choice_required",
            "native Effect sequence requires an explicit valid choice identity",
            sequence.sourceSpan);
        return false;
    }
    const auto append = [&sequence, &diagnostics](const BoundNativeField& field) {
        if (!field.effect)
        {
            diagnostics.Error("native_binding.effect_missing",
                "native Effect sequence contains an unbound Effect field",
                field.source ? parser::ConvertSyntaxSpan(field.source->span) : sequence.sourceSpan);
            return false;
        }
        sequence.sequence.push_back({
            kernel::AlgorithmSemanticEffectBlock::StepKind::Block, sequence.blocks.size()});
        sequence.blocks.push_back(*field.effect);
        return true;
    };
    for (const auto& field : interaction.fields)
        if (field.role == parser::NativeInteractionFieldRole::Effect && !append(field))
            return false;
    if (selectedChoice && !append(*selected))
        return false;
    output = std::move(sequence);
    return true;
}

bool ResolveNativeInteractionEffectSequence(
    const BoundNativeInteraction& interaction,
    std::optional<std::string_view> selectedChoice,
    const kernel::FrozenRuntimeCatalog& catalog,
    kernel::AlgorithmSemanticContextEffects& output,
    parser::DiagnosticBag& diagnostics
)
{
    output = {};
    kernel::AlgorithmSemanticEffectBlock sequence;
    if (!BuildNativeInteractionEffectSequence(interaction, selectedChoice, sequence, diagnostics))
        return false;
    kernel::AlgorithmSemanticBuildReport report;
    if (!kernel::ResolveContextSemanticEffects(sequence, *interaction.subject,
            catalog, output, report))
    {
        for (const auto& issue : report.issues)
            diagnostics.Error("native_binding.effect_resolution_failed",
                issue.message, issue.sourceSpan);
        return false;
    }
    return true;
}

bool BuildNativeContextProgram(
    const BoundNativeInteraction& interaction,
    kernel::ContextProgramDefinition& output,
    parser::DiagnosticBag& diagnostics
)
{
    output = {};
    const auto span = interaction.source ? parser::ConvertSyntaxSpan(interaction.source->span)
        : kernel::AlgorithmSourceSpan{};
    if (interaction.identityNamespace.empty() || interaction.identity.empty()
        || interaction.identityNamespace.find("::") != std::string::npos
        || interaction.identity.find("::") != std::string::npos
        || !interaction.subject || !NativeCommitPredicate(interaction))
    {
        diagnostics.Error("native_binding.program_contract_invalid",
            "registered interaction requires explicit namespace, identity, subject and commit predicate; '::' is reserved",
            span);
        return false;
    }
    if (!ValidateChoiceIdentities(interaction, diagnostics)) return false;
    kernel::ContextProgramDefinition definition;
    definition.canonicalName = interaction.identityNamespace + "::" + interaction.identity;
    definition.id = kernel::StableContextProgramId(definition.canonicalName);
    definition.subject = *interaction.subject;
    definition.precondition = *NativeCommitPredicate(interaction);
    definition.sourceSpan = span;
    std::set<kernel::ContextPredicateId> predicates;
    for (const auto& field : interaction.fields)
    {
        if (field.role == parser::NativeInteractionFieldRole::Predicate)
        {
            kernel::ContextProgramDefinition::Predicate predicate;
            predicate.name = field.identity;
            predicate.id = kernel::StableContextPredicateId(definition.id, predicate.name);
            if (!field.predicate || predicate.name.empty()
                || predicate.name.find("::") != std::string::npos
                || !predicates.insert(predicate.id).second)
            {
                diagnostics.Error("native_binding.program_contract_invalid",
                    "registered predicate needs a unique declared field identity without reserved '::'",
                    field.source ? parser::ConvertSyntaxSpan(field.source->span) : span);
                return false;
            }
            predicate.predicate = *field.predicate;
            definition.predicates.push_back(std::move(predicate));
            continue;
        }
        if (field.role != parser::NativeInteractionFieldRole::Choice) continue;
        if (field.identity.find("::") != std::string::npos)
        {
            diagnostics.Error("native_binding.program_contract_invalid",
                "registered entry identity cannot contain reserved '::'", span);
            return false;
        }
        kernel::ContextEntryDefinition entry;
        entry.name = field.identity;
        entry.id = kernel::StableContextEntryId(definition.id, entry.name);
        if (!BuildNativeInteractionEffectSequence(interaction, entry.name, entry.effects, diagnostics))
            return false;
        definition.entries.push_back(std::move(entry));
    }
    if (definition.entries.empty())
    {
        kernel::ContextEntryDefinition entry;
        if (!BuildNativeInteractionEffectSequence(interaction, std::nullopt, entry.effects, diagnostics))
            return false;
        definition.entries.push_back(std::move(entry));
    }
    output = std::move(definition);
    return true;
}

}
