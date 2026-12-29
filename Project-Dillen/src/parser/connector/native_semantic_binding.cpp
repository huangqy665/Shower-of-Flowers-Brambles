#include "native_semantic_binding.hpp"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <cmath>
#include <deque>
#include <limits>
#include <regex>
#include <set>
#include <string_view>
#include <tuple>
#include <utility>

#include "diagnostic.hpp"
#include "authoring_parser.hpp"
#include "native_assembly_binding.hpp"
#include "source_identity.hpp"
#include "mechanism_ids.hpp"

namespace dillen::authoring {

class NativeSemanticBindingCache
{
public:
    std::set<const parser::NativeOperatorDeclaration*> contracts;
    std::set<const parser::NativeOperatorTable*> validatedTables;
    std::map<const parser::NativeOperatorTable*, std::vector<const parser::NativeOperatorDeclaration*>> effectProjections;
    std::map<const parser::NativeOperatorDeclaration*, std::string> effectParents;
    using EffectKey = std::tuple<const syntax::Node*, const parser::NativeOperatorLibraries*, std::string, std::string>;
    std::map<EffectKey, std::shared_ptr<const kernel::AlgorithmSemanticEffectTemplate>> effects;
    std::map<const syntax::Node*, kernel::AlgorithmSemanticPredicate> predicates;
    std::map<const syntax::Node*, kernel::AlgorithmSemanticScope> scopes;
    std::set<const syntax::Node*> compiling;
    std::vector<std::shared_ptr<const parser::NativeLayoutSyntax>> owners;
    std::vector<parser::NativeOperatorTableRef> tables;
    std::map<const parser::NativeOperatorLibraries*, std::shared_ptr<const parser::NativeOperatorLibraries>> libraries;
};

std::shared_ptr<NativeSemanticBindingCache> CreateNativeSemanticBindingCache()
{
    return std::make_shared<NativeSemanticBindingCache>();
}

namespace {

using parser::NativeOperatorDeclaration;
using syntax::Entry;
using syntax::Node;
using syntax::NodeKind;
using kernel::AlgorithmSemanticEffectBlock;
using kernel::AlgorithmSemanticPredicate;

struct NativeRoleArgument
{
    std::string role;
    std::string context;
    kernel::ComponentTypeId component;
    std::string field;
};

void BindBodyArgument(AlgorithmSemanticPredicate& predicate, const kernel::MechanismValue& argument,
    const kernel::AlgorithmSourceSpan& span, const kernel::MechanismValue* value,
    const NativeRoleArgument* role);

std::shared_ptr<const kernel::AlgorithmSemanticEffectTemplate> CompileEffectTemplate(
    const NativeOperatorDeclaration& declaration, parser::DiagnosticBag& diagnostics,
    NativeSemanticBindingCache& cache,
    std::shared_ptr<const parser::NativeOperatorLibraries> libraries = {});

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
    parser::SourceSpan span
)
{
    diagnostics.Error(
        std::move(code),
        std::move(message),
        span
    );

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

bool ReadChoiceScale(const NativeOperatorDeclaration& declaration, std::uint32_t& scale)
{
    const auto text = Property(declaration, "probability_scale");
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), scale);
    return parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size() && scale > 0;
}

bool ValidateDeclaration(
    const NativeOperatorDeclaration& declaration,
    parser::DiagnosticBag& diagnostics,
    bool parseBody = true,
    NativeSemanticBindingCache* cache = nullptr
)
{
    const std::string& role = declaration.role;
    if (role == "interaction_metadata" || declaration.metadata)
    {
        if (role != "interaction_metadata" || !declaration.metadata || declaration.properties.size() != 2
            || declaration.effectBody || declaration.predicateBody || declaration.afterAssembly
            || !declaration.scopePaths.empty() || !declaration.argumentRoles.empty())
            return Error(diagnostics, "native_binding.metadata_profile_invalid",
                "interaction_metadata requires only a named metadata_body", declaration.declarationSpan);
        return true;
    }
    if (role == "effect_context")
    {
        if (declaration.properties.size() != 5 || declaration.effectBody || declaration.predicateBody
            || declaration.afterAssembly || !declaration.scopePaths.empty() || !declaration.argumentRoles.empty()
            || Property(declaration, "parent").empty() || Property(declaration, "child").empty()
            || Property(declaration, "outside") != "report_inactive")
            return Error(diagnostics, "native_binding.effect_context_invalid",
                "effect context requires parent, child and outside = report_inactive", declaration.declarationSpan);
        return true;
    }
    if (role == "effect_projection")
    {
        const bool member = declaration.properties.count("members_relation") != 0;
        if (declaration.effectBody || declaration.predicateBody || declaration.afterAssembly
            || !declaration.scopePaths.empty() || !declaration.argumentRoles.empty()
            || Property(declaration, "target_type").empty()
            || (member ? declaration.properties.size() != 4 || Property(declaration, "members_relation").empty()
                       : declaration.properties.size() != 5 || Property(declaration, "subject_type").empty()
                           || Property(declaration, "role_name").empty()))
            return Error(diagnostics, "native_binding.effect_projection_invalid",
                "effect projection requires a target type and either a member relation or a subject type and role",
                declaration.declarationSpan);
        return true;
    }
    if (declaration.properties.count("subject_members_relation")
        && (role != "predicate" || Property(declaration, "subject_members_relation").empty()))
        return Error(diagnostics, "native_binding.predicate_contract_invalid",
            "subject_members_relation requires a nonempty predicate relation", declaration.declarationSpan);
    if ((declaration.properties.count("redirect_subject_type") || declaration.properties.count("redirect_role"))
        && (role != "predicate" || Property(declaration, "redirect_subject_type").empty()
            || Property(declaration, "redirect_role").empty()))
        return Error(diagnostics, "native_binding.predicate_contract_invalid",
            "predicate redirection needs a subject type and a context role", declaration.declarationSpan);
    if (Property(declaration, "operation") == "instantiate_assembly")
    {
        std::set<std::string> properties = {"name", "role", "operation", "argument_type",
            "assembly_binding", "prototype", "counter_role", "counter_component", "counter_field"};
        if (Property(declaration, "missing_file") == "report") properties.insert("missing_file");
        if (Property(declaration, "unkeyed") == "report") properties.insert("unkeyed");
        if (Property(declaration, "duplicate_fields") == "last") properties.insert("duplicate_fields");
        if (Property(declaration, "missing_leaf_reference") == "report") properties.insert("missing_leaf_reference");
        if (declaration.predicateBody) properties.insert("scope_type");
        if (role != "effect" || Property(declaration, "argument_type") != "string"
            || declaration.effectBody || !declaration.scopePaths.empty()
            || (declaration.predicateBody && !declaration.syntaxOwner) || !declaration.argumentRoles.empty()
            || std::any_of(declaration.properties.begin(), declaration.properties.end(), [&](const auto& property) {
                return !properties.count(property.first) || property.second.empty();
            }) || declaration.properties.size() != properties.size())
            return Error(diagnostics, "native_binding.assembly_contract_invalid",
                "assembly instantiation requires an explicit binding, prototype and counter role/Component/field", declaration.declarationSpan);
        if (declaration.predicateBody && parseBody && (!cache || !cache->predicates.count(declaration.predicateBody)))
        {
            AlgorithmSemanticPredicate predicate;
            if (!ParseSemanticPredicateNode(*declaration.predicateBody, predicate, diagnostics)) return false;
            if (cache) cache->predicates.emplace(declaration.predicateBody, std::move(predicate));
        }
        return true;
    }
    if (declaration.afterAssembly)
        return Error(diagnostics, "native_binding.assembly_after_invalid",
            "after_assembly is only valid for instantiate_assembly", declaration.declarationSpan);
    if (Property(declaration, "operation") == "report_unknown_alternative")
    {
        const auto type = Property(declaration, "argument_type");
        if (role != "predicate" || declaration.properties.size() != 5
            || declaration.effectBody || declaration.predicateBody || !declaration.scopePaths.empty()
            || !declaration.argumentRoles.empty() || Property(declaration, "argument_field").empty()
            || (type != "integer" && type != "decimal" && type != "boolean" && type != "string"))
            return Error(diagnostics, "native_binding.alternative_invalid",
                "reported alternative requires a single typed parameter", declaration.declarationSpan);
        return true;
    }
    const bool hasArgumentIdentity = declaration.properties.count("argument_component")
        || declaration.properties.count("argument_identity_field");
    if ((!declaration.argumentRoles.empty() || hasArgumentIdentity)
        && (declaration.argumentRoles.empty() || Property(declaration, "argument_component").empty()
            || Property(declaration, "argument_identity_field").empty()
            || Property(declaration, "argument_type") != "string"
            || (role != "predicate" && role != "effect")
            || (role == "effect" && !declaration.effectBody)
            || (role == "predicate" && !Property(declaration, "operation").empty()
                && Property(declaration, "operation") != "related_field")))
        return Error(diagnostics, "native_binding.argument_role_invalid",
            "role arguments require String identity fields and a field predicate or Effect body", declaration.declarationSpan);
    const auto argumentPattern = Property(declaration, "argument_pattern");
    if (declaration.properties.count("argument_pattern"))
    {
        if ((role != "effect" && role != "predicate") || argumentPattern.empty() || !Property(declaration, "argument_field").empty())
            return Error(diagnostics, "native_binding.effect_contract_invalid",
                "argument_pattern requires a scalar predicate or Effect declaration", declaration.declarationSpan);
        try { const std::regex pattern(argumentPattern); }
        catch (const std::regex_error&)
        {
            return Error(diagnostics, "native_binding.scope_key_pattern_invalid",
                "argument_pattern must be a valid ECMAScript regular expression", declaration.declarationSpan);
        }
    }
    if (declaration.predicateBody)
    {
        const auto type = Property(declaration, "argument_type");
        const auto argumentField = Property(declaration, "argument_field");
        const auto valueField = Property(declaration, "value_field");
        const auto valueType = Property(declaration, "value_type");
        const bool truncate = declaration.properties.count("argument_rounding") != 0;
        if (truncate && (Property(declaration, "argument_rounding") != "truncate"
            || type != "decimal" || !argumentField.empty()))
            return Error(diagnostics, "native_binding.predicate_contract_invalid",
                "argument_rounding = truncate requires a scalar decimal predicate", declaration.declarationSpan);
        if (declaration.properties.count("reported_word_value"))
        {
            kernel::MechanismValue fallback;
            if ((!truncate && (type != "integer" || argumentPattern.empty())) || !argumentField.empty()
                || !ParseScalarValue(Property(declaration, "reported_word_value"), "integer", fallback))
                return Error(diagnostics, "native_binding.predicate_contract_invalid",
                    "reported_word_value requires a patterned integer or truncated decimal predicate and an integer fallback",
                    declaration.declarationSpan);
        }
        if (role != "predicate" || declaration.effectBody || !declaration.syntaxOwner || !declaration.scopePaths.empty()
            || (type != "string" && type != "integer" && type != "decimal" && type != "boolean")
            || (declaration.properties.count("identity_effect") && (type != "boolean"
                || Property(declaration, "identity_effect").empty() || !argumentField.empty()
                || declaration.properties.count("redirect_role")))
            || (declaration.properties.count("argument_field") && argumentField.empty())
            || (declaration.properties.count("value_field") && valueField.empty())
            || (declaration.properties.count("value_type") && valueType.empty())
            || (valueField.empty() != valueType.empty())
            || (!valueField.empty() && (argumentField.empty() || KeyEquals(argumentField, valueField, true)
                || (valueType != "integer" && valueType != "decimal" && valueType != "boolean" && valueType != "string")))
            || std::any_of(declaration.properties.begin(), declaration.properties.end(), [](const auto& property) {
                return property.first != "name" && property.first != "role" && property.first != "argument_type"
                    && property.first != "argument_field" && property.first != "value_field" && property.first != "value_type"
                    && property.first != "redirect_subject_type" && property.first != "redirect_role"
                    && property.first != "subject_members_relation"
                    && property.first != "identity_effect" && property.first != "reported_word_value"
                    && property.first != "argument_rounding"
                    && property.first != "argument_pattern" && property.first != "argument_component" && property.first != "argument_identity_field";
            })) return Error(diagnostics, "native_binding.predicate_contract_invalid", "predicate body requires a typed argument without flat properties", declaration.declarationSpan);
        if (!parseBody) return true;
        if (cache && cache->predicates.count(declaration.predicateBody)) return true;
        AlgorithmSemanticPredicate predicate;
        if (!ParseSemanticPredicateNode(*declaration.predicateBody, predicate, diagnostics)) return false;
        if (cache) cache->predicates.emplace(declaration.predicateBody, std::move(predicate));
        return true;
    }
    if (declaration.effectBody && role == "effect_scope")
    {
        AlgorithmSemanticEffectBlock prefix;
        if (declaration.scopePaths.empty() || !ParseSemanticEffectBlockNode(*declaration.effectBody, prefix, diagnostics)
            || prefix.effects.size() != 1 || prefix.effects.front().kind != kernel::AlgorithmSemanticEffectKind::SampleInteger
            || prefix.sequence.size() != 1 || !prefix.blocks.empty() || prefix.selectionStream)
            return Error(diagnostics, "native_binding.scope_sample_invalid",
                "sampled Effect Scope requires a path preceded by one sample_integer", declaration.declarationSpan);
    }
    else if (declaration.effectBody)
    {
        const auto argumentType = Property(declaration, "argument_type");
        const auto argumentCase = Property(declaration, "argument_case");
        const auto argumentField = Property(declaration, "argument_field");
        const auto valueField = Property(declaration, "value_field");
        const auto valueType = Property(declaration, "value_type");
        const auto alias = Property(declaration, "argument_field_alias");
        if (role != "effect" || !declaration.syntaxOwner || !declaration.scopePaths.empty()
            || ((declaration.properties.count("origin_context") || declaration.properties.count("origin_role"))
                && (Property(declaration, "origin_context").empty() || Property(declaration, "origin_role").empty()))
            || ((declaration.properties.count("report_missing_definition") || declaration.properties.count("argument_definition_prefix")
                    || declaration.properties.count("argument_definition_field"))
                && (argumentType != "string" || !declaration.argumentRoles.empty()
                    || Property(declaration, "report_missing_definition").empty()
                    || Property(declaration, "argument_definition_field").empty()))
            || (declaration.properties.count("argument_field_alias")
                && (argumentField.empty() || alias.empty() || alias == argumentField || alias == valueField))
            || (declaration.properties.count("parameter_duplicates")
                && (argumentField.empty() || Property(declaration, "parameter_duplicates") != "first"))
            || (argumentType != "string" && argumentType != "integer" && argumentType != "decimal" && argumentType != "boolean")
            || (!argumentCase.empty() && (argumentCase != "upper" || argumentType != "string"))
            || (declaration.properties.count("argument_field") && argumentField.empty())
            || (declaration.properties.count("value_field") && valueField.empty())
            || (declaration.properties.count("value_type") && valueType.empty())
            || (valueField.empty() != valueType.empty())
            || (!valueField.empty() && (argumentField.empty() || argumentField == valueField
                || (valueType != "integer" && valueType != "decimal" && valueType != "boolean" && valueType != "string")))
            || std::any_of(declaration.properties.begin(), declaration.properties.end(), [](const auto& property)
                { return property.first != "name" && property.first != "role" && property.first != "argument_type"
                    && property.first != "argument_case" && property.first != "argument_pattern"
                    && property.first != "argument_component" && property.first != "argument_identity_field"
                    && property.first != "argument_field_alias" && property.first != "parameter_duplicates"
                    && property.first != "origin_context" && property.first != "origin_role"
                    && property.first != "report_missing_definition" && property.first != "argument_definition_prefix"
                    && property.first != "argument_definition_field"
                    && property.first != "argument_field" && property.first != "value_field" && property.first != "value_type"; }))
            return Error(diagnostics, "native_binding.effect_contract_invalid",
                "Effect body requires typed declared arguments and cannot mix operation or Scope properties", declaration.declarationSpan);
        if (!parseBody) return true;
        NativeSemanticBindingCache localCache;
        return static_cast<bool>(CompileEffectTemplate(declaration, diagnostics, cache ? *cache : localCache));
    }
    if (!declaration.scopePaths.empty())
    {
        if ((role != "predicate_scope" && role != "effect_scope") || !declaration.syntaxOwner
            || (role == "effect_scope" && (declaration.scopePaths.size() != 1
                || declaration.properties.count("quantifier")))
            || (!Property(declaration, "quantifier").empty() && Property(declaration, "quantifier") != "exists")
            || std::any_of(declaration.properties.begin(), declaration.properties.end(), [](const auto& property)
                { return property.first != "name" && property.first != "role" && property.first != "quantifier"
                    && property.first != "carry_origin"; })
            || (declaration.properties.count("carry_origin")
                && (role != "effect_scope" || Property(declaration, "carry_origin") != "yes")))
            return Error(diagnostics, "native_binding.scope_path_invalid",
                "Scope paths require predicate_scope/exists or one effect_scope path without flat properties", declaration.declarationSpan);
        for (const auto& path : declaration.scopePaths)
        {
            if (path.empty() || path.size() > 64)
                return Error(diagnostics, "native_binding.scope_path_invalid", "Scope path must contain 1 to 64 scopes", declaration.declarationSpan);
            for (const auto* node : path)
            {
                kernel::AlgorithmSemanticScope scope;
                if (!node) return false;
                if (cache && cache->scopes.count(node)) continue;
                if (!ParseSemanticScopeNode(*node, scope, diagnostics)) return false;
                if (cache) cache->scopes.emplace(node, std::move(scope));
            }
        }
        return true;
    }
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
    const std::set<std::string> common = {"name", "role", "scope_type", "argument_pattern",
        "argument_component", "argument_identity_field"};
    const std::set<std::string> predicateProperties = {
        "redirect_subject_type", "redirect_role", "subject_members_relation", "guard_scope",
        "argument_type", "argument_field", "value_field", "value_type", "decimal_places", "field_source", "component", "field", "compare", "assignment_compare", "operation", "scope_role", "relation", "direction", "member_key", "guard_component", "guard_field"
    };
    const std::set<std::string> effectProperties = {
        "argument_type", "argument_field", "value_field", "value_type", "decimal_places", "operation", "component", "field", "target", "scope_role", "member_type", "member_value", "missing_member_value"
    };
    const std::set<std::string> scopeProperties = {
        "root", "role_name", "relation", "direction", "filter_component", "filter_field",
        "query_type", "key_pattern", "key_type", "key_case", "identity_component", "identity_field",
        "key_definition_type", "key_definition_prefix", "key_definition_field", "key_definition_encoding"
    };
    const std::set<std::string> choiceProperties = {
        "rng_stream", "weight_type", "probability_field", "probability_scale", "cumulative_boundary"};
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
            || (role == "effect_scope" && (property.first == "members_relation" || property.first == "members_direction"
                || property.first == "missing_key_pattern" || property.first == "missing_key_scope"
                || property.first == "missing_member_type"))
            || (role == "predicate_scope"
                && (property.first == "quantifier"
                    || property.first == "minimum"
                    || property.first == "maximum" || property.first == "members_relation"
                    || property.first == "members_direction" || property.first == "require_nonempty")))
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
    if (role == "effect_choice" && (declaration.properties.count("probability_field") || declaration.properties.count("probability_scale")))
    {
        std::uint32_t scale = 0;
        if (Property(declaration, "probability_field").empty() || !ReadChoiceScale(declaration, scale))
            return Error(diagnostics, "native_binding.choice_contract_invalid",
                "probability requires a field name and a positive integer scale", declaration.declarationSpan);
    }
    if (role == "effect_choice" && declaration.properties.count("cumulative_boundary"))
    {
        const auto boundary = Property(declaration, "cumulative_boundary");
        if ((boundary != "inclusive" && boundary != "exclusive") || declaration.properties.count("probability_field"))
            return Error(diagnostics, "native_binding.choice_contract_invalid",
                "cumulative_boundary must be inclusive or exclusive on a weighted choice", declaration.declarationSpan);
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
        if (declaration.properties.count("guard_scope") && (Property(declaration, "guard_scope") != "subject"
            || Property(declaration, "guard_component").empty()))
            return Error(diagnostics, "native_binding.guard_invalid",
                "guard_scope requires subject and a declared predicate guard", declaration.declarationSpan);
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
        if (root != "current" && root != "subject" && root != "role" && root != "entity_type")
        {
            diagnostics.Error(
                "native_binding.scope_root_unknown",
                "Scope root must be current, subject, role or entity_type",
                declaration.declarationSpan
            );
            return false;
        }
        if ((root == "entity_type") != !Property(declaration, "query_type").empty())
        {
            diagnostics.Error("native_binding.scope_contract_invalid",
                "query_type is required only for an entity_type Scope", declaration.declarationSpan);
            return false;
        }
        const auto keyPattern = Property(declaration, "key_pattern");
        const auto keyType = Property(declaration, "key_type");
        const auto keyCase = Property(declaration, "key_case");
        const auto definitionType = Property(declaration, "key_definition_type");
        const bool hasDefinition = declaration.properties.count("key_definition_type")
            || declaration.properties.count("key_definition_prefix") || declaration.properties.count("key_definition_field")
            || declaration.properties.count("key_definition_encoding");
        if (hasDefinition && (keyPattern.empty() || definitionType.empty()
                || Property(declaration, "key_definition_prefix").empty()
                || Property(declaration, "key_definition_field").empty()
                || !ValidSourceIdentityEncoding(Property(declaration, "key_definition_encoding"))
                || (!keyCase.empty() && keyCase != "preserve")))
        {
            diagnostics.Error("native_binding.scope_identity_invalid",
                "Definition-selected keys require an explicit type, prefix and identity field without case conversion",
                declaration.declarationSpan);
            return false;
        }
        const bool hasIdentity = declaration.properties.count("identity_component")
            || declaration.properties.count("identity_field") || declaration.properties.count("key_type")
            || declaration.properties.count("key_case");
        if ((!keyPattern.empty() && (root != "entity_type"
                || (keyType != "string" && keyType != "integer")
                || Property(declaration, "identity_component").empty()
                || Property(declaration, "identity_field").empty()
                || !Property(declaration, "relation").empty()
                || (!keyCase.empty() && (keyType != "string"
                    || (keyCase != "upper" && keyCase != "lower" && keyCase != "preserve")))))
            || (keyPattern.empty() && (hasIdentity || declaration.properties.count("key_pattern"))))
        {
            diagnostics.Error("native_binding.scope_identity_invalid",
                "key selection requires an entity_type root, key_pattern, typed identity field and no relation step",
                declaration.declarationSpan);
            return false;
        }
        const auto missingPattern = Property(declaration, "missing_key_pattern");
        if ((declaration.properties.count("missing_key_pattern") || declaration.properties.count("missing_key_scope")
                || declaration.properties.count("missing_member_type"))
            && (definitionType.empty() || missingPattern.empty() || Property(declaration, "missing_key_scope").empty()
                || Property(declaration, "members_relation").empty() || Property(declaration, "missing_member_type").empty()))
            return Error(diagnostics, "native_binding.scope_identity_invalid",
                "missing key fallback requires a Definition, capture pattern, target Scope and member relation/type",
                declaration.declarationSpan);
        if (!keyPattern.empty())
        {
            try
            {
                const std::regex pattern(keyPattern);
                if (!missingPattern.empty() && std::regex(missingPattern).mark_count() != 1)
                    return Error(diagnostics, "native_binding.scope_key_pattern_invalid",
                        "missing_key_pattern must capture one fallback key", declaration.declarationSpan);
            }
            catch (const std::regex_error&)
            {
                diagnostics.Error("native_binding.scope_key_pattern_invalid",
                    "Scope key patterns must be valid ECMAScript regular expressions", declaration.declarationSpan);
                return false;
            }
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
            const auto membersRelation = Property(declaration, "members_relation");
            const auto membersDirection = Property(declaration, "members_direction");
            const auto nonempty = Property(declaration, "require_nonempty");
            if ((!membersRelation.empty() && (keyPattern.empty() || (quantifier != "all" && quantifier != "exists")))
                || (!membersDirection.empty() && (membersRelation.empty()
                    || (membersDirection != "outgoing" && membersDirection != "incoming")))
                || (!nonempty.empty() && (quantifier != "all" || (nonempty != "yes" && nonempty != "no"))))
            {
                diagnostics.Error("native_binding.scope_contract_invalid",
                    "member aggregation requires an all or exists identity Scope; require_nonempty only applies to all",
                    declaration.declarationSpan);
                return false;
            }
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
        if (role == "effect_scope")
        {
            const auto members = Property(declaration, "members_relation");
            const auto memberDirection = Property(declaration, "members_direction");
            if ((!members.empty() && keyPattern.empty()) || (!memberDirection.empty()
                && (members.empty() || (memberDirection != "outgoing" && memberDirection != "incoming"))))
                return Error(diagnostics, "native_binding.scope_contract_invalid",
                    "Effect members require an identity selector and valid member direction", declaration.declarationSpan);
        }
    }
    return true;
}

