#include <algorithm>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include "native_semantic_binding.hpp"
#include "authoring_parser.hpp"
#include "mechanism_ids.hpp"
#include "parser_registry.hpp"
#include "source_buffer.hpp"
#include "template_registry.hpp"

namespace {

using namespace dillen;

std::shared_ptr<parser::NativeSourceDocument> ParseDocument(
    const std::string& body,
    parser::DiagnosticBag& diagnostics
)
{
    const parser::SourceBuffer layoutSource(
        700,
        "sample/source_layout.dsource",
        "sample/source_layout.dsource",
        R"(source_layout = {
            binding = {
                name = sample.interactions
                pattern = sample/**/*.txt
                content_type = sample.text
                mode = document_or_tokens
                interaction = {
                    item_path = story/*
                    identity = field:code
                    subject_type = sample.actor
                    predicate = gate
                    effect = action
                    choice = option
                    choice_identity = field:code
                    choice_data = label
                    logical_all = and
                    logical_any = or
                    logical_not = not
                }
                operator = {
                    name = enabled
                    role = predicate
                    argument_type = boolean
                    field_source = component
                    component = sample.state
                    field = enabled
                    compare = source
                }
                operator = {
                    name = near
                    role = predicate_scope
                    root = current
                    relation = sample.link
                    quantifier = exists
                }
                operator = {
                    name = neighbors_at_least_two
                    role = predicate_scope
                    root = current
                    relation = sample.link
                    quantifier = count
                    minimum = 2
                }
                operator = {
                    name = visits
                    role = effect
                    argument_type = integer
                    operation = add_mechanism_field
                    field = visits
                }
                operator = {
                    name = each_neighbor
                    role = effect_scope
                    root = current
                    relation = sample.link
                }
                operator = { name = limit role = effect_filter }
            }
        })"
    );
    parser::TemplateRegistry layoutTemplates;
    parser::ParserRegistry layoutParsers;
    if (!parser::RegisterSourceLayoutFrontend(
            layoutTemplates, layoutParsers)) return {};
    parser::ParseArtifact layoutArtifact;
    const parser::ParserDescriptor* layoutParser =
        layoutParsers.Find(parser::kSourceLayoutParser);
    if (layoutParser == nullptr
        || !layoutParser->parseSource(
            layoutSource, diagnostics, layoutArtifact)) return {};
    const auto* bindings = layoutArtifact.As<
        std::vector<parser::NativeSourceBinding>>();
    parser::TemplateRegistry templates;
    parser::ParserRegistry parsers;
    if (bindings == nullptr || bindings->size() != 1
        || !parser::RegisterNativeSourceBindings(
            *bindings, templates, parsers, diagnostics)) return {};
    parser::ParseArtifact artifact;
    const parser::SourceBuffer source(
        701,
        "sample/story.txt",
        "sample/story.txt",
        body
    );
    if (!parsers.All().front().parseSource(source, diagnostics, artifact))
        return {};
    const auto* result = artifact.As<
        std::shared_ptr<parser::NativeSourceDocument>>();
    return result == nullptr ? nullptr : *result;
}

bool HasCode(
    const parser::DiagnosticBag& diagnostics,
    const std::string& code
)
{
    for (const parser::Diagnostic& issue : diagnostics.All())
    {
        if (issue.code == code) return true;
    }
    return false;
}

bool CheckAssignmentComparison()
{
    using Compare = kernel::AlgorithmCompareOperator;
    const std::vector<std::pair<std::string, Compare>> comparisons = {
        {"=", Compare::GreaterOrEqual}, {"!=", Compare::NotEqual},
        {"<", Compare::Less}, {"<=", Compare::LessOrEqual},
        {">", Compare::Greater}, {">=", Compare::GreaterOrEqual}
    };
    for (const auto& comparison : comparisons)
    {
        parser::DiagnosticBag diagnostics;
        auto document = ParseDocument("story = { scene = { code = threshold gate = { enabled "
            + comparison.first + " 3 } } }", diagnostics);
        if (!document) return false;
        auto& declaration = document->operators.front();
        declaration.properties["argument_type"] = "integer";
        declaration.properties["assignment_compare"] = "ge";
        std::vector<authoring::BoundNativeInteraction> bound;
        if (!authoring::BindNativeSourceDocument(*document, bound, diagnostics)
            || diagnostics.HasErrors() || bound.size() != 1
            || bound.front().fields[1].predicate->children.front().compare != comparison.second
            || bound.front().fields[1].predicate->children.front().sourceSpan.begin.source != 701)
            return false;
        declaration.properties.erase("assignment_compare");
        if (!authoring::BindNativeSourceDocument(*document, bound, diagnostics)
            || bound.front().fields[1].predicate->children.front().compare
                != (comparison.first == "=" ? Compare::Equal : comparison.second)) return false;
        const auto valid = declaration.properties;
        for (const auto& invalid : std::vector<std::pair<std::string, std::string>>{
                {"source", ""}, {"source", "source"}, {"source", "unknown"},
                {"ge", "ge"}, {"", "ge"}})
        {
            declaration.properties = valid;
            declaration.properties["compare"] = invalid.first;
            declaration.properties["assignment_compare"] = invalid.second;
            parser::DiagnosticBag invalidDiagnostics;
            if (authoring::BindNativeSourceDocument(*document, bound, invalidDiagnostics)
                || !bound.empty()
                || !HasCode(invalidDiagnostics, "native_binding.assignment_compare_invalid")) return false;
        }
    }
    return true;
}

bool CheckNativeIdentityPredicates()
{
    std::ifstream input("Dillen-Game/events/source_layout.dsource", std::ios::binary);
    if (!input) return false;
    const std::string layoutText((std::istreambuf_iterator<char>(input)),
        std::istreambuf_iterator<char>());
    parser::TemplateRegistry layoutTemplates;
    parser::ParserRegistry layoutParsers;
    parser::DiagnosticBag diagnostics;
    parser::ParseArtifact layoutArtifact;
    if (!parser::RegisterSourceLayoutFrontend(layoutTemplates, layoutParsers)) return false;
    const auto* frontend = layoutParsers.Find(parser::kSourceLayoutParser);
    const parser::SourceBuffer layoutSource(703, "events/source_layout.dsource",
        "Dillen-Game/events/source_layout.dsource", layoutText);
    if (!frontend || !frontend->parseSource(layoutSource, diagnostics, layoutArtifact)) return false;
    const auto* bindings = layoutArtifact.As<std::vector<parser::NativeSourceBinding>>();
    parser::TemplateRegistry templates;
    parser::ParserRegistry parsers;
    if (!bindings || !parser::RegisterNativeSourceBindings(*bindings, templates, parsers, diagnostics)) return false;
    const auto parse = [&](const std::string& body) {
        parser::ParseArtifact artifact;
        const parser::SourceBuffer source(704, "events/identity.txt", "events/identity.txt", body);
        if (!parsers.All().front().parseSource(source, diagnostics, artifact))
            return std::shared_ptr<parser::NativeSourceDocument>{};
        const auto* document = artifact.As<std::shared_ptr<parser::NativeSourceDocument>>();
        return document ? *document : nullptr;
    };
    auto document = parse(R"(
        country_event = { id = 1 trigger = { tag = "JAP" } }
        province_event = { id = 2 trigger = { province_id = 630 } }
        country_event = { id = 3 trigger = { TAG != CHI } }
        country_event = { id = 4 trigger = { is_core = 630 } }
        province_event = { id = 5 trigger = { controlled_by = JAP } }
        province_event = { id = 6 trigger = { owned_by = CHI } }
    )");
    std::vector<authoring::BoundNativeInteraction> bound;
    if (!document || !authoring::BindNativeSourceDocument(*document, bound, diagnostics)
        || diagnostics.HasErrors() || bound.size() != 6) return false;
    for (std::size_t index = 0; index < 3; ++index)
    {
        const bool province = index == 1;
        const auto& predicate = bound[index].fields[1].predicate->children.front();
        const auto& field = predicate.left.nodes.back();
        if (predicate.kind != kernel::AlgorithmSemanticPredicateKind::Compare
            || !predicate.left.nodes.front().contextName.empty()
            || predicate.left.nodes.front().kind != kernel::AlgorithmSemanticExpressionKind::ScopeValue
            || field.fieldKind != kernel::AlgorithmSemanticFieldKind::Component
            || field.component != kernel::StableComponentTypeId(province
                ? "dillen.map.geography" : "dillen.country.identity")
            || field.fieldName != (province ? "source_id" : "source_tag")
            || predicate.compare != (index == 2 ? kernel::AlgorithmCompareOperator::NotEqual
                : kernel::AlgorithmCompareOperator::Equal)
            || predicate.right.nodes.front().constant != (province ? kernel::MechanismValue(std::int64_t{630})
                : kernel::MechanismValue(index == 0 ? "JAP" : "CHI"))
            || predicate.sourceSpan.begin.source != 704) return false;
    }
    const std::vector<std::string> relations = {"dillen.country.core_on_region",
        "dillen.country.controls_region", "dillen.country.owns_region"};
    for (std::size_t index = 3; index < bound.size(); ++index)
    {
        const auto& predicate = bound[index].fields[1].predicate->children.front();
        if (predicate.kind != kernel::AlgorithmSemanticPredicateKind::Exists
            || predicate.scope->steps.front().relationType != kernel::StableRelationTypeId(relations[index - 3])
            || predicate.scope->steps.front().direction != (index == 3
                ? kernel::AlgorithmRelationDirection::Outgoing : kernel::AlgorithmRelationDirection::Incoming)
            || predicate.children.front().compare != kernel::AlgorithmCompareOperator::Equal
            || predicate.children.front().left.nodes.back().fieldName != (index == 3 ? "source_id" : "source_tag"))
            return false;
    }
    document = parse(R"(
        country_event = { id = 27 trigger = { head_of_state = 12001 } }
        country_event = { id = 28 trigger = { head_of_government = 1002 } }
    )");
    if (!document || !authoring::BindNativeSourceDocument(*document, bound, diagnostics)
        || diagnostics.HasErrors() || bound.size() != 2) return false;
    for (std::size_t index = 0; index < bound.size(); ++index)
    {
        const auto& appointment = bound[index].fields[1].predicate->children.front();
        if (appointment.kind != kernel::AlgorithmSemanticPredicateKind::Exists
            || appointment.scope->steps.front().relationType != kernel::StableRelationTypeId(index == 0
                ? "dillen.country.head_of_state" : "dillen.country.head_of_government")
            || appointment.scope->steps.front().direction != kernel::AlgorithmRelationDirection::Outgoing
            || appointment.scope->steps.front().sourceSpan.begin.source != 704) return false;
        const auto& person = appointment.children.front();
        if (person.scope->requiredEntityType != kernel::StableEntityTypeId("dillen.person")
            || person.children.front().left.nodes.back().component != kernel::StableComponentTypeId("dillen.person.identity")
            || person.children.front().left.nodes.back().fieldName != "source_id"
            || person.children.front().compare != kernel::AlgorithmCompareOperator::Equal
            || person.children.front().right.nodes.front().constant != kernel::MechanismValue(std::int64_t{index == 0 ? 12001 : 1002}))
            return false;
    }
    document = parse(R"(
        country_event = { id = 7
            trigger = { has_country_flag = Ready dissent = 2.5
                check_variable = { which = "prepare" value >= 1.5 } has_global_flag = Shared }
            effect = { set_country_flag = Ready clr_country_flag = Ready
                set_variable = { which = "prepare" value = +1.5 }
                change_variable = { which = "prepare" value = -0.5 } government = republic }
        }
        province_event = { id = 8 trigger = { has_province_flag = Ready land_fort = 10 }
            effect = { set_province_flag = Ready } }
    )");
    if (!document || !authoring::BindNativeSourceDocument(*document, bound, diagnostics)
        || diagnostics.HasErrors() || bound.size() != 2) return false;
    const auto& conditions = bound.front().fields[1].predicate->children;
    if (conditions.size() != 4 || conditions[0].scope->requiredEntityType != kernel::StableEntityTypeId("dillen.country")
        || conditions[0].children.front().left.nodes.back().kind != kernel::AlgorithmSemanticExpressionKind::ObjectContains
        || conditions[0].children.front().left.nodes[2].constant != kernel::MechanismValue("Ready")
        || conditions[1].children.front().compare != kernel::AlgorithmCompareOperator::GreaterOrEqual
        || conditions[3].scope->role != "world"
        || conditions[3].children.front().scope->requiredEntityType != kernel::StableEntityTypeId("dillen.world.state")) return false;
    const auto& variable = conditions[2];
    if (variable.kind != kernel::AlgorithmSemanticPredicateKind::And || variable.children.size() != 2
        || variable.children.front().left.nodes.back().kind != kernel::AlgorithmSemanticExpressionKind::ObjectContains
        || variable.children[1].left.nodes.back().kind != kernel::AlgorithmSemanticExpressionKind::ObjectGet
        || variable.children[1].left.nodes.back().memberKind != kernel::MechanismValueKind::Decimal
        || variable.children[1].right.nodes.front().constant != kernel::MechanismValue(1.5)
        || variable.children[1].right.nodes.front().sourceSpan.begin.source != 704) return false;
    const auto& actions = *bound.front().fields[2].effect;
    if (actions.blocks.size() != 3 || actions.effects.size() != 2 || actions.sequence.size() != 5
        || actions.effects.front().operand->nodes[3].constant != kernel::MechanismValue(1.5)
        || actions.effects.front().operand->nodes.back().kind != kernel::AlgorithmSemanticExpressionKind::ObjectSet
        || bound[1].fields[1].predicate->children.front().scope->requiredEntityType != kernel::StableEntityTypeId("dillen.map.region")
        || bound[1].fields[2].effect->blocks.front().scope.requiredEntityType != kernel::StableEntityTypeId("dillen.map.region")) return false;
    const auto& addition = *actions.effects[1].operand;
    const auto& sum = addition.nodes[addition.nodes[addition.root].right];
    const auto& previous = addition.nodes[sum.left];
    if (addition.nodes[addition.root].kind != kernel::AlgorithmSemanticExpressionKind::ObjectSet
        || sum.kind != kernel::AlgorithmSemanticExpressionKind::Binary
        || sum.binaryOperator != kernel::AlgorithmBinaryOperator::Add
        || previous.kind != kernel::AlgorithmSemanticExpressionKind::ObjectGet
        || previous.memberKind != kernel::MechanismValueKind::Decimal
        || addition.nodes[previous.right].constant != kernel::MechanismValue(0.0)
        || addition.nodes[sum.right].constant != kernel::MechanismValue(-0.5)) return false;
    const auto& fort = bound[1].fields[1].predicate->children[1];
    if (fort.scope->requiredEntityType != kernel::StableEntityTypeId("dillen.map.region")
        || fort.children.front().kind != kernel::AlgorithmSemanticPredicateKind::And
        || fort.children.front().children[1].compare != kernel::AlgorithmCompareOperator::GreaterOrEqual
        || fort.children.front().children[1].left.nodes[1].component != kernel::StableComponentTypeId("dillen.map.buildings")
        || fort.children.front().children[1].left.nodes[2].constant != kernel::MechanismValue("land_fort")
        || fort.children.front().children[1].left.nodes.back().memberKind != kernel::MechanismValueKind::Integer
        || fort.children.front().children[1].right.nodes.front().constant != kernel::MechanismValue(std::int64_t{10})) return false;
    for (const auto& invalid : std::vector<std::pair<std::string, std::string>>{
            {"which = prepare", "native_binding.parameter_missing"},
            {"which = prepare which = other value = 1", "native_binding.parameter_duplicate"},
            {"which = prepare value = 1 extra = 2", "native_binding.parameter_undefined"},
            {"which = prepare value = 1.25", "native_binding.argument_precision_mismatch"},
            {"which = prepare value = invalid", "native_binding.argument_type_mismatch"}})
    {
        document = parse("country_event = { id = 9 trigger = { check_variable = { " + invalid.first + " } } }");
        parser::DiagnosticBag rejected;
        if (!document || authoring::BindNativeSourceDocument(*document, bound, rejected)
            || !bound.empty() || !HasCode(rejected, invalid.second)) return false;
    }
    for (const auto& value : {"1", "1.0", "1.10", "+1.5", "15e-1", "100e-3", "-0.1"})
    {
        document = parse("country_event = { id = 9 effect = { set_variable = { which = prepare value = "
            + std::string(value) + " } } }");
        parser::DiagnosticBag accepted;
        if (!document || !authoring::BindNativeSourceDocument(*document, bound, accepted)
            || accepted.HasErrors()) return false;
    }
    document = parse(R"(country_event = { id = 10 effect = { random_list = {
        200 = { dissent = 1 }
        300 = { random_list = { 1 = { dissent = -1 } 1 = { dissent = 2 } } }
        0 = { dissent = 3 }
    } } })");
    if (!document || !authoring::BindNativeSourceDocument(*document, bound, diagnostics)
        || diagnostics.HasErrors()) return false;
    const auto& selection = bound.front().fields[1].effect->blocks.front();
    if (selection.selectionStream != kernel::StableRngStreamId("dillen.events.effects")
        || selection.weights != std::vector<std::uint64_t>{200, 300, 0}
        || selection.blocks.size() != 3 || selection.scope.root != kernel::AlgorithmSemanticScopeRootKind::Current
        || selection.blocks[1].blocks.front().weights != std::vector<std::uint64_t>{1, 1}
        || selection.blocks.front().sourceSpan.begin.source != 704) return false;
    for (const auto& invalid : std::vector<std::pair<std::string, std::string>>{
            {"", "native_binding.choice_block_required"},
            {"0 = {}", "native_binding.choice_weight_empty"},
            {"-1 = {}", "native_binding.choice_weight_invalid"},
            {"1.5 = {}", "native_binding.choice_weight_invalid"},
            {"1 = 2", "native_binding.choice_weight_invalid"},
            {"1 = { unknown_effect = yes }", "native_binding.effect_undefined"},
            {"18446744073709551615 = {} 1 = {}", "native_binding.choice_weight_overflow"}})
    {
        document = parse("country_event = { id = 11 effect = { random_list = { " + invalid.first + " } } }");
        parser::DiagnosticBag rejected;
        if (!document || authoring::BindNativeSourceDocument(*document, bound, rejected)
            || !bound.empty() || !HasCode(rejected, invalid.second)) return false;
    }
    document = parse("country_event = { id = 4 trigger = { tag = JAP unknown_condition = yes } }");
    if (!document || authoring::BindNativeSourceDocument(*document, bound, diagnostics)
        || !bound.empty() || !HasCode(diagnostics, "native_binding.predicate_undefined")) return false;
    return true;
}

bool CheckRelatedFieldPredicate()
{
    parser::DiagnosticBag diagnostics;
    auto document = ParseDocument("story = { scene = { code = related gate = { enabled = yes } } }", diagnostics);
    if (!document) return false;
    auto& declaration = document->operators.front();
    declaration.properties["operation"] = "related_field";
    declaration.properties["relation"] = "sample.link";
    declaration.properties["direction"] = "incoming";
    std::vector<authoring::BoundNativeInteraction> bound;
    if (!authoring::BindNativeSourceDocument(*document, bound, diagnostics)) return false;
    const auto& predicate = bound.front().fields[1].predicate->children.front();
    if (predicate.kind != kernel::AlgorithmSemanticPredicateKind::Exists
        || predicate.scope->root != kernel::AlgorithmSemanticScopeRootKind::Current
        || predicate.scope->steps.size() != 1
        || predicate.scope->steps.front().relationType != kernel::StableRelationTypeId("sample.link")
        || predicate.scope->steps.front().direction != kernel::AlgorithmRelationDirection::Incoming
        || predicate.scope->steps.front().sourceSpan.begin.source != 701
        || predicate.children.size() != 1
        || predicate.children.front().left.nodes.front().kind != kernel::AlgorithmSemanticExpressionKind::ScopeValue
        || !predicate.children.front().left.nodes.front().contextName.empty()
        || predicate.children.front().left.nodes.back().fieldName != "enabled") return false;
    const auto valid = declaration.properties;
    for (const auto& invalid : std::vector<std::pair<std::string, std::string>>{
            {"relation", ""}, {"direction", ""}, {"direction", "sideways"}, {"operation", ""}})
    {
        declaration.properties = valid;
        declaration.properties[invalid.first] = invalid.second;
        parser::DiagnosticBag invalidDiagnostics;
        if (authoring::BindNativeSourceDocument(*document, bound, invalidDiagnostics)
            || !bound.empty()
            || !HasCode(invalidDiagnostics, "native_binding.related_field_contract_invalid")) return false;
    }
    return true;
}

}

int main()
{
    if (!CheckAssignmentComparison())
    {
        std::cerr << "Native assignment comparison confused thresholds and explicit operators\n";
        return 34;
    }
    if (!CheckNativeIdentityPredicates())
    {
        std::cerr << "Native identity predicates did not use the declared current Scope fields\n";
        return 35;
    }
    if (!CheckRelatedFieldPredicate())
    {
        std::cerr << "Native related field predicates duplicated authority or lost relation direction\n";
        return 36;
    }
    parser::DiagnosticBag diagnostics;
    auto document = ParseDocument(R"(story = {
        scene = {
            code = alpha
            gate = {
                enabled = yes
                or = { enabled != no near = { enabled = yes } }
                not = { neighbors_at_least_two = { enabled = no } }
            }
            action = {
                visits = 1
                each_neighbor = {
                    limit = { enabled = yes }
                    visits = 2
                }
                visits = 3
            }
            option = { code = go label = "Go" visits = 4 }
        }
    })", diagnostics);
    if (!document || diagnostics.HasErrors()
        || document->interactions.size() != 1)
    {
        std::cerr << "Native binding fixture could not be parsed\n";
        return 1;
    }
    std::vector<authoring::BoundNativeInteraction> bound;
    if (!authoring::BindNativeSourceDocument(
            *document, bound, diagnostics)
        || diagnostics.HasErrors() || bound.size() != 1
        || bound.front().identity != "alpha"
        || !bound.front().subject
        || bound.front().subject->referenceType
            != kernel::StableEntityTypeId("sample.actor").value
        || bound.front().fields.size() != 4)
    {
        std::cerr << "Native binding failed for declared operators\n";
        return 2;
    }
    const auto& predicate = *bound.front().fields[1].predicate;
    const auto& action = *bound.front().fields[2].effect;
    const auto& choice = *bound.front().fields[3].effect;
    if (predicate.kind != kernel::AlgorithmSemanticPredicateKind::And
        || predicate.children.size() != 3
        || predicate.children[0].kind
            != kernel::AlgorithmSemanticPredicateKind::Compare
        || predicate.children[1].kind
            != kernel::AlgorithmSemanticPredicateKind::Or
        || predicate.children[1].children[0].compare
            != kernel::AlgorithmCompareOperator::NotEqual
        || predicate.children[1].children[1].kind
            != kernel::AlgorithmSemanticPredicateKind::Exists
        || predicate.children[2].kind
            != kernel::AlgorithmSemanticPredicateKind::Not
        || predicate.children[2].children[0].children[0].kind
            != kernel::AlgorithmSemanticPredicateKind::Count
        || predicate.children[2].children[0].children[0].minimumCount != 2
        || action.sequence.size() != 3
        || action.sequence[1].kind
            != kernel::AlgorithmSemanticEffectBlock::StepKind::Block
        || !action.blocks[0].trigger
        || action.blocks[0].trigger->children.size() != 1
        || choice.effects.size() != 1
        || choice.effects[0].fieldName != "visits")
    {
        std::cerr << "Native binding lost logical, Scope, or Effect order\n";
        return 3;
    }
    parser::DiagnosticBag missingDiagnostics;
    auto missing = ParseDocument(R"(story = {
        scene = {
            code = beta
            gate = { unknown_gate = yes }
            action = { unknown_action = 1 }
        }
    })", missingDiagnostics);
    std::vector<authoring::BoundNativeInteraction> rejected = bound;
    if (!missing || authoring::BindNativeSourceDocument(
            *missing, rejected, missingDiagnostics)
        || !rejected.empty()
        || !HasCode(
            missingDiagnostics, "native_binding.predicate_undefined")
        || !HasCode(
            missingDiagnostics, "native_binding.effect_undefined"))
    {
        std::cerr << "Unregistered native operators were not rejected\n";
        return 4;
    }
    parser::DiagnosticBag typeDiagnostics;
    auto wrongType = ParseDocument(R"(story = {
        scene = {
            code = gamma
            gate = { enabled = yes }
            action = { visits = many }
        }
    })", typeDiagnostics);
    if (!wrongType || authoring::BindNativeSourceDocument(
            *wrongType, rejected, typeDiagnostics)
        || !HasCode(
            typeDiagnostics, "native_binding.argument_type_mismatch"))
    {
        std::cerr << "Native argument type was not checked\n";
        return 5;
    }
    parser::DiagnosticBag recoveredDiagnostics;
    auto recovered = ParseDocument(R"(story = {
        scene = { code = broken
    })", recoveredDiagnostics);
    if (!recovered || recovered->structured
        || authoring::BindNativeSourceDocument(
            *recovered, rejected, recoveredDiagnostics)
        || !HasCode(
            recoveredDiagnostics, "native_binding.structure_unavailable"))
    {
        std::cerr << "Recovered token-only source was bound\n";
        return 6;
    }
    const std::vector<std::pair<std::string, std::string>> invalidChoices{
        {"option = { label = missing visits = 1 }", "native_binding.choice_identity_required"},
        {"option = { code = \"\" visits = 1 }", "native_binding.choice_identity_invalid"},
        {"option = { code = { nested = x } visits = 1 }", "native_binding.choice_identity_invalid"},
        {"option = { code = first code = second visits = 1 }", "native_binding.choice_identity_invalid"},
        {"option = { code = same visits = 1 } option = { code = same visits = 2 }",
            "native_binding.duplicate_choice_identity"}
    };
    for (const auto& invalid : invalidChoices)
    {
        parser::DiagnosticBag choiceDiagnostics;
        const auto invalidDocument = ParseDocument("story = { scene = { code = identity_test "
            + invalid.first + " } }", choiceDiagnostics);
        if (!invalidDocument || authoring::BindNativeSourceDocument(*invalidDocument, rejected, choiceDiagnostics)
            || !rejected.empty() || !HasCode(choiceDiagnostics, invalid.second))
        {
            std::cerr << "Missing, malformed or duplicate choice identity was accepted\n";
            return 8;
        }
    }
    parser::DiagnosticBag identityDiagnostics;
    auto undeclaredIdentity = ParseDocument(
        "story = { scene = { code = check option = { code = go visits = 1 } } }", identityDiagnostics);
    if (!undeclaredIdentity) return 9;
    undeclaredIdentity->interactions.front().layout.choiceIdentityField.clear();
    if (authoring::BindNativeSourceDocument(*undeclaredIdentity, rejected, identityDiagnostics)
        || !HasCode(identityDiagnostics, "native_binding.choice_identity_required")) return 9;
    for (const auto& field : {std::string("missing"), std::string("action")})
    {
        document->interactions.front().layout.commitPredicateFields = {field};
        parser::DiagnosticBag commitDiagnostics;
        if (authoring::BindNativeSourceDocument(*document, rejected, commitDiagnostics)
            || !rejected.empty()) return 10;
    }
    document->interactions.front().layout.commitPredicateFields = {"gate"};
    parser::DiagnosticBag selectedDiagnostics;
    if (!authoring::BindNativeSourceDocument(*document, bound, selectedDiagnostics)
        || bound.front().commitPredicateIndices.empty()) return 11;
    kernel::ContextProgramDefinition program;
    parser::DiagnosticBag missingNamespace;
    if (authoring::BuildNativeContextProgram(bound.front(), program, missingNamespace)
        || program.id) return 12;
    bound.front().identityNamespace = "sample.test";
    parser::DiagnosticBag registrationDiagnostics;
    if (!authoring::BuildNativeContextProgram(bound.front(), program, registrationDiagnostics)
        || program.canonicalName != "sample.test::alpha" || program.entries.size() != 1
        || program.predicates.size() != 1 || program.predicates.front().name != "gate"
        || program.predicates.front().id != kernel::StableContextPredicateId(program.id, "gate")
        || program.entries.front().id != kernel::StableContextEntryId(program.id, "go")) return 13;
    auto duplicatePredicate = bound.front();
    duplicatePredicate.fields.push_back(duplicatePredicate.fields.front());
    const auto originalPredicate = std::find_if(bound.front().fields.begin(), bound.front().fields.end(),
        [](const auto& field) { return field.predicate.has_value(); });
    if (originalPredicate == bound.front().fields.end()) return 29;
    duplicatePredicate.fields.back() = *originalPredicate;
    kernel::ContextProgramDefinition rejectedPredicate = program;
    parser::DiagnosticBag duplicatePredicateDiagnostics;
    if (authoring::BuildNativeContextProgram(duplicatePredicate, rejectedPredicate, duplicatePredicateDiagnostics)
        || rejectedPredicate.id || !HasCode(duplicatePredicateDiagnostics, "native_binding.program_contract_invalid")) return 29;
    kernel::ContextProgramRegistry registry;
    if (registry.Register(program) != kernel::ContextProgramRegisterResult::Added) return 14;
    auto relocated = bound.front();
    relocated.source = undeclaredIdentity->interactions.front().entry;
    kernel::ContextProgramDefinition movedProgram;
    if (!authoring::BuildNativeContextProgram(relocated, movedProgram, registrationDiagnostics)
        || program.id != movedProgram.id
        || program.predicates.front().id != movedProgram.predicates.front().id
        || registry.Register(movedProgram) != kernel::ContextProgramRegisterResult::Duplicate) return 15;
    relocated.identityNamespace = "sample.other";
    if (!authoring::BuildNativeContextProgram(relocated, movedProgram, registrationDiagnostics)
        || program.id == movedProgram.id
        || registry.Register(movedProgram) != kernel::ContextProgramRegisterResult::Added) return 16;
    registry.Freeze();
    if (registry.Register(program) != kernel::ContextProgramRegisterResult::Frozen) return 17;
    auto declaredCase = document->interactions.front().layout;
    document->interactions.front().layout.predicateFields = {"Gate"};
    document->interactions.front().layout.caseInsensitive = true;
    std::vector<authoring::BoundNativeInteraction> caseBound;
    parser::DiagnosticBag caseDiagnostics;
    if (!authoring::BindNativeSourceDocument(*document, caseBound, caseDiagnostics)) return 30;
    caseBound.front().identityNamespace = "sample.test";
    if (!authoring::BuildNativeContextProgram(caseBound.front(), movedProgram, caseDiagnostics)
        || movedProgram.predicates.front().name != "Gate"
        || movedProgram.predicates.front().id == program.predicates.front().id) return 30;
    document->interactions.front().layout = std::move(declaredCase);
    parser::DiagnosticBag repeatedIdentity;
    auto repeated = ParseDocument("story = { scene = { code = first code = second } }", repeatedIdentity);
    if (!repeated) return 18;
    repeated->interactions.front().layout.identityNamespace = "sample.test";
    if (authoring::BindNativeSourceDocument(*repeated, rejected, repeatedIdentity)
        || !rejected.empty() || !HasCode(repeatedIdentity, "native_binding.interaction_identity_invalid")) return 18;
    document->operators[3].properties["argument_type"] = "string";
    parser::DiagnosticBag contractDiagnostics;
    if (authoring::BindNativeSourceDocument(
            *document, rejected, contractDiagnostics)
        || !HasCode(
            contractDiagnostics, "native_binding.effect_contract_invalid"))
    {
        std::cerr << "Invalid native operator contract was accepted\n";
        return 7;
    }
    std::cout << "Native Semantic binding probe: passed\n";
    for (const auto& invalid : std::vector<std::pair<std::string, std::string>>{
        {"{ named = bad }", "dillen.authoring.context_program_list_required"},
        {"{ \"\" }", "dillen.authoring.context_program_name_required"}})
    {
        parser::SourceBuffer source(702, "rulesets/invalid.druleset", "rulesets/invalid.druleset",
            "root_ruleset = { name = sample.root version = 1 required_context_programs = "
                + invalid.first + " }");
        parser::DiagnosticBag invalidDiagnostics;
        parser::ParserCursor cursor(source, invalidDiagnostics);
        parser::ParseArtifact artifact;
        if (authoring::ParseRuleset(cursor, artifact) || !HasCode(invalidDiagnostics, invalid.second)) return 19;
    }
    parser::DiagnosticBag incrementDiagnostics;
    auto increments = ParseDocument(R"(story = {
        scene = { code = increment action = { visits = 3 visits = -2 } }
    })", incrementDiagnostics);
    if (!increments) return 20;
    auto& increment = increments->operators[3];
    increment.properties["operation"] = "add_component_field";
    increment.properties["component"] = "sample.state";
    increment.properties["target"] = "outer";
    if (!authoring::BindNativeSourceDocument(*increments, bound, incrementDiagnostics)) return 20;
    const auto& effects = bound.front().fields[1].effect->effects;
    for (std::size_t index = 0; index < effects.size(); ++index)
    {
        const auto& effect = effects[index];
        const auto& expression = *effect.operand;
        if (effect.kind != kernel::AlgorithmSemanticEffectKind::SetComponentField
            || effect.component != kernel::StableComponentTypeId("sample.state")
            || effect.targetContext != "outer" || expression.root != 3
            || expression.nodes.size() != 4
            || expression.nodes[0].contextName != effect.targetContext
            || expression.nodes[1].fieldKind != kernel::AlgorithmSemanticFieldKind::Component
            || expression.nodes[1].component != effect.component
            || expression.nodes[1].fieldName != effect.fieldName
            || expression.nodes[1].target != 0
            || expression.nodes[2].constant != kernel::MechanismValue(std::int64_t{index == 0 ? 3 : -2})
            || expression.nodes[3].binaryOperator != kernel::AlgorithmBinaryOperator::Add
            || expression.nodes[3].left != 1 || expression.nodes[3].right != 2
            || expression.nodes[1].sourceSpan.begin.source != 701) return 21;
    }
    increment.properties["argument_type"] = "decimal";
    if (!authoring::BindNativeSourceDocument(*increments, bound, incrementDiagnostics)
        || bound.front().fields[1].effect->effects[1].operand->nodes[2].constant
            != kernel::MechanismValue(-2.0)) return 22;
    increment.properties.erase("target");
    increment.properties["scope_role"] = "recipient";
    parser::NativeInteractionLayout::ContextRole recipient;
    recipient.name = "recipient";
    recipient.entityType = "sample.actor";
    recipient.cardinality = "exactly_one";
    recipient.missing = "fault";
    increments->interactions.front().layout.contextRoles.push_back(recipient);
    if (!authoring::BindNativeSourceDocument(*increments, bound, incrementDiagnostics)) return 31;
    const auto& directed = *bound.front().fields[1].effect;
    if (!directed.effects.empty() || directed.blocks.size() != 2 || directed.sequence.size() != 2
        || !bound.front().subject || bound.front().subject->roles.size() != 1) return 31;
    for (std::size_t index = 0; index < directed.blocks.size(); ++index)
    {
        const auto& block = directed.blocks[index];
        if (block.scope.root != kernel::AlgorithmSemanticScopeRootKind::Role
            || block.scope.role != "recipient" || block.effects.size() != 1
            || directed.sequence[index].kind != kernel::AlgorithmSemanticEffectBlock::StepKind::Block
            || directed.sequence[index].index != index) return 32;
        const auto& effect = block.effects.front();
        const auto& expression = *effect.operand;
        if (!effect.targetContext.empty() || !expression.nodes[0].contextName.empty()
            || expression.nodes[1].target != 0 || expression.nodes[1].component != effect.component
            || expression.nodes[1].fieldName != effect.fieldName
            || expression.nodes[2].constant != kernel::MechanismValue(index == 0 ? 3.0 : -2.0)
            || expression.nodes[3].kind != kernel::AlgorithmSemanticExpressionKind::Binary
            || expression.nodes[3].binaryOperator != kernel::AlgorithmBinaryOperator::Add
            || block.sourceSpan.begin.source != 701) return 33;
    }
    increment.properties.erase("scope_role");
    increment.properties["target"] = "outer";
    increments->interactions.front().layout.contextRoles.clear();
    for (const auto* invalidType : {"boolean", "string"})
    {
        increment.properties["argument_type"] = invalidType;
        parser::DiagnosticBag invalidDiagnostics;
        if (authoring::BindNativeSourceDocument(*increments, rejected, invalidDiagnostics)
            || !rejected.empty()
            || !HasCode(invalidDiagnostics, "native_binding.effect_contract_invalid")) return 23;
    }
    increment.properties["argument_type"] = "integer";
    increment.properties.erase("component");
    parser::DiagnosticBag missingComponent;
    if (authoring::BindNativeSourceDocument(*increments, rejected, missingComponent)
        || !HasCode(missingComponent, "native_binding.effect_contract_invalid")) return 24;
    increment.properties["operation"] = "set_component_object_member";
    increment.properties["component"] = "sample.state";
    increment.properties["argument_type"] = "string";
    increment.properties["member_type"] = "boolean";
    increment.properties["member_value"] = "yes";
    const auto validProperties = increment.properties;
    parser::DiagnosticBag objectDiagnostics;
    if (!authoring::BindNativeSourceDocument(*increments, bound, objectDiagnostics)) return 25;
    const auto& objectExpression = *bound.front().fields[1].effect->effects.front().operand;
    if (objectExpression.nodes[objectExpression.root].kind != kernel::AlgorithmSemanticExpressionKind::ObjectSet
        || objectExpression.nodes.front().contextName != "outer"
        || objectExpression.nodes[objectExpression.root].sourceSpan.begin.source != 701) return 25;
    for (const auto& invalid : std::vector<std::pair<std::string, std::string>>{
            {"argument_type", "integer"}, {"member_type", "unknown"}, {"member_value", "maybe"},
            {"scope_role", "world"}, {"operation", "erase_component_object_member"}})
    {
        increment.properties = validProperties;
        increment.properties[invalid.first] = invalid.second;
        parser::DiagnosticBag invalidDiagnostics;
        if (authoring::BindNativeSourceDocument(*increments, rejected, invalidDiagnostics)
            || !rejected.empty() || !HasCode(invalidDiagnostics, "native_binding.effect_contract_invalid")) return 26;
    }
    increment.properties = validProperties;
    increment.properties.erase("target");
    increment.properties["scope_role"] = "";
    parser::DiagnosticBag emptyRole;
    if (authoring::BindNativeSourceDocument(*increments, rejected, emptyRole)
        || !rejected.empty() || !HasCode(emptyRole, "native_binding.scope_role_missing")) return 28;
    increment.properties = validProperties;
    increment.properties["operation"] = "erase_component_object_member";
    increment.properties.erase("member_type");
    increment.properties.erase("member_value");
    if (!authoring::BindNativeSourceDocument(*increments, bound, objectDiagnostics)
        || bound.front().fields[1].effect->effects.front().operand->nodes.back().kind
            != kernel::AlgorithmSemanticExpressionKind::ObjectErase) return 27;
    return 0;
}
