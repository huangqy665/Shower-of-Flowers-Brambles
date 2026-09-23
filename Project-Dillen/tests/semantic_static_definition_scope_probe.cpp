// The static_definition_type Scope root, end to end from authoring text.
//
// Static Definitions were the one typed table with no type-level Scope root.
// Entity, Relation and Mechanism could each be walked by type; a Definition
// could only be reached by naming exactly one of them, or by following a
// reference already sitting in a field. So "the rules of this kind that
// currently apply" -- the shape every reference domain needs, from a law list
// to a recipe list to a technology tree -- was inexpressible, and the only way
// around it was to promote each candidate to its own Mechanism Spawn, turning
// a table that was meant to be data into instance count.
//
// Three claims, because the interesting one is not that it iterates:
//
//   1. It iterates every Definition of the named type, in stable id order.
//   2. The reachability closure pulls that type in even though the Ruleset
//      names no Static Definition at all -- the Algorithm declaring that it
//      iterates the type IS the dependency.
//   3. Pruning still means something: a second type nobody iterates stays
//      out of the build entirely.
//
// Claim 3 is what separates this from a Ruleset-wide "select everything"
// switch, which is the thing it must not become.
#include <algorithm>
#include <cstdint>
#include <iostream>
#include <string>
#include <variant>
#include <vector>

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

using namespace dillen::kernel;

int failures = 0;

void Check(bool condition, const std::string& message)
{
    if (!condition)
    {
        std::cerr << "static definition scope: " << message << '\n';
        ++failures;
    }
}