class NativeEffectExpansion
{
public:
    NativeEffectExpansion(const NativeOperatorDeclaration& declaration, parser::DiagnosticBag& diagnostics,
        NativeSemanticBindingCache& cache,
        std::shared_ptr<const parser::NativeOperatorLibraries> libraries = {})
        : declaration_(declaration), diagnostics_(diagnostics), cache_(cache),
          libraries_(libraries ? std::move(libraries) : declaration.effectLibraries) {}

    bool Parse(AlgorithmSemanticEffectBlock& output)
    {
        return ParseExpanded(output, ParseSemanticEffectBlockNode);
    }

    bool Parse(kernel::AlgorithmSemanticProgram& output)
    {
        return ParseExpanded(output, ParseSemanticProgramNode);
    }

    std::size_t ExpandedCalls() const noexcept { return calls_; }

private:

    bool ParseArgument(const Node& argument, kernel::AlgorithmSemanticExpression& output)
    {
        auto comparison = Block(argument.span);
        Add(*comparison, "left", Clone(argument));
        Add(*comparison, "right", Clone(argument));
        Add(*comparison, "op", Scalar("eq", argument.span));
        auto predicateNode = Form("compare", std::move(comparison));
        AlgorithmSemanticPredicate predicate;
        if (!ParseSemanticPredicateNode(*predicateNode, predicate, diagnostics_)) return false;
        output = std::move(predicate.left);
        return true;
    }

    template <typename Output, typename ParseNode>
    bool ParseExpanded(Output& output, ParseNode parse)
    {
        try
        {
            CollectTokens(*declaration_.effectBody);
            stack_.push_back(declaration_.effectBody);
            auto body = Clone(*declaration_.effectBody);
            const auto expansionErrors = diagnostics_.ErrorCount();
            if (!Expand(*body, "body", 0))
            {
                if (diagnostics_.ErrorCount() == expansionErrors)
                    Error(diagnostics_, "native_binding.apply_effect_callee_invalid",
                        "Semantic body expansion failed without a more specific diagnostic", body->span);
                return false;
            }
            const auto parseErrors = diagnostics_.ErrorCount();
            const auto diagnosticBegin = diagnostics_.All().size();
            if (parse(*body, output, diagnostics_, &templateCalls_))
            {
                return true;
            }
            if (diagnostics_.ErrorCount() == parseErrors)
                Error(diagnostics_, "native_binding.apply_effect_callee_invalid",
                    "Expanded Semantic body parsing failed without a more specific diagnostic", body->span);
            const auto failure = std::find_if(diagnostics_.All().begin() + diagnosticBegin, diagnostics_.All().end(),
                [](const auto& issue) {
                    return issue.severity == parser::DiagnosticSeverity::Error
                        || issue.severity == parser::DiagnosticSeverity::Fatal;
                });
            const auto failureSpan = failure == diagnostics_.All().end()
                ? parser::ConvertSyntaxSpan(body->span) : failure->span;
            for (const auto& site : callSites_)
                if (failureSpan.begin.source == site.definition.begin.source
                    && failureSpan.begin.offset >= site.definition.begin.offset
                    && failureSpan.begin.offset < site.definition.end.offset)
                    diagnostics_.Note("native_binding.apply_effect_call",
                        "Call site importing the rejected Semantic body: " + site.name,
                        parser::ConvertSyntaxSpan(site.call));
            return false;
        }
        catch (const ExpansionLimit& limit)
        {
            return Error(diagnostics_, "native_binding.apply_effect_budget",
                "apply_effect exceeds its syntax depth or work budget (depth="
                    + std::to_string(limit.depth) + ", work=" + std::to_string(limit.work) + ")", limit.span);
        }
    }

    using NodePtr = std::unique_ptr<Node>;
    struct ExpansionLimit { syntax::SourceSpan span; std::size_t depth; std::size_t work; };
    struct ExpansionCallSite
    {
        syntax::SourceSpan definition;
        syntax::SourceSpan call;
        std::string name;
    };
    const NativeOperatorDeclaration& declaration_;
    parser::DiagnosticBag& diagnostics_;
    NativeSemanticBindingCache& cache_;
    std::shared_ptr<const parser::NativeOperatorLibraries> libraries_;
    std::map<std::string, std::shared_ptr<kernel::AlgorithmSemanticTemplateCall>> templateCalls_;
    std::deque<std::string> strings_;
    std::set<std::string> tokens_;
    std::set<const Node*> collectedTokens_;
    std::vector<const Node*> stack_;
    std::vector<ExpansionCallSite> callSites_;
    std::size_t serial_ = 0;
    std::size_t visited_ = 0;
    std::size_t calls_ = 0;

    void Charge(syntax::SourceSpan span, std::size_t depth = 0)
    {
        if (depth > 192 || ++visited_ > 1048576) throw ExpansionLimit{span, depth, visited_};
    }

    std::string_view Keep(std::string text)
    {
        strings_.push_back(std::move(text));
        return strings_.back();
    }

    static std::string Text(const Node& node)
    {
        return node.scalar.kind == syntax::TokenKind::QuotedString
            ? syntax::DecodeQuotedString(node.scalar.text) : std::string(node.scalar.text);
    }

    static const Node* Member(const Node& node, std::string_view name)
    {
        for (const auto& entry : node.entries)
            if (entry.key && entry.key->text == name) return entry.value.get();
        return nullptr;
    }

    void CollectTokens(const Node& node, std::size_t depth = 0)
    {
        if (depth == 0 && !collectedTokens_.insert(&node).second) return;
        Charge(node.span, depth);
        if (node.kind == NodeKind::Scalar) tokens_.insert(Text(node));
        for (const auto& entry : node.entries)
            if (entry.value) CollectTokens(*entry.value, depth + 1);
    }

    std::string Fresh()
    {
        std::string result;
        do { result = "__dillen_apply_" + std::to_string(++serial_); }
        while (!tokens_.insert(result).second);
        return result;
    }

    NodePtr Clone(const Node& source, std::size_t depth = 0)
    {
        Charge(source.span, depth);
        auto result = std::make_unique<Node>();
        result->kind = source.kind;
        result->span = source.span;
        result->scalar = source.scalar;
        for (const auto& entry : source.entries)
        {
            Entry copy;
            copy.key = entry.key;
            copy.relation = entry.relation;
            copy.span = entry.span;
            if (entry.value) copy.value = Clone(*entry.value, depth + 1);
            result->entries.push_back(std::move(copy));
        }
        return result;
    }

    NodePtr Block(syntax::SourceSpan span)
    {
        Charge(span);
        auto result = std::make_unique<Node>();
        result->kind = NodeKind::Block;
        result->span = span;
        return result;
    }

    NodePtr Scalar(std::string text, syntax::SourceSpan span, bool quoted = false)
    {
        Charge(span);
        auto result = std::make_unique<Node>();
        result->span = span;
        result->scalar = {quoted ? syntax::TokenKind::QuotedString : syntax::TokenKind::BareScalar,
            Keep(std::move(text)), span};
        return result;
    }

    void Add(Node& node, std::string key, NodePtr value)
    {
        Entry entry;
        entry.span = value->span;
        entry.key = syntax::Token{syntax::TokenKind::BareScalar, Keep(std::move(key)), value->span};
        entry.relation = syntax::RelationOperator::Assign;
        entry.value = std::move(value);
        node.entries.push_back(std::move(entry));
    }

    NodePtr Form(std::string key, NodePtr value)
    {
        auto result = Block(value->span);
        Add(*result, std::move(key), std::move(value));
        return result;
    }

    NodePtr Scope(std::string root, std::string context, std::string name, syntax::SourceSpan span)
    {
        auto result = Block(span);
        Add(*result, "root", Scalar(std::move(root), span));
        if (!context.empty()) Add(*result, "context", Scalar(std::move(context), span));
        if (!name.empty()) Add(*result, "name", Scalar(std::move(name), span));
        return result;
    }


    bool CheckArgument(const Node& argument, const std::string& kind)
    {
        auto comparison = Block(argument.span);
        Add(*comparison, "left", Clone(argument));
        Add(*comparison, "right", Clone(argument));
        Add(*comparison, "op", Scalar("eq", argument.span));
        AlgorithmSemanticPredicate parsed;
        if (!ParseSemanticPredicateNode(*Form("compare", std::move(comparison)), parsed, diagnostics_)) return false;
        const auto& root = parsed.left.nodes[parsed.left.root];
        if (root.kind != kernel::AlgorithmSemanticExpressionKind::Constant) return true;
        if (root.constant == kernel::MechanismValue("$argument") || root.constant == kernel::MechanismValue("$value"))
        {
            const auto expected = Property(declaration_, root.constant == kernel::MechanismValue("$argument")
                ? "argument_type" : "value_type");
            if (expected == kind) return true;
        }
        else
        {
            const auto expected = kind == "integer" ? kernel::MechanismValueKind::Integer
                : kind == "decimal" ? kernel::MechanismValueKind::Decimal
                : kind == "boolean" ? kernel::MechanismValueKind::Boolean : kernel::MechanismValueKind::String;
            if (root.constant.Kind() == expected) return true;
        }
        return Error(diagnostics_, "native_binding.apply_effect_argument_type",
            "apply_effect argument must have the callee's exact declared type: " + kind, argument.span);
    }

