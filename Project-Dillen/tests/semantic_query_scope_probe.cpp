// One Scope, two callers, one answer.
//
// The Semantic IR's Scope / Filter machinery was written inside the Algorithm
// executor and reachable only from an Algorithm invocation. Presentation needs
// the same machinery -- a Query Binding can express "one subject, at most one
// relation hop, one field" and nothing else, while an Algorithm has N hops, N
// filters and nested scopes. The tempting fix is a second Scope evaluator for
// Presentation. That would give the project two answers to "what does this
// Scope mean", identical on the day they are written and diverging quietly
// afterwards, because nothing would ever compare them.
//
// So the context narrowed instead (SemanticQueryContext), and this probe is
// the thing that keeps the two callers honest: it takes ONE Scope -- read back
// out of the FrozenRuntimeCatalog, not rebuilt -- and resolves it twice.
//
//   * through an Algorithm, which writes a marker onto every entity the Scope
//     selected;
//   * through EvaluateSemanticScope with no Algorithm at all.
//
// Then it asserts the two sets are equal AND that they are the set the probe
// computes independently by walking the world. The third check matters: two
// evaluators that are both wrong the same way would satisfy the first.
//
// It also pins the two things the narrow context must NOT do quietly:
// a Scope rooted on the invoking Mechanism must report Unavailable rather than
// resolving to nothing, and a starved budget must report BudgetExceeded rather
// than a short answer.
#include <algorithm>
#include <memory>
#include <cstdint>
#include <iostream>
#include <string>
#include <variant>
#include <vector>

#include "algorithm_execution_budget.hpp"
#include "algorithm_semantic_ir.hpp"
#include "component_schema.hpp"
#include "entity_definition_registry.hpp"
#include "initial_world_builder.hpp"
#include "kernel_runtime.hpp"
#include "mechanism_definition_registry.hpp"
#include "mechanism_schema_registry.hpp"
#include "mechanism_spawn_definition_registry.hpp"
#include "package_lock.hpp"
#include "package_manifest.hpp"
#include "relation_definition_registry.hpp"
#include "relation_schema.hpp"
#include "ruleset.hpp"
#include "runtime_capability_contract.hpp"
#include "runtime_compiler.hpp"
#include "semantic_algorithm_executor.hpp"
#include "source_lock.hpp"
#include "static_definition_registry.hpp"

namespace {

using namespace dillen;
using namespace dillen::kernel;

// Entities with rank strictly greater than this are what the Scope selects.
constexpr std::int64_t kRankThreshold = 2;
constexpr std::int64_t kEntityCount = 4;

int failures = 0;

void Check(bool condition, const std::string& what)
{
    if (!condition)
    {
        std::cerr << "semantic query scope: " << what << '\n';
        ++failures;
    }
}

MechanismFieldSchema FieldSchema(
    std::string name,
    MechanismValueKind kind,
    MechanismValue initial
)
{
    MechanismFieldSchema field;
    field.name = std::move(name);
    field.kind = kind;
    field.defaultValue = std::move(initial);
    return field;
}

AlgorithmSemanticExpression Constant(MechanismValue value)
{
    AlgorithmSemanticExpression expression;
    AlgorithmSemanticExpressionNode node;
    node.kind = AlgorithmSemanticExpressionKind::Constant;
    node.constant = std::move(value);
    expression.nodes.push_back(std::move(node));
    expression.root = 0;
    return expression;
}

// A component field of whatever the enclosing Scope bound. The empty context
// name is what "current" means here, exactly as in the Algorithm probes.
AlgorithmSemanticExpression CurrentComponentField(
    ComponentTypeId component,
    std::string field
)
{
    AlgorithmSemanticExpression expression;
    AlgorithmSemanticExpressionNode subject;
    subject.kind = AlgorithmSemanticExpressionKind::ScopeValue;
    expression.nodes.push_back(std::move(subject));
    AlgorithmSemanticExpressionNode read;
    read.kind = AlgorithmSemanticExpressionKind::Field;
    read.target = 0;
    read.fieldKind = AlgorithmSemanticFieldKind::Component;
    read.component = component;
    read.fieldName = std::move(field);
    expression.nodes.push_back(std::move(read));
    expression.root = 1;
    return expression;
}

EntityDefinition MakeEntity(
    EntityTypeId type,
    ComponentTypeId profile,
    const std::string& name,
    std::int64_t rank
)
{
    EntityDefinition entity;
    entity.type = type;
    entity.canonicalName = name;
    entity.id = StableEntityDefinitionId(type, entity.canonicalName);
    entity.source.sourceName = "semantic_query_scope_probe";
    entity.components.push_back({profile, 1, {
        {"rank", MechanismValue(rank)},
        {"marked", MechanismValue(std::int64_t{0})}
    }});
    return entity;
}

std::vector<std::uint64_t> Sorted(std::vector<std::uint64_t> values)
{
    std::sort(values.begin(), values.end());
    return values;
}

std::string Join(const std::vector<std::uint64_t>& values)
{
    std::string text = "{";
    for (std::size_t at = 0; at < values.size(); ++at)
    {
        if (at != 0) text += ", ";
        text += std::to_string(values[at]);
    }
    return text + "}";
}

}

