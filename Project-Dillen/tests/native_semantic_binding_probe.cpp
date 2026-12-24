#include <algorithm>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "native_semantic_binding.hpp"
#include "authoring_parser.hpp"
#include "native_event_dependencies.hpp"
#include "mechanism_ids.hpp"
#include "parser_registry.hpp"
#include "source_buffer.hpp"
#include "template_registry.hpp"

namespace {

using namespace dillen;

std::shared_ptr<parser::NativeSourceDocument> ParseDocument(
    const std::string& body,
    parser::DiagnosticBag& diagnostics,
    const std::string& operators = {},
    const std::string& libraries = {},
    const std::string& interactionProperties = {},
    parser::SourceId sourceId = 701,
    const std::string& bindingProperties = {}
)
{
    const auto layoutSource = std::make_shared<const parser::SourceBuffer>(
        700,
        "sample/source_layout.dsource",
        "sample/source_layout.dsource",
        R"(source_layout = {
            binding = {
                name = sample.interactions
                pattern = sample/**/*.txt
                content_type = sample.text
                mode = document_or_tokens
        )" + bindingProperties + R"(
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
        )" + interactionProperties + R"(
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
                operator = {
                    name = connected role = predicate_scope quantifier = exists
                    path = {
                        scope = { root = current name = origin }
                        scope = { root = current steps = { relation = { type = sample.link direction = outgoing } } }
                    }
                    path = {
                        scope = { root = current steps = { relation = { type = sample.link direction = incoming } } }
                    }
                }
        )" + operators + " } " + libraries + " }"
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
    if (bindings == nullptr || bindings->empty()
        || !parser::RegisterNativeSourceBindings(
            *bindings, templates, parsers, diagnostics)) return {};
    parser::ParseArtifact artifact;
    const auto source = std::make_shared<const parser::SourceBuffer>(
        sourceId,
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

bool IsConstantExpression(const kernel::AlgorithmSemanticExpression& expression,
    const kernel::MechanismValue& value, parser::SourceId source)
{
    return expression.root == 0 && expression.nodes.size() == 1
        && expression.nodes.front().kind == kernel::AlgorithmSemanticExpressionKind::Constant
        && expression.nodes.front().constant == value
        && expression.nodes.front().sourceSpan.begin.source == source
        && expression.nodes.front().sourceSpan.end.source == source;
}

bool IsParameterExpression(const kernel::AlgorithmSemanticExpression& expression,
    std::uint32_t parameter, parser::SourceId source)
{
    return expression.root == 0 && expression.nodes.size() == 1
        && expression.nodes.front().kind == kernel::AlgorithmSemanticExpressionKind::TemplateParameter
        && expression.nodes.front().templateParameter == parameter
        && expression.nodes.front().sourceSpan.begin.source == source
        && expression.nodes.front().sourceSpan.end.source == source;
}

std::vector<const kernel::AlgorithmSemanticEffectBlock*> TemplateCallBlocks(
    const kernel::AlgorithmSemanticEffectBlock& root)
{
    std::vector<const kernel::AlgorithmSemanticEffectBlock*> calls;
    const auto visit = [&](const auto& self, const kernel::AlgorithmSemanticEffectBlock& block) -> void {
        if (block.templateCall) calls.push_back(&block);
        for (const auto& child : block.blocks) self(self, child);
    };
    visit(visit, root);
    return calls;
}

bool CheckSynchronousEffects()
{
    const std::string library = R"(
        binding = {
            name = sample.library pattern = library/*.txt content_type = sample.library mode = document
            operator = {
                name = refresh role = effect argument_type = integer
                body = {
                    scope = { root = current name = caller }
                    sequence = {
                        set_component_field = { component = sample.state field = visits value = "$argument" }
                        set_component_field = { component = sample.state field = "$argument" value = 3 }
                        effect_block = {
                            scope = {
                                root = graph name = reached
                                graph = {
                                    start = { scope_value = caller }
                                    from = walk_from node_limit = 4
                                    neighbors = { root = named context = walk_from name = walk_neighbor }
                                    cost = { binary = { op = add
                                        left = { field = { source = component component = sample.state name = visits context = walk_from } }
                                        right = { field = { source = component component = sample.state name = visits context = walk_neighbor } }
                                    } }
                                }
                            }
                            effects = { set_component_field = { component = sample.state field = visits value = "$argument" } }
                        }
                        call_context = { target = caller namespace = sample.future identity = "entry" roles = {
                            scope_value = caller graph_distance = walk_from recipient = @target
                            subject = @subject optional = @subject_if_type_matches
                        } }
                        effect_block = {
                            scope = { root = mechanism_type type = sample.clock name = clock }
                            effects = { cancel_events = { target = clock type = sample.future } }
                        }
                        instantiate_graph = {
                            nodes = { node = { entity_type = sample.actor definition = sample.prototype ordinal = 10 bind = newborn } }
                            body = {
                                scope = { root = current }
                                sequence = {
                                    set_component_field = { target = newborn component = sample.state field = visits value = "$argument" }
                                }
                            }
                        }
                    }
                }
            }
        }
    )";
    const auto caller = [](const std::string& call) {
        return R"(operator = {
            name = invoke role = effect argument_type = integer
            body = {
                scope = { root = current name = caller }
                sequence = {
                    instantiate_graph = {
                        nodes = { node = { entity_type = sample.actor definition = sample.prototype ordinal = 1 bind = newborn } }
                        body = { scope = { root = current } sequence = { )" + call + R"( } }
                    }
                }
            }
        })";
    };
    const auto action = "story = { scene = { code = inline action = { invoke = 4 } } }";
    const auto validCall = "apply_effect = { library = sample.library operator = refresh target = newborn "
        "argument = { field = { source = component component = sample.state name = visits context = caller } } }";
    parser::DiagnosticBag diagnostics;
    auto document = ParseDocument(action, diagnostics, caller(validCall), library);
    std::vector<authoring::BoundNativeInteraction> bound;
    if (!document || !authoring::BindNativeSourceDocument(*document, bound, diagnostics) || bound.size() != 1) return false;
    const auto check = [](const kernel::AlgorithmSemanticEffectBlock& root, parser::SourceId source) {
        const auto outerCalls = TemplateCallBlocks(root);
        if (outerCalls.size() != 1 || !outerCalls.front()->templateCall->definition) return false;
        const auto& outer = *outerCalls.front()->templateCall;
        if (outer.definition->identity != "invoke" || !outer.targetContext.empty()
            || outer.definition->parameterTypes != std::vector<kernel::MechanismValueKind>{kernel::MechanismValueKind::Integer}
            || outer.arguments.size() != 1
            || !IsConstantExpression(outer.arguments.front(), kernel::MechanismValue(std::int64_t{4}), source)
            || outerCalls.front()->sourceSpan.begin.source != source) return false;
        const auto& callerBody = outer.definition->body;
        const auto nestedCalls = TemplateCallBlocks(callerBody);
        if (nestedCalls.size() != 1 || !nestedCalls.front()->templateCall->definition) return false;
        const auto& nested = *nestedCalls.front()->templateCall;
        if (nested.definition == outer.definition || nested.definition->identity != "refresh"
            || nested.definition->parameterTypes != outer.definition->parameterTypes
            || nested.targetContext != "newborn" || nested.arguments.size() != 1
            || nestedCalls.front()->sourceSpan.begin.source != 700) return false;
        const auto& argument = nested.arguments.front();
        if (argument.root >= argument.nodes.size()) return false;
        const auto& field = argument.nodes[argument.root];
        if (field.kind != kernel::AlgorithmSemanticExpressionKind::Field
            || field.fieldKind != kernel::AlgorithmSemanticFieldKind::Component
            || field.component != kernel::StableComponentTypeId("sample.state") || field.fieldName != "visits"
            || field.target >= argument.nodes.size() || field.sourceSpan.begin.source != 700
            || argument.nodes[field.target].kind != kernel::AlgorithmSemanticExpressionKind::ScopeValue
            || argument.nodes[field.target].contextName != "caller"
            || argument.nodes[field.target].sourceSpan.begin.source != 700) return false;
        const auto& calleeBody = nested.definition->body;
        if (callerBody.scope.root != kernel::AlgorithmSemanticScopeRootKind::Current
            || calleeBody.scope.root != kernel::AlgorithmSemanticScopeRootKind::Current
            || callerBody.scope.name != "caller" || calleeBody.scope.name != "caller"
            || callerBody.sourceSpan.begin.source != 700 || calleeBody.sourceSpan.begin.source != 700) return false;
        std::vector<std::pair<const kernel::AlgorithmSemanticEffectTemplate*, std::string>> instances;
        bool literalField = false;
        bool graphNames = false, rolesPreserved = false, cancellationTarget = false;
        std::size_t parameterReads = 0;
        const auto visit = [&](const auto& self, const kernel::AlgorithmSemanticEffectBlock& block,
                               const kernel::AlgorithmSemanticEffectTemplate* definition) -> void {
            if (block.scope.root == kernel::AlgorithmSemanticScopeRootKind::Graph)
            {
                const auto& scope = block.scope;
                if (scope.graphNeighbors.size() == 1 && scope.graphCost)
                {
                    const auto& neighbor = scope.graphNeighbors.front();
                    bool fromRead = false, neighborRead = false;
                    for (const auto& node : scope.graphCost->nodes)
                    {
                        if (node.contextName == scope.graphFrom) fromRead = true;
                        if (node.contextName == neighbor.name) neighborRead = true;
                    }
                    graphNames = scope.graphFrom == "walk_from"
                        && neighbor.name == "walk_neighbor" && neighbor.name != scope.graphFrom
                        && neighbor.contextName == scope.graphFrom && fromRead && neighborRead;
                }
            }
            for (const auto& effect : block.effects)
            {
                if (effect.kind == kernel::AlgorithmSemanticEffectKind::InstantiateEntity)
                    instances.emplace_back(definition, effect.resultContext);
                if (effect.fieldName == "$argument") literalField = effect.operand
                    && IsConstantExpression(*effect.operand, kernel::MechanismValue(std::int64_t{3}), 700);
                if (effect.fieldName == "visits" && effect.operand && IsParameterExpression(*effect.operand, 0, 700))
                    ++parameterReads;
                if (effect.kind == kernel::AlgorithmSemanticEffectKind::CallContext)
                    rolesPreserved = effect.targetContext == block.scope.name && effect.targetContext == "caller"
                        && effect.sourceSpan.begin.source == 700
                        && effect.callRoles == std::map<std::string, std::string>{
                            {"scope_value", "caller"}, {"graph_distance", "walk_from"}, {"recipient", "@target"},
                            {"subject", "@subject"}, {"optional", "@subject_if_type_matches"}};
                if (effect.kind == kernel::AlgorithmSemanticEffectKind::CancelEventsByType)
                    cancellationTarget = effect.targetContext == block.scope.name && effect.targetContext == "clock"
                        && effect.sourceSpan.begin.source == 700;
            }
            for (const auto& child : block.blocks) self(self, child, definition);
        };
        visit(visit, callerBody, outer.definition.get());
        visit(visit, calleeBody, nested.definition.get());
        return literalField && graphNames && rolesPreserved && cancellationTarget && parameterReads == 3
            && instances.size() == 2 && instances[0].second == "newborn" && instances[1].second == "newborn"
            && instances[0].first == outer.definition.get() && instances[1].first == nested.definition.get()
            && instances[0].first != instances[1].first;
    };
    if (!check(*bound.front().fields[1].effect, 701)) return false;
    parser::NativeSourceBinding copied;
    copied.name = "sample.debug";
    copied.pattern = "debug.txt";
    copied.contentType = "sample.text";
    copied.interactions = {document->interactions.front().layout};
    copied.operators = document->Operators();
    document.reset();
    parser::TemplateRegistry templates;
    parser::ParserRegistry parsers;
    if (!parser::RegisterNativeSourceBindings({copied}, templates, parsers, diagnostics)) return false;
    parser::ParseArtifact artifact;
    const auto source = std::make_shared<const parser::SourceBuffer>(702, "debug.txt", "debug.txt", action);
    if (!parsers.All().front().parseSource(source, diagnostics, artifact)) return false;
    const auto* reimported = artifact.As<std::shared_ptr<parser::NativeSourceDocument>>();
    if (!reimported || !authoring::BindNativeSourceDocument(**reimported, bound, diagnostics)
        || !check(*bound.front().fields[1].effect, 702)) return false;
    auto repeated = ParseDocument(action, diagnostics, caller(std::string(validCall) + validCall), library);
    if (!repeated || !authoring::BindNativeSourceDocument(*repeated, bound, diagnostics)) return false;
    const auto checkRepeated = [](const kernel::AlgorithmSemanticEffectBlock& root, std::size_t count) {
        const auto outer = TemplateCallBlocks(root);
        if (outer.size() != 1 || !outer.front()->templateCall->definition) return false;
        const auto calls = TemplateCallBlocks(outer.front()->templateCall->definition->body);
        if (calls.size() != count || !calls.front()->templateCall->definition) return false;
        const auto definition = calls.front()->templateCall->definition;
        std::set<const kernel::AlgorithmSemanticTemplateCall*> identities;
        std::set<std::size_t> offsets;
        for (const auto* block : calls)
        {
            const auto& call = *block->templateCall;
            if (call.definition != definition || call.targetContext != "newborn" || call.arguments.size() != 1
                || call.arguments.front().root >= call.arguments.front().nodes.size()
                || call.arguments.front().nodes[call.arguments.front().root].kind != kernel::AlgorithmSemanticExpressionKind::Field
                || block->sourceSpan.begin.source != 700) return false;
            identities.insert(&call);
            offsets.insert(block->sourceSpan.begin.offset);
        }
        return definition->identity == "refresh" && definition->body.scope.name == "caller"
            && definition->body.sourceSpan.begin.source == 700
            && identities.size() == count && offsets.size() == count;
    };
    if (!checkRepeated(*bound.front().fields[1].effect, 2)) return false;
    std::string repeatedCalls;
    for (std::size_t index = 0; index < 16; ++index) repeatedCalls += validCall;
    auto manyCalls = ParseDocument(action, diagnostics, caller(repeatedCalls), library);
    if (!manyCalls || !authoring::BindNativeSourceDocument(*manyCalls, bound, diagnostics)) return false;
    if (!checkRepeated(*bound.front().fields[1].effect, 16)) return false;
    const std::vector<std::pair<std::string, std::string>> invalid = {
        {"library = absent operator = refresh target = current argument = 1", "native_binding.apply_effect_missing"},
        {"library = sample.library operator = absent target = current argument = 1", "native_binding.apply_effect_missing"},
        {"library = sample.library operator = refresh argument = 1", "native_binding.apply_effect_contract_invalid"},
        {"library = sample.library operator = refresh target = current argument = 1 argument = 2", "native_binding.apply_effect_contract_invalid"},
        {"library = sample.library operator = refresh target = current argument = 1 value = 2", "native_binding.apply_effect_value_invalid"},
        {"library = sample.library operator = refresh target = current argument = 1.0", "native_binding.apply_effect_argument_type"},
        {"library = sample.library operator = refresh target = current argument = yes", "native_binding.apply_effect_argument_type"},
        {"library = sample.interactions operator = invoke target = current argument = 1", "native_binding.apply_effect_cycle"}
    };
    for (const auto& invalidCall : invalid)
    {
        parser::DiagnosticBag issues;
        auto rejected = ParseDocument(action, issues, caller("apply_effect = { " + invalidCall.first + " }"), library);
        if (!rejected || authoring::BindNativeSourceDocument(*rejected, bound, issues)
            || !bound.empty() || !HasCode(issues, invalidCall.second)) return false;
    }
    std::string deepLibrary = "binding = { name = sample.deep pattern = deep.txt content_type = sample.deep mode = document ";
    for (std::size_t index = 0; index < 34; ++index)
    {
        deepLibrary += "operator = { name = step" + std::to_string(index) + " role = effect argument_type = integer "
            "body = { scope = { root = current } sequence = { ";
        deepLibrary += index == 33 ? "set_component_field = { component = sample.state field = visits value = 1 }"
            : "apply_effect = { library = sample.deep operator = step" + std::to_string(index + 1) + " target = current argument = 1 }";
        deepLibrary += " } } } ";
    }
    deepLibrary += "}";
    parser::DiagnosticBag deepIssues;
    auto deep = ParseDocument(action, deepIssues, caller("apply_effect = { library = sample.deep operator = step0 target = current argument = 1 }"), deepLibrary);
    if (!deep || authoring::BindNativeSourceDocument(*deep, bound, deepIssues)
        || !HasCode(deepIssues, "native_binding.apply_effect_budget") || !bound.empty()) return false;
    const std::string pairLibrary = R"(
        binding = {
            name = sample.pair pattern = pair.txt content_type = sample.pair mode = document
            operator = {
                name = pair role = effect argument_type = integer argument_field = first value_type = string value_field = second
                body = { scope = { root = current } effects = {
                    set_component_field = { component = sample.state field = visits value = "$argument" }
                    set_component_field = { component = sample.state field = label value = "$value" }
                } }
            }
        }
    )";
    for (const bool supplyValue : {false, true})
    {
        parser::DiagnosticBag issues;
        auto pair = ParseDocument(action, issues, caller("apply_effect = { library = sample.pair operator = pair target = current argument = 7 "
            + std::string(supplyValue ? "value = \"captured\"" : "") + " }"), pairLibrary);
        if (!pair || authoring::BindNativeSourceDocument(*pair, bound, issues) != supplyValue
            || (!supplyValue && !HasCode(issues, "native_binding.apply_effect_value_invalid"))) return false;
    }
    return true;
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
        auto operators = document->Operators();
        auto& declaration = operators.front();
        declaration.properties["argument_type"] = "integer";
        declaration.properties["assignment_compare"] = "ge";
        document->SetOperators(std::make_shared<const parser::NativeOperatorTable>(operators));
        std::vector<authoring::BoundNativeInteraction> bound;
        if (!authoring::BindNativeSourceDocument(*document, bound, diagnostics)
            || diagnostics.HasErrors() || bound.size() != 1
            || bound.front().fields[1].predicate->children.front().compare != comparison.second
            || bound.front().fields[1].predicate->children.front().sourceSpan.begin.source != 701)
            return false;
        declaration.properties.erase("assignment_compare");
        document->SetOperators(std::make_shared<const parser::NativeOperatorTable>(operators));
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
            document->SetOperators(std::make_shared<const parser::NativeOperatorTable>(operators));
            parser::DiagnosticBag invalidDiagnostics;
            if (authoring::BindNativeSourceDocument(*document, bound, invalidDiagnostics)
                || !bound.empty()
                || !HasCode(invalidDiagnostics, "native_binding.assignment_compare_invalid")) return false;
        }
    }
    return true;
}

const kernel::AlgorithmSemanticPredicate* CountryPredicateBody(
    const kernel::AlgorithmSemanticPredicate& predicate)
{
    if (predicate.kind != kernel::AlgorithmSemanticPredicateKind::And
        || predicate.children.size() != 2) return nullptr;
    const auto& guard = predicate.children.front();
    if (guard.kind != kernel::AlgorithmSemanticPredicateKind::Compare
        || guard.compare != kernel::AlgorithmCompareOperator::Equal
        || guard.left.nodes.empty() || guard.right.nodes.size() != 1
        || guard.left.nodes.front().kind != kernel::AlgorithmSemanticExpressionKind::ScopeValue
        || !guard.left.nodes.front().contextName.empty()
        || guard.left.nodes.back().fieldKind != kernel::AlgorithmSemanticFieldKind::Component
        || guard.left.nodes.back().component != kernel::StableComponentTypeId("dillen.country.lifecycle")
        || guard.left.nodes.back().fieldName != "active"
        || guard.right.nodes.front().constant != kernel::MechanismValue(true)
        || guard.sourceSpan.begin.source != 704) return nullptr;
    return &predicate.children[1];
}

bool ReportIdentityFailure(int line, const parser::DiagnosticBag& diagnostics)
{
    std::cerr << "Native identity probe failed at " << __FILE__ << ':' << line << '\n';
    for (const auto& issue : diagnostics.All()) std::cerr << parser::FormatDiagnostic(issue) << '\n';
    return false;
}

bool CheckEventSchedule(const parser::ParserRegistry& parsers, parser::DiagnosticBag& diagnostics)
{
    const auto schedule = std::find_if(parsers.All().begin(), parsers.All().end(),
        [](const auto& descriptor) { return descriptor.name == "game.assembly.events"; });
    if (schedule == parsers.All().end()) return ReportIdentityFailure(__LINE__, diagnostics);
    {
        parser::DiagnosticBag rejected;
        const auto untyped = std::make_shared<const parser::SourceBuffer>(706, "events/other.txt", "events/other.txt",
            "province_event = { id = 6 trigger = { units_in_province = GER } option = { name = F } }");
        parser::ParseArtifact parsed;
        if (!schedule->parseSource(untyped, rejected, parsed)) return ReportIdentityFailure(__LINE__, rejected);
        const auto* invalid = parsed.As<std::shared_ptr<parser::NativeSourceDocument>>();
        std::vector<authoring::BoundNativeInteraction> interactions;
        if (!invalid || !*invalid || authoring::BindNativeSourceDocument(**invalid, interactions, rejected)
            || !HasCode(rejected, "native_binding.predicate_undefined")) return ReportIdentityFailure(__LINE__, rejected);
    }
    const auto sample = std::make_shared<const parser::SourceBuffer>(704, "events/timing.txt", "events/timing.txt", R"(
        country_event = { id = 1 trigger = { tag = CHI } TRIGGER = { NOT = { tag = JAP tag = GER } }
            mean_time_to_happen = { months = 36 modifier = { factor = 0.25 OR = { tag = CHI tag = FRA } } }
            option = { name = A ai_chance = { factor = 0.125 modifier = { factor = 2 tag = CHI } } } }
        country_event = { id = 2 is_triggered_only = yes
            mean_time_to_happen = { days = 2 months = 6 years = 4 } option = { name = B } }
        province_event = { id = 3 mean_time_to_happen = { month = 1 }
            trigger = { country_units_in_province = GER units_in_province = 1 units_in_province = FROM }
            option = { name = C } }
        country_event = { id = 4 is_triggered_only = yes
            trigger = { alliance_with = JAP neighbour = CGX is_threatend = 40 total_amount_of_brigades = 120 }
            option = { name = D } }
        province_event = { id = 5 is_triggered_only = yes fire_only_once = yes
            trigger = { province_id = 1982 OR = {
                last_battle_winner_losses = 1000 last_battle_loser_losses = 1000
                last_air_battle_winner_losses = 1.9 last_air_battle_loser_losses = -1.9
                last_naval_battle_winner_losses = 0 last_naval_battle_loser_losses = 300
            } }
            option = { name = E } }
    )");
    parser::ParseArtifact artifact;
    if (!schedule->parseSource(sample, diagnostics, artifact)) return ReportIdentityFailure(__LINE__, diagnostics);
    const auto* document = artifact.As<std::shared_ptr<parser::NativeSourceDocument>>();
    std::vector<authoring::BoundNativeInteraction> bound;
    if (!document || !*document || !authoring::BindNativeSourceDocument(**document, bound, diagnostics)
        || bound.size() != 5 || !HasCode(diagnostics, "native_binding.metadata_unknown_field")
        || !HasCode(diagnostics, "native_binding.argument_truncated")
        || HasCode(diagnostics, "native_binding.argument_word_default")) return ReportIdentityFailure(__LINE__, diagnostics);
    using Value = kernel::MechanismValue;
    using Kind = kernel::AlgorithmSemanticPredicateKind;
    for (const auto& interaction : bound)
    {
        kernel::ContextProgramDefinition program;
        if (!authoring::BuildNativeContextProgram(interaction, program, diagnostics)) return ReportIdentityFailure(__LINE__, diagnostics);
        const auto& metadata = std::get<Value::Object>(program.metadata.data);
        const std::int64_t days = interaction.identity == "1" ? 1080 : interaction.identity == "2" ? 1460 : 1;
        if (metadata.at("auto") != Value(interaction.identity == "1") || metadata.at("days") != Value(days)) return ReportIdentityFailure(__LINE__, diagnostics);
        if (metadata.at("province") != Value(interaction.identity == "3" || interaction.identity == "5")
            || metadata.at("province_id") != Value(interaction.identity == "5" ? "1982" : ""))
            return ReportIdentityFailure(__LINE__, diagnostics);
        if (interaction.identity == "5")
        {
            const auto trigger = std::find_if(program.predicates.begin(), program.predicates.end(),
                [](const auto& predicate) { return predicate.name == "trigger"; });
            if (trigger == program.predicates.end() || metadata.at("once") != Value(true)
                || program.precondition.children.size() != 2
                || std::none_of(program.precondition.children.begin(), program.precondition.children.end(),
                    [](const auto& predicate) { return predicate.kind == Kind::And && predicate.children.size() == 2; }))
                return ReportIdentityFailure(__LINE__, diagnostics);
            const auto& clauses = trigger->predicate.children;
            const std::vector<std::pair<std::string, double>> expected{
                {"last_battle_winner_losses", 1000.0}, {"last_battle_loser_losses", 1000.0},
                {"last_air_battle_winner_losses", 1.0}, {"last_air_battle_loser_losses", -1.0},
                {"last_naval_battle_winner_losses", 0.0}, {"last_naval_battle_loser_losses", 300.0}};
            if (clauses.size() != 2 || clauses[0].kind != Kind::Compare
                || clauses[0].right.nodes.at(0).constant != Value(std::int64_t{1982})
                || clauses[1].kind != Kind::Or || clauses[1].children.size() != expected.size())
                return ReportIdentityFailure(__LINE__, diagnostics);
            for (std::size_t index = 0; index < expected.size(); ++index)
            {
                const auto& test = clauses[1].children[index];
                if (test.kind != Kind::Exists || !test.scope || test.scope->role != "world"
                    || test.scope->requiredEntityType != kernel::StableEntityTypeId("dillen.world.state")
                    || test.children.size() != 1) return ReportIdentityFailure(__LINE__, diagnostics);
                const auto& comparison = test.children.front();
                if (comparison.kind != Kind::Compare || comparison.compare != kernel::AlgorithmCompareOperator::Greater
                    || comparison.right.nodes.at(comparison.right.root).constant != Value(expected[index].second))
                    return ReportIdentityFailure(__LINE__, diagnostics);
                const auto& left = comparison.left;
                const auto& read = left.nodes.at(left.root);
                if (read.kind != kernel::AlgorithmSemanticExpressionKind::ObjectGet
                    || read.memberKind != kernel::MechanismValueKind::Decimal
                    || left.nodes.at(read.target).component != kernel::StableComponentTypeId("dillen.script.variables")
                    || left.nodes.at(read.target).fieldName != "variables"
                    || left.nodes.at(read.left).constant != Value(expected[index].first)
                    || left.nodes.at(read.right).constant != Value(0.0))
                    return ReportIdentityFailure(__LINE__, diagnostics);
            }
        }
        if (interaction.identity == "3")
        {
            const auto& clauses = program.precondition.children.at(0).children;
            if (clauses.size() != 3 || clauses[0].kind != Kind::Exists || clauses[1].kind != Kind::Compare
                || !clauses[0].scope || clauses[0].scope->predicates.empty() || clauses[0].children.size() != 1
                || clauses[0].children[0].kind != Kind::Exists || clauses[0].children[0].children.size() != 1
                || clauses[0].children[0].children[0].right.nodes.at(0).constant != Value(std::string("GER"))
                || clauses[1].right.nodes.at(0).constant != Value(std::int64_t{1})
                || clauses[2].kind != Kind::Exists || clauses[2].children.size() != 1
                || !clauses[2].children[0].scope || clauses[2].children[0].scope->role != "action_source") return ReportIdentityFailure(__LINE__, diagnostics);
        }
        if (interaction.identity == "4")
        {
            const auto* conditions = CountryPredicateBody(program.precondition.children.at(0));
            if (!conditions || conditions->children.size() != 4) return ReportIdentityFailure(__LINE__, diagnostics);
            const auto& clauses = conditions->children;
            if (!clauses[0].scope || !clauses[0].scope->steps.at(0).bidirectional
                || !clauses[1].children.at(0).scope || clauses[1].children[0].scope->predicates.empty()
                || !clauses[2].children.at(0).scope
                || clauses[2].children[0].scope->steps.at(1).additionalRelations.at(0)
                    != kernel::StableRelationTypeId("dillen.map.connection")
                || !clauses[3].left.nodes.at(0).aggregate
                || clauses[3].left.nodes[0].aggregate->scope.predicates.empty()) return ReportIdentityFailure(__LINE__, diagnostics);
        }
        if (interaction.identity != "1") continue;
        const auto* trigger = CountryPredicateBody(program.precondition.children.at(0));
        if (!trigger || trigger->children.size() != 2 || trigger->children[1].kind != Kind::Not
            || trigger->children[1].children.at(0).kind != Kind::Or
            || trigger->children[1].children[0].children.size() != 2) return ReportIdentityFailure(__LINE__, diagnostics);
        const auto& option = std::get<Value::Object>(std::get<Value::List>(metadata.at("options").data).at(0).data);
        if (option.at("factor") != Value(0.125) || option.at("days") != Value(std::int64_t{1})) return ReportIdentityFailure(__LINE__, diagnostics);
        for (const auto* group : {&metadata, &option})
        {
            const auto& modifiers = std::get<Value::List>(group->at("modifiers").data);
            if (modifiers.size() != 1) return ReportIdentityFailure(__LINE__, diagnostics);
            const auto& rule = std::get<Value::Object>(modifiers.front().data);
            if (rule.at("factor") != Value(group == &metadata ? 0.25 : 2.0)
                || std::none_of(program.predicates.begin(), program.predicates.end(), [&](const auto& predicate) {
                    return Value(predicate.name) == rule.at("predicate") && predicate.predicate.children.size() == 1;
                })) return ReportIdentityFailure(__LINE__, diagnostics);
        }
    }
    return !diagnostics.HasErrors();
}

bool CheckNativeIdentityPredicates()
{
    parser::DiagnosticBag diagnostics;
    std::ifstream input("Dillen-Game/events/source_layout.dsource", std::ios::binary);
    if (!input) return ReportIdentityFailure(__LINE__, diagnostics);
    const std::string layoutText((std::istreambuf_iterator<char>(input)),
        std::istreambuf_iterator<char>());
    parser::TemplateRegistry layoutTemplates;
    parser::ParserRegistry layoutParsers;
    parser::ParseArtifact layoutArtifact;
    if (!parser::RegisterSourceLayoutFrontend(layoutTemplates, layoutParsers)) return ReportIdentityFailure(__LINE__, diagnostics);
    const auto* frontend = layoutParsers.Find(parser::kSourceLayoutParser);
    const auto layoutSource = std::make_shared<const parser::SourceBuffer>(703, "events/source_layout.dsource",
        "Dillen-Game/events/source_layout.dsource", layoutText);
    if (!frontend || !frontend->parseSource(layoutSource, diagnostics, layoutArtifact)) return ReportIdentityFailure(__LINE__, diagnostics);
    const auto* bindings = layoutArtifact.As<std::vector<parser::NativeSourceBinding>>();
    parser::TemplateRegistry templates;
    parser::ParserRegistry parsers;
    if (!bindings) return ReportIdentityFailure(__LINE__, diagnostics);
    auto allBindings = *bindings;
    const auto importLayout = [&](const char* path)
    {
        std::ifstream dependency(path, std::ios::binary);
        if (!dependency) return ReportIdentityFailure(__LINE__, diagnostics);
        const std::string text((std::istreambuf_iterator<char>(dependency)), std::istreambuf_iterator<char>());
        const auto source = std::make_shared<const parser::SourceBuffer>(705 + static_cast<std::uint32_t>(allBindings.size()), path, path, text);
        parser::ParseArtifact artifact;
        if (!frontend->parseSource(source, diagnostics, artifact)) return ReportIdentityFailure(__LINE__, diagnostics);
        const auto* imported = artifact.As<std::vector<parser::NativeSourceBinding>>();
        if (!imported) return ReportIdentityFailure(__LINE__, diagnostics);
        allBindings.insert(allBindings.end(), imported->begin(), imported->end());
        return true;
    };
    for (const auto* path : ::dillen::tests::NativeEventDependencies)
        if (!importLayout(path)) return ReportIdentityFailure(__LINE__, diagnostics);
    if (std::none_of(allBindings.begin(), allBindings.end(),
            [](const auto& binding) { return binding.name == "game.events.cleanup"; })
        && !importLayout("Dillen-Game/country/native/initialization/event_cleanup.dsource"))
        return ReportIdentityFailure(__LINE__, diagnostics);
    if (!importLayout("Dillen-Game/assembly/interactions/event_layouts.dsource")
        || !parser::RegisterNativeSourceBindings(allBindings, templates, parsers, diagnostics)) return ReportIdentityFailure(__LINE__, diagnostics);
    parser::DiagnosticBag scheduleDiagnostics;
    if (!CheckEventSchedule(parsers, scheduleDiagnostics)) return false;
    const auto identityParser = std::find_if(parsers.All().begin(), parsers.All().end(),
        [](const auto& descriptor) { return descriptor.name == "game.events"; });
    if (identityParser == parsers.All().end()) return ReportIdentityFailure(__LINE__, diagnostics);
    const auto parse = [&](const std::string& body) {
        parser::ParseArtifact artifact;
        const auto source = std::make_shared<const parser::SourceBuffer>(704, "events/identity.txt", "events/identity.txt", body);
        if (!identityParser->parseSource(source, diagnostics, artifact))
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
        || diagnostics.HasErrors() || bound.size() != 6)
    {
        return ReportIdentityFailure(__LINE__, diagnostics);
    }
    for (std::size_t index = 0; index < 3; ++index)
    {
        const bool province = index == 1;
        const auto* body = &*bound[index].fields[1].predicate;
        if (!province) body = CountryPredicateBody(*body);
        if (!body || body->children.size() != 1) return ReportIdentityFailure(__LINE__, diagnostics);
        const auto* leaf = &body->children.front();
        if (!province) leaf = CountryPredicateBody(*leaf);
        if (!leaf) return ReportIdentityFailure(__LINE__, diagnostics);
        const auto& predicate = *leaf;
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
            || predicate.sourceSpan.begin.source != 704) return ReportIdentityFailure(__LINE__, diagnostics);
    }
    const std::vector<std::string> relations = {"dillen.country.core_on_region",
        "dillen.country.controls_region", "dillen.country.owns_region"};
    for (std::size_t index = 3; index < bound.size(); ++index)
    {
        const auto* body = &*bound[index].fields[1].predicate;
        if (index == 3) body = CountryPredicateBody(*body);
        if (!body || body->children.size() != 1) return ReportIdentityFailure(__LINE__, diagnostics);
        const auto& predicate = body->children.front();
        if (predicate.kind != kernel::AlgorithmSemanticPredicateKind::Exists
            || predicate.scope->steps.front().relationType != kernel::StableRelationTypeId(relations[index - 3])
            || predicate.scope->steps.front().direction != (index == 3
                ? kernel::AlgorithmRelationDirection::Outgoing : kernel::AlgorithmRelationDirection::Incoming)
            || predicate.children.front().compare != kernel::AlgorithmCompareOperator::Equal
            || predicate.children.front().left.nodes.back().fieldName != (index == 3 ? "source_id" : "source_tag"))
            return ReportIdentityFailure(__LINE__, diagnostics);
    }
    document = parse(R"(
        country_event = { id = 27 trigger = { head_of_state = 12001 } }
        country_event = { id = 28 trigger = { head_of_government = 1002 } }
    )");
    if (!document || !authoring::BindNativeSourceDocument(*document, bound, diagnostics)
        || diagnostics.HasErrors() || bound.size() != 2) return ReportIdentityFailure(__LINE__, diagnostics);
    for (std::size_t index = 0; index < bound.size(); ++index)
    {
        const auto* body = CountryPredicateBody(*bound[index].fields[1].predicate);
        if (!body || body->children.size() != 1) return ReportIdentityFailure(__LINE__, diagnostics);
        const auto& appointment = body->children.front();
        if (appointment.kind != kernel::AlgorithmSemanticPredicateKind::Exists
            || appointment.scope->steps.front().relationType != kernel::StableRelationTypeId(index == 0
                ? "dillen.country.head_of_state" : "dillen.country.head_of_government")
            || appointment.scope->steps.front().direction != kernel::AlgorithmRelationDirection::Outgoing
            || appointment.scope->steps.front().sourceSpan.begin.source != 704) return ReportIdentityFailure(__LINE__, diagnostics);
        const auto& person = appointment.children.front();
        if (person.scope->requiredEntityType != kernel::StableEntityTypeId("dillen.person")
            || person.children.front().left.nodes.back().component != kernel::StableComponentTypeId("dillen.person.identity")
            || person.children.front().left.nodes.back().fieldName != "source_id"
            || person.children.front().compare != kernel::AlgorithmCompareOperator::Equal
            || person.children.front().right.nodes.front().constant != kernel::MechanismValue(std::int64_t{index == 0 ? 12001 : 1002}))
            return ReportIdentityFailure(__LINE__, diagnostics);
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
        || diagnostics.HasErrors() || bound.size() != 2) return ReportIdentityFailure(__LINE__, diagnostics);
    const auto* body = CountryPredicateBody(*bound.front().fields[1].predicate);
    if (!body) return ReportIdentityFailure(__LINE__, diagnostics);
    const auto& conditions = body->children;
    if (conditions.size() != 4 || conditions[0].scope->requiredEntityType != kernel::StableEntityTypeId("dillen.country")
        || conditions[0].children.front().left.nodes.back().kind != kernel::AlgorithmSemanticExpressionKind::ObjectContains
        || conditions[0].children.front().left.nodes[2].constant != kernel::MechanismValue("Ready")
        || conditions[1].children.front().compare != kernel::AlgorithmCompareOperator::GreaterOrEqual
        || conditions[3].scope->role != "world"
        || conditions[3].children.front().scope->requiredEntityType != kernel::StableEntityTypeId("dillen.world.state")) return ReportIdentityFailure(__LINE__, diagnostics);
    const auto& variable = conditions[2];
    if (variable.kind != kernel::AlgorithmSemanticPredicateKind::And || variable.children.size() != 2
        || variable.children.front().left.nodes.back().kind != kernel::AlgorithmSemanticExpressionKind::ObjectContains
        || variable.children[1].left.nodes.back().kind != kernel::AlgorithmSemanticExpressionKind::ObjectGet
        || variable.children[1].left.nodes.back().memberKind != kernel::MechanismValueKind::Decimal
        || variable.children[1].right.nodes.front().constant != kernel::MechanismValue(1.5)
        || variable.children[1].right.nodes.front().sourceSpan.begin.source != 704) return ReportIdentityFailure(__LINE__, diagnostics);
    const auto& actions = *bound.front().fields[2].effect;
    if (actions.blocks.size() != 3 || actions.effects.size() != 2 || actions.sequence.size() != 5
        || actions.effects.front().operand->nodes[3].constant != kernel::MechanismValue(1.5)
        || actions.effects.front().operand->nodes.back().kind != kernel::AlgorithmSemanticExpressionKind::ObjectSet
        || bound[1].fields[1].predicate->children.front().scope->requiredEntityType != kernel::StableEntityTypeId("dillen.map.region")
        || bound[1].fields[2].effect->blocks.front().scope.requiredEntityType != kernel::StableEntityTypeId("dillen.map.region")) return ReportIdentityFailure(__LINE__, diagnostics);
    const auto& addition = *actions.effects[1].operand;
    const auto& sum = addition.nodes[addition.nodes[addition.root].right];
    const auto& previous = addition.nodes[sum.left];
    if (addition.nodes[addition.root].kind != kernel::AlgorithmSemanticExpressionKind::ObjectSet
        || sum.kind != kernel::AlgorithmSemanticExpressionKind::Binary
        || sum.binaryOperator != kernel::AlgorithmBinaryOperator::Add
        || previous.kind != kernel::AlgorithmSemanticExpressionKind::ObjectGet
        || previous.memberKind != kernel::MechanismValueKind::Decimal
        || addition.nodes[previous.right].constant != kernel::MechanismValue(0.0)
        || addition.nodes[sum.right].constant != kernel::MechanismValue(-0.5)) return ReportIdentityFailure(__LINE__, diagnostics);
    const auto& fort = bound[1].fields[1].predicate->children[1];
    if (fort.scope->requiredEntityType != kernel::StableEntityTypeId("dillen.map.region")
        || fort.children.front().kind != kernel::AlgorithmSemanticPredicateKind::And
        || fort.children.front().children[1].compare != kernel::AlgorithmCompareOperator::GreaterOrEqual
        || fort.children.front().children[1].left.nodes[1].component != kernel::StableComponentTypeId("dillen.map.buildings")
        || fort.children.front().children[1].left.nodes[2].constant != kernel::MechanismValue("land_fort")
        || fort.children.front().children[1].left.nodes.back().memberKind != kernel::MechanismValueKind::Integer
        || fort.children.front().children[1].right.nodes.front().constant != kernel::MechanismValue(std::int64_t{10})) return ReportIdentityFailure(__LINE__, diagnostics);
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
            || !bound.empty() || !HasCode(rejected, invalid.second)) return ReportIdentityFailure(__LINE__, rejected);
    }
    for (const auto& value : {"1", "1.0", "1.10", "+1.5", "15e-1", "100e-3", "-0.1"})
    {
        document = parse("country_event = { id = 9 effect = { set_variable = { which = prepare value = "
            + std::string(value) + " } } }");
        parser::DiagnosticBag accepted;
        if (!document || !authoring::BindNativeSourceDocument(*document, bound, accepted)
            || accepted.HasErrors()) return ReportIdentityFailure(__LINE__, accepted);
    }
    document = parse(R"(country_event = { id = 10 effect = { random_list = {
        200 = { dissent = 1 }
        300 = { random_list = { 1 = { dissent = -1 } 1 = { dissent = 2 } } }
        0 = { dissent = 3 }
    } } })");
    if (!document || !authoring::BindNativeSourceDocument(*document, bound, diagnostics)
        || diagnostics.HasErrors()) return ReportIdentityFailure(__LINE__, diagnostics);
    const auto& selection = bound.front().fields[1].effect->blocks.front();
    if (selection.selectionStream != kernel::StableRngStreamId("dillen.events.effects")
        || selection.weights != std::vector<std::uint64_t>{201, 299, 0}
        || selection.blocks.size() != 3 || selection.scope.root != kernel::AlgorithmSemanticScopeRootKind::Current
        || selection.blocks[1].blocks.front().weights != std::vector<std::uint64_t>{2, 0}
        || selection.blocks.front().sourceSpan.begin.source != 704) return ReportIdentityFailure(__LINE__, diagnostics);
    for (const auto& test : std::vector<std::pair<std::string, std::vector<std::uint64_t>>>{
            {"30 = {} 40 = {} 30 = {}", {31, 40, 29}},
            {"0 = {} 3 = {} 1 = {} 0 = {}", {1, 3, 0, 0}},
            {"18446744073709551615 = {}", {std::numeric_limits<std::uint64_t>::max()}}})
    {
        document = parse("country_event = { id = 12 effect = { random_list = { " + test.first + " } } }");
        if (!document || !authoring::BindNativeSourceDocument(*document, bound, diagnostics)
            || bound.front().fields[1].effect->blocks.front().weights != test.second)
            return ReportIdentityFailure(__LINE__, diagnostics);
    }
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
            || !bound.empty() || !HasCode(rejected, invalid.second)) return ReportIdentityFailure(__LINE__, rejected);
    }
    document = parse("country_event = { id = 4 trigger = { tag = JAP unknown_condition = yes } }");
    if (!document || authoring::BindNativeSourceDocument(*document, bound, diagnostics)
        || !bound.empty() || !HasCode(diagnostics, "native_binding.predicate_undefined")) return ReportIdentityFailure(__LINE__, diagnostics);
    return true;
}

bool CheckKeyScopes()
{
    parser::DiagnosticBag diagnostics;
    auto document = ParseDocument(R"(story = { scene = {
        code = keyed gate = { B2 = { enabled = yes } }
        action = { B2 = { visits = 1 } }
    } })", diagnostics);
    if (!document) return false;
    auto operators = document->Operators();
    parser::NativeOperatorDeclaration selector;
    selector.name = "actor_by_key";
    selector.role = "predicate_scope";
    selector.properties = {{"root", "entity_type"}, {"query_type", "sample.actor"},
        {"key_pattern", "[A-Z][0-9]"}, {"key_type", "string"}, {"key_case", "lower"},
        {"identity_component", "sample.identity"}, {"identity_field", "source_id"}};
    operators.push_back(selector);
    selector.role = "effect_scope";
    operators.push_back(selector);
    document->SetOperators(std::make_shared<const parser::NativeOperatorTable>(operators));
    std::vector<authoring::BoundNativeInteraction> bound;
    if (!authoring::BindNativeSourceDocument(*document, bound, diagnostics)) return false;
    const auto& predicate = bound.front().fields[1].predicate->children.front();
    const auto& effect = bound.front().fields[2].effect->blocks.front();
    for (const auto* scope : {&*predicate.scope, &effect.scope})
    {
        if (scope->root != kernel::AlgorithmSemanticScopeRootKind::EntityType
            || scope->queryType != kernel::StableEntityTypeId("sample.actor").value
            || scope->filters.size() != 1
            || scope->filters.front().left.nodes.back().component != kernel::StableComponentTypeId("sample.identity")
            || scope->filters.front().left.nodes.back().fieldName != "source_id"
            || scope->filters.front().right.nodes.front().constant != kernel::MechanismValue("b2")
            || scope->filters.front().sourceSpan.begin.source != 701) return false;
    }
    auto& declaration = operators[operators.size() - 2];
    const auto valid = declaration.properties;
    for (const auto& invalid : std::vector<std::pair<std::string, std::string>>{
            {"root", "current"}, {"query_type", ""}, {"identity_field", ""},
            {"identity_component", ""}, {"key_pattern", ""}, {"key_type", "decimal"},
            {"key_case", "unexpected"}, {"relation", "sample.link"}, {"key_pattern", "["}})
    {
        declaration.properties = valid;
        declaration.properties[invalid.first] = invalid.second;
        document->SetOperators(std::make_shared<const parser::NativeOperatorTable>(operators));
        parser::DiagnosticBag rejected;
        if (authoring::BindNativeSourceDocument(*document, bound, rejected)
            || !bound.empty() || !rejected.HasErrors()) return false;
    }
    declaration.properties = valid;
    auto duplicate = declaration;
    duplicate.name = "overlapping_selector";
    duplicate.properties["key_pattern"] = "[A-Z0-9]+";
    operators.push_back(std::move(duplicate));
    document->SetOperators(std::make_shared<const parser::NativeOperatorTable>(operators));
    parser::DiagnosticBag ambiguous;
    if (authoring::BindNativeSourceDocument(*document, bound, ambiguous)
        || !bound.empty() || !HasCode(ambiguous, "native_binding.scope_key_ambiguous")) return false;
    operators.pop_back();
    auto exact = selector;
    exact.name = "B2";
    exact.role = "predicate_scope";
    exact.properties = {{"root", "current"}};
    operators.push_back(std::move(exact));
    document->SetOperators(std::make_shared<const parser::NativeOperatorTable>(operators));
    parser::DiagnosticBag explicitName;
    return authoring::BindNativeSourceDocument(*document, bound, explicitName)
        && bound.front().fields[1].predicate->children.front().scope->root
            == kernel::AlgorithmSemanticScopeRootKind::Current;
}

bool CheckScopePaths()
{
    parser::DiagnosticBag diagnostics;
    auto document = ParseDocument("story = { scene = { code = paths gate = { connected = { enabled = yes } } } }", diagnostics);
    if (!document) return false;
    std::vector<authoring::BoundNativeInteraction> bound;
    if (!authoring::BindNativeSourceDocument(*document, bound, diagnostics)) return false;
    const auto& predicate = bound.front().fields[1].predicate->children.front();
    if (predicate.kind != kernel::AlgorithmSemanticPredicateKind::Or || predicate.children.size() != 2
        || predicate.children[0].scope->name != "origin"
        || predicate.children[0].children.front().scope->steps.front().direction != kernel::AlgorithmRelationDirection::Outgoing
        || predicate.children[1].scope->steps.front().direction != kernel::AlgorithmRelationDirection::Incoming
        || predicate.children[1].scope->sourceSpan.begin.source != 700
        || predicate.children[1].sourceSpan.begin.source != 701) return false;
    auto operators = document->Operators();
    auto& declaration = operators.back();
    declaration.properties["quantifier"] = "count";
    document->SetOperators(std::make_shared<const parser::NativeOperatorTable>(operators));
    parser::DiagnosticBag rejected;
    return !authoring::BindNativeSourceDocument(*document, bound, rejected) && bound.empty()
        && HasCode(rejected, "native_binding.scope_path_invalid");
}

bool CheckEffectBodyArguments()
{
    {
        parser::DiagnosticBag diagnostics;
        const auto document = ParseDocument("story = { scene = { code = sampling action = { draw = 17 } } }", diagnostics, R"(
            operator = {
                name = draw role = effect argument_type = integer
                body = {
                    scope = { root = current }
                    sequence = {
                        sample_integer = { stream = sample.random upper = "$argument" bind = result }
                        set_component_field = { component = sample.state field = visits value = { scope_value = result } }
                    }
                }
            }
        )");
        std::vector<authoring::BoundNativeInteraction> bound;
        if (!document || !authoring::BindNativeSourceDocument(*document, bound, diagnostics) || bound.size() != 1) return false;
        const auto& invocation = bound.front().fields[1].effect->blocks.front();
        if (!invocation.templateCall || !invocation.templateCall->definition
            || invocation.templateCall->arguments.size() != 1
            || invocation.templateCall->definition->parameterTypes
                != std::vector<kernel::MechanismValueKind>{kernel::MechanismValueKind::Integer}
            || !IsConstantExpression(invocation.templateCall->arguments.front(), kernel::MechanismValue(std::int64_t{17}), 701)
            || invocation.sourceSpan.begin.source != 701) return false;
        const auto& block = invocation.templateCall->definition->body;
        if (block.sequence.size() != 2 || block.effects.size() != 2
            || block.effects.front().kind != kernel::AlgorithmSemanticEffectKind::SampleInteger
            || block.effects.front().rngStream != kernel::StableRngStreamId("sample.random")
            || block.effects.front().resultContext != "result"
            || !block.effects.front().operand || !IsParameterExpression(*block.effects.front().operand, 0, 700)
            || block.sourceSpan.begin.source != 700
            || block.effects.front().sourceSpan.begin.source != 700
            || !block.effects[1].operand || block.effects[1].operand->root >= block.effects[1].operand->nodes.size()
            || block.effects[1].operand->nodes[block.effects[1].operand->root].kind != kernel::AlgorithmSemanticExpressionKind::ScopeValue
            || block.effects[1].operand->nodes[block.effects[1].operand->root].contextName != "result") return false;
    }
    const std::string declaration = R"(
        operator = {
            name = adjust role = effect argument_type = string argument_field = label value_field = amount value_type = integer
            body = {
                scope = { root = current filters = { compare = { left = "$value" op = eq right = 4 } } }
                effects = { set_component_field = { component = sample.state field = label value = "$argument" } }
            }
        }
    )";
    for (const auto& argument : {std::string("{ label = chosen amount = 4 }"), std::string("chosen"),
            std::string("{ label = chosen }"), std::string("{ label = chosen amount = wrong }"),
            std::string("{ label = chosen amount = 4 extra = yes }"), std::string("{ label = chosen amount = 4 amount = 4 }")})
    {
        parser::DiagnosticBag diagnostics;
        auto document = ParseDocument("story = { scene = { code = parameterized action = { adjust = " + argument + " } } }", diagnostics, declaration);
        std::vector<authoring::BoundNativeInteraction> bound;
        if (!document) return false;
        const bool accepted = authoring::BindNativeSourceDocument(*document, bound, diagnostics);
        if (accepted != (argument == "{ label = chosen amount = 4 }")) return false;
        if (!accepted) continue;
        const auto& invocation = bound.front().fields[1].effect->blocks.front();
        if (!invocation.templateCall || !invocation.templateCall->definition
            || invocation.templateCall->arguments.size() != 2 || invocation.sourceSpan.begin.source != 701
            || invocation.templateCall->definition->parameterTypes != std::vector<kernel::MechanismValueKind>{
                kernel::MechanismValueKind::String, kernel::MechanismValueKind::Integer}
            || !IsConstantExpression(invocation.templateCall->arguments[0], kernel::MechanismValue("chosen"), 701)
            || !IsConstantExpression(invocation.templateCall->arguments[1], kernel::MechanismValue(std::int64_t{4}), 701)) return false;
        const auto& block = invocation.templateCall->definition->body;
        if (block.sourceSpan.begin.source != 700 || block.scope.filters.size() != 1 || block.effects.size() != 1
            || !IsParameterExpression(block.scope.filters.front().left, 1, 700)
            || !IsConstantExpression(block.scope.filters.front().right, kernel::MechanismValue(std::int64_t{4}), 700)
            || !block.effects.front().operand || !IsParameterExpression(*block.effects.front().operand, 0, 700)) return false;
        auto operators = document->Operators();
        operators.back().properties["value_type"] = "";
        document->SetOperators(std::make_shared<const parser::NativeOperatorTable>(operators));
        parser::DiagnosticBag rejected;
        if (authoring::BindNativeSourceDocument(*document, bound, rejected)
            || !HasCode(rejected, "native_binding.effect_contract_invalid")) return false;
    }
    const std::string nestedDeclaration = R"(
        operator = {
            name = adjust role = effect argument_type = string argument_field = target
            value_field = settings.value value_type = integer
            body = {
                scope = { root = current }
                effects = {
                    set_component_field = { component = sample.state field = label value = "$argument" }
                    set_component_field = { component = sample.state field = visits value = "$value" }
                }
            }
        }
    )";
    for (const auto& text : std::vector<std::string>{
            "target = chosen settings = { value = 4 }", "target = chosen settings = {}",
            "target = chosen settings = { value = 4 extra = 1 }", "target = chosen settings.value = 4",
            "target = chosen settings = { value = 4 value = 5 }",
            "target = chosen settings = { value = 4 } settings = { value = 4 }"})
    {
        parser::DiagnosticBag diagnostics;
        auto document = ParseDocument("story = { scene = { code = nested action = { adjust = { " + text + " } } } }",
            diagnostics, nestedDeclaration);
        std::vector<authoring::BoundNativeInteraction> bound;
        if (!document) return false;
        const bool accepted = authoring::BindNativeSourceDocument(*document, bound, diagnostics);
        if (accepted != (text == "target = chosen settings = { value = 4 }")) return false;
        if (accepted)
        {
            const auto& invocation = bound.front().fields[1].effect->blocks.front();
            if (!invocation.templateCall || !invocation.templateCall->definition
                || invocation.templateCall->arguments.size() != 2 || invocation.sourceSpan.begin.source != 701
                || invocation.templateCall->definition->parameterTypes != std::vector<kernel::MechanismValueKind>{
                    kernel::MechanismValueKind::String, kernel::MechanismValueKind::Integer}
                || !IsConstantExpression(invocation.templateCall->arguments[0], kernel::MechanismValue("chosen"), 701)
                || !IsConstantExpression(invocation.templateCall->arguments[1], kernel::MechanismValue(std::int64_t{4}), 701)) return false;
            const auto& block = invocation.templateCall->definition->body;
            const auto& effects = block.effects;
            if (block.sourceSpan.begin.source != 700 || effects.size() != 2 || !effects[0].operand || !effects[1].operand
                || !IsParameterExpression(*effects[0].operand, 0, 700)
                || !IsParameterExpression(*effects[1].operand, 1, 700)) return false;
        }
        else if (!bound.empty() || !diagnostics.HasErrors()) return false;
    }
    return true;
}

bool CheckEffectOverloads()
{
    parser::DiagnosticBag diagnostics;
    auto document = ParseDocument("story = { scene = { code = overloaded action = { visits = 3 visits = label } } }", diagnostics);
    if (!document) return false;
    auto operators = document->Operators();
    auto original = std::find_if(operators.begin(), operators.end(),
        [](const auto& declaration) { return declaration.name == "visits" && declaration.role == "effect"; });
    if (original == operators.end()) return false;
    original->properties["argument_pattern"] = "[0-9]+";
    auto alternate = *original;
    alternate.properties["argument_pattern"] = "[A-Za-z]+";
    alternate.properties["argument_type"] = "string";
    alternate.properties["operation"] = "set_component_field";
    alternate.properties["component"] = "sample.state";
    alternate.properties["field"] = "label";
    operators.push_back(std::move(alternate));
    document->SetOperators(std::make_shared<const parser::NativeOperatorTable>(operators));
    std::vector<authoring::BoundNativeInteraction> bound;
    if (!authoring::BindNativeSourceDocument(*document, bound, diagnostics)) return false;
    const auto& effects = bound.front().fields[1].effect->effects;
    if (effects.size() != 2 || effects[0].fieldName != "visits" || effects[1].fieldName != "label") return false;
    operators.back().properties["argument_pattern"] = ".+";
    document->SetOperators(std::make_shared<const parser::NativeOperatorTable>(operators));
    parser::DiagnosticBag ambiguous;
    if (authoring::BindNativeSourceDocument(*document, bound, ambiguous) || !bound.empty()
        || !HasCode(ambiguous, "native_binding.effect_contract_invalid")) return false;
    operators.back().properties["argument_pattern"] = "[";
    document->SetOperators(std::make_shared<const parser::NativeOperatorTable>(operators));
    parser::DiagnosticBag invalid;
    return !authoring::BindNativeSourceDocument(*document, bound, invalid)
        && HasCode(invalid, "native_binding.scope_key_pattern_invalid");
}

bool CheckContextConditionExpansion()
{
    const std::string library = R"(
        binding = {
            name = sample.condition_library pattern = library/*.txt content_type = sample.library mode = document
            operator = {
                name = inspect role = effect argument_type = string
                body = {
                    scope = { root = current name = callee }
                    effects = {
                        invoke_context = {
                            namespace = sample.commands identity = "$argument" target = callee
                            roles = { observer = { scope_value = callee } }
                        }
                        set_component_field = { component = sample.state field = enabled value = {
                            context_condition = {
                                namespace = sample.conditions identity = "$argument"
                                subject = { scope_value = callee } predicate = gate
                                roles = {
                                    observer = { scope_value = callee }
                                    scope_value = { scope_value = callee }
                                }
                            }
                        } }
                    }
                }
            }
        }
    )";
    const std::string caller = R"(
        operator = {
            name = invoke role = effect argument_type = string
            body = {
                scope = { root = current name = caller }
                sequence = {
                    apply_effect = { library = sample.condition_library operator = inspect target = caller argument = "$argument" }
                    apply_effect = { library = sample.condition_library operator = inspect target = caller argument = alternate }
                }
            }
        }
    )";
    const std::string text = "story = { scene = { code = call action = { invoke = ready } } }";
    parser::DiagnosticBag diagnostics;
    auto document = ParseDocument(text, diagnostics, caller, library);
    std::vector<authoring::BoundNativeInteraction> bound;
    if (!document || !authoring::BindNativeSourceDocument(*document, bound, diagnostics)) return false;
    const auto check = [](const kernel::AlgorithmSemanticEffectBlock& root, parser::SourceId source) {
        const auto outerCalls = TemplateCallBlocks(root);
        if (outerCalls.size() != 1 || !outerCalls.front()->templateCall->definition) return false;
        const auto& outer = *outerCalls.front()->templateCall;
        if (outer.definition->identity != "invoke" || outer.arguments.size() != 1
            || outer.definition->parameterTypes != std::vector<kernel::MechanismValueKind>{kernel::MechanismValueKind::String}
            || !IsConstantExpression(outer.arguments.front(), kernel::MechanismValue("ready"), source)
            || outerCalls.front()->sourceSpan.begin.source != source
            || outer.definition->body.sourceSpan.begin.source != 700
            || outer.definition->body.scope.name != "caller") return false;
        const auto calls = TemplateCallBlocks(outer.definition->body);
        if (calls.size() != 2 || !calls[0]->templateCall->definition
            || calls[0]->templateCall == calls[1]->templateCall
            || calls[0]->templateCall->definition != calls[1]->templateCall->definition
            || calls[0]->sourceSpan.begin.offset == calls[1]->sourceSpan.begin.offset) return false;
        for (const auto* call : calls)
            if (call->templateCall->targetContext != "caller" || call->templateCall->arguments.size() != 1
                || call->sourceSpan.begin.source != 700) return false;
        if (!IsParameterExpression(calls[0]->templateCall->arguments.front(), 0, 700)
            || !IsConstantExpression(calls[1]->templateCall->arguments.front(), kernel::MechanismValue("alternate"), 700)) return false;
        const auto& definition = *calls[0]->templateCall->definition;
        if (definition.identity != "inspect" || definition.parameterTypes != outer.definition->parameterTypes
            || &definition == outer.definition.get() || definition.body.scope.name != "callee"
            || definition.body.sourceSpan.begin.source != 700) return false;
        std::size_t invocations = 0;
        std::size_t conditions = 0;
        bool valid = true;
        const auto visit = [&](const auto& self, const kernel::AlgorithmSemanticEffectBlock& block) -> void {
            for (const auto& effect : block.effects)
            {
                if (effect.kind == kernel::AlgorithmSemanticEffectKind::InvokeContext)
                {
                    ++invocations;
                    const auto role = effect.invocationRoles.find("observer");
                    valid = valid && effect.targetContext == block.scope.name && effect.targetContext == "callee"
                        && effect.contextNamespace == "sample.commands" && effect.sourceSpan.begin.source == 700
                        && effect.operand && IsParameterExpression(*effect.operand, 0, 700)
                        && role != effect.invocationRoles.end() && role->second.root < role->second.nodes.size()
                        && role->second.nodes[role->second.root].kind == kernel::AlgorithmSemanticExpressionKind::ScopeValue
                        && role->second.nodes[role->second.root].contextName == block.scope.name;
                }
                if (!effect.operand) continue;
                const auto& expression = *effect.operand;
                if (expression.root >= expression.nodes.size()) { valid = false; continue; }
                const auto& node = expression.nodes[expression.root];
                if (node.kind != kernel::AlgorithmSemanticExpressionKind::ContextCondition) continue;
                ++conditions;
                if (node.target >= expression.nodes.size() || node.left >= expression.nodes.size())
                { valid = false; continue; }
                const auto& subject = expression.nodes[node.target];
                const auto& identity = expression.nodes[node.left];
                valid = valid && node.contextNamespace == "sample.conditions" && node.contextPredicate == "gate"
                    && node.objectKeys == std::vector<std::string>{"observer", "scope_value"}
                    && subject.contextName == block.scope.name && subject.contextName == "callee"
                    && subject.kind == kernel::AlgorithmSemanticExpressionKind::ScopeValue
                    && identity.kind == kernel::AlgorithmSemanticExpressionKind::TemplateParameter
                    && identity.templateParameter == 0 && identity.sourceSpan.begin.source == 700
                    && node.sourceSpan.begin.source == 700 && node.elements.size() == 2;
                for (const auto role : node.elements)
                    valid = valid && role < expression.nodes.size()
                        && expression.nodes[role].kind == kernel::AlgorithmSemanticExpressionKind::ScopeValue
                        && expression.nodes[role].contextName == subject.contextName;
            }
            for (const auto& child : block.blocks) self(self, child);
        };
        visit(visit, definition.body);
        return valid && invocations == 1 && conditions == 1;
    };
    if (!check(*bound.front().fields[1].effect, 701)) return false;
    parser::NativeSourceBinding copy;
    copy.name = "sample.condition_copy";
    copy.pattern = "copy.txt";
    copy.contentType = "sample.text";
    copy.interactions = {document->interactions.front().layout};
    copy.operators = document->Operators();
    document.reset();
    parser::TemplateRegistry templates;
    parser::ParserRegistry parsers;
    if (!parser::RegisterNativeSourceBindings({copy}, templates, parsers, diagnostics)) return false;
    parser::ParseArtifact artifact;
    const auto source = std::make_shared<const parser::SourceBuffer>(702, "copy.txt", "copy.txt", text);
    if (!parsers.All().front().parseSource(source, diagnostics, artifact)) return false;
    const auto* reimported = artifact.As<std::shared_ptr<parser::NativeSourceDocument>>();
    return reimported && authoring::BindNativeSourceDocument(**reimported, bound, diagnostics)
        && check(*bound.front().fields[1].effect, 702);
}

bool CheckSharedTemplateArguments()
{
    const std::string library = R"(
        binding = {
            name = sample.shared_template pattern = library.txt content_type = sample.library
            operator = {
                name = store role = effect argument_type = integer argument_field = amount
                value_type = string value_field = label
                body = {
                    scope = { root = current name = callee }
                    effects = {
                        set_component_field = { component = sample.state field = visits value = "$argument" }
                        set_component_field = { component = sample.state field = label value = "$value" }
                    }
                }
            }
        }
    )";
    const std::string declaration = R"(
        operator = {
            name = relay role = effect argument_type = integer argument_field = amount
            value_type = string value_field = label
            body = {
                scope = { root = current name = caller }
                sequence = {
                    apply_effect = { library = sample.shared_template operator = store target = caller
                        argument = "$argument" value = "$value" }
                }
            }
        }
    )";
    parser::DiagnosticBag diagnostics;
    const auto fail = [&](const char* stage) {
        std::cerr << "Shared native template check failed at: " << stage << '\n';
        for (const auto& issue : diagnostics.All())
            std::cerr << parser::FormatDiagnostic(issue) << '\n';
        return false;
    };
    auto first = ParseDocument("story = { scene = { code = first action = { relay = { amount = 7 label = first } } } }",
        diagnostics, declaration, library, {}, 711);
    auto second = ParseDocument("story = { scene = { code = second action = { relay = { amount = 11 label = second } } } }",
        diagnostics, declaration, library, {}, 712);
    if (!first || !second || !first->SharedOperators()) return fail("parse documents/shared operator table");
    second->SetOperators(first->SharedOperators());
    if (first->SharedOperators() != second->SharedOperators()) return fail("shared operator table identity");
    auto cache = authoring::CreateNativeSemanticBindingCache();
    std::vector<authoring::BoundNativeInteraction> firstBound;
    std::vector<authoring::BoundNativeInteraction> secondBound;
    if (!authoring::BindNativeSourceDocument(*first, firstBound, diagnostics, nullptr, nullptr, cache.get()))
        return fail("bind first document");
    if (!authoring::BindNativeSourceDocument(*second, secondBound, diagnostics, nullptr, nullptr, cache.get()))
        return fail("bind second document");
    if (diagnostics.HasErrors()) return fail("binding diagnostics");
    const auto callBlock = [](const std::vector<authoring::BoundNativeInteraction>& bound)
        -> const kernel::AlgorithmSemanticEffectBlock* {
        if (bound.size() != 1 || bound.front().fields.size() != 2 || !bound.front().fields[1].effect) return nullptr;
        const auto& effect = *bound.front().fields[1].effect;
        if (effect.blocks.size() != 1 || effect.sequence.size() != 1
            || effect.sequence.front().kind != kernel::AlgorithmSemanticEffectBlock::StepKind::Block
            || effect.sequence.front().index != 0 || !effect.blocks.front().templateCall
            || !effect.blocks.front().templateCall->definition) return nullptr;
        return &effect.blocks.front();
    };
    const auto* firstBlock = callBlock(firstBound);
    const auto* secondBlock = callBlock(secondBound);
    if (!firstBlock || !secondBlock || firstBlock->templateCall == secondBlock->templateCall
        || firstBlock->templateCall->definition != secondBlock->templateCall->definition)
        return fail("distinct calls/shared definition identity");
    const auto definition = firstBlock->templateCall->definition;
    const auto parameters = std::vector<kernel::MechanismValueKind>{
        kernel::MechanismValueKind::Integer, kernel::MechanismValueKind::String};
    if (definition->identity != "relay" || definition->parameterTypes != parameters
        || definition->body.sourceSpan.begin.source != 700) return fail("relay template identity/types/source");
    const auto nested = TemplateCallBlocks(definition->body);
    if (nested.size() != 1 || !nested.front()->templateCall->definition
        || nested.front()->sourceSpan.begin.source != 700) return fail("nested template call/source");
    const auto& nestedCall = *nested.front()->templateCall;
    if (nestedCall.definition->identity != "store" || nestedCall.definition->parameterTypes != parameters
        || nestedCall.targetContext != "caller" || nestedCall.arguments.size() != 2
        || !IsParameterExpression(nestedCall.arguments[0], 0, 700)
        || !IsParameterExpression(nestedCall.arguments[1], 1, 700)) return fail("nested template parameter forwarding");
    const auto& body = nestedCall.definition->body;
    if (body.sourceSpan.begin.source != 700 || body.effects.size() != 2
        || body.effects[0].fieldName != "visits" || body.effects[1].fieldName != "label"
        || !body.effects[0].operand || !body.effects[1].operand) return fail("store template body/source");
    const auto checkParameters = [&] {
        return IsParameterExpression(nestedCall.arguments[0], 0, 700)
            && IsParameterExpression(nestedCall.arguments[1], 1, 700)
            && IsParameterExpression(*body.effects[0].operand, 0, 700)
            && IsParameterExpression(*body.effects[1].operand, 1, 700);
    };
    const auto sameSpan = [](const auto& left, const auto& right) {
        return left.begin.source == right.begin.source && left.end.source == right.end.source
            && left.begin.offset == right.begin.offset && left.end.offset == right.end.offset
            && left.begin.line == right.begin.line && left.end.line == right.end.line
            && left.begin.column == right.begin.column && left.end.column == right.end.column;
    };
    const auto checkArguments = [&](const kernel::AlgorithmSemanticEffectBlock& block,
                                    const parser::NativeSourceDocument& document, std::int64_t amount,
                                    const std::string& label) {
        const auto& call = *block.templateCall;
        const auto& entry = document.interactions.front().fields[1].entry->value->entries.front();
        return call.definition == definition && call.targetContext.empty() && call.arguments.size() == 2
            && IsConstantExpression(call.arguments[0], kernel::MechanismValue(amount), document.source->Id())
            && IsConstantExpression(call.arguments[1], kernel::MechanismValue(label), document.source->Id())
            && sameSpan(block.sourceSpan, entry.span)
            && sameSpan(call.arguments[0].nodes.front().sourceSpan, entry.span)
            && sameSpan(call.arguments[1].nodes.front().sourceSpan, entry.span);
    };
    if (!checkParameters()) return fail("initial template parameter reads");
    if (!checkArguments(*firstBlock, *first, 7, "first")) return fail("first call arguments/source spans");
    if (!checkArguments(*secondBlock, *second, 11, "second")) return fail("second call arguments/source spans");
    firstBlock->templateCall->arguments[0].nodes.front().constant = kernel::MechanismValue(std::int64_t{99});
    firstBlock->templateCall->arguments[1].nodes.front().constant = kernel::MechanismValue("changed");
    if (!checkArguments(*firstBlock, *first, 99, "changed")) return fail("mutated first call arguments/source spans");
    if (!checkArguments(*secondBlock, *second, 11, "second")) return fail("second call isolation after first call mutation");
    if (!checkParameters()) return fail("template isolation after first call mutation");
    std::vector<authoring::BoundNativeInteraction> rebound;
    if (!authoring::BindNativeSourceDocument(*first, rebound, diagnostics, nullptr, nullptr, cache.get())
        || diagnostics.HasErrors()) return fail("rebind first document");
    const auto* reboundBlock = callBlock(rebound);
    if (!reboundBlock || reboundBlock->templateCall == firstBlock->templateCall
        || reboundBlock->templateCall == secondBlock->templateCall) return fail("rebound call identity");
    if (!checkArguments(*reboundBlock, *first, 7, "first")) return fail("rebound arguments/source spans");
    if (!checkArguments(*firstBlock, *first, 99, "changed")) return fail("first call isolation after rebinding");
    if (!checkArguments(*secondBlock, *second, 11, "second")) return fail("second call isolation after rebinding");
    if (!checkParameters()) return fail("template isolation after rebinding");
    return true;
}

bool CheckSharedContextPrograms()
{
    const auto operators = [](std::size_t count) {
        std::string text;
        for (std::size_t index = 0; index < count; ++index)
        {
            text += "operator = { name = macro" + std::to_string(index)
                + " role = effect argument_type = integer body = { scope = { root = current } sequence = { ";
            if (index == 0)
                text += "set_component_field = { component = sample.state field = visits value = \"$argument\" } ";
            else
                for (std::size_t branch = 0; branch < 2; ++branch)
                    text += "apply_effect = { library = sample.interactions operator = macro"
                        + std::to_string(index - 1) + " target = current argument = \"$argument\" } ";
            text += "} } } ";
        }
        return text;
    };
    const std::string properties = "namespace = sample.shared commit_predicate = gate";
    for (const std::size_t choiceCount : {std::size_t{0}, std::size_t{1}, std::size_t{16}})
    {
        std::string body = "story = { scene = { code = binary gate = { enabled = yes } action = { macro9 = 7 } ";
        for (std::size_t index = 0; index < choiceCount; ++index)
            body += "option = { code = choice" + std::to_string(index) + " visits = 1 } ";
        body += "} }";
        parser::DiagnosticBag diagnostics;
        auto document = ParseDocument(body, diagnostics, operators(10), {}, properties);
        std::vector<authoring::BoundNativeInteraction> bound;
        kernel::ContextProgramDefinition program;
        if (!document || !authoring::BindNativeSourceDocument(*document, bound, diagnostics)
            || bound.size() != 1 || !authoring::BuildNativeContextProgram(bound.front(), program, diagnostics)
            || program.entries.size() != std::max(std::size_t{1}, choiceCount)) return false;
        std::shared_ptr<const kernel::AlgorithmSemanticEffectTemplate> common;
        std::set<const kernel::AlgorithmSemanticTemplateCall*> calls;
        std::set<std::size_t> callOffsets;
        for (const auto& entry : program.entries)
        {
            const auto& sequence = entry.effects;
            const std::size_t blockCount = choiceCount == 0 ? 1 : 2;
            if (sequence.blocks.size() != blockCount || sequence.sequence.size() != blockCount
                || sequence.scope.root != kernel::AlgorithmSemanticScopeRootKind::Subject) return false;
            for (std::size_t index = 0; index < sequence.sequence.size(); ++index)
                if (sequence.sequence[index].kind != kernel::AlgorithmSemanticEffectBlock::StepKind::Block
                    || sequence.sequence[index].index != index) return false;
            const auto& block = sequence.blocks.front();
            if (!block.templateCall || !block.templateCall->definition || !block.templateCall->arguments.empty()
                || block.sourceSpan.begin.source != 701) return false;
            if (!common) common = block.templateCall->definition;
            if (common != block.templateCall->definition || !calls.insert(block.templateCall.get()).second
                || !callOffsets.insert(block.sourceSpan.begin.offset).second) return false;
        }
        if (!common || !common->contextProgramBody || common->CallDepthCost() != 0
            || !common->parameterTypes.empty() || common->body.sourceSpan.begin.source != 701) return false;
        std::set<const kernel::AlgorithmSemanticEffectTemplate*> definitions;
        std::size_t edges = 0;
        const auto visit = [&](const auto& self,
                               const std::shared_ptr<const kernel::AlgorithmSemanticEffectTemplate>& definition) -> bool {
            if (!definitions.insert(definition.get()).second) return true;
            const auto children = TemplateCallBlocks(definition->body);
            edges += children.size();
            if (definition != common)
            {
                if (definition->body.sourceSpan.begin.source != 700 || definition->CallDepthCost() != 1) return false;
                if (definition->identity == "macro0")
                {
                    if (!children.empty() || definition->expandedCalls != 0) return false;
                }
                else if (children.size() != 2
                    || children[0]->templateCall == children[1]->templateCall
                    || children[0]->templateCall->definition != children[1]->templateCall->definition) return false;
                if (definition->identity == "macro9" && definition->expandedCalls != 1022) return false;
            }
            else if (children.size() != 1) return false;
            for (const auto* child : children)
                if (!child->templateCall->definition || !self(self, child->templateCall->definition)) return false;
            return true;
        };
        if (!visit(visit, common) || definitions.size() != 11 || edges != 19) return false;
        auto other = bound.front();
        other.identity = "other";
        kernel::ContextProgramDefinition separate;
        if (!authoring::BuildNativeContextProgram(other, separate, diagnostics)
            || separate.entries.front().effects.blocks.front().templateCall->definition == common) return false;
    }
    parser::DiagnosticBag diagnostics;
    auto oversized = ParseDocument(
        "story = { scene = { code = oversized gate = { enabled = yes } action = { macro10 = 7 } } }",
        diagnostics, operators(11), {}, properties);
    std::vector<authoring::BoundNativeInteraction> rejected;
    return oversized && !authoring::BindNativeSourceDocument(*oversized, rejected, diagnostics)
        && rejected.empty() && HasCode(diagnostics, "native_binding.apply_effect_budget");
}

bool CheckInteractionMetadata()
{
    const std::string operators = R"(
        operator = { name = upcoming role = predicate argument_type = boolean
            field_source = component component = sample.state field = pending compare = source }
        operator = { name = timing role = interaction_metadata metadata_body = {
            flag = { name = active source = manual default = no invert = yes subject_type = sample.actor require_choice = yes }
            group = { source = time
                integer = { name = span default = 1 units = { ticks = 1 batches = 5 cycles = 30 periods = 365 } }
                conditions = { name = rules source = adjust predicate = test
                    decimal = { name = rate default = 1 precision = 3 units = { ratio = 1 } } }
            }
            choices = { name = alternatives identity = key source = weight
                decimal = { name = base default = 1 precision = 3 units = { share = 1 } }
                conditions = { name = rules source = adjust predicate = test
                    decimal = { name = rate default = 1 precision = 3 units = { ratio = 1 } } }
            }
            variant = { source = gate name = future replace = enabled with = upcoming }
        } }
    )";
    const std::string properties = "namespace = sample.timing commit_predicate = gate "
        "metadata_profile = timing choice_data = weight missing_predicate_true = gate";
    parser::DiagnosticBag diagnostics;
    auto document = ParseDocument(R"(story = {
        scene = { code = start gate = { enabled = yes }
            time = { ticks = 4 batches = 2.9 unknown_unit = 7
                adjust = { ratio = 0.1259 not = { enabled = no } }
                adjust = { ratio = -0.5 } }
            option = { code = choose weight = { share = 0 adjust = { enabled = yes } } visits = 1 }
            option = { visits = 2 }
        }
        scene = { code = stop manual = yes option = { code = end visits = 1 } }
    })", diagnostics, operators, {}, properties);
    if (!document || document->interactions.size() != 2) return false;
    document->interactions.front().layout.choiceIdentityField = "code|$index";
    std::vector<authoring::BoundNativeInteraction> bound;
    kernel::ContextProgramDefinition program;
    if (!authoring::BindNativeSourceDocument(*document, bound, diagnostics) || bound.size() != 2
        || !authoring::BuildNativeContextProgram(bound.front(), program, diagnostics)
        || diagnostics.HasErrors() || !HasCode(diagnostics, "native_binding.metadata_unknown_field")
        || !HasCode(diagnostics, "native_binding.metadata_truncated")
        || program.predicates.size() != 5 || program.entries.size() != 2
        || bound.front().commitPredicateIndices.size() != 1) return false;
    using Value = kernel::MechanismValue;
    const auto& output = std::get<Value::Object>(program.metadata.data);
    const auto& rules = std::get<Value::List>(output.at("rules").data);
    const auto& alternatives = std::get<Value::List>(output.at("alternatives").data);
    if (output.at("active") != Value(true) || output.at("span") != Value(std::int64_t{10})
        || rules.size() != 2 || alternatives.size() != 2) return false;
    const auto& first = std::get<Value::Object>(alternatives[0].data);
    const auto& second = std::get<Value::Object>(alternatives[1].data);
    if (first.at("key") != Value("choose") || second.at("key") != Value("$index:1")
        || first.at("base") != Value(0.0) || second.at("base") != Value(1.0)
        || std::get<Value::Object>(rules[0].data).at("rate") != Value(0.125)
        || std::get<Value::Object>(rules[1].data).at("rate") != Value(-0.5)) return false;
    const auto& nested = std::get<Value::Object>(std::get<Value::List>(first.at("rules").data).at(0).data);
    if (nested.at("test") != Value("alternatives.0.rules.0") || nested.at("rate") != Value(1.0)) return false;
    const auto future = std::find_if(program.predicates.begin(), program.predicates.end(),
        [](const auto& predicate) { return predicate.name == "future"; });
    if (future == program.predicates.end()
        || future->predicate.children.at(0).left.nodes.back().fieldName != "pending"
        || program.precondition.children.at(0).left.nodes.back().fieldName != "enabled") return false;
    const auto& defaults = std::get<Value::Object>(bound.back().metadata.data);
    if (defaults.at("active") != Value(false) || defaults.at("span") != Value(std::int64_t{1})) return false;
    parser::DiagnosticBag repeatedDiagnostics;
    const std::string append = "repeated_predicate_blocks = append";
    auto repeated = ParseDocument(R"(story = {
        scene = { code = staged
            gate = { upcoming = no } requisite = { enabled = yes }
            time = { cycles = 36 adjust = { ratio = 2 enabled = no } }
            gate = { or = { enabled = yes enabled = no } } requisite = { enabled = no }
            time = { periods = 4 adjust = { ratio = 0.5 not = { enabled = yes } } }
            option = { code = pick visits = 1 }
        }
        scene = { code = short requisite = { enabled = yes }
            time = { cycles = 36 } option = { code = pick visits = 1 } }
    })", repeatedDiagnostics, operators, {}, properties + " predicate = requisite commit_predicate = requisite",
        701, append);
    if (!repeated || !authoring::BindNativeSourceDocument(*repeated, bound, repeatedDiagnostics)
        || bound.size() != 2 || !authoring::BuildNativeContextProgram(bound.front(), program, repeatedDiagnostics)
        || repeatedDiagnostics.HasErrors() || program.precondition.children.size() != 2
        || std::get<Value::Object>(bound.back().metadata.data).at("span") != Value(std::int64_t{1080})) return false;
    kernel::ContextProgramRegistry registry;
    if (registry.Register(program) != kernel::ContextProgramRegisterResult::Added) return false;
    registry.Freeze();
    const auto* frozen = registry.Find(program.id);
    if (!frozen || frozen->metadata != bound.front().metadata) return false;
    const auto& staged = std::get<Value::Object>(frozen->metadata.data);
    const auto& stagedRules = std::get<Value::List>(staged.at("rules").data);
    if (staged.at("span") != Value(std::int64_t{1460}) || stagedRules.size() != 2
        || std::get<Value::Object>(stagedRules[0].data).at("test") != Value("rules.0")
        || std::get<Value::Object>(stagedRules[1].data).at("test") != Value("rules.1")) return false;
    const auto candidate = std::find_if(frozen->predicates.begin(), frozen->predicates.end(),
        [](const auto& predicate) { return predicate.name == "future"; });
    const auto& gate = frozen->precondition.children[0];
    const auto& requisite = frozen->precondition.children[1];
    if (candidate == frozen->predicates.end() || candidate->predicate.children.size() != 2
        || gate.children.size() != 2 || requisite.children.size() != 2
        || requisite.children[0].right.nodes.at(0).constant != Value(true)
        || requisite.children[1].right.nodes.at(0).constant != Value(false)
        || gate.children[1].kind != kernel::AlgorithmSemanticPredicateKind::Or
        || gate.children[1].children.size() != 2 || candidate->predicate.children[1].children.size() != 2) return false;
    for (std::size_t index = 0; index < 2; ++index)
        if (gate.children[1].children[index].left.nodes.back().fieldName != "enabled"
            || candidate->predicate.children[1].children[index].left.nodes.back().fieldName != "pending") return false;
    parser::DiagnosticBag invalidDuplicate;
    auto invalidGate = ParseDocument("story = { scene = { code = bad gate = { } gate = { missing = yes } } }",
        invalidDuplicate, operators, {}, properties + " empty_predicate_true = gate", 701, append);
    if (!invalidGate || authoring::BindNativeSourceDocument(*invalidGate, bound, invalidDuplicate)
        || !invalidDuplicate.HasErrors()) return false;
    for (const auto* invalid : {"adjust = { missing_test = yes }", "ticks = {}", "batches = 9223372036854775807"})
    {
        parser::DiagnosticBag rejected;
        auto broken = ParseDocument(std::string("story = { scene = { code = bad time = { ") + invalid
            + " } option = { code = pick visits = 1 } } }", rejected, operators, {}, properties);
        if (!broken || authoring::BindNativeSourceDocument(*broken, bound, rejected)
            || !bound.empty() || !rejected.HasErrors()) return false;
    }
    return true;
}

bool CheckMissingPredicates()
{
    const std::string properties = R"(
        namespace = sample.conditions
        predicate = potential commit_predicate = potential commit_predicate = gate
        missing_predicate_true = potential missing_predicate_true = gate
    )";
    parser::DiagnosticBag diagnostics;
    auto document = ParseDocument("story = { scene = { code = absent } }", diagnostics, {}, {}, properties);
    std::vector<authoring::BoundNativeInteraction> bound;
    if (!document || !authoring::BindNativeSourceDocument(*document, bound, diagnostics)
        || bound.size() != 1 || bound.front().commitPredicateIndices.size() != 2) return false;
    kernel::ContextProgramDefinition program;
    if (!authoring::BuildNativeContextProgram(bound.front(), program, diagnostics)
        || program.predicates.size() != 2 || program.precondition.children.size() != 2) return false;
    for (const auto& predicate : program.predicates)
        if (predicate.predicate.kind != kernel::AlgorithmSemanticPredicateKind::Literal
            || !predicate.predicate.literal || predicate.predicate.sourceSpan.begin.source != 701) return false;
    for (const auto& body : {
            "story = { scene = { code = invalid gate = { unknown = yes } } }",
            "story = { scene = { code = scalar gate = yes } }",
            "story = { scene = { code = twice gate = { enabled = yes } gate = { enabled = yes } } }"})
    {
        parser::DiagnosticBag rejected;
        auto present = ParseDocument(body, rejected, {}, {}, properties);
        if (present && authoring::BindNativeSourceDocument(*present, bound, rejected)) return false;
        if (!rejected.HasErrors()) return false;
    }
    parser::DiagnosticBag emptyDiagnostics;
    auto empty = ParseDocument("story = { scene = { code = empty gate = { } } }", emptyDiagnostics,
        {}, {}, properties);
    if (!empty || !authoring::BindNativeSourceDocument(*empty, bound, emptyDiagnostics)) return false;
    const auto emptyGate = std::find_if(bound.front().fields.begin(), bound.front().fields.end(),
        [](const auto& field) { return field.identity == "gate"; });
    if (emptyGate == bound.front().fields.end() || !emptyGate->predicate
        || emptyGate->predicate->kind != kernel::AlgorithmSemanticPredicateKind::And
        || !emptyGate->predicate->children.empty()) return false;
    parser::DiagnosticBag enabledDiagnostics;
    auto enabled = ParseDocument("story = { scene = { code = empty gate = { } } }", enabledDiagnostics,
        {}, {}, properties + " empty_predicate_true = gate");
    if (!enabled || !authoring::BindNativeSourceDocument(*enabled, bound, enabledDiagnostics)) return false;
    const auto enabledGate = std::find_if(bound.front().fields.begin(), bound.front().fields.end(),
        [](const auto& field) { return field.identity == "gate"; });
    if (enabledGate == bound.front().fields.end() || !enabledGate->predicate
        || enabledGate->predicate->kind != kernel::AlgorithmSemanticPredicateKind::Literal
        || !enabledGate->predicate->literal) return false;
    parser::DiagnosticBag nonemptyDiagnostics;
    auto nonempty = ParseDocument("story = { scene = { code = invalid gate = { unknown = yes } } }",
        nonemptyDiagnostics, {}, {}, properties + " empty_predicate_true = gate");
    if (nonempty && authoring::BindNativeSourceDocument(*nonempty, bound, nonemptyDiagnostics)) return false;
    if (!nonemptyDiagnostics.HasErrors()) return false;
    parser::DiagnosticBag presentDiagnostics;
    auto present = ParseDocument("story = { scene = { code = present gate = { enabled = no } } }",
        presentDiagnostics, {}, {}, properties);
    if (!present || !authoring::BindNativeSourceDocument(*present, bound, presentDiagnostics)) return false;
    const auto presentGate = std::find_if(bound.front().fields.begin(), bound.front().fields.end(),
        [](const auto& field) { return field.identity == "gate"; });
    if (presentGate == bound.front().fields.end() || !presentGate->predicate
        || presentGate->predicate->kind != kernel::AlgorithmSemanticPredicateKind::And
        || presentGate->predicate->children.size() != 1
        || presentGate->predicate->children.front().right.nodes.front().constant != kernel::MechanismValue(false)) return false;
    parser::DiagnosticBag strictDiagnostics;
    auto strict = ParseDocument("story = { scene = { code = strict } }", strictDiagnostics,
        {}, {}, "commit_predicate = gate empty_predicate_true = gate");
    if (!strict || authoring::BindNativeSourceDocument(*strict, bound, strictDiagnostics)
        || !HasCode(strictDiagnostics, "native_binding.commit_predicate_missing")) return false;
    for (const auto& invalid : {"missing_predicate_true = absent",
            "missing_predicate_true = gate missing_predicate_true = gate",
            "case_insensitive = yes missing_predicate_true = gate missing_predicate_true = GATE"})
    {
        parser::DiagnosticBag rejected;
        if (ParseDocument("story = { scene = { code = invalid } }", rejected, {}, {}, invalid)
            || !HasCode(rejected, "source_layout.invalid_missing_predicate")) return false;
    }
    parser::DiagnosticBag guardedDiagnostics;
    auto guarded = ParseDocument("story = { scene = { code = guarded } }", guardedDiagnostics, {}, {},
        properties + " subject_guard_component = sample.state subject_guard_field = enabled");
    if (!guarded || !authoring::BindNativeSourceDocument(*guarded, bound, guardedDiagnostics)
        || !authoring::BuildNativeContextProgram(bound.front(), program, guardedDiagnostics)) return false;
    for (const auto& predicate : program.predicates)
        if (predicate.predicate.kind != kernel::AlgorithmSemanticPredicateKind::And
            || predicate.predicate.children.size() != 2
            || predicate.predicate.children.front().kind != kernel::AlgorithmSemanticPredicateKind::Compare
            || !predicate.predicate.children.back().literal) return false;
    parser::DiagnosticBag guardedEmptyDiagnostics;
    auto guardedEmpty = ParseDocument("story = { scene = { code = guarded_empty potential = { } gate = { } } }",
        guardedEmptyDiagnostics, {}, {}, properties
            + " empty_predicate_true = potential empty_predicate_true = gate"
            + " subject_guard_component = sample.state subject_guard_field = enabled");
    if (!guardedEmpty || !authoring::BindNativeSourceDocument(*guardedEmpty, bound, guardedEmptyDiagnostics)
        || !authoring::BuildNativeContextProgram(bound.front(), program, guardedEmptyDiagnostics)) return false;
    for (const auto& predicate : program.predicates)
        if (predicate.predicate.kind != kernel::AlgorithmSemanticPredicateKind::And
            || predicate.predicate.children.size() != 2
            || predicate.predicate.children.front().kind != kernel::AlgorithmSemanticPredicateKind::Compare
            || predicate.predicate.children.back().kind != kernel::AlgorithmSemanticPredicateKind::Literal
            || !predicate.predicate.children.back().literal) return false;
    return true;
}

bool CheckReportedAlternative()
{
    const std::string operators = R"(
        operator = { name = unknown_label role = predicate operation = report_unknown_alternative
            argument_field = level argument_type = integer }
    )";
    parser::DiagnosticBag diagnostics;
    auto document = ParseDocument(R"(story = { scene = { code = linked gate = {
        or = { enabled = no unknown_label = { level = 4 } }
    } } })", diagnostics, operators);
    std::vector<authoring::BoundNativeInteraction> bound;
    if (!document || !authoring::BindNativeSourceDocument(*document, bound, diagnostics)
        || diagnostics.HasErrors() || !HasCode(diagnostics, "native_binding.alternative_unrecognized")
        || bound.size() != 1) return false;
    const auto& group = bound.front().fields.at(1).predicate->children.at(0);
    if (group.kind != kernel::AlgorithmSemanticPredicateKind::Or || group.children.size() != 1
        || group.children.at(0).right.nodes.at(0).constant != kernel::MechanismValue(false)) return false;
    for (const auto* invalid : {
            "unknown_label = { level = 4 }",
            "or = { unknown_label = { level = 4 } }",
            "or = { enabled = yes unknown_label = { level = invalid } }",
            "or = { enabled = yes unknown_label = { level = 4 extra = yes } }",
            "or = { enabled = yes other_label = { level = 4 } }"})
    {
        parser::DiagnosticBag rejected;
        auto broken = ParseDocument(std::string("story = { scene = { code = bad gate = { ") + invalid
            + " } } }", rejected, operators);
        if (!broken || authoring::BindNativeSourceDocument(*broken, bound, rejected)
            || !bound.empty() || !rejected.HasErrors()) return false;
    }
    return true;
}

bool CheckScalarScopeOverloads()
{
    const std::string operators = R"(
        operator = { name = near role = predicate argument_type = integer argument_pattern = "[0-9]+"
            operation = related_field relation = sample.link direction = outgoing
            field_source = component component = sample.state field = number compare = eq }
        operator = { name = near role = predicate argument_type = string argument_pattern = "[A-Z]{3}"
            operation = related_field relation = sample.link direction = incoming
            field_source = component component = sample.state field = symbol compare = eq }
    )";
    parser::DiagnosticBag diagnostics;
    auto document = ParseDocument(R"(story = { scene = { code = linked gate = {
        near = 42 near = ABC near = { enabled = yes }
    } } })", diagnostics, operators);
    std::vector<authoring::BoundNativeInteraction> bound;
    if (!document || !authoring::BindNativeSourceDocument(*document, bound, diagnostics)
        || diagnostics.HasErrors() || !HasCode(diagnostics, "native_binding.scalar_scope_overload")
        || bound.size() != 1) return false;
    const auto& conditions = bound.front().fields.at(1).predicate->children;
    if (conditions.size() != 3 || !conditions[0].scope || !conditions[1].scope || !conditions[2].scope
        || conditions[0].scope->steps.at(0).direction != kernel::AlgorithmRelationDirection::Outgoing
        || conditions[1].scope->steps.at(0).direction != kernel::AlgorithmRelationDirection::Incoming
        || conditions[0].children.at(0).right.nodes.at(0).constant != kernel::MechanismValue(std::int64_t{42})
        || conditions[1].children.at(0).right.nodes.at(0).constant != kernel::MechanismValue("ABC")
        || conditions[2].scope->steps.at(0).relationType != kernel::StableRelationTypeId("sample.link")) return false;
    for (const auto* invalid : {"near = wrong", "near = { unknown = yes }"})
    {
        parser::DiagnosticBag rejected;
        auto broken = ParseDocument(std::string("story = { scene = { code = bad gate = { ") + invalid
            + " } } }", rejected, operators);
        if (!broken || authoring::BindNativeSourceDocument(*broken, bound, rejected)
            || !bound.empty() || !rejected.HasErrors()) return false;
    }
    return true;
}

bool CheckRelatedFieldPredicate()
{
    parser::DiagnosticBag diagnostics;
    auto document = ParseDocument("story = { scene = { code = related gate = { enabled = yes } } }", diagnostics);
    if (!document) return false;
    auto operators = document->Operators();
    auto& declaration = operators.front();
    declaration.properties["operation"] = "related_field";
    declaration.properties["relation"] = "sample.link";
    declaration.properties["direction"] = "incoming";
    document->SetOperators(std::make_shared<const parser::NativeOperatorTable>(operators));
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
        document->SetOperators(std::make_shared<const parser::NativeOperatorTable>(operators));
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
    if (!CheckReportedAlternative())
    {
        std::cerr << "Reported alternative handling failed\n";
        return 89;
    }
    if (!CheckScalarScopeOverloads())
    {
        std::cerr << "Scalar predicate and block scope overload dispatch failed\n";
        return 88;
    }
    if (!CheckInteractionMetadata())
    {
        std::cerr << "Interaction metadata projection or independent predicates failed\n";
        return 87;
    }
    if (!CheckSharedContextPrograms())
    {
        std::cerr << "Shared context body, binary macro size or call budget contract failed\n";
        return 42;
    }
    if (!CheckSharedTemplateArguments())
    {
        std::cerr << "Shared native template arguments or source spans were contaminated\n";
        return 41;
    }
    if (!CheckContextConditionExpansion())
    {
        std::cerr << "Context condition expansion and hygiene failed\n";
        return 40;
    }
    if (!CheckMissingPredicates())
    {
        std::cerr << "Missing predicate whitelist contract failed\n";
        return 39;
    }
    if (!CheckSynchronousEffects())
    {
        std::cerr << "Synchronous native Effect expansion failed\n";
        return 38;
    }
    if (!CheckEffectBodyArguments() || !CheckEffectOverloads())
    {
        std::cerr << "Typed native Effect overload selection failed\n";
        return 37;
    }
    if (!CheckScopePaths())
    {
        std::cerr << "Shared Semantic Scope path lowering failed\n";
        return 30;
    }
    if (!CheckKeyScopes())
    {
        std::cerr << "Declared key Scope selection failed\n";
        return 29;
    }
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
    auto operators = document->Operators();
    operators[3].properties["argument_type"] = "string";
    document->SetOperators(std::make_shared<const parser::NativeOperatorTable>(operators));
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
    auto incrementOperators = increments->Operators();
    auto& increment = incrementOperators[3];
    increment.properties["operation"] = "add_component_field";
    increment.properties["component"] = "sample.state";
    increment.properties["target"] = "outer";
    increments->SetOperators(std::make_shared<const parser::NativeOperatorTable>(incrementOperators));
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
    increments->SetOperators(std::make_shared<const parser::NativeOperatorTable>(incrementOperators));
    if (!authoring::BindNativeSourceDocument(*increments, bound, incrementDiagnostics)
        || bound.front().fields[1].effect->effects[1].operand->nodes[2].constant
            != kernel::MechanismValue(-2.0)) return 22;
    increment.properties.erase("target");
    increment.properties["scope_role"] = "recipient";
    increments->SetOperators(std::make_shared<const parser::NativeOperatorTable>(incrementOperators));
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
        increments->SetOperators(std::make_shared<const parser::NativeOperatorTable>(incrementOperators));
        parser::DiagnosticBag invalidDiagnostics;
        if (authoring::BindNativeSourceDocument(*increments, rejected, invalidDiagnostics)
            || !rejected.empty()
            || !HasCode(invalidDiagnostics, "native_binding.effect_contract_invalid")) return 23;
    }
    increment.properties["argument_type"] = "integer";
    increment.properties.erase("component");
    increments->SetOperators(std::make_shared<const parser::NativeOperatorTable>(incrementOperators));
    parser::DiagnosticBag missingComponent;
    if (authoring::BindNativeSourceDocument(*increments, rejected, missingComponent)
        || !HasCode(missingComponent, "native_binding.effect_contract_invalid")) return 24;
    increment.properties["operation"] = "set_component_object_member";
    increment.properties["component"] = "sample.state";
    increment.properties["argument_type"] = "string";
    increment.properties["member_type"] = "boolean";
    increment.properties["member_value"] = "yes";
    increments->SetOperators(std::make_shared<const parser::NativeOperatorTable>(incrementOperators));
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
        increments->SetOperators(std::make_shared<const parser::NativeOperatorTable>(incrementOperators));
        parser::DiagnosticBag invalidDiagnostics;
        if (authoring::BindNativeSourceDocument(*increments, rejected, invalidDiagnostics)
            || !rejected.empty() || !HasCode(invalidDiagnostics, "native_binding.effect_contract_invalid")) return 26;
    }
    increment.properties = validProperties;
    increment.properties.erase("target");
    increment.properties["scope_role"] = "";
    increments->SetOperators(std::make_shared<const parser::NativeOperatorTable>(incrementOperators));
    parser::DiagnosticBag emptyRole;
    if (authoring::BindNativeSourceDocument(*increments, rejected, emptyRole)
        || !rejected.empty() || !HasCode(emptyRole, "native_binding.scope_role_missing")) return 28;
    increment.properties = validProperties;
    increment.properties["operation"] = "erase_component_object_member";
    increment.properties.erase("member_type");
    increment.properties.erase("member_value");
    increments->SetOperators(std::make_shared<const parser::NativeOperatorTable>(incrementOperators));
    if (!authoring::BindNativeSourceDocument(*increments, bound, objectDiagnostics)
        || bound.front().fields[1].effect->effects.front().operand->nodes.back().kind
            != kernel::AlgorithmSemanticExpressionKind::ObjectErase) return 27;
    {
        parser::DiagnosticBag inputDiagnostics;
        const auto inputDocument = ParseDocument(
            "story = { scene = { code = parameterized gate = { enabled = yes } action = { assign = yes } } }",
            inputDiagnostics,
            R"(operator = { name = assign role = effect argument_type = boolean
                body = { scope = { root = current name = actor }
                    effects = { set_component_field = { target = actor component = sample.state field = visits value = { input = amount } } }
                }
            })", {}, "namespace = sample.input commit_predicate = gate context_input = { name = amount kind = integer }");
        std::vector<authoring::BoundNativeInteraction> interactions;
        kernel::ContextProgramDefinition inputProgram;
        if (!inputDocument || !authoring::BindNativeSourceDocument(*inputDocument, interactions, inputDiagnostics)
            || interactions.size() != 1 || !authoring::BuildNativeContextProgram(interactions.front(), inputProgram, inputDiagnostics)
            || inputProgram.subject.inputs.size() != 1 || inputProgram.subject.inputs.front().name != "amount")
        {
            for (const auto& issue : inputDiagnostics.All()) std::cerr << parser::FormatDiagnostic(issue) << '\n';
            return 86;
        }
    }
    return 0;
}