    bool Call(Entry& entry)
    {
        const auto span = entry.span;
        const auto& call = *entry.value;
        if (call.kind != NodeKind::Block)
            return Error(diagnostics_, "native_binding.apply_effect_contract_invalid", "apply_effect requires a property block", span);
        std::map<std::string, const Node*> properties;
        for (const auto& property : call.entries)
        {
            if (!property.key || !property.value || !property.relation || *property.relation != syntax::RelationOperator::Assign
                || (property.key->text != "library" && property.key->text != "operator" && property.key->text != "target"
                    && property.key->text != "argument" && property.key->text != "value")
                || !properties.emplace(std::string(property.key->text), property.value.get()).second)
                return Error(diagnostics_, "native_binding.apply_effect_contract_invalid", "unknown, duplicate or unassigned apply_effect property", span);
        }
        for (const auto* name : {"library", "operator", "target", "argument"})
            if (!properties.count(name))
                return Error(diagnostics_, "native_binding.apply_effect_contract_invalid", "missing apply_effect property: " + std::string(name), span);
        for (const auto* name : {"library", "operator", "target"})
            if (properties[name]->kind != NodeKind::Scalar || Text(*properties[name]).empty())
                return Error(diagnostics_, "native_binding.apply_effect_contract_invalid", "apply_effect identity and target must be nonempty scalars", span);
        const auto library = Text(*properties["library"]);
        const auto operation = Text(*properties["operator"]);
        const auto target = Text(*properties["target"]);
        const NativeOperatorDeclaration* callee = nullptr;
        if (libraries_)
        {
            const auto found = libraries_->declarations.find(library);
            if (found != libraries_->declarations.end())
                for (const auto& candidate : found->second)
                    if (candidate.name == operation && candidate.role == "effect")
                    {
                        if (callee)
                            return Error(diagnostics_, "native_binding.apply_effect_ambiguous", "apply_effect cannot select an overloaded operator", span);
                        callee = &candidate;
                    }
        }
        if (!callee)
            return Error(diagnostics_, "native_binding.apply_effect_missing", "effect library/operator is not declared: " + library + "::" + operation, span);
        if (!callee->effectBody || !callee->argumentRoles.empty() || !Property(*callee, "argument_case").empty()
            || !Property(*callee, "argument_pattern").empty()
            || (!cache_.contracts.count(callee) && !ValidateDeclaration(*callee, diagnostics_, false, &cache_)))
            return Error(diagnostics_, "native_binding.apply_effect_callee_invalid",
                "apply_effect requires a typed Semantic body without text-token transforms or role argument dispatch", span);
        if (std::find(stack_.begin(), stack_.end(), callee->effectBody) != stack_.end())
            return Error(diagnostics_, "native_binding.apply_effect_cycle", "cyclic apply_effect: " + library + "::" + operation, span);
        if (stack_.size() >= 32 || ++calls_ > 1024)
            return Error(diagnostics_, "native_binding.apply_effect_budget", "apply_effect exceeds its binding depth or call budget", span);
        callSites_.push_back({callee->effectBody->span, span, library + "::" + operation});
        const auto argumentType = Property(*callee, "argument_type");
        const auto valueType = Property(*callee, "value_type");
        if (properties.count("value") != static_cast<std::size_t>(!valueType.empty()))
            return Error(diagnostics_, "native_binding.apply_effect_value_invalid", "apply_effect value must be present exactly when the callee declares it", span);
        if (!CheckArgument(*properties["argument"], argumentType)
            || (!valueType.empty() && !CheckArgument(*properties["value"], valueType))) return false;
        auto definition = CompileEffectTemplate(*callee, diagnostics_, cache_, libraries_);
        if (!definition)
        {
            diagnostics_.Note("native_binding.apply_effect_call", "while expanding " + library + "::" + operation,
                parser::ConvertSyntaxSpan(span));
            return false;
        }
        if (definition->expandedCalls > 1024 - calls_)
            return Error(diagnostics_, "native_binding.apply_effect_budget", "apply_effect exceeds its call budget", span);
        calls_ += definition->expandedCalls;
        auto callTemplate = std::make_shared<kernel::AlgorithmSemanticTemplateCall>();
        callTemplate->definition = std::move(definition);
        callTemplate->targetContext = target == "current" ? std::string{} : target;
        callTemplate->arguments.emplace_back();
        if (!ParseArgument(*properties["argument"], callTemplate->arguments.back())) return false;
        if (!valueType.empty())
        {
            callTemplate->arguments.emplace_back();
            if (!ParseArgument(*properties["value"], callTemplate->arguments.back())) return false;
        }
        const auto marker = Fresh();
        templateCalls_.emplace(marker, std::move(callTemplate));
        entry.value = Block(span);
        Add(*entry.value, "scope", Scope("current", {}, marker, span));
        entry.key->text = Keep("effect_block");
        return true;
    }

    bool Expand(Node& node, std::string_view form, std::size_t depth)
    {
        Charge(node.span, depth);
        if (form == "constant") return true;
        for (auto& entry : node.entries)
        {
            if (!entry.value || !entry.key) continue;
            if (form == "sequence" && entry.key->text == "apply_effect")
            {
                if (!entry.relation || *entry.relation != syntax::RelationOperator::Assign)
                    return Error(diagnostics_, "native_binding.apply_effect_contract_invalid",
                        "apply_effect must use '='", entry.span);
                if (!Call(entry)) return false;
            }
            else if (!Expand(*entry.value, entry.key->text, depth + 1)) return false;
        }
        return true;
    }
};

void PrepareTemplateParameters(kernel::AlgorithmSemanticExpression& expression,
    const std::vector<kernel::MechanismValueKind>& parameters);
void PrepareTemplateParameters(kernel::AlgorithmSemanticScope& scope,
    const std::vector<kernel::MechanismValueKind>& parameters);

void PrepareTemplateParameters(AlgorithmSemanticPredicate& predicate,
    const std::vector<kernel::MechanismValueKind>& parameters)
{
    PrepareTemplateParameters(predicate.left, parameters);
    PrepareTemplateParameters(predicate.right, parameters);
    if (predicate.scope) PrepareTemplateParameters(*predicate.scope, parameters);
    for (auto& child : predicate.children) PrepareTemplateParameters(child, parameters);
}

void PrepareTemplateParameters(kernel::AlgorithmSemanticScope& scope,
    const std::vector<kernel::MechanismValueKind>& parameters)
{
    if (scope.collection) PrepareTemplateParameters(*scope.collection, parameters);
    if (scope.graphStart) PrepareTemplateParameters(*scope.graphStart, parameters);
    if (scope.graphGoal) PrepareTemplateParameters(*scope.graphGoal, parameters);
    if (scope.graphCost) PrepareTemplateParameters(*scope.graphCost, parameters);
    for (auto& child : scope.graphNeighbors) PrepareTemplateParameters(child, parameters);
    for (auto& predicate : scope.predicates) PrepareTemplateParameters(predicate, parameters);
    for (auto& filter : scope.filters)
    {
        PrepareTemplateParameters(filter.left, parameters);
        PrepareTemplateParameters(filter.right, parameters);
    }
}

void PrepareTemplateParameters(kernel::AlgorithmSemanticExpression& expression,
    const std::vector<kernel::MechanismValueKind>& parameters)
{
    for (auto& node : expression.nodes)
    {
        if (node.aggregate)
        {
            node.aggregate = std::make_shared<kernel::AlgorithmSemanticAggregate>(*node.aggregate);
            PrepareTemplateParameters(node.aggregate->scope, parameters);
            PrepareTemplateParameters(node.aggregate->value, parameters);
        }
        if (node.kind != kernel::AlgorithmSemanticExpressionKind::Constant) continue;
        const auto* token = std::get_if<std::string>(&node.constant.data);
        if (!token || (*token != "$argument" && (*token != "$value" || parameters.size() < 2))) continue;
        node.templateParameter = *token == "$argument" ? 0 : 1;
        node.kind = kernel::AlgorithmSemanticExpressionKind::TemplateParameter;
        node.constant = {};
    }
}

void PrepareTemplateParameters(AlgorithmSemanticEffectBlock& block,
    const std::vector<kernel::MechanismValueKind>& parameters)
{
    PrepareTemplateParameters(block.scope, parameters);
    if (block.trigger) PrepareTemplateParameters(*block.trigger, parameters);
    for (auto& effect : block.effects)
    {
        if (effect.operand) PrepareTemplateParameters(*effect.operand, parameters);
        for (auto& role : effect.invocationRoles) PrepareTemplateParameters(role.second, parameters);
        for (auto& argument : effect.invocationArguments) PrepareTemplateParameters(argument.expression, parameters);
    }
    if (block.templateCall)
    {
        block.templateCall = std::make_shared<kernel::AlgorithmSemanticTemplateCall>(*block.templateCall);
        for (auto& argument : block.templateCall->arguments) PrepareTemplateParameters(argument, parameters);
    }
    for (auto& nested : block.blocks) PrepareTemplateParameters(nested, parameters);
}

std::shared_ptr<const kernel::AlgorithmSemanticEffectTemplate> CompileEffectTemplate(
    const NativeOperatorDeclaration& declaration, parser::DiagnosticBag& diagnostics,
    NativeSemanticBindingCache& cache,
    std::shared_ptr<const parser::NativeOperatorLibraries> libraries)
{
    if (!libraries) libraries = declaration.effectLibraries;
    if (libraries) cache.libraries.emplace(libraries.get(), libraries);
    const auto argumentType = Property(declaration, "argument_type");
    const auto valueType = Property(declaration, "value_type");
    const NativeSemanticBindingCache::EffectKey key{declaration.effectBody, libraries.get(), argumentType, valueType};
    const auto found = cache.effects.find(key);
    if (found != cache.effects.end()) return found->second;
    if (!declaration.effectBody || (!cache.contracts.count(&declaration)
            && !ValidateDeclaration(declaration, diagnostics, false, &cache))) return {};
    cache.contracts.insert(&declaration);
    if (cache.compiling.count(declaration.effectBody))
    {
        Error(diagnostics, "native_binding.apply_effect_cycle", "cyclic apply_effect template", declaration.effectBody->span);
        return {};
    }
    if (cache.compiling.size() >= 32)
    {
        Error(diagnostics, "native_binding.apply_effect_budget", "apply_effect exceeds its binding depth", declaration.effectBody->span);
        return {};
    }
    cache.compiling.insert(declaration.effectBody);
    struct Guard
    {
        NativeSemanticBindingCache& cache;
        const Node* body;
        ~Guard() { cache.compiling.erase(body); }
    } guard{cache, declaration.effectBody};
    auto compiled = std::make_shared<kernel::AlgorithmSemanticEffectTemplate>();
    compiled->identity = declaration.name;
    const auto kind = [](const std::string& type) {
        return type == "integer" ? kernel::MechanismValueKind::Integer
            : type == "decimal" ? kernel::MechanismValueKind::Decimal
            : type == "boolean" ? kernel::MechanismValueKind::Boolean : kernel::MechanismValueKind::String;
    };
    compiled->parameterTypes.push_back(kind(argumentType));
    if (!valueType.empty()) compiled->parameterTypes.push_back(kind(valueType));
    bool containsCall = false;
    if (!ContainsNativeEffectCalls(*declaration.effectBody, containsCall, diagnostics)) return {};
    if (containsCall)
    {
        NativeEffectExpansion parser(declaration, diagnostics, cache, libraries);
        if (!parser.Parse(compiled->body)) return {};
        compiled->expandedCalls = parser.ExpandedCalls();
    }
    else if (!ParseSemanticEffectBlockNode(*declaration.effectBody, compiled->body, diagnostics)) return {};
    PrepareTemplateParameters(compiled->body, compiled->parameterTypes);
    cache.effects.emplace(key, compiled);
    if (declaration.syntaxOwner) cache.owners.push_back(declaration.syntaxOwner);
    return compiled;
}

bool ScanNativeEffectCalls(const Node& node, bool& containsCall, parser::DiagnosticBag& diagnostics)
{
    struct Pending { const Node* node; std::string_view form; std::size_t depth; };
    std::vector<Pending> pending{{&node, "body", 0}};
    std::size_t visited = 0;
    containsCall = false;
    while (!pending.empty())
    {
        const auto next = pending.back();
        pending.pop_back();
        constexpr std::size_t kMaxSyntaxScanDepth = 4096;
        constexpr std::size_t kMaxVisitedNodes = 1048576;
        if (next.depth > kMaxSyntaxScanDepth|| ++visited > kMaxVisitedNodes)
            {
                return Error(
                    diagnostics,
                    "native_binding.apply_effect_budget",
                    "Semantic body exceeds its syntax scan budget",
                    next.node->span
                    );
            }
        if (next.form == "constant") continue;
            for (const auto& entry : next.node->entries)
            if (entry.key && entry.value)
            {
                containsCall = containsCall || (next.form == "sequence" && entry.key->text == "apply_effect");
                if (pending.size() >= 1048576)
                    return Error(diagnostics, "native_binding.apply_effect_budget", "Semantic body exceeds its syntax scan budget", entry.span);
                pending.push_back({entry.value.get(), entry.key->text, next.depth + 1});
            }
    }
    return true;
}

bool FindOperator(const parser::NativeSourceDocument& document, const Entry& entry, bool predicate,
    bool insensitive, const NativeOperatorDeclaration*& declaration, parser::DiagnosticBag& diagnostics,
    std::string_view replacement = {})
{
    const std::string_view name = replacement.empty() ? entry.key->text : replacement;
    const NativeOperatorDeclaration* blockScope = nullptr;
    for (const auto& candidate : document.Operators())
    {
        const bool matches = predicate ? (candidate.role == "predicate" || candidate.role == "predicate_scope")
            : (candidate.role == "effect" || candidate.role == "effect_scope"
                || candidate.role == "effect_filter" || candidate.role == "effect_choice");
        if (!matches
            || !Property(candidate, "key_pattern").empty()
            || !KeyEquals(name, candidate.name, insensitive)) continue;
        if (candidate.role == "predicate_scope" && entry.value && entry.value->kind == NodeKind::Scalar)
        {
            blockScope = &candidate;
            continue;
        }
        const auto pattern = Property(candidate, "argument_pattern");
        if (!pattern.empty())
        {
            if (!entry.value || entry.value->kind != NodeKind::Scalar) continue;
            const auto argument = entry.value->scalar.kind == syntax::TokenKind::QuotedString
                ? syntax::DecodeQuotedString(entry.value->scalar.text) : std::string(entry.value->scalar.text);
            const bool roleMatch = entry.value->scalar.kind != syntax::TokenKind::QuotedString
                && std::any_of(candidate.argumentRoles.begin(), candidate.argumentRoles.end(), [&](const auto& mapping)
                    { return KeyEquals(argument, mapping.first, insensitive); });
            if (!roleMatch && !std::regex_match(argument, std::regex(pattern))) continue;
        }
        if (declaration)
            return Error(diagnostics, predicate ? "native_binding.predicate_contract_invalid" : "native_binding.effect_contract_invalid",
                "more than one declaration matches this argument: " + std::string(name), entry.span);
        declaration = &candidate;
    }
    if (blockScope && declaration)
        diagnostics.Warning("native_binding.scalar_scope_overload",
            "using declared scalar predicate instead of block scope: " + std::string(name),
            parser::ConvertSyntaxSpan(entry.span));
    if (!declaration) declaration = blockScope;
    return true;
}

struct MissingDefinitionScope
{
    const NativeOperatorDeclaration* source = nullptr;
    std::string key;
};