int main()
{
    const EntityTypeId nodeType =
        StableEntityTypeId("dillen.test.query_scope_node");
    const ComponentTypeId profileType =
        StableComponentTypeId("dillen.test.query_scope_profile");
    const MechanismTypeId mechanismType =
        StableMechanismTypeId("dillen.test.query_scope_controller");

    ComponentSchema profile;
    profile.type = profileType;
    profile.canonicalName = "dillen.test.query_scope_profile";
    profile.version = 1;
    profile.fields.push_back(FieldSchema(
        "rank", MechanismValueKind::Integer, MechanismValue(std::int64_t{0})));
    profile.fields.push_back(FieldSchema(
        "marked",
        MechanismValueKind::Integer,
        MechanismValue(std::int64_t{0})));
    ComponentSchemaRegistry componentSchemas;
    if (componentSchemas.Register(std::move(profile))
        != ComponentSchemaRegisterResult::Added)
    {
        return 1;
    }
    componentSchemas.Freeze();

    EntityDefinitionRegistry entities;
    std::vector<EntityId> entityIds;
    std::vector<std::uint64_t> expected;
    for (std::int64_t rank = 1; rank <= kEntityCount; ++rank)
    {
        EntityDefinition entity = MakeEntity(
            nodeType,
            profileType,
            "dillen.test.query_scope_node_" + std::to_string(rank),
            rank
        );
        const EntityId id = StableEntityId(entity.id);
        entityIds.push_back(id);
        if (rank > kRankThreshold) expected.push_back(id.value);
        if (entities.Declare(entity, componentSchemas)
            != EntityDefinitionDeclareResult::Added)
        {
            return 2;
        }
    }
    entities.Freeze();
    expected = Sorted(std::move(expected));

    // --- the Algorithm, whose nested block holds the Scope under test ------
    AlgorithmSemanticEffectBlock top;
    top.scope.root = AlgorithmSemanticScopeRootKind::Invocation;
    top.scope.name = "self";

    AlgorithmSemanticEffectBlock selection;
    selection.scope.root = AlgorithmSemanticScopeRootKind::EntityType;
    selection.scope.queryType = nodeType.value;
    selection.scope.name = "candidate";
    selection.scope.filters.push_back({
        CurrentComponentField(profileType, "rank"),
        Constant(MechanismValue(kRankThreshold)),
        AlgorithmCompareOperator::Greater,
        {}
    });
    AlgorithmSemanticEffect mark;
    mark.kind = AlgorithmSemanticEffectKind::SetComponentField;
    mark.component = profileType;
    mark.fieldName = "marked";
    mark.operand = Constant(MechanismValue(std::int64_t{1}));
    selection.effects.push_back(std::move(mark));
    top.blocks.push_back(std::move(selection));

    AlgorithmSemanticStatement statement;
    statement.effectBlock = std::move(top);

    // Instances spawn Created, and Tick only visits Active ones. Without this
    // stage the tick stage never runs at all -- and "the Algorithm marked
    // nothing" reads exactly like a broken Scope. That is how the first run
    // of this probe failed, so the invocation count is asserted below too.
    AlgorithmSemanticEffectBlock activate;
    activate.scope.root = AlgorithmSemanticScopeRootKind::Invocation;
    activate.scope.name = "self";
    AlgorithmSemanticEffect transition;
    transition.kind = AlgorithmSemanticEffectKind::TransitionLifecycle;
    transition.lifecycle = MechanismLifecycleState::Active;
    activate.effects.push_back(std::move(transition));
    AlgorithmSemanticStatement activation;
    activation.effectBlock = std::move(activate);

    AlgorithmSemanticProgram semanticProgram;
    semanticProgram.backend = AlgorithmSemanticBackend::Declarative;
    semanticProgram.entryPoints =
        AlgorithmEntryPoint::Create | AlgorithmEntryPoint::Tick;
    semanticProgram.stages[AlgorithmEntryPoint::Create].push_back(
        std::move(activation));
    semanticProgram.stages[AlgorithmEntryPoint::Tick].push_back(
        std::move(statement));

    AlgorithmDescriptor algorithm;
    algorithm.canonicalName = "dillen.test.query_scope_algorithm";
    algorithm.id = StableAlgorithmId(algorithm.canonicalName);
    algorithm.version = 1;
    algorithm.backend = AlgorithmBackend::Declarative;
    algorithm.entryPoints =
        AlgorithmEntryPoint::Create | AlgorithmEntryPoint::Tick;
    algorithm.executionPolicy.instructionBudget = 128;
    algorithm.semanticProgram =
        std::make_shared<AlgorithmSemanticProgram>(std::move(semanticProgram));
    const AlgorithmId algorithmId = algorithm.id;
    AlgorithmRegistry algorithms;
    if (algorithms.Register(std::move(algorithm))
        != AlgorithmRegisterResult::Added)
    {
        std::cerr << "semantic query scope: the Algorithm did not register\n";
        return 3;
    }
    algorithms.Freeze();

    MechanismSchema mechanism;
    mechanism.type = mechanismType;
    mechanism.canonicalName = "dillen.test.query_scope_controller";
    mechanism.version = 1;
    mechanism.fields.push_back(FieldSchema(
        "ticks", MechanismValueKind::Integer, MechanismValue(std::int64_t{0})));
    MechanismSchemaRegistry mechanismSchemas;
    if (mechanismSchemas.Register(std::move(mechanism))
        != MechanismSchemaRegisterResult::Added)
    {
        return 4;
    }
    mechanismSchemas.Freeze();

    MechanismDefinition definition;
    definition.type = mechanismType;
    definition.canonicalName = "dillen.test.query_scope_controller.main";
    definition.id = StableMechanismDefinitionId(
        mechanismType, definition.canonicalName);
    definition.schemaVersion = 1;
    definition.algorithm = algorithmId;
    definition.algorithmVersion = 1;
    definition.source.sourceName = "semantic_query_scope_probe";
    const MechanismDefinitionId definitionId = definition.id;
    MechanismDefinitionRegistry definitions;
    if (definitions.Declare(definition, mechanismSchemas, algorithms)
        != MechanismDefinitionDeclareResult::Added)
    {
        return 5;
    }
    definitions.Freeze();

    MechanismSpawnDefinition spawn;
    spawn.canonicalName = "dillen.test.query_scope_controller.initial";
    spawn.definition = definitionId;
    spawn.id = StableMechanismSpawnDefinitionId(
        definitionId, spawn.canonicalName);
    spawn.source.sourceName = "semantic_query_scope_probe";
    const MechanismSpawnDefinitionId spawnId = spawn.id;
    MechanismSpawnDefinitionRegistry spawns;
    if (spawns.Declare(spawn, definitions, mechanismSchemas)
        != MechanismSpawnDeclareResult::Added)
    {
        return 6;
    }
    spawns.Freeze();

    RelationSchemaRegistry relationSchemas;
    relationSchemas.Freeze();
    RelationDefinitionRegistry relations;
    relations.Freeze();
    StaticDefinitionSchemaRegistry staticSchemas;
    staticSchemas.Freeze();
    StaticDefinitionRegistry staticDefinitions;
    StaticDefinitionFreezeReport staticReport;
    if (!staticDefinitions.Freeze(staticReport)) return 7;
    RuntimeCapabilityContractRegistry capabilities;
    capabilities.Freeze();

    RulesetDefinition ruleset;
    ruleset.id = StableRulesetId("dillen.test.query_scope_ruleset");
    ruleset.canonicalName = "dillen.test.query_scope_ruleset";
    ruleset.version = 1;
    ruleset.requiredComponents.push_back({profileType, 1});
    ruleset.requiredSchemas.push_back({mechanismType, 1});
    ruleset.requiredAlgorithms.push_back({algorithmId, 1});
    ruleset.requiredDefinitions.push_back(definitionId);
    ruleset.requiredMechanismSpawns.push_back(spawnId);
    for (const EntityDefinition& entity : entities.All())
    {
        ruleset.requiredEntityDefinitions.push_back(entity.id);
    }

    PackageManifestRegistry manifests;
    manifests.Freeze();
    PackageLock packageLock;
    PackageLockReport packageReport;
    if (!PackageLockBuilder{}.Resolve(
            manifests, ruleset, packageLock, packageReport))
    {
        return 8;
    }
    SourceLock sourceLock;
    std::string sourceLockMessage;
    if (!SourceLockBuilder{}.Build({}, sourceLock, sourceLockMessage))
    {
        return 9;
    }

    FrozenRuntimeCatalog catalog;
    RuntimeCompileReport compileReport;
    if (!RuntimeCompiler{}.Compile(
            ruleset,
            packageLock,
            sourceLock,
            mechanismSchemas,
            componentSchemas,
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
        std::cerr << "semantic query scope: compilation failed";
        if (!compileReport.issues.empty())
        {
            std::cerr << ": " << compileReport.issues.front().message;
        }
        std::cerr << '\n';
        return 10;
    }

    world::AuthoritativeWorld world;
    world::InitialWorldBuildReport initialReport;
    if (!world::InitialWorldBuilder{}.Build(catalog, world, initialReport))
    {
        return 11;
    }
    runtime::KernelRuntime kernelRuntime(world, catalog);
    if (!kernelRuntime.RunTick(1)
        || kernelRuntime.LastCreateAlgorithms().FailedCount() != 0
        || kernelRuntime.LastTickAlgorithms().FailedCount() != 0)
    {
        std::cerr << "semantic query scope: the Algorithm tick failed\n";
        return 12;
    }
    // An empty stage report is not success. The first version of this probe
    // asserted only FailedCount == 0, which a stage that never ran satisfies
    // perfectly -- and it did not run, because the instance was still
    // Created. The Scope looked broken and was not.
    if (kernelRuntime.LastTickAlgorithms().invocations.size() != 1)
    {
        std::cerr << "semantic query scope: the tick stage ran "
                  << kernelRuntime.LastTickAlgorithms().invocations.size()
                  << " times, expected exactly 1\n";
        return 12;
    }

    // --- what the Algorithm selected ---------------------------------------
    const auto markedSlot =
        catalog.ResolveComponentFieldSlot(profileType, 1, "marked");
    if (!markedSlot) return 13;
    std::vector<std::uint64_t> byAlgorithm;
    for (const EntityId id : entityIds)
    {
        const MechanismValue* value = kernelRuntime.Query().Components()
            .FindField(id, profileType, *markedSlot);
        if (value != nullptr && *value == MechanismValue(std::int64_t{1}))
        {
            byAlgorithm.push_back(id.value);
        }
    }
    byAlgorithm = Sorted(std::move(byAlgorithm));
    Check(byAlgorithm == expected,
        "the Algorithm marked " + Join(byAlgorithm) + ", the world says "
            + Join(expected) + " have rank > "
            + std::to_string(kRankThreshold));

    // --- the same Scope, no Algorithm --------------------------------------
    //
    // Read back out of the frozen catalog rather than rebuilt here. A Scope
    // rebuilt by the probe would be a Scope the probe believes is the same,
    // which is the belief this whole probe exists to avoid relying on.
    const CompiledAlgorithmProgram* program =
        catalog.FindAlgorithmProgram(definitionId);
    if (program == nullptr
        || !program->semanticProgram
        || !program->semanticProgram->resolved)
    {
        std::cerr << "semantic query scope: no resolved Semantic IR froze\n";
        return 14;
    }
    const auto stage =
        program->semanticProgram->stages.find(AlgorithmEntryPoint::Tick);
    if (stage == program->semanticProgram->stages.end()
        || stage->second.size() != 1
        || stage->second.front().effectBlock.blocks.size() != 1)
    {
        std::cerr << "semantic query scope: the frozen shape is not the one "
                     "this probe built\n";
        return 15;
    }
    const AlgorithmSemanticScope& frozenScope =
        stage->second.front().effectBlock.blocks.front().scope;
    const std::uint32_t slots = program->semanticProgram->contextSlotCount;

    AlgorithmExecutionPolicy policy;
    policy.instructionBudget = 128;
    runtime::AlgorithmExecutionBudget budget(policy);
    const runtime::SemanticQueryContext queryContext{
        kernelRuntime.Query(),
        kernelRuntime.Snapshot(),
        catalog,
        budget
        // instance, rng, scheduledEvent, subject all null: this is a Query.
    };
    const runtime::SemanticScopeResult standalone =
        runtime::EvaluateSemanticScope(frozenScope, slots, queryContext);
    Check(standalone.status == runtime::SemanticScopeStatus::Ok,
        "the standalone Scope did not resolve: " + standalone.message);
    std::vector<std::uint64_t> byQuery;
    for (const runtime::SemanticScopeSubject& value : standalone.values)
    {
        Check(value.kind
                == AlgorithmSemanticScopeSubjectKind::Entity,
            "the standalone Scope returned a subject that is not an entity");
        byQuery.push_back(value.id);
    }
    byQuery = Sorted(std::move(byQuery));
    Check(byQuery == expected,
        "the standalone Scope selected " + Join(byQuery) + ", the world says "
            + Join(expected));
    // The parity claim itself. Stated separately from the two comparisons
    // above so a failure says which of the three broke.
    Check(byQuery == byAlgorithm,
        "the two callers disagree: Algorithm " + Join(byAlgorithm)
            + " vs Query " + Join(byQuery));

    // --- what a Query may not quietly do -----------------------------------
    {
        // The enclosing block's own Scope roots on the invoking Mechanism.
        // A Query has none, and must say so.
        const AlgorithmSemanticScope& invocation =
            stage->second.front().effectBlock.scope;
        runtime::AlgorithmExecutionBudget fresh(policy);
        const runtime::SemanticQueryContext noInstance{
            kernelRuntime.Query(),
            kernelRuntime.Snapshot(),
            catalog,
            fresh
        };
        const runtime::SemanticScopeResult result =
            runtime::EvaluateSemanticScope(invocation, slots, noInstance);
        Check(result.status == runtime::SemanticScopeStatus::Unavailable,
            "a Scope rooted on the invoking Mechanism did not report "
            "Unavailable -- resolving it to nothing would make 'this Query "
            "cannot use self' indistinguishable from 'self selected nothing'");
        Check(result.values.empty(),
            "an unavailable Scope still returned subjects");
    }
    {
        // A budget too small to walk the entities. The Scope must report the
        // budget rather than return the prefix it managed to visit.
        AlgorithmExecutionPolicy starved;
        starved.instructionBudget = 1;
        runtime::AlgorithmExecutionBudget tiny(starved);
        const runtime::SemanticQueryContext limited{
            kernelRuntime.Query(),
            kernelRuntime.Snapshot(),
            catalog,
            tiny
        };
        const runtime::SemanticScopeResult result =
            runtime::EvaluateSemanticScope(frozenScope, slots, limited);
        Check(result.status == runtime::SemanticScopeStatus::BudgetExceeded,
            "a starved Scope reported something other than BudgetExceeded");
    }

    if (failures != 0)
    {
        std::cerr << "semantic query scope: " << failures << " failure(s)\n";
        return 16;
    }
    std::cout << "semantic query scope: passed (one Scope, two callers, "
              << expected.size() << " subjects both times)\n";
    return 0;
}
