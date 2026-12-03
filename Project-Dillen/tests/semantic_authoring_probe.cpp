#include <memory>
#include <iostream>
#include <string>
#include <algorithm>
#include <cstdint>
#include <vector>

#include "algorithm_semantic_ir.hpp"
#include "authoring_parser.hpp"
#include "authoring_pipeline.hpp"
#include "native_semantic_binding.hpp"
#include "diagnostic.hpp"
#include "parse_result.hpp"
#include "parser_cursor.hpp"
#include "source_buffer.hpp"

namespace {

bool CheckAlgorithmEffectImports()
{
    using namespace dillen;
    const auto check = [](bool reverse, const std::string& call, const std::string& body,
                          const std::string& ownWrites, const std::string& expected) {
        authoring::AuthoringSession session({});
        parser::TemplateRegistry templates;
        parser::ParserRegistry parsers;
        parser::Resolver resolver;
        parser::DiagnosticBag diagnostics;
        if (!session.Register(templates, parsers, resolver)) return false;
        parser::ParseWorkspace workspace;
        parser::ParsedFile algorithm;
        algorithm.catalog.disposition = parser::CatalogDisposition::Active;
        algorithm.catalog.sourceLayerName = "test";
        algorithm.source = std::make_shared<const parser::SourceBuffer>(801, "import.dalgorithm", "import.dalgorithm",
            "algorithm_descriptor = { name = sample.algorithm version = 1 backend = declarative entry_points = { tick } "
            "execution_policy = { instruction_budget = 10000 } semantic_program = { read_own_writes = " + ownWrites
            + " tick = { effect_block = { scope = { root = invocation name = shared } sequence = { " + call + " } } } } }");
        parser::ParserCursor cursor(*algorithm.source, diagnostics);
        if (!authoring::ParseAlgorithmDescriptor(cursor, algorithm.result.artifact)) return false;
        algorithm.result.artifact.type = authoring::kAlgorithmDescriptorDocumentType;
        algorithm.result.success = true;
        if (!algorithm.result.artifact.As<authoring::AlgorithmDescriptorDocument>()->deferredSemanticProgram) return false;
        algorithm.source = std::make_shared<const parser::SourceBuffer>(801, "import.dalgorithm", "import.dalgorithm", "released source bytes");
        workspace.files.push_back(std::move(algorithm));
        parser::ParsedFile layout;
        layout.catalog.disposition = parser::CatalogDisposition::Active;
        layout.source = std::make_shared<const parser::SourceBuffer>(802, "library.dsource", "library.dsource",
            "source_layout = { binding = { name = sample.alias pattern = alias.txt content_type = sample.alias mode = document "
            "operators_from = sample.library } binding = { name = sample.library pattern = library.txt "
            "content_type = sample.library mode = document operator = { name = refresh role = effect argument_type = integer "
            "body = { scope = { root = current name = shared } sequence = { " + body + " } } } } }");
        parser::TemplateRegistry layoutTemplates;
        parser::ParserRegistry layoutParsers;
        if (!parser::RegisterSourceLayoutFrontend(layoutTemplates, layoutParsers)
            || !layoutParsers.Find(parser::kSourceLayoutParser)->parseSource(layout.source, diagnostics, layout.result.artifact)) return false;
        layout.result.success = true;
        workspace.files.push_back(std::move(layout));
        if (reverse) std::reverse(workspace.files.begin(), workspace.files.end());
        bool declared = false;
        for (const auto& pass : resolver.Passes())
            if (pass.phase == parser::ResolutionPhase::Declare) declared = pass.run(workspace, diagnostics);
        if (!expected.empty())
            return !declared && std::any_of(diagnostics.All().begin(), diagnostics.All().end(),
                [&](const auto& issue) { return issue.code == expected; });
        if (!declared || diagnostics.HasErrors() || session.Algorithms().Size() != 1) return false;
        const auto* document = workspace.files[reverse ? 1 : 0].result.artifact.As<authoring::AlgorithmDescriptorDocument>();
        if (!document || document->deferredSemanticProgram || !document->value.semanticProgram) return false;
        const auto& statements = document->value.semanticProgram->stages.at(kernel::AlgorithmEntryPoint::Tick);
        if (statements.size() != 1) return false;
        const auto& caller = statements.front().effectBlock;
        if (caller.scope.root != kernel::AlgorithmSemanticScopeRootKind::Invocation || caller.scope.name != "shared"
            || caller.sourceSpan.begin.source != 801 || caller.scope.sourceSpan.begin.source != 801
            || !caller.effects.empty() || caller.blocks.size() != 2 || caller.sequence.size() != 2) return false;
        for (std::size_t index = 0; index < caller.blocks.size(); ++index)
        {
            const auto& block = caller.blocks[index];
            if (caller.sequence[index].kind != kernel::AlgorithmSemanticEffectBlock::StepKind::Block
                || caller.sequence[index].index != index || !block.templateCall || !block.templateCall->definition
                || !block.effects.empty() || !block.blocks.empty() || !block.sequence.empty()
                || block.sourceSpan.begin.source != 801 || block.sourceSpan.end.source != 801
                || block.scope.sourceSpan.begin.source != 801 || block.templateCall->targetContext != "shared"
                || block.templateCall->arguments.size() != 1) return false;
            const auto& argument = block.templateCall->arguments.front();
            if (argument.root != 0 || argument.nodes.size() != 1
                || argument.nodes.front().kind != kernel::AlgorithmSemanticExpressionKind::Constant
                || argument.nodes.front().constant != kernel::MechanismValue(static_cast<std::int64_t>(index + 2))
                || argument.nodes.front().sourceSpan.begin.source != 801
                || argument.nodes.front().sourceSpan.end.source != 801) return false;
        }
        const auto& first = *caller.blocks[0].templateCall;
        const auto& second = *caller.blocks[1].templateCall;
        if (&first == &second || first.definition != second.definition
            || first.arguments.data() == second.arguments.data()
            || first.arguments.front().nodes.data() == second.arguments.front().nodes.data()
            || caller.blocks[0].sourceSpan.begin.offset == caller.blocks[1].sourceSpan.begin.offset
            || first.arguments.front().nodes.front().sourceSpan.begin.offset
                == second.arguments.front().nodes.front().sourceSpan.begin.offset) return false;
        const auto& definition = *first.definition;
        const auto& imported = definition.body;
        if (definition.identity != "refresh"
            || definition.parameterTypes != std::vector<kernel::MechanismValueKind>{kernel::MechanismValueKind::Integer}
            || imported.scope.root != kernel::AlgorithmSemanticScopeRootKind::Current || imported.scope.name != "shared"
            || imported.sourceSpan.begin.source != 802 || imported.scope.sourceSpan.begin.source != 802
            || imported.effects.size() != 1 || !imported.blocks.empty() || imported.sequence.size() != 1
            || imported.sequence.front().kind != kernel::AlgorithmSemanticEffectBlock::StepKind::Effect
            || imported.sequence.front().index != 0) return false;
        const auto& effect = imported.effects.front();
        if (effect.kind != kernel::AlgorithmSemanticEffectKind::AddMechanismField || effect.fieldName != "value"
            || effect.sourceSpan.begin.source != 802 || !effect.operand
            || effect.operand->root != 0 || effect.operand->nodes.size() != 1) return false;
        const auto& parameter = effect.operand->nodes.front();
        return parameter.kind == kernel::AlgorithmSemanticExpressionKind::TemplateParameter
            && parameter.templateParameter == 0 && parameter.sourceSpan.begin.source == 802
            && parameter.sourceSpan.end.source == 802;
    };
    const std::string call = "apply_effect = { library = sample.alias operator = refresh target = shared argument = 2 } ";
    const std::string secondCall = "apply_effect = { library = sample.alias operator = refresh target = shared argument = 3 } ";
    const std::string body = "add_mechanism_field = { field = value value = \"$argument\" }";
    for (const bool reverse : {false, true})
        if (!check(reverse, call + secondCall, body, "yes", {})) return false;
    const std::vector<std::pair<std::string, std::string>> invalid = {
        {"library = absent operator = refresh target = shared argument = 2", "native_binding.apply_effect_missing"},
        {"library = sample.alias operator = refresh argument = 2", "native_binding.apply_effect_contract_invalid"},
        {"library = sample.alias operator = refresh target = shared argument = yes", "native_binding.apply_effect_argument_type"},
        {"library = sample.alias operator = refresh target = shared argument = 2 value = 1", "native_binding.apply_effect_value_invalid"}
    };
    for (const auto& rejected : invalid)
        if (!check(false, "apply_effect = { " + rejected.first + " }", body, "yes", rejected.second)) return false;
    return check(false, call, body, "no", "dillen.authoring.apply_effect_read_own_writes_required")
        && check(false, call, call, "yes", "native_binding.apply_effect_cycle");
}

}