bool FindKeyScope(
    const parser::NativeSourceDocument& document,
    const Entry& entry,
    std::string_view role,
    const NativeOperatorDeclaration*& output,
    parser::DiagnosticBag& diagnostics,
    const kernel::StaticDefinitionRegistry* definitions,
    MissingDefinitionScope* missing = nullptr
)
{
    if (!entry.key || !entry.value || entry.value->kind != NodeKind::Block) return true;
    for (const auto& declaration : document.Operators())
    {
        const auto pattern = Property(declaration, "key_pattern");
        if (declaration.role != role || pattern.empty()
            || !std::regex_match(entry.key->text.begin(), entry.key->text.end(), std::regex(pattern))) continue;
        const auto definitionType = Property(declaration, "key_definition_type");
        if (!definitionType.empty())
        {
            if (!definitions || !definitions->IsFrozen()) continue;
            const auto name = kernel::NormalizeMechanismSymbol(Property(declaration, "key_definition_prefix")
                + EncodeSourceIdentity(entry.key->text, Property(declaration, "key_definition_encoding")));
            if (!definitions->Find(kernel::StableStaticDefinitionTypeId(definitionType), name))
            {
                if (!missing || !entry.relation || *entry.relation != syntax::RelationOperator::Assign) continue;
                const auto patternForMissing = Property(declaration, "missing_key_pattern");
                std::match_results<std::string_view::const_iterator> match;
                if (patternForMissing.empty() || !std::regex_match(entry.key->text.begin(), entry.key->text.end(),
                        match, std::regex(patternForMissing))) continue;
                if (missing->source)
                    return Error(diagnostics, "native_binding.scope_key_ambiguous",
                        "multiple missing Definition policies match: " + std::string(entry.key->text), entry.key->span);
                missing->source = &declaration;
                missing->key = match[1].str();
                continue;
            }
        }
        if (output != nullptr)
            return Error(diagnostics, "native_binding.scope_key_ambiguous",
                "more than one declared Scope selects this key: " + std::string(entry.key->text), entry.key->span);
        output = &declaration;
    }
    return true;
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
        if (kind == "decimal" && declaration.properties.count("argument_rounding"))
        {
            const auto number = std::get<double>(output.data);
            const auto whole = std::trunc(number);
            if (number != whole)
                diagnostics.Warning("native_binding.argument_truncated",
                    declaration.name + " requires a whole number; truncating " + value + " toward zero",
                    parser::ConvertSyntaxSpan(token.span));
            output = kernel::MechanismValue(whole);
        }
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
    if (declaration.predicateBody && declaration.properties.count("reported_word_value")
        && !value.empty() && std::all_of(value.begin(), value.end(), [](unsigned char character) {
            return (character >= 'A' && character <= 'Z') || (character >= 'a' && character <= 'z');
        }))
    {
        const auto fallback = Property(declaration, "reported_word_value");
        if (!ParseScalarValue(fallback, kind, output))
            return Error(diagnostics, "native_binding.argument_type_mismatch",
                "declared fallback has the wrong type: " + declaration.name, declaration.declarationSpan);
        diagnostics.Warning("native_binding.argument_word_default",
            declaration.name + " requires an integer; reading " + value + " as " + fallback,
            parser::ConvertSyntaxSpan(token.span));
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
    const auto alias = Property(declaration, "argument_field_alias");
    const bool keepFirst = Property(declaration, "parameter_duplicates") == "first";
    if ((!valueField.empty() && KeyEquals(argumentField, valueField, insensitive))
        || (!alias.empty() && (KeyEquals(alias, argumentField, insensitive) || KeyEquals(alias, valueField, insensitive))))
        return Error(diagnostics, "native_binding.structured_argument_invalid",
            "parameter names overlap under the layout's case matching rule", declaration.declarationSpan);
    const Entry* argument = nullptr;
    const Entry* fallback = nullptr;
    const Entry* value = nullptr;
    const auto scan = [&](const auto& recurse, const Node& node, const std::string& prefix, std::size_t depth) -> bool
    {
        if (depth > 64) return Error(diagnostics, "native_binding.parameter_depth",
            "operator parameter nesting exceeds 64 levels", node.span);
        std::set<std::string> groups;
        for (const auto& member : node.entries)
        {
            if (!member.key || member.key->text.find('.') != std::string_view::npos)
                return Error(diagnostics, "native_binding.parameter_undefined", "operator parameter requires a declared path", member.span);
            const auto path = prefix + std::string(member.key->text);
            const bool isArgument = KeyEquals(path, argumentField, insensitive);
            const bool isValue = !valueField.empty() && KeyEquals(path, valueField, insensitive);
            const bool isAlias = !alias.empty() && KeyEquals(path, alias, insensitive);
            if (isArgument || isValue || isAlias)
            {
                auto& selected = isArgument ? argument : (isAlias ? fallback : value);
                if ((isAlias || (selected && keepFirst)) && (!member.relation || *member.relation != syntax::RelationOperator::Assign
                    || !member.value || member.value->kind != NodeKind::Scalar))
                    return Error(diagnostics, "native_binding.scalar_argument_required",
                        "operator requires an assigned scalar argument: " + declaration.name, member.span);
                if (selected && keepFirst) continue;
                if (selected) return Error(diagnostics, "native_binding.parameter_duplicate",
                    "operator parameter is assigned more than once: " + declaration.name, member.span);
                selected = &member;
                continue;
            }
            const auto nestedPrefix = path + ".";
            const auto hasPrefix = [&](const std::string& declared)
            {
                return declared.size() > nestedPrefix.size()
                    && KeyEquals(std::string_view(declared).substr(0, nestedPrefix.size()), nestedPrefix, insensitive);
            };
            if ((!hasPrefix(argumentField) && !hasPrefix(valueField) && !hasPrefix(alias)) || !member.relation
                || *member.relation != syntax::RelationOperator::Assign || !member.value
                || member.value->kind != NodeKind::Block || member.value->entries.empty())
                return Error(diagnostics, "native_binding.parameter_undefined",
                    "operator parameter is not declared: " + declaration.name, member.span);
            auto normalized = path;
            if (insensitive) for (auto& character : normalized)
                character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
            if (!groups.insert(normalized).second)
                return Error(diagnostics, "native_binding.parameter_duplicate", "operator parameter group is repeated", member.span);
            if (!recurse(recurse, *member.value, nestedPrefix, depth + 1)) return false;
        }
        return true;
    };
    if (!scan(scan, *entry.value, "", 0)) return false;
    if (!argument) argument = fallback;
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
    parser::DiagnosticBag& diagnostics,
    const Entry* invocation = nullptr,
    const kernel::StaticDefinitionRegistry* definitions = nullptr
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
    else if (root == "entity_type")
    {
        output.root = kernel::AlgorithmSemanticScopeRootKind::EntityType;
        output.queryType = kernel::StableEntityTypeId(Property(declaration, "query_type")).value;
    }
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
    if (!Property(declaration, "key_pattern").empty())
    {
        if (!invocation || !invocation->key) return false;
        std::string key(invocation->key->text);
        const auto keyCase = Property(declaration, "key_case");
        for (auto& character : key)
        {
            const auto byte = static_cast<unsigned char>(character);
            if (keyCase == "upper") character = static_cast<char>(std::toupper(byte));
            else if (keyCase == "lower") character = static_cast<char>(std::tolower(byte));
        }
        kernel::MechanismValue identity;
        if (!ParseScalarValue(key, Property(declaration, "key_type"), identity))
            return Error(diagnostics, "native_binding.scope_key_invalid",
                "Scope key does not fit the declared identity type", invocation->key->span);
        const auto definitionType = Property(declaration, "key_definition_type");
        if (!definitionType.empty())
        {
            const auto name = kernel::NormalizeMechanismSymbol(Property(declaration, "key_definition_prefix")
                + EncodeSourceIdentity(key, Property(declaration, "key_definition_encoding")));
            const auto* definition = definitions
                ? definitions->Find(kernel::StableStaticDefinitionTypeId(definitionType), name) : nullptr;
            if (!definition) return Error(diagnostics, "native_binding.scope_identity_invalid",
                "Scope key requires a loaded static Definition", invocation->key->span);
            const auto value = definition->fields.find(Property(declaration, "key_definition_field"));
            if (value == definition->fields.end() || value->second.Kind() != identity.Kind())
                return Error(diagnostics, "native_binding.scope_identity_invalid",
                    "static Definition identity field is missing or has the wrong type", invocation->key->span);
            identity = value->second;
        }
        NativeOperatorDeclaration field;
        field.properties = {{"field_source", "component"},
            {"component", Property(declaration, "identity_component")},
            {"field", Property(declaration, "identity_field")}};
        output.filters.push_back({Field(field, invocation->key->span),
            Constant(std::move(identity), invocation->key->span), kernel::AlgorithmCompareOperator::Equal,
            parser::ConvertSyntaxSpan(invocation->key->span)});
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

bool ReadRoleArgument(const NativeOperatorDeclaration& declaration, const NativeArguments& arguments,
    bool insensitive, std::optional<NativeRoleArgument>& output, parser::DiagnosticBag& diagnostics)
{
    const auto* token = std::get_if<std::string>(&arguments.argument.data);
    if (!token || declaration.argumentRoles.empty() || !arguments.argumentSource
        || !arguments.argumentSource->value || arguments.argumentSource->value->kind != NodeKind::Scalar
        || arguments.argumentSource->value->scalar.kind == syntax::TokenKind::QuotedString) return true;
    for (const auto& mapping : declaration.argumentRoles)
    {
        if (!KeyEquals(*token, mapping.first, insensitive)) continue;
        if (output) return Error(diagnostics, "native_binding.argument_role_ambiguous",
            "multiple argument role declarations match this token", arguments.argumentSource->span);
        const auto span = parser::ConvertSyntaxSpan(arguments.argumentSource->span);
        output = NativeRoleArgument{mapping.second, "native_operand_" + std::to_string(span.begin.source)
            + "_" + std::to_string(span.begin.offset), kernel::StableComponentTypeId(Property(declaration, "argument_component")),
            Property(declaration, "argument_identity_field")};
    }
    return true;
}

kernel::AlgorithmSemanticExpression RoleArgumentExpression(const NativeRoleArgument& argument,
    const kernel::AlgorithmSourceSpan& span)
{
    kernel::AlgorithmSemanticExpression result;
    kernel::AlgorithmSemanticExpressionNode context;
    context.kind = kernel::AlgorithmSemanticExpressionKind::ScopeValue;
    context.contextName = argument.context;
    context.sourceSpan = span;
    result.nodes.push_back(std::move(context));
    kernel::AlgorithmSemanticExpressionNode field;
    field.kind = kernel::AlgorithmSemanticExpressionKind::Field;
    field.fieldKind = kernel::AlgorithmSemanticFieldKind::Component;
    field.component = argument.component;
    field.fieldName = argument.field;
    field.target = 0;
    field.sourceSpan = span;
    result.nodes.push_back(std::move(field));
    result.root = 1;
    return result;
}

void WrapRoleArgument(AlgorithmSemanticPredicate& predicate, const NativeRoleArgument& argument)
{
    const auto span = predicate.sourceSpan;
    const auto origin = argument.context + "_origin";
    const auto wrap = [&](kernel::AlgorithmSemanticScope scope)
    {
        AlgorithmSemanticPredicate wrapper;
        wrapper.kind = kernel::AlgorithmSemanticPredicateKind::Exists;
        wrapper.sourceSpan = span;
        scope.sourceSpan = span;
        wrapper.scope = std::move(scope);
        wrapper.children.push_back(std::move(predicate));
        predicate = std::move(wrapper);
    };
    kernel::AlgorithmSemanticScope restore;
    restore.root = kernel::AlgorithmSemanticScopeRootKind::Named;
    restore.contextName = origin;
    wrap(std::move(restore));
    kernel::AlgorithmSemanticScope role;
    role.root = kernel::AlgorithmSemanticScopeRootKind::Role;
    role.role = argument.role;
    role.name = argument.context;
    wrap(std::move(role));
    kernel::AlgorithmSemanticScope caller;
    caller.root = kernel::AlgorithmSemanticScopeRootKind::Current;
    caller.name = origin;
    wrap(std::move(caller));
}

void WrapEffectContext(AlgorithmSemanticEffectBlock& block, kernel::AlgorithmSemanticScope context)
{
    const auto span = block.sourceSpan;
    const auto origin = context.name + "_origin";
    const auto wrap = [&](kernel::AlgorithmSemanticScope scope)
    {
        AlgorithmSemanticEffectBlock wrapper;
        wrapper.sourceSpan = span;
        scope.sourceSpan = span;
        wrapper.scope = std::move(scope);
        wrapper.minimumMatches = 1;
        wrapper.maximumMatches = 1;
        wrapper.blocks.push_back(std::move(block));
        wrapper.sequence.push_back({AlgorithmSemanticEffectBlock::StepKind::Block, 0});
        block = std::move(wrapper);
    };
    kernel::AlgorithmSemanticScope restore;
    restore.root = kernel::AlgorithmSemanticScopeRootKind::Named;
    restore.contextName = origin;
    wrap(std::move(restore));
    wrap(std::move(context));
    kernel::AlgorithmSemanticScope caller;
    caller.root = kernel::AlgorithmSemanticScopeRootKind::Current;
    caller.name = origin;
    wrap(std::move(caller));
}

bool ParseCachedScope(const Node& node, kernel::AlgorithmSemanticScope& output,
    parser::DiagnosticBag& diagnostics, NativeSemanticBindingCache& cache)
{
    auto found = cache.scopes.find(&node);
    if (found == cache.scopes.end())
    {
        kernel::AlgorithmSemanticScope scope;
        if (!ParseSemanticScopeNode(node, scope, diagnostics)) return false;
        found = cache.scopes.emplace(&node, std::move(scope)).first;
    }
    output = found->second;
    return true;
}

bool ParseCachedPredicate(const Node& node, AlgorithmSemanticPredicate& output,
    parser::DiagnosticBag& diagnostics, NativeSemanticBindingCache& cache)
{
    auto found = cache.predicates.find(&node);
    if (found == cache.predicates.end())
    {
        AlgorithmSemanticPredicate predicate;
        if (!ParseSemanticPredicateNode(node, predicate, diagnostics)) return false;
        found = cache.predicates.emplace(&node, std::move(predicate)).first;
    }
    output = found->second;
    return true;
}

bool BindIdentityEffect(
    const parser::NativeSourceDocument& document, const NativeOperatorDeclaration& marker,
    const Entry& source, BoundNativeInteraction& interaction, AlgorithmSemanticPredicate& predicate,
    parser::DiagnosticBag& diagnostics, NativeSemanticBindingCache& cache)
{
    kernel::MechanismValue enabled;
    if (!ScalarArgument(source, marker, enabled, diagnostics)) return false;
    if (!std::get<bool>(enabled.data))
    {
        predicate.kind = kernel::AlgorithmSemanticPredicateKind::Literal;
        predicate.literal = true;
        return true;
    }
    const auto name = Property(marker, "identity_effect");
    const NativeOperatorDeclaration* effect = nullptr;
    for (const auto& candidate : document.Operators())
    {
        if (candidate.role != "effect" || candidate.name != name) continue;
        if (effect || !candidate.effectBody || Property(candidate, "argument_type") != "string"
            || !candidate.argumentRoles.empty() || candidate.properties.count("argument_field")
            || candidate.properties.count("argument_pattern") || candidate.properties.count("argument_case"))
            return Error(diagnostics, "native_binding.identity_effect_invalid",
                "identity_effect requires a unique String template: " + name, source.span);
        effect = &candidate;
    }
    if (!effect || interaction.identity.empty())
        return Error(diagnostics, "native_binding.identity_effect_missing",
            "identity_effect requires a template and an interaction identity: " + name, source.span);
    auto definition = CompileEffectTemplate(*effect, diagnostics, cache);
    if (!definition || !ParseCachedPredicate(*marker.predicateBody, predicate, diagnostics, cache)) return false;
    const kernel::MechanismValue identity(interaction.identity);
    predicate.sourceSpan = parser::ConvertSyntaxSpan(source.span);
    BindBodyArgument(predicate, identity, predicate.sourceSpan, nullptr, nullptr);
    BoundNativeField field;
    field.role = parser::NativeInteractionFieldRole::Effect;
    field.source = &source;
    auto& block = field.effect.emplace();
    block.scope.root = kernel::AlgorithmSemanticScopeRootKind::Current;
    block.scope.sourceSpan = block.sourceSpan = predicate.sourceSpan;
    block.templateCall = std::make_shared<kernel::AlgorithmSemanticTemplateCall>();
    block.templateCall->definition = std::move(definition);
    block.templateCall->arguments.push_back(Constant(identity, source.span));
    interaction.fields.push_back(std::move(field));
    return true;
}

bool BindPredicate(
    const parser::NativePredicate& source,
    const parser::NativeSourceDocument& document,
    const parser::NativeInteractionLayout& layout,
    AlgorithmSemanticPredicate& output,
    parser::DiagnosticBag& diagnostics,
    const kernel::StaticDefinitionRegistry* definitions,
    NativeSemanticBindingCache& cache,
    std::size_t depth = 0,
    bool subjectScope = false,
    BoundNativeInteraction* interaction = nullptr,
    std::string_view membersRelation = {},
    const parser::NativeMetadataProfile::Variant* variant = nullptr,
    bool* omittedAlternative = nullptr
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
        if (interaction && depth == 0 && source.entry->key
            && std::any_of(document.Operators().begin(), document.Operators().end(), [&](const auto& candidate) {
                return KeyEquals(candidate.name, source.entry->key->text, layout.caseInsensitive)
                    && candidate.properties.count("identity_effect");
            }))
            return Error(diagnostics, "native_binding.identity_effect_invalid",
                "identity_effect marker must be an assigned boolean scalar", source.entry->span);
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
        const bool alternatives = source.kind == parser::NativePredicateKind::Any && source.entry->key
            && KeyEquals(source.entry->key->text, layout.logicalAny, layout.caseInsensitive);
        bool success = true;
        for (const parser::NativePredicate& child : source.children)
        {
            AlgorithmSemanticPredicate bound;
            bool omitted = false;
            success = BindPredicate(
                child, document, layout, bound, diagnostics, definitions, cache, depth + 1,
                subjectScope, nullptr, membersRelation, variant, alternatives ? &omitted : nullptr
            ) && success;
            if (success && !omitted) output.children.push_back(std::move(bound));
        }
        if (success && alternatives && !source.children.empty() && output.children.empty())
            return Error(diagnostics, "native_binding.alternative_missing",
                "no recognized predicates remain in the alternative group", source.entry->span);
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
    const NativeOperatorDeclaration* declaration = nullptr;
    const bool replacing = variant && KeyEquals(name, variant->replace, layout.caseInsensitive);
    if (!FindOperator(document, *source.entry, true, layout.caseInsensitive, declaration, diagnostics,
            replacing ? std::string_view(variant->replacement) : std::string_view{})) return false;
    if (replacing && (!declaration || declaration->role != "predicate"))
        return Error(diagnostics, "native_binding.metadata_variant_invalid",
            "predicate variant has no matching replacement: " + variant->replacement, source.entry->span);
    if (declaration == nullptr
        && !FindKeyScope(document, *source.entry, "predicate_scope", declaration, diagnostics, definitions)) return false;
    if (declaration == nullptr)
    {
        return Error(
            diagnostics, "native_binding.predicate_undefined",
            "predicate operator is not declared: " + std::string(name),
            source.entry->key->span
        );
    }
    if (Property(*declaration, "operation") == "report_unknown_alternative")
    {
        if (!omittedAlternative)
            return Error(diagnostics, "native_binding.alternative_invalid",
                "unrecognized alternative outside an explicit disjunction: " + std::string(name), source.entry->span);
        NativeArguments arguments;
        if (!ReadArguments(*source.entry, *declaration, layout.caseInsensitive, arguments, diagnostics)) return false;
        diagnostics.Warning("native_binding.alternative_unrecognized",
            "unrecognized alternative omitted by declaration: " + std::string(name), output.sourceSpan);
        *omittedAlternative = true;
        return true;
    }
    if (declaration->properties.count("identity_effect"))
    {
        if (!interaction || depth != 0 || !source.entry->key
            || std::none_of(layout.commitPredicateFields.begin(), layout.commitPredicateFields.end(),
                [&](const auto& field) { return KeyEquals(field, name, layout.caseInsensitive); }))
            return Error(diagnostics, "native_binding.identity_effect_invalid",
                "identity_effect is only valid on a commit predicate field", source.entry->span);
        return BindIdentityEffect(document, *declaration, *source.entry, *interaction, output, diagnostics, cache);
    }
    const bool useSubject = !membersRelation.empty()
        && Property(*declaration, "subject_members_relation") == membersRelation;
    const bool useRole = (subjectScope || useSubject) && !layout.subjectEntityType.empty()
        && Property(*declaration, "redirect_subject_type") == layout.subjectEntityType;
    if (useSubject || useRole)
    {
        output.kind = kernel::AlgorithmSemanticPredicateKind::Exists;
        output.scope.emplace();
        output.scope->root = useRole ? kernel::AlgorithmSemanticScopeRootKind::Role
                                    : kernel::AlgorithmSemanticScopeRootKind::Subject;
        if (useRole) output.scope->role = Property(*declaration, "redirect_role");
        output.scope->sourceSpan = output.sourceSpan;
        output.children.emplace_back();
        return BindPredicate(source, document, layout, output.children.back(), diagnostics,
            definitions, cache, depth + 1, false, nullptr, {}, variant);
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
        if (!declaration->scopePaths.empty())
        {
            AlgorithmSemanticPredicate body;
            body.kind = source.children.empty() ? kernel::AlgorithmSemanticPredicateKind::Literal
                : kernel::AlgorithmSemanticPredicateKind::And;
            body.sourceSpan = output.sourceSpan;
            for (const auto& child : source.children)
            {
                AlgorithmSemanticPredicate bound;
                if (!BindPredicate(child, document, layout, bound, diagnostics, definitions, cache, depth + 1,
                        false, nullptr, {}, variant)) return false;
                body.children.push_back(std::move(bound));
            }
            output.kind = kernel::AlgorithmSemanticPredicateKind::Or;
            for (const auto& path : declaration->scopePaths)
            {
                auto branch = body;
                for (auto scope = path.rbegin(); scope != path.rend(); ++scope)
                {
                    AlgorithmSemanticPredicate step;
                    step.kind = kernel::AlgorithmSemanticPredicateKind::Exists;
                    step.sourceSpan = output.sourceSpan;
                    step.scope.emplace();
                    if (!ParseCachedScope(**scope, *step.scope, diagnostics, cache)) return false;
                    for (auto& filter : step.scope->predicates) filter.sourceSpan = output.sourceSpan;
                    step.children.push_back(std::move(branch));
                    branch = std::move(step);
                }
                output.children.push_back(std::move(branch));
            }
            return true;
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
        if (!Scope(*declaration, *output.scope, diagnostics, source.entry, definitions)) return false;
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
        const auto childMembers = Property(*declaration, "members_relation");
        bool success = true;
        for (const parser::NativePredicate& child : source.children)
        {
            AlgorithmSemanticPredicate bound;
            const bool childSuccess = BindPredicate(
                child, document, layout, bound, diagnostics, definitions, cache, depth + 1,
                false, nullptr, childMembers, variant
            );
            success = childSuccess && success;
            if (childSuccess) body.children.push_back(std::move(bound));
        }
        if (success)
        {
            if (body.children.empty()) body.kind = kernel::AlgorithmSemanticPredicateKind::Literal;
            output.children.push_back(std::move(body));
            std::optional<kernel::AlgorithmSemanticScope> selection;
            if (!childMembers.empty())
            {
                selection = std::move(output.scope);
                output.scope.emplace();
                output.scope->root = kernel::AlgorithmSemanticScopeRootKind::Current;
                output.scope->sourceSpan = output.sourceSpan;
                kernel::AlgorithmSemanticScopeStep step;
                step.kind = kernel::AlgorithmSemanticScopeStepKind::Relation;
                step.relationType = kernel::StableRelationTypeId(childMembers);
                step.sourceSpan = declaration->declarationSpan;
                step.direction = Property(*declaration, "members_direction") == "incoming"
                    ? kernel::AlgorithmRelationDirection::Incoming : kernel::AlgorithmRelationDirection::Outgoing;
                output.scope->steps.push_back(step);
            }
            if (Property(*declaration, "require_nonempty") == "yes")
            {
                AlgorithmSemanticPredicate exists;
                exists.kind = kernel::AlgorithmSemanticPredicateKind::Exists;
                exists.sourceSpan = output.sourceSpan;
                exists.scope = output.scope;
                AlgorithmSemanticPredicate literal;
                literal.kind = kernel::AlgorithmSemanticPredicateKind::Literal;
                literal.literal = true;
                literal.sourceSpan = output.sourceSpan;
                exists.children.push_back(std::move(literal));
                AlgorithmSemanticPredicate combined;
                combined.kind = kernel::AlgorithmSemanticPredicateKind::And;
                combined.sourceSpan = output.sourceSpan;
                combined.children.push_back(std::move(exists));
                combined.children.push_back(std::move(output));
                output = std::move(combined);
            }
            if (selection)
            {
                AlgorithmSemanticPredicate selected;
                selected.kind = kernel::AlgorithmSemanticPredicateKind::Exists;
                selected.sourceSpan = output.sourceSpan;
                selected.scope = std::move(selection);
                selected.children.push_back(std::move(output));
                output = std::move(selected);
            }
        }
        return success;
    }
    if (declaration->predicateBody)
    {
        NativeArguments arguments;
        if (!ReadArguments(*source.entry, *declaration, layout.caseInsensitive, arguments, diagnostics)
            || !ParseCachedPredicate(*declaration->predicateBody, output, diagnostics, cache)) return false;
        std::optional<NativeRoleArgument> roleArgument;
        if (!ReadRoleArgument(*declaration, arguments, layout.caseInsensitive, roleArgument, diagnostics)) return false;
        BindBodyArgument(output, arguments.argument, parser::ConvertSyntaxSpan(source.entry->span),
            arguments.value ? &*arguments.value : nullptr,
            roleArgument ? &*roleArgument : nullptr);
        output.sourceSpan = parser::ConvertSyntaxSpan(source.entry->span);
        if (roleArgument) WrapRoleArgument(output, *roleArgument);
        return true;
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
    std::optional<NativeRoleArgument> roleArgument;
    if (!ReadRoleArgument(*declaration, arguments, layout.caseInsensitive, roleArgument, diagnostics)) return false;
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
        output.right = roleArgument ? RoleArgumentExpression(*roleArgument, parser::ConvertSyntaxSpan(arguments.argumentSource->span))
            : Constant(std::move(arguments.argument), arguments.argumentSource->span);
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
    if (subjectScope || Property(*declaration, "guard_scope") != "subject")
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
    if (roleArgument) WrapRoleArgument(output, *roleArgument);
    return true;
}

struct MetadataProjector
{
    using Profile = parser::NativeMetadataProfile;
    using Value = kernel::MechanismValue;
    using Object = Value::Object;
    using List = Value::List;

    const parser::NativeSourceDocument& document;
    const parser::NativeInteraction& interaction;
    const kernel::StaticDefinitionRegistry* definitions;
    NativeSemanticBindingCache& cache;
    parser::DiagnosticBag& diagnostics;
    BoundNativeInteraction& bound;

    bool Matches(const Entry& entry, std::string_view name) const
    {
        return entry.key && KeyEquals(entry.key->text, name, interaction.layout.caseInsensitive);
    }

    bool Assigned(const Entry& entry, NodeKind kind) const
    {
        if (entry.key && entry.relation && *entry.relation == syntax::RelationOperator::Assign
            && entry.value && entry.value->kind == kind) return true;
        return Error(diagnostics, "native_binding.metadata_shape",
            kind == NodeKind::Block ? "metadata requires an assigned block" : "metadata requires an assigned scalar",
            entry.span);
    }

    static std::string Text(const Entry& entry)
    {
        const auto& token = entry.value->scalar;
        return token.kind == syntax::TokenKind::QuotedString
            ? syntax::DecodeQuotedString(token.text) : std::string(token.text);
    }

    bool Number(const Profile::Number& field, const Entry* input, std::int64_t scale, Object& output) const
    {
        if (input && !Assigned(*input, NodeKind::Scalar)) return false;
        auto text = input ? Text(*input) : field.fallback;
        const auto span = input ? input->span : interaction.entry->span;
        const auto invalid = [&]() {
            return Error(diagnostics, "native_binding.metadata_number",
                "invalid or out-of-range numeric metadata: " + field.name, span);
        };
        const auto first = text.find_first_not_of(" \t\r\n");
        if (first == std::string::npos) return invalid();
        text = text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
        const std::size_t sign = text.front() == '-' || text.front() == '+' ? 1 : 0;
        const auto point = text.find('.');
        if (text.find_first_not_of("0123456789.", sign) != std::string::npos
            || text.find_first_of("0123456789", sign) == std::string::npos
            || (point != std::string::npos && text.find('.', point + 1) != std::string::npos)) return invalid();
        if (point != std::string::npos)
        {
            if (field.integer && text.find_first_not_of('0', point + 1) != std::string::npos)
                diagnostics.Warning("native_binding.metadata_truncated",
                    "fractional part truncated for integer metadata: " + field.name, parser::ConvertSyntaxSpan(span));
            const auto digits = std::min<std::size_t>(field.precision, text.size() - point - 1);
            text.resize(point + (digits ? digits + 1 : 0));
            if (text.size() == sign) text.push_back('0');
        }
        Value parsed;
        if (!ParseScalarValue(text, field.integer ? "integer" : "decimal", parsed)) return invalid();
        if (field.integer)
        {
            const auto value = std::get<std::int64_t>(parsed.data);
            if (value > std::numeric_limits<std::int64_t>::max() / scale
                || value < std::numeric_limits<std::int64_t>::min() / scale) return invalid();
            output[field.name] = Value(value * scale);
        }
        else
        {
            const auto value = std::get<double>(parsed.data) * static_cast<double>(scale);
            if (!std::isfinite(value)) return invalid();
            output[field.name] = Value(value);
        }
        return true;
    }

    bool ReadNumbers(const std::vector<Profile::Number>& fields, const Entry* entry,
        Object& output, bool& matched) const
    {
        matched = false;
        for (const auto& field : fields)
        {
            if (!entry)
            {
                if (!Number(field, nullptr, 1, output)) return false;
                continue;
            }
            for (const auto& unit : field.units)
            {
                if (!Matches(*entry, unit.first)) continue;
                if (matched)
                    return Error(diagnostics, "native_binding.metadata_ambiguous",
                        "multiple metadata fields match the same assignment", entry->span);
                matched = true;
                if (!Number(field, entry, unit.second, output)) return false;
            }
        }
        return true;
    }

    bool Condition(const Profile::Group& group, const Entry& entry, const std::string& name, List& list)
    {
        if (!Assigned(entry, NodeKind::Block)) return false;
        Object record;
        bool matched = false;
        if (!ReadNumbers(group.conditionNumbers, nullptr, record, matched)) return false;
        BoundNativeField condition;
        condition.role = parser::NativeInteractionFieldRole::Predicate;
        condition.identity = name;
        condition.source = &entry;
        auto& predicate = condition.predicate.emplace();
        predicate.sourceSpan = parser::ConvertSyntaxSpan(entry.span);
        predicate.kind = kernel::AlgorithmSemanticPredicateKind::And;
        for (const auto& part : entry.value->entries)
        {
            if (!ReadNumbers(group.conditionNumbers, &part, record, matched)) return false;
            if (matched) continue;
            auto& child = predicate.children.emplace_back();
            if (!BindPredicate(parser::BuildNativePredicate(part, interaction.layout), document,
                    interaction.layout, child, diagnostics, definitions, cache, 1, true)) return false;
        }
        if (predicate.children.empty())
        {
            predicate.kind = kernel::AlgorithmSemanticPredicateKind::Literal;
            predicate.literal = true;
        }
        record[group.predicate] = Value(name);
        list.emplace_back(std::move(record));
        bound.fields.push_back(std::move(condition));
        return true;
    }

    bool Group(const Profile::Group& group, const Node& source, const std::string& prefix, Object& output)
    {
        bool matched = false;
        if (!ReadNumbers(group.numbers, nullptr, output, matched)) return false;
        List conditions;
        for (const auto& block : source.entries)
        {
            if (!Matches(block, group.source)) continue;
            if (!Assigned(block, NodeKind::Block)) return false;
            for (const auto& part : block.value->entries)
            {
                if (!group.conditionSource.empty() && Matches(part, group.conditionSource))
                {
                    const auto name = prefix + group.conditionList + "." + std::to_string(conditions.size());
                    if (!Condition(group, part, name, conditions)) return false;
                    continue;
                }
                if (!ReadNumbers(group.numbers, &part, output, matched)) return false;
                if (!matched)
                    diagnostics.Warning("native_binding.metadata_unknown_field",
                        "unrecognized metadata field in " + group.source + ": "
                            + (part.key ? std::string(part.key->text) : std::string("<unnamed>")),
                        parser::ConvertSyntaxSpan(part.span));
            }
        }
        if (!group.conditionList.empty()) output[group.conditionList] = Value(std::move(conditions));
        return true;
    }

    bool ContainsKey(const parser::NativePredicate& predicate, std::string_view key) const
    {
        if (predicate.entry && Matches(*predicate.entry, key)) return true;
        return std::any_of(predicate.children.begin(), predicate.children.end(),
            [&](const auto& child) { return ContainsKey(child, key); });
    }

    bool Variant(const Profile::Variant& variant)
    {
        const auto& layout = interaction.layout;
        if (!variant.subjectType.empty() && layout.subjectEntityType != variant.subjectType) return true;
        const auto original = std::find_if(bound.fields.begin(), bound.fields.end(), [&](const auto& field) {
            return field.predicate && KeyEquals(field.identity, variant.source, layout.caseInsensitive);
        });
        if (original == bound.fields.end())
            return Error(diagnostics, "native_binding.metadata_variant_invalid",
                "predicate variant requires a bound source: " + variant.source, interaction.entry->span);
        BoundNativeField field;
        field.role = parser::NativeInteractionFieldRole::Predicate;
        field.identity = variant.name;
        field.source = original->source;
        const auto syntaxField = std::find_if(interaction.fields.begin(), interaction.fields.end(),
            [&](const auto& candidate) { return candidate.entry == original->source && candidate.predicate; });
        if (syntaxField == interaction.fields.end() || !ContainsKey(*syntaxField->predicate, variant.replace))
            field.predicate = original->predicate;
        else
        {
            auto& predicate = field.predicate.emplace();
            if (!BindPredicate(*syntaxField->predicate, document, layout, predicate, diagnostics, definitions,
                    cache, 0, true, nullptr, {}, &variant)) return false;
            GuardPredicate(predicate, layout.subjectGuardComponent, layout.subjectGuardField,
                parser::ConvertSyntaxSpan(interaction.entry->span));
        }
        bound.fields.push_back(std::move(field));
        return true;
    }

    bool PartProbe(const parser::NativePredicate& node, const std::vector<kernel::AlgorithmSemanticScope>& scopes,
        bool presence, const std::string& name, Object& record)
    {
        const auto& layout = interaction.layout;
        BoundNativeField field;
        field.role = parser::NativeInteractionFieldRole::Predicate;
        field.source = node.entry;
        field.identity = name;
        auto& predicate = field.predicate.emplace();
        if (presence)
        {
            predicate.kind = kernel::AlgorithmSemanticPredicateKind::Literal;
            predicate.literal = true;
            predicate.sourceSpan = parser::ConvertSyntaxSpan(node.entry->span);
        }
        else if (!BindPredicate(node, document, layout, predicate, diagnostics, definitions,
                     cache, 1, scopes.empty())) return false;
        for (auto scope = scopes.rbegin(); scope != scopes.rend(); ++scope)
        {
            AlgorithmSemanticPredicate wrapper;
            wrapper.kind = kernel::AlgorithmSemanticPredicateKind::Exists;
            wrapper.scope = *scope;
            wrapper.sourceSpan = scope->sourceSpan;
            wrapper.children.push_back(std::move(predicate));
            predicate = std::move(wrapper);
        }
        GuardPredicate(predicate, layout.subjectGuardComponent, layout.subjectGuardField,
            parser::ConvertSyntaxSpan(interaction.entry->span));
        record["predicate"] = Value(name);
        bound.fields.push_back(std::move(field));
        return true;
    }

    bool ProjectParts(const Profile::PredicateParts& spec, Object& output)
    {
        using Kind = parser::NativePredicateKind;
        const auto& layout = interaction.layout;
        const auto matches = [&](const std::string& name) { return KeyEquals(name, spec.source, layout.caseInsensitive); };
        if (output.count(spec.name) || std::none_of(layout.predicateFields.begin(), layout.predicateFields.end(), matches))
            return Error(diagnostics, "native_binding.metadata_parts_invalid",
                "predicate_parts requires a unique name and a declared predicate: " + spec.source, interaction.entry->span);
        const parser::NativePredicate* root = nullptr;
        for (const auto& field : interaction.fields)
        {
            if (!field.predicate || !Matches(*field.entry, spec.source)) continue;
            if (root || field.predicate->kind != Kind::All)
                return Error(diagnostics, "native_binding.metadata_parts_invalid",
                    "predicate_parts requires one predicate block: " + spec.source, field.entry->span);
            root = &*field.predicate;
        }
        if (!root && std::none_of(layout.missingPredicateTrueFields.begin(), layout.missingPredicateTrueFields.end(), matches))
            return Error(diagnostics, "native_binding.metadata_parts_missing",
                "predicate_parts source is missing: " + spec.source, interaction.entry->span);

        struct Frame
        {
            const std::vector<parser::NativePredicate>* children;
            std::size_t next;
            std::int64_t parent;
            std::size_t scopeDepth;
        };
        List parts;
        std::vector<Frame> stack;
        std::vector<kernel::AlgorithmSemanticScope> scopes;
        if (root) stack.push_back({&root->children, 0, 0, 0});
        while (!stack.empty())
        {
            auto& frame = stack.back();
            if (frame.next == frame.children->size())
            {
                stack.pop_back();
                continue;
            }
            const auto& node = frame.children->at(frame.next++);
            if (stack.size() > 64 || !node.entry || !node.entry->key || !node.entry->value)
                return Error(diagnostics, "native_binding.metadata_parts_invalid",
                    "invalid or excessively nested predicate part", interaction.entry->span);
            scopes.resize(frame.scopeDepth);
            const auto& entry = *node.entry;
            Object record;
            record["parent"] = Value(frame.parent);
            record["key"] = Value(std::string(entry.key->text));
            record["value"] = Value(entry.value->kind == NodeKind::Scalar ? Text(entry) : std::string{});
            const auto* children = &node.children;
            std::string kind;
            if (node.kind == Kind::All) kind = "all";
            else if (node.kind == Kind::Any) kind = "any";
            else if (node.kind == Kind::Not)
            {
                if (node.children.size() != 1 || node.children.front().entry != node.entry)
                    return Error(diagnostics, "native_binding.metadata_parts_invalid",
                        "invalid negation group", entry.span);
                kind = "not";
                children = &node.children.front().children;
            }
            else
            {
                const NativeOperatorDeclaration* declaration = nullptr;
                if (entry.value->kind == NodeKind::Block
                    && (!FindOperator(document, entry, true, layout.caseInsensitive, declaration, diagnostics)
                        || (!declaration && !FindKeyScope(document, entry, "predicate_scope",
                            declaration, diagnostics, definitions)))) return false;
                if (declaration && declaration->role == "predicate_scope")
                {
                    record["operator"] = Value(declaration->name);
                    if (std::any_of(spec.inheritedScopes.begin(), spec.inheritedScopes.end(),
                            [&](const auto& name) { return KeyEquals(name, declaration->name, layout.caseInsensitive); }))
                        kind = "inherited";
                    else
                    {
                        const auto quantifier = Property(*declaration, "quantifier");
                        if (!declaration->scopePaths.empty() || !Property(*declaration, "members_relation").empty()
                            || (!quantifier.empty() && quantifier != "exists"))
                            return Error(diagnostics, "native_binding.metadata_parts_scope",
                                "predicate_parts requires an explicit scope policy: " + declaration->name, entry.span);
                        kind = "scope";
                        auto& selected = scopes.emplace_back();
                        if (!Scope(*declaration, selected, diagnostics, &entry, definitions)) return false;
                        selected.sourceSpan = parser::ConvertSyntaxSpan(entry.span);
                        for (auto& step : selected.steps) step.sourceSpan = selected.sourceSpan;
                    }
                }
                else
                {
                    kind = "atom";
                    children = nullptr;
                }
                if (!PartProbe(node, scopes, kind == "scope",
                        spec.name + "." + std::to_string(parts.size() + 1), record)) return false;
            }
            record["kind"] = Value(std::move(kind));
            parts.emplace_back(std::move(record));
            if (children && !children->empty())
                stack.push_back({children, 0, static_cast<std::int64_t>(parts.size()), scopes.size()});
        }
        output[spec.name] = Value(std::move(parts));
        return true;
    }

    bool Project()
    {
        const auto& layout = interaction.layout;
        const auto declaration = std::find_if(document.Operators().begin(), document.Operators().end(),
            [&](const auto& op) { return op.metadata && op.name == layout.metadataProfile; });
        if (declaration == document.Operators().end())
            return Error(diagnostics, "native_binding.metadata_profile_missing",
                "undeclared metadata profile: " + layout.metadataProfile, interaction.entry->span);
        const auto& profile = *declaration->metadata;
        Object output;
        for (const auto& selector : profile.selectors)
        {
            std::string selection;
            bool unique = true;
            for (const auto& field : interaction.entry->value->entries)
            {
                if (!Matches(field, selector.source) || !field.value || field.value->kind != NodeKind::Block) continue;
                for (const auto& member : field.value->entries)
                {
                    if (!Matches(member, selector.member)) continue;
                    if (!selection.empty() || !member.value || member.value->kind != NodeKind::Scalar
                        || member.relation != syntax::RelationOperator::Assign)
                    {
                        unique = false;
                        break;
                    }
                    selection = Text(member);
                }
            }
            output.emplace(selector.name, Value(unique ? std::move(selection) : std::string{}));
        }
        for (const auto& flag : profile.flags)
        {
            bool value = flag.fallback;
            for (const auto& field : interaction.entry->value->entries)
            {
                if (flag.source.empty() || !Matches(field, flag.source)) continue;
                if (!Assigned(field, NodeKind::Scalar)) return false;
                const auto text = Text(field);
                if (!KeyEquals(text, "yes", layout.caseInsensitive) && !KeyEquals(text, "no", layout.caseInsensitive))
                    return Error(diagnostics, "native_binding.metadata_flag",
                        "metadata flag must be yes or no: " + flag.source, field.span);
                value = KeyEquals(text, "yes", layout.caseInsensitive);
            }
            output[flag.name] = Value((value != flag.invert)
                && (flag.subjectType.empty() || layout.subjectEntityType == flag.subjectType)
                && (!flag.requireChoice || !interaction.choices.empty()));
        }
        for (const auto& variant : profile.variants)
            if (!Variant(variant)) return false;
        const auto initialSize = bound.fields.size();
        for (const auto& group : profile.groups)
        {
            if (group.name.empty())
            {
                if (!Group(group, *interaction.entry->value, {}, output)) return false;
                continue;
            }
            List choices;
            for (std::size_t index = 0; index < initialSize; ++index)
            {
                if (bound.fields[index].role != parser::NativeInteractionFieldRole::Choice) continue;
                Object record;
                record[group.identity] = Value(bound.fields[index].identity);
                const auto prefix = group.name + "." + std::to_string(choices.size()) + ".";
                if (!Group(group, *bound.fields[index].source->value, prefix, record)) return false;
                choices.emplace_back(std::move(record));
            }
            output[group.name] = Value(std::move(choices));
        }
        for (const auto& spec : profile.predicateParts)
        {
            if (std::count_if(profile.predicateParts.begin(), profile.predicateParts.end(), [&](const auto& other) {
                    return KeyEquals(spec.source, other.source, layout.caseInsensitive);
                }) != 1)
                return Error(diagnostics, "native_binding.metadata_parts_invalid",
                    "duplicate predicate_parts source: " + spec.source, interaction.entry->span);
            for (const auto& name : spec.inheritedScopes)
                if (std::none_of(document.Operators().begin(), document.Operators().end(), [&](const auto& candidate) {
                        return candidate.role == "predicate_scope" && KeyEquals(candidate.name, name, layout.caseInsensitive);
                    }))
                    return Error(diagnostics, "native_binding.metadata_parts_scope",
                        "inherit_scope requires a declared predicate scope: " + name, interaction.entry->span);
            if (!ProjectParts(spec, output)) return false;
        }
        bound.metadata = Value(std::move(output));
        return true;
    }
};

bool ReadChoiceIdentity(
    const Entry& source,
    const parser::NativeInteractionLayout& layout,
    std::size_t index,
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
    const auto field = layout.ChoiceIdentityKey();
    const bool indexed = layout.HasChoiceIndexFallback();
    const Entry* found = nullptr;
    for (const auto& entry : source.value->entries)
    {
        if (!entry.key || !KeyEquals(entry.key->text, field,
                layout.caseInsensitive)) continue;
        if (found || !entry.relation || *entry.relation != syntax::RelationOperator::Assign
            || !entry.value || entry.value->kind != NodeKind::Scalar)
            return Error(diagnostics, "native_binding.choice_identity_invalid",
                "choice identity must occur once as an assigned scalar", entry.span);
        found = &entry;
    }
    if (!found && indexed)
    {
        identity = parser::NativeInteractionLayout::IndexedChoiceIdentity(index);
        return true;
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

// Scope / Predicate / Aggregate form a mutually recursive value-owned graph.
// A single heterogeneous worklist replaces all BindBodyArgument recursion.
struct BodyArgumentJob
{
    enum class Kind : std::uint8_t { Scope, Predicate, Expression, Node } kind;
    void* target = nullptr;
    std::size_t nodeIndex = 0;
    bool afterAggregate = false;
};

void BindBodyArgumentIterative(
    BodyArgumentJob root,
    const kernel::MechanismValue& argument,
    const kernel::AlgorithmSourceSpan& span,
    const kernel::MechanismValue* value,
    const NativeRoleArgument* role)
{
    using Kind = BodyArgumentJob::Kind;
    std::vector<BodyArgumentJob> pending{root};
    const auto push = [&](Kind kind, auto& target)
    {
        pending.push_back({kind, &target});
    };
    while (!pending.empty())
    {
        const auto job = pending.back();
        pending.pop_back();
        switch (job.kind)
        {
        case Kind::Expression:
        {
            auto& expression = *static_cast<kernel::AlgorithmSemanticExpression*>(
                job.target);
            // Newly appended Role nodes were not in the original loop.
            for (std::size_t index = expression.nodes.size(); index-- > 0;)
                pending.push_back({Kind::Node, &expression, index});
            break;
        }
        case Kind::Node:
        {
            auto& expression = *static_cast<kernel::AlgorithmSemanticExpression*>(
                job.target);
            auto& node = expression.nodes[job.nodeIndex];
            if (!job.afterAggregate && node.aggregate)
            {
                node.aggregate = std::make_shared<kernel::AlgorithmSemanticAggregate>(
                    *node.aggregate);
                auto* aggregate = node.aggregate.get();
                pending.push_back({Kind::Node, &expression, job.nodeIndex, true});
                push(Kind::Expression, aggregate->value);
                push(Kind::Scope, aggregate->scope);
                break;
            }
            const kernel::MechanismValue argumentMarker("$argument");
            const kernel::MechanismValue valueMarker("$value");
            if (node.kind == kernel::AlgorithmSemanticExpressionKind::Constant
                && (node.constant == argumentMarker
                    || (value && node.constant == valueMarker)))
            {
                if (role && node.constant == argumentMarker)
                {
                    auto replacement = RoleArgumentExpression(*role, span);
                    replacement.nodes[1].target =
                        static_cast<kernel::AlgorithmSemanticExpressionNodeId>(
                            expression.nodes.size());
                    node = std::move(replacement.nodes[1]);
                    expression.nodes.push_back(std::move(replacement.nodes[0]));
                }
                else
                {
                    node.constant = node.constant == argumentMarker ? argument : *value;
                    node.sourceSpan = span;
                }
            }
            break;
        }
        case Kind::Scope:
        {
            auto& scope = *static_cast<kernel::AlgorithmSemanticScope*>(job.target);
            for (auto it = scope.filters.rbegin(); it != scope.filters.rend(); ++it)
            {
                push(Kind::Expression, it->right);
                push(Kind::Expression, it->left);
            }
            for (auto it = scope.predicates.rbegin(); it != scope.predicates.rend(); ++it)
                push(Kind::Predicate, *it);
            for (auto it = scope.graphNeighbors.rbegin(); it != scope.graphNeighbors.rend(); ++it)
                push(Kind::Scope, *it);
            if (scope.graphCost) push(Kind::Expression, *scope.graphCost);
            if (scope.graphGoal) push(Kind::Expression, *scope.graphGoal);
            if (scope.graphStart) push(Kind::Expression, *scope.graphStart);
            if (scope.collection) push(Kind::Expression, *scope.collection);
            break;
        }
        case Kind::Predicate:
        {
            auto& predicate = *static_cast<AlgorithmSemanticPredicate*>(job.target);
            predicate.sourceSpan = span;
            for (auto it = predicate.children.rbegin(); it != predicate.children.rend(); ++it)
                push(Kind::Predicate, *it);
            if (predicate.scope) push(Kind::Scope, *predicate.scope);
            push(Kind::Expression, predicate.right);
            push(Kind::Expression, predicate.left);
            break;
        }
        }
    }
}

void BindBodyArgument(
    AlgorithmSemanticPredicate& predicate,
    const kernel::MechanismValue& argument,
    const kernel::AlgorithmSourceSpan& span,
    const kernel::MechanismValue* value = nullptr,
    const NativeRoleArgument* role = nullptr)
{
    BindBodyArgumentIterative({BodyArgumentJob::Kind::Predicate, &predicate},
        argument, span, value, role);
}

void BindMemberOrigin(kernel::AlgorithmSemanticScope& scope, kernel::AlgorithmSemanticScope* memberOrigin,
    const kernel::AlgorithmSourceSpan& span, const std::string& fallbackRole)
{
    if (memberOrigin)
    {
        if (memberOrigin->name.empty())
            memberOrigin->name = "native_member_origin_" + std::to_string(span.begin.source)
                + "_" + std::to_string(span.begin.offset);
        scope.root = kernel::AlgorithmSemanticScopeRootKind::Named;
        scope.contextName = memberOrigin->name;
    }
    else
    {
        scope.root = kernel::AlgorithmSemanticScopeRootKind::Role;
        scope.role = fallbackRole;
    }
}

bool ProjectInteractionEffect(
    AlgorithmSemanticEffectBlock& block, const kernel::AlgorithmSemanticScope& required,
    const parser::NativeSourceDocument& document, const parser::NativeInteractionLayout& layout,
    NativeSemanticBindingCache& cache, std::string_view membersRelation,
    kernel::AlgorithmSemanticScope* memberOrigin, parser::DiagnosticBag& diagnostics)
{
    using Root = kernel::AlgorithmSemanticScopeRootKind;
    if (required.root != Root::Current || !required.requiredEntityType || !required.steps.empty()) return true;
    const auto rules = cache.effectProjections.find(document.SharedOperators().get());
    if (rules == cache.effectProjections.end()) return true;
    const NativeOperatorDeclaration* selected = nullptr;
    for (const auto* rule : rules->second)
    {
        if (kernel::StableEntityTypeId(Property(*rule, "target_type")) != required.requiredEntityType) continue;
        if (memberOrigin)
        {
            if (membersRelation.empty() || Property(*rule, "members_relation") != membersRelation) continue;
        }
        else if (layout.subjectEntityType.empty() || Property(*rule, "subject_type") != layout.subjectEntityType) continue;
        if (selected)
            return Error(diagnostics, "native_binding.effect_projection_ambiguous",
                "multiple projections select the same interaction effect", block.sourceSpan);
        selected = rule;
    }
    if (!selected) return true;
    AlgorithmSemanticEffectBlock wrapper;
    wrapper.scope.sourceSpan = wrapper.sourceSpan = block.sourceSpan;
    wrapper.scope.requiredEntityType = required.requiredEntityType;
    BindMemberOrigin(wrapper.scope, memberOrigin, block.sourceSpan, Property(*selected, "role_name"));
    if (!memberOrigin)
    {
        if (std::none_of(layout.contextRoles.begin(), layout.contextRoles.end(), [&](const auto& role) {
            return role.name == wrapper.scope.role && role.entityType == Property(*selected, "target_type")
                && role.cardinality != "many";
        }))
            return Error(diagnostics, "native_binding.effect_projection_role_invalid",
                "interaction effect requires a matching single target role: " + wrapper.scope.role, block.sourceSpan);
    }
    wrapper.minimumMatches = 1;
    wrapper.maximumMatches = 1;
    wrapper.blocks.push_back(std::move(block));
    wrapper.sequence.push_back({AlgorithmSemanticEffectBlock::StepKind::Block, 0});
    block = std::move(wrapper);
    return true;
}

bool BindEffects(
    const Node& source,
    const parser::NativeSourceDocument& document,
    const parser::NativeInteractionLayout& layout,
    AlgorithmSemanticEffectBlock& output,
    parser::DiagnosticBag& diagnostics,
    const kernel::StaticDefinitionRegistry* definitions,
    const NativeAssemblyBindingContext* assemblies,
    NativeSemanticBindingCache& cache,
    const std::vector<std::string>* ignored = nullptr,
    std::size_t depth = 0,
    std::string_view membersRelation = {},
    kernel::AlgorithmSemanticScope* memberOrigin = nullptr,
    std::string_view parentScopeName = {},
    kernel::EntityTypeId absentMemberType = {}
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
        const NativeOperatorDeclaration* declaration = nullptr;
        if (!FindOperator(document, entry, false, layout.caseInsensitive, declaration, diagnostics))
        {
            success = false;
            continue;
        }
        MissingDefinitionScope missing;
        if (declaration == nullptr && !FindKeyScope(document, entry, "effect_scope", declaration, diagnostics, definitions, &missing))
        {
            success = false;
            continue;
        }
        const bool fallback = !declaration && missing.source;
        if (fallback)
        {
            const auto target = Property(*missing.source, "missing_key_scope");
            for (const auto& candidate : document.Operators())
            {
                if (candidate.role != "effect_scope" || candidate.name != target) continue;
                const auto pattern = Property(candidate, "key_pattern");
                if (declaration || pattern.empty() || !Property(candidate, "key_definition_type").empty()
                    || !Property(candidate, "members_relation").empty() || !std::regex_match(missing.key, std::regex(pattern)))
                    return Error(diagnostics, "native_binding.scope_key_invalid",
                        "missing key fallback requires one matching direct keyed Scope: " + target, entry.key->span);
                declaration = &candidate;
            }
            if (!declaration)
                return Error(diagnostics, "native_binding.scope_key_invalid",
                    "missing key fallback Scope is not declared: " + target, entry.key->span);
            diagnostics.Warning("native_binding.effect_scope_definition_missing",
                "missing " + Property(*missing.source, "key_definition_type") + " key " + std::string(name)
                    + "; using " + target + " " + missing.key + " if present, without members or member filter",
                parser::ConvertSyntaxSpan(entry.span));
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
            const auto probability = Property(*declaration, "probability_field");
            if (!probability.empty())
            {
                std::uint32_t scale = 0;
                if (!ReadChoiceScale(*declaration, scale)) return false;
                const auto field = std::find_if(entry.value->entries.begin(), entry.value->entries.end(),
                    [&](const Entry& member) { return member.key && KeyEquals(member.key->text, probability, layout.caseInsensitive); });
                if (field == entry.value->entries.end())
                {
                    success = Error(diagnostics, "native_binding.parameter_missing",
                        "probability field is missing: " + probability, entry.span) && success;
                    continue;
                }
                auto numeric = *declaration;
                numeric.properties["argument_type"] = "decimal";
                kernel::MechanismValue amount;
                if (!ScalarArgument(*field, numeric, amount, diagnostics))
                {
                    success = false;
                    continue;
                }
                total = scale;
                const auto weight = static_cast<std::uint64_t>(std::clamp(std::get<double>(amount.data), 0.0, static_cast<double>(scale)));
                choice.weights = {weight, total - weight};
                choice.blocks.resize(2);
                for (auto& branch : choice.blocks)
                {
                    branch.scope.root = kernel::AlgorithmSemanticScopeRootKind::Current;
                    branch.scope.sourceSpan = choice.sourceSpan;
                    branch.sourceSpan = choice.sourceSpan;
                }
                const std::vector<std::string> metadata{probability};
                choiceSuccess = BindEffects(*entry.value, document, layout, choice.blocks.front(), diagnostics,
                    definitions, assemblies, cache, &metadata, depth + 1, membersRelation, memberOrigin, parentScopeName, absentMemberType);
            }
            else for (const auto& branch : entry.value->entries)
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
                const auto bodySuccess = BindEffects(*branch.value, document, layout, body, diagnostics,
                    definitions, assemblies, cache, nullptr, depth + 1, membersRelation, memberOrigin, {}, absentMemberType);
                choiceSuccess = bodySuccess && choiceSuccess;
                choice.weights.push_back(weight);
                choice.blocks.push_back(std::move(body));
            }
            if (choiceSuccess && total == 0)
                choiceSuccess = Error(diagnostics, "native_binding.choice_weight_empty",
                    "weighted Effect choice total must be positive", entry.span);
            if (choiceSuccess && Property(*declaration, "cumulative_boundary") == "inclusive")
            {
                const auto last = std::find_if(choice.weights.rbegin(), choice.weights.rend(),
                    [](std::uint64_t weight) { return weight != 0; });
                --*last;
                ++choice.weights.front();
            }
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
                    document, layout, bound, diagnostics, definitions, cache, depth + 1,
                    false, nullptr, membersRelation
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
            Entry fallbackEntry;
            if (fallback)
            {
                fallbackEntry.key = entry.key;
                fallbackEntry.key->text = missing.key;
            }
            if (!Property(*declaration, "key_pattern").empty())
            {
                nested.minimumMatches = fallback ? 0 : 1;
                nested.maximumMatches = 1;
            }
            const bool scopeSuccess = declaration->scopePaths.empty()
                ? Scope(*declaration, nested.scope, diagnostics, fallback ? &fallbackEntry : &entry, definitions)
                : ParseCachedScope(*declaration->scopePaths.front().back(), nested.scope, diagnostics, cache);
            nested.scope.sourceSpan = nested.sourceSpan;
            for (auto& step : nested.scope.steps) step.sourceSpan = nested.sourceSpan;
            auto* body = &nested;
            const auto members = Property(*declaration, "members_relation");
            if (!members.empty())
            {
                nested.blocks.emplace_back();
                nested.sequence.push_back({AlgorithmSemanticEffectBlock::StepKind::Block, 0});
                body = &nested.blocks.back();
                body->sourceSpan = nested.sourceSpan;
                body->scope.root = kernel::AlgorithmSemanticScopeRootKind::Current;
                body->scope.sourceSpan = nested.sourceSpan;
                kernel::AlgorithmSemanticScopeStep step;
                step.relationType = kernel::StableRelationTypeId(members);
                step.direction = Property(*declaration, "members_direction") == "incoming"
                    ? kernel::AlgorithmRelationDirection::Incoming : kernel::AlgorithmRelationDirection::Outgoing;
                step.sourceSpan = nested.sourceSpan;
                body->scope.steps.push_back(std::move(step));
            }
            const bool carryOrigin = !members.empty() || Property(*declaration, "carry_origin") == "yes";
            const bool bodySuccess = BindEffects(
                *entry.value, document, layout, *body, diagnostics, definitions, assemblies, cache,
                nullptr, depth + 1, members, carryOrigin ? (memberOrigin ? memberOrigin : &output.scope) : nullptr, declaration->name,
                fallback ? kernel::StableEntityTypeId(Property(*missing.source, "missing_member_type")) : kernel::EntityTypeId{}
            );
            if (fallback) body->trigger.reset();
            if (scopeSuccess && bodySuccess && (fallback || absentMemberType) && !declaration->effectBody
                && body->blocks.empty() && body->effects.empty() && !body->templateCall)
                continue;
            if (declaration->effectBody && body->trigger)
            {
                success = Error(diagnostics, "native_binding.sample_filter_invalid",
                    "sampled Scope requires candidate filters before sampling", entry.span) && success;
                continue;
            }
            success = scopeSuccess && bodySuccess && success;
            if (scopeSuccess && bodySuccess)
            {
                const auto requiredParent = cache.effectParents.find(declaration);
                if (requiredParent != cache.effectParents.end() && requiredParent->second != parentScopeName)
                {
                    diagnostics.Warning("native_binding.effect_context_inactive",
                        "inactive effect scope " + declaration->name + " outside " + requiredParent->second,
                        parser::ConvertSyntaxSpan(entry.span));
                    continue;
                }
                if (!declaration->scopePaths.empty())
                {
                    const auto& path = declaration->scopePaths.front();
                    for (std::size_t index = path.size() - 1; index > 0; --index)
                    {
                        AlgorithmSemanticEffectBlock parent;
                        parent.sourceSpan = nested.sourceSpan;
                        if (!ParseCachedScope(*path[index - 1], parent.scope, diagnostics, cache)) return false;
                        parent.blocks.push_back(std::move(nested));
                        parent.sequence.push_back({AlgorithmSemanticEffectBlock::StepKind::Block, 0});
                        nested = std::move(parent);
                    }
                }
                if (declaration->effectBody)
                {
                    AlgorithmSemanticEffectBlock prefix;
                    if (!ParseSemanticEffectBlockNode(*declaration->effectBody, prefix, diagnostics)) return false;
                    prefix.sequence.push_back({AlgorithmSemanticEffectBlock::StepKind::Block, prefix.blocks.size()});
                    prefix.blocks.push_back(std::move(nested));
                    nested = std::move(prefix);
                }
                if (memberOrigin && !ProjectInteractionEffect(nested, nested.scope, document, layout,
                        cache, membersRelation, memberOrigin, diagnostics))
                {
                    success = false;
                    continue;
                }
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
        if (Property(*declaration, "operation") == "instantiate_assembly")
        {
            AlgorithmSemanticEffectBlock body;
            if (!assemblies || !definitions)
            {
                success = Error(diagnostics, "native_binding.assembly_sources_missing",
                    "assembly instantiation requires the declared native source catalog", entry.span) && success;
                continue;
            }
            bool skipped = false;
            if (!BindNativeAssemblyEffect(entry, *declaration, *assemblies, *definitions, body, skipped, diagnostics))
            {
                success = false;
                continue;
            }
            if (skipped) continue;
            if (declaration->predicateBody)
            {
                body.scope.requiredEntityType = kernel::StableEntityTypeId(Property(*declaration, "scope_type"));
                body.trigger.emplace();
                if (!ParseCachedPredicate(*declaration->predicateBody, *body.trigger, diagnostics, cache)) return false;
                BindBodyArgument(*body.trigger, arguments.argument, body.sourceSpan, nullptr, nullptr);
            }
            if (declaration->afterAssembly
                && !BindEffects(*declaration->afterAssembly, document, layout, body, diagnostics, definitions, assemblies, cache, nullptr, depth + 1))
                success = false;
            if ((depth == 0 || memberOrigin)
                && !ProjectInteractionEffect(body, body.scope, document, layout, cache, membersRelation, memberOrigin, diagnostics))
            {
                success = false;
                continue;
            }
            output.sequence.push_back({AlgorithmSemanticEffectBlock::StepKind::Block, output.blocks.size()});
            output.blocks.push_back(std::move(body));
            continue;
        }
        if (declaration->effectBody)
        {
            std::optional<NativeRoleArgument> roleArgument;
            if (!ReadRoleArgument(*declaration, arguments, layout.caseInsensitive, roleArgument, diagnostics))
            {
                success = false;
                continue;
            }
            AlgorithmSemanticEffectBlock body;
            const auto effectTemplate = CompileEffectTemplate(*declaration, diagnostics, cache);
            if (!effectTemplate)
            {
                success = false;
                continue;
            }
            if (absentMemberType && effectTemplate->body.scope.root == kernel::AlgorithmSemanticScopeRootKind::Current
                && effectTemplate->body.scope.requiredEntityType == absentMemberType)
            {
                diagnostics.Warning("native_binding.effect_member_unavailable",
                    "Effect requires an absent Scope member: " + std::string(name), parser::ConvertSyntaxSpan(entry.span));
                continue;
            }
            if (Property(*declaration, "argument_case") == "upper")
            {
                auto& text = std::get<std::string>(arguments.argument.data);
                for (auto& character : text)
                    if (character >= 'a' && character <= 'z') character = static_cast<char>(character - 'a' + 'A');
            }
            const auto definitionType = Property(*declaration, "report_missing_definition");
            if (!definitionType.empty())
            {
                if (!definitions || !definitions->IsFrozen())
                {
                    success = Error(diagnostics, "native_binding.definition_registry_missing",
                        "Effect argument requires a loaded static Definition registry", entry.span) && success;
                    continue;
                }
                const auto& argument = std::get<std::string>(arguments.argument.data);
                const auto identity = kernel::NormalizeMechanismSymbol(Property(*declaration, "argument_definition_prefix") + argument);
                const auto* definition = definitions->Find(kernel::StableStaticDefinitionTypeId(definitionType), identity);
                if (definition)
                {
                    const auto field = definition->fields.find(Property(*declaration, "argument_definition_field"));
                    if (field == definition->fields.end() || field->second.Kind() != arguments.argument.Kind())
                    {
                        success = Error(diagnostics, "native_binding.effect_identity_invalid",
                            "Effect Definition identity is missing or has the wrong type", entry.span) && success;
                        continue;
                    }
                    if (std::get<std::string>(field->second.data) != argument) definition = nullptr;
                }
                if (!definition)
                {
                    diagnostics.Warning("native_binding.effect_definition_missing",
                        "Inactive effect " + std::string(name) + ": missing " + definitionType + " " + argument,
                        parser::ConvertSyntaxSpan(arguments.argumentSource->span));
                    continue;
                }
            }
            body.scope.root = kernel::AlgorithmSemanticScopeRootKind::Current;
            body.scope.sourceSpan = parser::ConvertSyntaxSpan(entry.span);
            body.templateCall = std::make_shared<kernel::AlgorithmSemanticTemplateCall>();
            body.templateCall->definition = effectTemplate;
            body.templateCall->arguments.push_back(roleArgument
                ? RoleArgumentExpression(*roleArgument, parser::ConvertSyntaxSpan(entry.span))
                : Constant(arguments.argument, entry.span));
            if (arguments.value) body.templateCall->arguments.push_back(Constant(*arguments.value, entry.span));
            body.sourceSpan = parser::ConvertSyntaxSpan(entry.span);
            if (roleArgument)
            {
                kernel::AlgorithmSemanticScope role;
                role.root = kernel::AlgorithmSemanticScopeRootKind::Role;
                role.role = roleArgument->role;
                role.name = roleArgument->context;
                WrapEffectContext(body, std::move(role));
            }
            const auto originContext = Property(*declaration, "origin_context");
            if (!originContext.empty())
            {
                kernel::AlgorithmSemanticScope origin;
                BindMemberOrigin(origin, memberOrigin, body.sourceSpan, Property(*declaration, "origin_role"));
                origin.name = originContext;
                WrapEffectContext(body, std::move(origin));
            }
            if ((depth == 0 || memberOrigin)
                && !ProjectInteractionEffect(body, effectTemplate->body.scope, document, layout,
                    cache, membersRelation, memberOrigin, diagnostics))
            {
                success = false;
                continue;
            }
            output.sequence.push_back({AlgorithmSemanticEffectBlock::StepKind::Block, output.blocks.size()});
            output.blocks.push_back(std::move(body));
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

bool ContainsNativeEffectCalls(const syntax::Node& node, bool& containsCall, parser::DiagnosticBag& diagnostics)
{
    return ScanNativeEffectCalls(node, containsCall, diagnostics);
}

std::shared_ptr<const kernel::AlgorithmSemanticEffectTemplate> BindNativeCommandTemplate(
    const parser::NativeSourceBinding& library, const std::string& operation,
    parser::DiagnosticBag& diagnostics, NativeSemanticBindingCache& cache)
{
    const auto& table = library.SharedOperators();
    if (!table)
    {
        diagnostics.Error("native_binding.command_library_unresolved", "native command library was not resolved: " + library.name,
            library.declarationSpan);
        return {};
    }
    const parser::NativeOperatorDeclaration* selected = nullptr;
    for (const auto& declared : *table)
    {
        if (declared.role != "effect" || declared.name != operation) continue;
        if (selected || !declared.effectBody || !declared.argumentRoles.empty()
            || declared.properties.count("argument_pattern") || declared.properties.count("argument_case"))
        {
            diagnostics.Error("native_binding.command_contract_invalid",
                "command requires one typed effect body without token dispatch: " + library.name + "::" + operation,
                declared.declarationSpan);
            return {};
        }
        selected = &declared;
    }
    if (selected) return CompileEffectTemplate(*selected, diagnostics, cache);
    diagnostics.Error("native_binding.command_missing", "native effect command not found: " + library.name + "::" + operation,
        library.declarationSpan);
    return {};
}

bool ResolveNativeEffectCommand(
    const NativeEffectCommand& command, const std::vector<kernel::MechanismValue>& arguments,
    const kernel::FrozenRuntimeCatalog& catalog, kernel::AlgorithmSemanticContextTransaction& output,
    kernel::AlgorithmSemanticBuildReport& report, kernel::AlgorithmSemanticResolutionCache* cache)
{
    output = {};
    report = {};
    if (!command.context || !command.effect || command.effect->parameterTypes.size() != arguments.size()
        || !std::equal(arguments.begin(), arguments.end(), command.effect->parameterTypes.begin(),
            [](const auto& value, auto type) { return value.Kind() == type; }))
    {
        report.issues.push_back({kernel::AlgorithmSemanticBuildIssueCode::InvalidSourceProgram, {},
            "arguments do not match the bound native command"});
        return false;
    }
    kernel::AlgorithmSemanticEffectBlock sequence;
    sequence.scope.root = kernel::AlgorithmSemanticScopeRootKind::Subject;
    sequence.sourceSpan = sequence.scope.sourceSpan = command.effect->body.sourceSpan;
    auto& invocation = sequence.blocks.emplace_back();
    sequence.sequence.push_back({kernel::AlgorithmSemanticEffectBlock::StepKind::Block, 0});
    invocation.scope.root = kernel::AlgorithmSemanticScopeRootKind::Current;
    invocation.sourceSpan = invocation.scope.sourceSpan = command.effect->body.sourceSpan;
    invocation.templateCall = std::make_shared<kernel::AlgorithmSemanticTemplateCall>();
    invocation.templateCall->definition = command.effect;
    for (const auto& argument : arguments)
    {
        auto& expression = invocation.templateCall->arguments.emplace_back();
        expression.root = 0;
        auto& literal = expression.nodes.emplace_back();
        literal.constant = argument;
        literal.sourceSpan = invocation.sourceSpan;
    }
    return kernel::ResolveContextSemanticTransaction(command.context->precondition, sequence,
        command.context->subject, catalog, output, report, cache);
}

bool BindAlgorithmNativeEffects(AlgorithmDescriptorDocument& document,
    std::shared_ptr<const parser::NativeOperatorLibraries> libraries, parser::DiagnosticBag& diagnostics,
    NativeSemanticBindingCache* suppliedCache)
{
    if (!document.deferredSemanticProgram) return true;
    NativeSemanticBindingCache localCache;
    auto& cache = suppliedCache ? *suppliedCache : localCache;
    NativeOperatorDeclaration declaration;
    declaration.effectBody = &document.deferredSemanticProgram->node;
    declaration.effectLibraries = std::move(libraries);
    auto program = std::make_shared<kernel::AlgorithmSemanticProgram>();
    const auto errors = diagnostics.ErrorCount();
    if (!NativeEffectExpansion(declaration, diagnostics, cache).Parse(*program))
    {
        if (diagnostics.ErrorCount() == errors)
            diagnostics.Error("dillen.authoring.algorithm_rejected",
                "Algorithm native Effect binding failed: " + document.value.canonicalName,
                document.declarationSpan);
        diagnostics.Note("native_binding.apply_effect_call",
            "while binding Algorithm " + document.value.canonicalName,
            document.declarationSpan);
        return false;
    }
    if (!program->readOwnWrites)
    {
        diagnostics.Error("dillen.authoring.apply_effect_read_own_writes_required",
            "Synchronous apply_effect requires semantic_program.read_own_writes = yes",
            document.declarationSpan);
        return false;
    }
    std::uint32_t declared = 0;
    for (const auto& stage : program->stages) declared |= static_cast<std::uint32_t>(stage.first);
    if (declared != static_cast<std::uint32_t>(document.value.entryPoints))
    {
        diagnostics.Error("dillen.authoring.algorithm_program_entry_mismatch",
            "semantic_program stages must exactly match entry_points", document.declarationSpan);
        return false;
    }
    program->entryPoints = document.value.entryPoints;
    document.value.semanticProgram = std::move(program);
    document.deferredSemanticProgram.reset();
    return true;
}

bool ResolveHistoryRecordEffect(
    const parser::NativeSourceDocument& document, const syntax::Entry& effect,
    kernel::EntityTypeId subjectType, const kernel::FrozenRuntimeCatalog& catalog,
    const kernel::StaticDefinitionRegistry& definitions, NativeSemanticBindingCache& cache,
    kernel::AlgorithmSemanticContextTransaction& output, parser::DiagnosticBag& diagnostics)
{
    output = {};
    if (!document.structured || effect.relation != syntax::RelationOperator::Assign || !effect.value)
        return Error(diagnostics, "native_binding.history_effect_invalid", "history effect requires an assigned block", effect.span);
    parser::NativeInteractionLayout layout;
    layout.caseInsensitive = true;
    kernel::AlgorithmSemanticEffectBlock block;
    block.scope.root = kernel::AlgorithmSemanticScopeRootKind::Subject;
    block.sourceSpan = parser::ConvertSyntaxSpan(effect.span);
    if (!BindEffects(*effect.value, document, layout, block, diagnostics, &definitions, nullptr, cache)) return false;
    kernel::AlgorithmSemanticPredicate always;
    always.kind = kernel::AlgorithmSemanticPredicateKind::Literal;
    always.literal = true;
    always.sourceSpan = block.sourceSpan;
    kernel::AlgorithmSemanticQuerySubject subject;
    subject.referenceType = subjectType.value;
    kernel::AlgorithmSemanticBuildReport report;
    if (kernel::ResolveContextSemanticTransaction(always, block, subject, catalog, output, report)) return true;
    for (const auto& issue : report.issues)
        diagnostics.Error("native_binding.history_effect_unresolved", issue.message, issue.sourceSpan);
    return false;
}

bool BindNativeSourceDocument(
    const parser::NativeSourceDocument& document,
    std::vector<BoundNativeInteraction>& output,
    parser::DiagnosticBag& diagnostics,
    const kernel::StaticDefinitionRegistry* definitions,
    const NativeAssemblyBindingContext* assemblies,
    NativeSemanticBindingCache* suppliedCache,
    const parser::NativeInteraction* single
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
    NativeSemanticBindingCache localCache;
    auto& cache = suppliedCache ? *suppliedCache : localCache;
    bool success = true;
    const auto& table = document.SharedOperators();
    if (!cache.validatedTables.count(table.get()))
    {
        for (const NativeOperatorDeclaration& declaration : document.Operators())
            success = ValidateDeclaration(declaration, diagnostics, true, &cache) && success;
        std::map<const NativeOperatorDeclaration*, std::string> parents;
        for (const auto& rule : document.Operators())
        {
            if (rule.role != "effect_context") continue;
            const auto scopeFor = [&](const std::string& name) -> const NativeOperatorDeclaration* {
                const NativeOperatorDeclaration* match = nullptr;
                for (const auto& candidate : document.Operators())
                {
                    if (candidate.role != "effect_scope" || candidate.name != name) continue;
                    if (match) return nullptr;
                    match = &candidate;
                }
                return match;
            };
            const auto* enclosing = scopeFor(Property(rule, "parent"));
            const auto* nested = scopeFor(Property(rule, "child"));
            if (!enclosing || !nested || enclosing == nested || !parents.emplace(nested, enclosing->name).second)
                success = Error(diagnostics, "native_binding.effect_context_invalid",
                    "effect context requires distinct, unambiguous scopes and a unique parent", rule.declarationSpan);
        }
        if (success)
        {
            cache.effectParents.insert(parents.begin(), parents.end());
            cache.validatedTables.insert(table.get());
            cache.tables.push_back(table);
            for (const auto& declaration : document.Operators())
                if (declaration.role == "effect_projection")
                    cache.effectProjections[table.get()].push_back(&declaration);
        }
    }
    if (!success) return false;
    std::vector<BoundNativeInteraction> bound;
    const auto count = single ? std::size_t{1} : document.interactions.size();
    for (std::size_t position = 0; position < count; ++position)
    {
        const auto& interaction = single ? *single : document.interactions[position];
        BoundNativeInteraction item;
        item.identity = interaction.identity;
        item.identityNamespace = interaction.layout.identityNamespace;
        item.admitOnSchedule = interaction.layout.admitOnSchedule;
        item.source = interaction.entry;
        if (!item.identityNamespace.empty() || !interaction.layout.selectedIdentities.empty())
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
        if (!interaction.layout.selectedIdentities.empty()
            && std::find(interaction.layout.selectedIdentities.begin(), interaction.layout.selectedIdentities.end(), item.identity)
                == interaction.layout.selectedIdentities.end()) continue;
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
            for (const auto& declaration : interaction.layout.contextInputs)
            {
                const std::map<std::string, kernel::MechanismValueKind> kinds{
                    {"integer", kernel::MechanismValueKind::Integer}, {"decimal", kernel::MechanismValueKind::Decimal},
                    {"boolean", kernel::MechanismValueKind::Boolean}, {"string", kernel::MechanismValueKind::String},
                    {"reference", kernel::MechanismValueKind::Reference},
                    {"object", kernel::MechanismValueKind::Object}, {"list", kernel::MechanismValueKind::List}};
                kernel::MechanismFieldSchema input;
                input.name = declaration.name;
                input.kind = kinds.at(declaration.kind);
                input.required = true;
                item.subject->inputs.push_back(std::move(input));
            }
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
        std::size_t choiceIndex = 0;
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
                        *result.predicate, diagnostics, definitions, cache, 0, true, &item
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
                    fieldSuccess = ReadChoiceIdentity(*field.entry, interaction.layout, choiceIndex++,
                        result.identity, diagnostics);
                    choiceData.emplace_back(interaction.layout.ChoiceIdentityKey());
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
                        *result.effect, diagnostics, definitions, assemblies, cache,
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
        if (choiceIndex == 0 && interaction.layout.HasChoiceIndexFallback())
            success = Error(diagnostics, "native_binding.choice_required",
                "indexed interaction requires at least one choice; no unnamed entry can be inferred", interaction.entry->span);
        for (const auto& name : interaction.layout.missingPredicateTrueFields)
        {
            const bool present = std::any_of(interaction.fields.begin(), interaction.fields.end(),
                [&](const auto& field) {
                    return field.entry->key && KeyEquals(field.entry->key->text, name,
                        interaction.layout.caseInsensitive);
                });
            if (present) continue;
            BoundNativeField result;
            result.role = parser::NativeInteractionFieldRole::Predicate;
            result.identity = name;
            result.source = interaction.entry;
            result.predicate.emplace();
            result.predicate->kind = kernel::AlgorithmSemanticPredicateKind::Literal;
            result.predicate->literal = true;
            result.predicate->sourceSpan = parser::ConvertSyntaxSpan(interaction.entry->span);
            GuardPredicate(*result.predicate, interaction.layout.subjectGuardComponent,
                interaction.layout.subjectGuardField, result.predicate->sourceSpan);
            if (std::any_of(interaction.layout.commitPredicateFields.begin(),
                    interaction.layout.commitPredicateFields.end(), [&](const auto& field) {
                        return KeyEquals(field, name, interaction.layout.caseInsensitive);
                    })) item.commitPredicateIndices.push_back(item.fields.size());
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
                    GuardPredicate(*item.unguardedInvocation, interaction.layout.subjectGuardComponent,
                        interaction.layout.subjectGuardField, parser::ConvertSyntaxSpan(interaction.entry->span));
                }
            }
        }
        if (item.commitPredicateIndices.size() != interaction.layout.commitPredicateFields.size()
            && !item.unguardedInvocation)
            success = Error(diagnostics, "native_binding.commit_predicate_missing",
                "declared commit_predicate field is absent from the interaction", interaction.entry->span);
        success = ValidateChoiceIdentities(item, diagnostics) && success;
        if (success && !interaction.layout.metadataProfile.empty())
            success = MetadataProjector{document, interaction, definitions, cache, diagnostics, item}.Project();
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
    parser::DiagnosticBag& diagnostics,
    kernel::AlgorithmSemanticResolutionCache* suppliedCache
)
{
    const auto localCache = suppliedCache ? nullptr : kernel::CreateAlgorithmSemanticResolutionCache();
    auto* cache = suppliedCache ? suppliedCache : localCache.get();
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
                    *interaction.subject, catalog, *field.resolvedEffect, report, cache))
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
    auto commitPredicate = NativeCommitPredicate(interaction);
    if (interaction.identityNamespace.empty() || interaction.identity.empty()
        || interaction.identityNamespace.find("::") != std::string::npos
        || interaction.identity.find("::") != std::string::npos
        || !interaction.subject || !commitPredicate)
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
    definition.metadata = interaction.metadata;
    definition.admitOnSchedule = interaction.admitOnSchedule;
    definition.precondition = std::move(*commitPredicate);
    definition.sourceSpan = span;
    auto common = std::make_shared<kernel::AlgorithmSemanticEffectTemplate>();
    common->identity = definition.canonicalName + "::common_effect";
    common->contextProgramBody = true;
    common->body.scope.root = kernel::AlgorithmSemanticScopeRootKind::Current;
    common->body.sourceSpan = span;
    const auto append = [&diagnostics, span](AlgorithmSemanticEffectBlock& sequence, const BoundNativeField& field) {
        if (!field.effect)
        {
            diagnostics.Error("native_binding.effect_missing",
                "native Effect sequence contains an unbound Effect field",
                field.source ? parser::ConvertSyntaxSpan(field.source->span) : span);
            return false;
        }
        sequence.sequence.push_back({AlgorithmSemanticEffectBlock::StepKind::Block, sequence.blocks.size()});
        sequence.blocks.push_back(*field.effect);
        return true;
    };
    for (const auto& field : interaction.fields)
        if (field.role == parser::NativeInteractionFieldRole::Effect && !append(common->body, field))
            return false;
    const std::shared_ptr<const kernel::AlgorithmSemanticEffectTemplate> commonDefinition = std::move(common);
    const auto makeSequence = [&commonDefinition](kernel::AlgorithmSourceSpan callSpan) {
        AlgorithmSemanticEffectBlock sequence;
        sequence.scope.root = kernel::AlgorithmSemanticScopeRootKind::Subject;
        sequence.sourceSpan = callSpan;
        AlgorithmSemanticEffectBlock call;
        call.scope.root = kernel::AlgorithmSemanticScopeRootKind::Current;
        call.sourceSpan = callSpan;
        call.templateCall = std::make_shared<kernel::AlgorithmSemanticTemplateCall>();
        call.templateCall->definition = commonDefinition;
        sequence.blocks.push_back(std::move(call));
        sequence.sequence.push_back({AlgorithmSemanticEffectBlock::StepKind::Block, 0});
        return sequence;
    };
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
        entry.effects = makeSequence(field.source ? parser::ConvertSyntaxSpan(field.source->span) : span);
        if (!append(entry.effects, field)) return false;
        definition.entries.push_back(std::move(entry));
    }
    if (definition.entries.empty())
    {
        kernel::ContextEntryDefinition entry;
        entry.effects = makeSequence(span);
        definition.entries.push_back(std::move(entry));
    }
    output = std::move(definition);
    return true;
}

}