// Counts the iterated Definitions and sums one of their fields, so the test
// can tell "iterated the right set" from "iterated something".
dillen::kernel::AlgorithmDescriptor ParseAlgorithm()
{
    using namespace dillen;
    const std::string text = R"(
algorithm_descriptor = {
    name = dillen.test.static_scope_algorithm
    version = 1
    backend = declarative
    entry_points = { create tick }
    deterministic = yes
    execution_policy = { instruction_budget = 256  failure_policy = fail_instance }

    semantic_program = {
        create = {
            effect_block = {
                scope = { root = invocation name = self }
                effects = {
                    transition_lifecycle = { target = self state = active }
                }
            }
        }
        tick = {
            effect_block = {
                scope = { root = invocation name = self }
                blocks = {
                    effect_block = {
                        scope = {
                            root = static_definition_type
                            definition_type = dillen.test.rule
                            name = rule
                        }
                        effects = {
                            add_mechanism_field = {
                                target = self
                                field = seen
                                value = 1
                            }
                            add_mechanism_field = {
                                target = self
                                field = weight_total
                                value = {
                                    field = {
                                        source = static_definition
                                        context = rule
                                        name = weight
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
        "tests/static_scope.dalgorithm",
        "tests/static_scope.dalgorithm",
        text
    );
    parser::DiagnosticBag diagnostics;
    parser::ParserCursor cursor(source, diagnostics);
    parser::ParseArtifact artifact;
    if (!authoring::ParseAlgorithmDescriptor(cursor, artifact))
    {
        for (const parser::Diagnostic& diagnostic : diagnostics.All())
        {
            std::cerr << parser::FormatDiagnostic(diagnostic) << '\n';
        }
        return {};
    }
    const authoring::AlgorithmDescriptorDocument* document =
        artifact.As<authoring::AlgorithmDescriptorDocument>();
    return document == nullptr ? AlgorithmDescriptor{} : document->value;
}

StaticDefinitionSchema RuleSchema(const char* name)
{
    StaticDefinitionSchema schema;
    schema.canonicalName = name;
    schema.type = StableStaticDefinitionTypeId(name);
    schema.version = 1;
    StaticDefinitionFieldSchema weight;
    weight.name = "weight";
    weight.value.kind = MechanismValueKind::Integer;
    weight.required = true;
    schema.fields.push_back(std::move(weight));
    return schema;
}

StaticDefinition MakeRule(
    const char* typeName,
    const std::string& name,
    std::int64_t weight
)
{
    StaticDefinition definition;
    definition.type = StableStaticDefinitionTypeId(typeName);
    definition.canonicalName = name;
    definition.id = StableStaticDefinitionId(definition.type, name);
    definition.schemaVersion = 1;
    definition.source.sourceName = "probe";
    definition.source.virtualPath = "tests/static_scope.dstatic";
    definition.fields["weight"] = MechanismValue(weight);
    return definition;
}

}

int main()
{
    using namespace dillen;
    using namespace dillen::kernel;

    const AlgorithmDescriptor algorithm = ParseAlgorithm();
    if (algorithm.canonicalName.empty())
    {
        std::cerr << "static definition scope: the Algorithm did not parse"
                     " -- static_definition_type was rejected\n";
        return 1;
    }

    const char* const ruleType = "dillen.test.rule";
    const char* const otherType = "dillen.test.other";

    StaticDefinitionSchemaRegistry staticSchemas;
    if (staticSchemas.Register(RuleSchema(ruleType))
            != StaticDefinitionSchemaRegisterResult::Added
        || staticSchemas.Register(RuleSchema(otherType))
            != StaticDefinitionSchemaRegisterResult::Added)
    {
        return 2;
    }
    staticSchemas.Freeze();

    // Three of the iterated type, two of a type nothing mentions.
    StaticDefinitionRegistry staticDefinitions;
    const std::vector<std::pair<std::string, std::int64_t>> rules = {
        {"dillen.test.rule_alpha", 2},
        {"dillen.test.rule_beta", 3},
        {"dillen.test.rule_gamma", 5}
    };
    for (const auto& rule : rules)
    {
        if (staticDefinitions.Declare(
                MakeRule(ruleType, rule.first, rule.second),
                staticSchemas) != StaticDefinitionDeclareResult::Added)
        {
            return 3;
        }
    }
    for (const char* name : {
             "dillen.test.other_first", "dillen.test.other_second"})
    {
        if (staticDefinitions.Declare(
                MakeRule(otherType, name, 100),
                staticSchemas) != StaticDefinitionDeclareResult::Added)
        {
            return 3;
        }
    }
    StaticDefinitionFreezeReport staticReport;
    if (!staticDefinitions.Freeze(staticReport))
    {
        return 3;
    }

    const MechanismTypeId mechanismType =
        StableMechanismTypeId("dillen.test.static_scope");
    MechanismSchema schema;
    schema.type = mechanismType;
    schema.canonicalName = "dillen.test.static_scope";
    schema.version = 1;
    for (const char* field : {"seen", "weight_total"})
    {
        MechanismFieldSchema entry;
        entry.name = field;
        entry.kind = MechanismValueKind::Integer;
        entry.required = true;
        entry.defaultValue = MechanismValue(std::int64_t{0});
        schema.fields.push_back(std::move(entry));
    }
    MechanismSchemaRegistry mechanismSchemas;
    if (mechanismSchemas.Register(std::move(schema))
        != MechanismSchemaRegisterResult::Added)
    {
        return 4;
    }
    mechanismSchemas.Freeze();

    AlgorithmRegistry algorithms;
    const AlgorithmId algorithmId = algorithm.id;
    if (algorithms.Register(algorithm) != AlgorithmRegisterResult::Added)
    {
        return 4;
    }
    algorithms.Freeze();

    MechanismDefinition definition;
    definition.type = mechanismType;
    definition.canonicalName = "dillen.test.static_scope_definition";
    definition.id = StableMechanismDefinitionId(
        mechanismType, definition.canonicalName);
    definition.schemaVersion = 1;
    definition.algorithm = algorithmId;
    definition.algorithmVersion = 1;
    definition.source.sourceName = "probe";
    MechanismDefinitionRegistry definitions;
    const MechanismDefinitionId definitionId = definition.id;
    if (definitions.Declare(definition, mechanismSchemas, algorithms)
        != MechanismDefinitionDeclareResult::Added)
    {
        return 5;
    }
    definitions.Freeze();

    MechanismSpawnDefinition spawn;
    spawn.canonicalName = "dillen.test.static_scope_spawn";
    spawn.definition = definitionId;
    spawn.count = 1;
    spawn.id = StableMechanismSpawnDefinitionId(
        spawn.definition, spawn.canonicalName);
    spawn.source.sourceName = "probe";
    MechanismSpawnDefinitionRegistry spawns;
    const MechanismSpawnDefinitionId spawnId = spawn.id;
    if (spawns.Declare(spawn, definitions, mechanismSchemas)
        != MechanismSpawnDeclareResult::Added)
    {
        return 5;
    }
    spawns.Freeze();

    ComponentSchemaRegistry components;
    components.Freeze();
    RelationSchemaRegistry relationSchemas;
    relationSchemas.Freeze();
    EntityDefinitionRegistry entities;
    entities.Freeze();
    RelationDefinitionRegistry relations;
    relations.Freeze();
    RuntimeCapabilityContractRegistry capabilities;
    capabilities.Freeze();

    // The Ruleset names NO Static Definition. Everything the build ends up
    // holding of them has to have arrived through the Scope's declaration.
    RulesetDefinition ruleset;
    ruleset.id = StableRulesetId("dillen.test.static_scope_ruleset");
    ruleset.canonicalName = "dillen.test.static_scope_ruleset";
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
        return 6;
    }
    SourceLock sourceLock;
    std::string sourceLockMessage;
    if (!SourceLockBuilder{}.Build({}, sourceLock, sourceLockMessage))
    {
        return 6;
    }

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
        std::cerr << "static definition scope: compilation failed";
        if (!compileReport.issues.empty())
        {
            std::cerr << ": " << compileReport.issues.front().message;
        }
        std::cerr << '\n';
        return 7;
    }

    // --- claim 2: the declared type came in, unnamed by the Ruleset -------
    for (const auto& rule : rules)
    {
        Check(
            catalog.FindStaticDefinition(StableStaticDefinitionId(
                StableStaticDefinitionTypeId(ruleType),
                rule.first)) != nullptr,
            "the iterated type's Definition " + rule.first
                + " did not reach the Catalog"
        );
    }

    // --- claim 3: the type nobody iterates stayed out --------------------
    for (const char* name : {
             "dillen.test.other_first", "dillen.test.other_second"})
    {
        Check(
            catalog.FindStaticDefinition(StableStaticDefinitionId(
                StableStaticDefinitionTypeId(otherType),
                name)) == nullptr,
            std::string("an un-iterated type's Definition ") + name
                + " entered the build -- the type-level Scope behaves like a"
                  " Ruleset-wide select-everything"
        );
    }
    Check(
        catalog.StaticDefinitionCount() == rules.size(),
        "the Catalog holds "
            + std::to_string(catalog.StaticDefinitionCount())
            + " Static Definitions, expected " + std::to_string(rules.size())
    );

    // --- claim 1: it iterated all three, once each -----------------------
    world::AuthoritativeWorld world;
    world::InitialWorldBuildReport initialReport;
    if (!world::InitialWorldBuilder{}.Build(catalog, world, initialReport))
    {
        return 8;
    }
    runtime::KernelRuntime runtime(world, catalog);
    if (!runtime.RunTick(1)
        || runtime.LastCreateAlgorithms().FailedCount() != 0)
    {
        std::cerr << "static definition scope: create tick failed\n";
        return 9;
    }
    // One tick only. The instance is active from tick 1 onward, so its tick
    // stage runs on every tick from then on; a second RunTick would double
    // every accumulator below and say nothing more about the Scope.
    if (runtime.LastTickAlgorithms().FailedCount() != 0)
    {
        std::cerr << "static definition scope: tick failed\n";
        return 9;
    }

    const auto& instances = world.Mechanisms().All();
    if (instances.size() != 1u)
    {
        std::cerr << "static definition scope: expected one instance, got "
                  << instances.size() << '\n';
        return 10;
    }
    const MechanismInstance& instance = instances.begin()->second;
    const auto readField = [&](const char* field) -> std::int64_t
    {
        const std::optional<MechanismFieldSlotId> slot =
            catalog.ResolveDefinitionFieldSlot(definitionId, field);
        if (!slot || slot->value >= instance.values.size())
        {
            return -1;
        }
        const auto* whole =
            std::get_if<std::int64_t>(&instance.values[slot->value].data);
        return whole == nullptr ? -1 : *whole;
    };

    Check(
        readField("seen") == 3,
        "the Scope visited " + std::to_string(readField("seen"))
            + " Definitions, expected 3"
    );
    // 2 + 3 + 5. A sum rather than a count, so visiting the right NUMBER of
    // the wrong Definitions cannot pass -- and it is order-independent on
    // purpose: addition would hide a shuffle, which is what the id-order
    // guarantee below is for.
    Check(
        readField("weight_total") == 10,
        "the Scope summed " + std::to_string(readField("weight_total"))
            + ", expected 10 -- it visited the wrong Definitions"
    );

    // Stable id order, asserted against the Catalog rather than assumed: the
    // Catalog sorts by id at freeze, and the executor filters it in place, so
    // these have to agree for iteration order to be reproducible.
    std::vector<std::uint64_t> catalogOrder;
    for (const CompiledStaticDefinition& compiled
        : catalog.StaticDefinitions())
    {
        catalogOrder.push_back(compiled.id.value);
    }
    std::vector<std::uint64_t> sorted = catalogOrder;
    std::sort(sorted.begin(), sorted.end());
    Check(
        catalogOrder == sorted,
        "the Catalog's Static Definitions are not in id order, so Scope"
        " iteration order is not reproducible"
    );

    if (failures != 0)
    {
        std::cerr << "static definition scope: " << failures
                  << " check(s) failed\n";
        return 11;
    }
    std::cout << "static definition scope: passed (3 of 5 Definitions"
                 " selected by one type-level Scope)\n";
    return 0;
}
