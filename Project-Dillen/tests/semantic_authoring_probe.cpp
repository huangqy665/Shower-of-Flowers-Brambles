#include <iostream>
#include <string>

#include "algorithm_semantic_ir.hpp"
#include "authoring_parser.hpp"
#include "diagnostic.hpp"
#include "parse_result.hpp"
#include "parser_cursor.hpp"
#include "source_buffer.hpp"

int main()
{
    using namespace dillen;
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