int main()
{
    using namespace dillen;
    if (!CheckAlgorithmEffectImports())
    {
        std::cerr << "Algorithm/native effect import failed\n";
        return 5;
    }
    const std::string text = R"(
algorithm_descriptor = {
    name = dillen.test.authored_semantic
    version = 1
    backend = declarative
    entry_points = { tick }
    semantic_program = {
        tick = {
            effect_block = {
                scope = { root = invocation name = self }
                trigger = {
                    and = {
                        predicate = { literal = yes }
                        predicate = {
                            or = {
                                predicate = { literal = no }
                                predicate = {
                                    not = {
                                        predicate = { literal = no }
                                    }
                                }
                            }
                        }
                        predicate = {
                            exists = {
                                scope = {
                                    root = role
                                    role = owner
                                    name = neighbor
                                    steps = {
                                        relation = {
                                            type = dillen.test.link
                                            direction = outgoing
                                        }
                                        relation = {
                                            type = dillen.test.link
                                            direction = incoming
                                        }
                                    }
                                    filters = {
                                        compare = {
                                            left = {
                                                field = {
                                                    source = component
                                                    component = dillen.test.profile
                                                    name = enabled
                                                }
                                            }
                                            op = eq
                                            right = { constant = yes }
                                        }
                                    }
                                }
                                predicate = { literal = yes }
                            }
                        }
                        predicate = {
                            all = {
                                scope = {
                                    root = entity_type
                                    type = dillen.test.node
                                    name = every_node
                                }
                                predicate = { literal = yes }
                            }
                        }
                        predicate = {
                            count = {
                                scope = {
                                    root = component_owners
                                    type = dillen.test.profile
                                    name = profiled
                                }
                                minimum = 1
                                maximum = 8
                            }
                        }
                        predicate = {
                            exists = {
                                scope = {
                                    root = relation_type
                                    type = dillen.test.link
                                    name = relation_target
                                    steps = { endpoint = target }
                                }
                                predicate = { literal = yes }
                            }
                        }
                        predicate = {
                            compare = {
                                left = { event_payload = yes }
                                op = ne
                                right = { constant = ignored }
                            }
                        }
                    }
                }
                effects = {
                    set_mechanism_field = {
                        target = self
                        field = payload
                        value = {
                            object = {
                                field = {
                                    name = owner
                                    value = { scope_value = neighbor }
                                }
                                field = {
                                    name = values
                                    value = {
                                        list = {
                                            item = { constant = one }
                                            item = {
                                                binary = {
                                                    left = { constant = 2 }
                                                    op = mul
                                                    right = { constant = 3 }
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                    set_component_field = {
                        target = neighbor
                        component = dillen.test.profile
                        field = label
                        value = {
                            read_path = { self_field = source_label }
                        }
                    }
                    add_mechanism_field = {
                        target = self
                        field = count
                        value = 1
                    }
                    transition_lifecycle = {
                        target = self
                        state = active
                    }
                    create_entity = {
                        entity_type = dillen.test.node
                        definition = dillen.test.node.created
                    }
                    add_relation = {
                        relation = dillen.test.link
                        source = neighbor
                        target = neighbor
                    }
                    spawn_mechanism = {
                        mechanism = dillen.test.worker
                        definition = dillen.test.worker.main
                        spawn = dillen.test.worker.initial
                    }
                    schedule_event = {
                        target = self
                        type = dillen.test.event
                        delay = 2
                        priority = -1
                        payload = { constant = scheduled }
                    }
                    cancel_events = {
                        target = self
                        type = dillen.test.event
                    }
                    create_rng = {
                        stream = dillen.test.random
                        seed = 7
                    }
                    advance_rng = {
                        stream = dillen.test.random
                        count = 3
                    }
                    invoke_capability = {
                        capability = dillen.test.interaction
                        version = 1
                        delay = 1
                        payload = {
                            object = {
                                field = {
                                    name = action
                                    value = confirm
                                }
                            }
                        }
                    }
                }
                blocks = {
                    effect_block = {
                        scope = {
                            root = named
                            context = neighbor
                            name = selected
                        }
                        effects = {
                            destroy_entity = { target = selected }
                        }
                    }
                    effect_block = {
                        scope = {
                            root = relation_type
                            type = dillen.test.link
                            name = edge
                        }
                        effects = { remove_relation = {} }
                    }
                    effect_block = {
                        scope = {
                            root = mechanism_type
                            type = dillen.test.worker
                            name = worker
                        }
                        effects = { destroy_mechanism = {} }
                    }
                    effect_block = {
                        scope = {
                            root = static_definition
                            definition_type = dillen.test.configuration
                            definition = dillen.test.configuration.main
                            name = configuration
                        }
                        effects = {
                            set_mechanism_field = {
                                target = self
                                field = mode
                                value = {
                                    field = {
                                        source = static_definition
                                        context = configuration
                                        name = mode
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
)";
    parser::SourceBuffer source(
        1,
        "tests/authored_semantic.dalgorithm",
        "tests/authored_semantic.dalgorithm",
        text
    );
    parser::DiagnosticBag diagnostics;
    parser::ParserCursor cursor(source, diagnostics);
    parser::ParseArtifact artifact;
    if (!authoring::ParseAlgorithmDescriptor(cursor, artifact)
        || !cursor.AtEnd()
        || diagnostics.HasErrors())
    {
        for (const parser::Diagnostic& diagnostic : diagnostics.All())
        {
            std::cerr << parser::FormatDiagnostic(diagnostic) << '\n';
        }
        std::cerr << "Semantic authoring parse failed\n";
        return 1;
    }
    const auto* document = artifact.As<
        authoring::AlgorithmDescriptorDocument>();
    if (document == nullptr
        || !document->value.semanticProgram
        || !document->value.program.stages.empty()
        || document->value.semanticProgram->stages.size() != 1)
    {
        std::cerr << "Semantic authoring artifact mismatch\n";
        return 2;
    }
    const kernel::AlgorithmSemanticEffectBlock& root =
        document->value.semanticProgram->stages.begin()
            ->second.front().effectBlock;
    const auto hasEffect = [&root](kernel::AlgorithmSemanticEffectKind kind)
    {
        for (const kernel::AlgorithmSemanticEffect& effect : root.effects)
        {
            if (effect.kind == kind) return true;
        }
        return false;
    };
    if (!root.trigger
        || root.trigger->kind != kernel::AlgorithmSemanticPredicateKind::And
        || root.trigger->children.size() != 7
        || !root.trigger->children[5].scope
        || root.trigger->children[5].scope->steps.size() != 1
        || root.trigger->children[5].scope->steps.front().kind
            != kernel::AlgorithmSemanticScopeStepKind::RelationEndpoint
        || root.trigger->children[5].scope->steps.front().endpoint
            != kernel::AlgorithmSemanticRelationEndpoint::Target
        || root.effects.size() != 12
        || root.blocks.size() != 4
        || !hasEffect(
            kernel::AlgorithmSemanticEffectKind::AddMechanismField)
        || !hasEffect(
            kernel::AlgorithmSemanticEffectKind::TransitionLifecycle)
        || !hasEffect(kernel::AlgorithmSemanticEffectKind::CreateEntity)
        || !hasEffect(kernel::AlgorithmSemanticEffectKind::AddRelation)
        || !hasEffect(kernel::AlgorithmSemanticEffectKind::SpawnMechanism)
        || !hasEffect(kernel::AlgorithmSemanticEffectKind::ScheduleEvent)
        || !hasEffect(
            kernel::AlgorithmSemanticEffectKind::CancelEventsByType)
        || !hasEffect(kernel::AlgorithmSemanticEffectKind::CreateRngStream)
        || !hasEffect(kernel::AlgorithmSemanticEffectKind::AdvanceRngStream)
        || !hasEffect(kernel::AlgorithmSemanticEffectKind::InvokeCapability)
        || root.effects.front().operand->nodes.back().kind
            != kernel::AlgorithmSemanticExpressionKind::Object
        || root.blocks[0].scope.root
            != kernel::AlgorithmSemanticScopeRootKind::Named
        || root.blocks[1].effects.front().kind
            != kernel::AlgorithmSemanticEffectKind::RemoveRelation
        || root.blocks[2].effects.front().kind
            != kernel::AlgorithmSemanticEffectKind::DestroyMechanism
        || root.blocks[3].scope.root
            != kernel::AlgorithmSemanticScopeRootKind::StaticDefinition)
    {
        std::cerr << "Semantic authoring tree mismatch\n";
        return 3;
    }
    kernel::AlgorithmRegistry registry;
    if (registry.Register(document->value)
        != kernel::AlgorithmRegisterResult::Added)
    {
        std::cerr << "Authored Semantic Algorithm registration failed\n";
        return 4;
    }
    std::cout << "Semantic authoring probe: passed\n";
    return 0;
}
