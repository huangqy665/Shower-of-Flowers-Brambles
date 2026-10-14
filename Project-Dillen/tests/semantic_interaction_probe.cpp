#include <cstdint>
#include <iostream>
#include <string>
#include <variant>

#include "algorithm_semantic_ir.hpp"
#include "authoring_parser.hpp"
#include "component_schema.hpp"
#include "diagnostic.hpp"
#include "entity_definition_registry.hpp"
#include "initial_world_builder.hpp"
#include "kernel_runtime.hpp"
#include "mechanism_definition_registry.hpp"
#include "mechanism_schema_registry.hpp"
#include "mechanism_spawn_definition_registry.hpp"
#include "package_lock.hpp"
#include "package_manifest.hpp"
#include "parse_result.hpp"
#include "parser_cursor.hpp"
#include "relation_definition_registry.hpp"
#include "relation_schema.hpp"
#include "ruleset.hpp"
#include "runtime_capability_contract.hpp"
#include "runtime_compiler.hpp"
#include "source_buffer.hpp"
#include "source_lock.hpp"
#include "static_definition_registry.hpp"
#include "static_definition_schema.hpp"

namespace {

dillen::kernel::AlgorithmDescriptor ParseAlgorithm()
{
    using namespace dillen;
    const std::string text = R"(
algorithm_descriptor = {
    name = dillen.test.semantic_interaction
    version = 1
    backend = declarative
    entry_points = { create command event }
    execution_policy = { instruction_budget = 128 }
    semantic_program = {
        create = {
            effect_block = {
                scope = { root = invocation name = self }
                effects = {
                    transition_lifecycle = { target = self state = active }
                }
            }
        }
        command = {
            effect_block = {
                scope = { root = invocation name = self }
                sequence = {
                    add_mechanism_field = {
                        target = self
                        field = accepted_commands
                        value = 1
                    }
                    effect_block = {
                        scope = { root = named context = self name = nested }
                        effects = {
                            set_mechanism_field = {
                                target = self
                                field = accepted_commands
                                value = 10
                            }
                        }
                    }
                    add_mechanism_field = {
                        target = self
                        field = accepted_commands
                        value = 1
                    }
                    schedule_event = {
                        target = self
                        type = dillen.test.interaction.accepted
                        delay = 1
                        priority = -2
                        payload = {
                            object = {
                                field = {
                                    name = interaction
                                    value = decision.sample
                                }
                                field = {
                                    name = accepted
                                    value = yes
                                }
                                field = {
                                    name = options
                                    value = {
                                        list = {
                                            item = first
                                            item = second
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
        event = {
            effect_block = {
                scope = { root = invocation name = self }
                trigger = {
                    scheduled_event = {
                        type = dillen.test.interaction.accepted
                    }
                }
                effects = {
                    set_mechanism_field = {
                        target = self
                        field = last_payload
                        value = { event_payload = yes }
                    }
                }
            }
        }
    }
}
)";
    parser::SourceBuffer source(
        1,
        "tests/semantic_interaction.dalgorithm",
        "tests/semantic_interaction.dalgorithm",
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
        return {};
    }
    const auto* document = artifact.As<
        authoring::AlgorithmDescriptorDocument>();
    return document == nullptr
        ? kernel::AlgorithmDescriptor{}
        : document->value;
}

dillen::kernel::MechanismFieldSchema Field(
    std::string name,
    dillen::kernel::MechanismValueKind kind,
    dillen::kernel::MechanismValue value
)
{
    dillen::kernel::MechanismFieldSchema field;
    field.name = std::move(name);
    field.kind = kind;
    field.defaultValue = std::move(value);
    return field;
}

}

int main()
{
    using namespace dillen;
    using namespace dillen::kernel;

    AlgorithmDescriptor algorithm = ParseAlgorithm();
    if (!algorithm.id || !algorithm.semanticProgram)
    {
        std::cerr << "Semantic interaction authoring parse failed\n";
        return 1;
    }
    const AlgorithmId algorithmId = algorithm.id;
    AlgorithmRegistry algorithms;
    if (algorithms.Register(std::move(algorithm))
            != AlgorithmRegisterResult::Added)
    {
        std::cerr << "Semantic interaction Algorithm registration failed\n";
        return 2;
    }
    algorithms.Freeze();

    const MechanismTypeId mechanismType = StableMechanismTypeId(
        "dillen.test.semantic_interaction_controller");
    MechanismSchema mechanism;
    mechanism.type = mechanismType;
    mechanism.canonicalName =
        "dillen.test.semantic_interaction_controller";
    mechanism.version = 1;
    mechanism.fields.push_back(Field(
        "accepted_commands",
        MechanismValueKind::Integer,
        MechanismValue(std::int64_t{0})
    ));
    mechanism.fields.push_back(Field(
        "last_payload",
        MechanismValueKind::Object,
        MechanismValue(MechanismValue::Object{})
    ));
    MechanismSchemaRegistry mechanismSchemas;
    if (mechanismSchemas.Register(std::move(mechanism))
            != MechanismSchemaRegisterResult::Added)
    {
        std::cerr << "Semantic interaction Schema registration failed\n";
        return 3;
    }
    mechanismSchemas.Freeze();

    MechanismDefinition definition;
    definition.type = mechanismType;
    definition.canonicalName =
        "dillen.test.semantic_interaction_controller.main";
    definition.id = StableMechanismDefinitionId(
        mechanismType, definition.canonicalName);
    definition.schemaVersion = 1;
    definition.algorithm = algorithmId;
    definition.algorithmVersion = 1;
    definition.source.sourceName = "semantic_interaction_probe";
    const MechanismDefinitionId definitionId = definition.id;
    MechanismDefinitionRegistry definitions;
    if (definitions.Declare(definition, mechanismSchemas, algorithms)
            != MechanismDefinitionDeclareResult::Added)
    {
        std::cerr << "Semantic interaction Definition registration failed\n";
        return 4;
    }
    definitions.Freeze();

    MechanismSpawnDefinition spawn;
    spawn.canonicalName =
        "dillen.test.semantic_interaction_controller.initial";
    spawn.definition = definitionId;
    spawn.id = StableMechanismSpawnDefinitionId(
        definitionId, spawn.canonicalName);
    spawn.source.sourceName = "semantic_interaction_probe";
    const MechanismSpawnDefinitionId spawnId = spawn.id;
    MechanismSpawnDefinitionRegistry spawns;
    if (spawns.Declare(spawn, definitions, mechanismSchemas)
            != MechanismSpawnDeclareResult::Added)
    {
        std::cerr << "Semantic interaction Spawn registration failed\n";
        return 5;
    }
    spawns.Freeze();

    ComponentSchemaRegistry components;
    components.Freeze();
    RelationSchemaRegistry relationSchemas;
    relationSchemas.Freeze();
    StaticDefinitionSchemaRegistry staticSchemas;
    staticSchemas.Freeze();
    EntityDefinitionRegistry entities;
    entities.Freeze();
    RelationDefinitionRegistry relations;
    relations.Freeze();
    StaticDefinitionRegistry staticDefinitions;
    StaticDefinitionFreezeReport staticReport;
    if (!staticDefinitions.Freeze(staticReport)) return 6;
    RuntimeCapabilityContractRegistry capabilities;
    capabilities.Freeze();

    RulesetDefinition ruleset;
    ruleset.id = StableRulesetId("dillen.test.semantic_interaction_ruleset");
    ruleset.canonicalName = "dillen.test.semantic_interaction_ruleset";
    ruleset.version = 1;
    ruleset.requiredSchemas.push_back({mechanismType, 1});
    ruleset.requiredAlgorithms.push_back({algorithmId, 1});
    ruleset.requiredDefinitions.push_back(definitionId);
    ruleset.requiredMechanismSpawns.push_back(spawnId);

    PackageManifestRegistry manifests;
    manifests.Freeze();
    PackageLock packageLock;
    PackageLockReport packageReport;
    if (!PackageLockBuilder{}.Resolve(
            manifests, ruleset, packageLock, packageReport))
    {
        return 7;
    }
    SourceLock sourceLock;
    std::string sourceLockMessage;
    if (!SourceLockBuilder{}.Build({}, sourceLock, sourceLockMessage)) return 8;

    FrozenRuntimeCatalog catalog;
    RuntimeCompileReport compileReport;
    if (!RuntimeCompiler{}.Compile(
            ruleset,
            packageLock,
            sourceLock,
            mechanismSchemas,
            components,
            relationSchemas,
            staticSchemas,
            algorithms,
            definitions,
            entities,
            relations,
            staticDefinitions,
            spawns,
            capabilities,
            catalog,
            compileReport))
    {
        std::cerr << "Semantic interaction compilation failed";
        if (!compileReport.issues.empty())
        {
            std::cerr << ": " << compileReport.issues.front().message;
        }
        std::cerr << '\n';
        return 9;
    }
    const CompiledAlgorithmProgram* program =
        catalog.FindAlgorithmProgram(definitionId);
    if (program == nullptr
        || !program->semanticProgram
        || !program->semanticProgram->resolved
        || !program->stages.empty())
    {
        std::cerr << "Semantic interaction did not use the unified IR\n";
        return 10;
    }
    const auto& commandBlock = program->semanticProgram->stages.at(
        AlgorithmEntryPoint::Command).front().effectBlock;
    if (commandBlock.sequence.size() != 4
        || commandBlock.sequence[1].kind
            != AlgorithmSemanticEffectBlock::StepKind::Block
        || commandBlock.sequence[2].kind
            != AlgorithmSemanticEffectBlock::StepKind::Effect)
    {
        std::cerr << "Semantic interaction lost Effect source order\n";
        return 17;
    }

    world::AuthoritativeWorld world;
    world::InitialWorldBuildReport initialReport;
    if (!world::InitialWorldBuilder{}.Build(catalog, world, initialReport))
    {
        return 11;
    }
    runtime::KernelRuntime runtime(world, catalog);
    if (!runtime.RunTick(1)
        || runtime.LastCreateAlgorithms().FailedCount() != 0)
    {
        std::cerr << "Semantic interaction create stage failed\n";
        return 12;
    }
    WorldTransaction interaction;
    if (!runtime.ApplyImmediate(interaction, 1)
        || runtime.LastCommandAlgorithms().FailedCount() != 0)
    {
        std::cerr << "Semantic interaction command stage failed\n";
        return 13;
    }
    if (!runtime.RunTick(2)
        || runtime.LastEventAlgorithms().FailedCount() != 0)
    {
        std::cerr << "Semantic interaction event stage failed\n";
        return 14;
    }

    const MechanismInstanceId instanceId = StableMechanismInstanceId(
        definitionId, 0);
    const MechanismInstance* instance = runtime.Snapshot().Find(instanceId);
    const auto countSlot = catalog.ResolveDefinitionFieldSlot(
        definitionId, "accepted_commands");
    const auto payloadSlot = catalog.ResolveDefinitionFieldSlot(
        definitionId, "last_payload");
    if (instance == nullptr || !countSlot || !payloadSlot
        || instance->lifecycle != MechanismLifecycleState::Active
        || instance->values[countSlot->value]
            != MechanismValue(std::int64_t{11}))
    {
        std::cerr << "Semantic interaction state transition mismatch\n";
        return 15;
    }
    const auto* payload = std::get_if<MechanismValue::Object>(
        &instance->values[payloadSlot->value].data);
    if (payload == nullptr
        || payload->size() != 3
        || payload->at("interaction") != MechanismValue("decision.sample")
        || payload->at("accepted") != MechanismValue(true)
        || std::get<MechanismValue::List>(
            payload->at("options").data).size() != 2)
    {
        std::cerr << "Semantic interaction payload mismatch\n";
        return 16;
    }

    std::cout << "Semantic event/command interaction probe: passed\n";
    return 0;
}
