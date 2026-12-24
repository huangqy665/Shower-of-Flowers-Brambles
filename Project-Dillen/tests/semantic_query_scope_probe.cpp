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
#include <limits>
#include <string>
#include <utility>
#include <variant>
#include <vector>
#include <string_view>

#include "algorithm_execution_budget.hpp"
#include "algorithm_semantic_ir.hpp"
#include "authoring_parser.hpp"
#include "component_schema.hpp"
#include "entity_definition_registry.hpp"
#include "fixed_point.hpp"
#include "initial_world_builder.hpp"
#include "kernel_runtime.hpp"
#include "mechanism_definition_registry.hpp"
#include "mechanism_schema_registry.hpp"
#include "mechanism_spawn_definition_registry.hpp"
#include "native_semantic_binding.hpp"
#include "package_lock.hpp"
#include "package_manifest.hpp"
#include "query_binding.hpp"
#include "query_evaluator.hpp"
#include "relation_definition_registry.hpp"
#include "relation_schema.hpp"
#include "ruleset.hpp"
#include "runtime_capability_contract.hpp"
#include "runtime_compiler.hpp"
#include "semantic_algorithm_executor.hpp"
#include "source_lock.hpp"
#include "source_provenance.hpp"
#include "syntax_parser.hpp"
#include "static_definition_registry.hpp"
#include "world_transaction_executor.hpp"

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

// A failing parser must report its actual diagnostic, not just a generic label.
// This helper changes no test assertions or diagnostic data.
void PrintParserDiagnostics(
    const parser::DiagnosticBag& diagnostics,
    std::string_view virtualPath)
{
    if (diagnostics.All().empty())
    {
        std::cerr << "[native query parser] no diagnostic emitted\n";
        return;
    }

    for (const auto& diagnostic : diagnostics.All())
    {
        std::cerr << "[native query parser] "
                  << parser::FormatDiagnostic(diagnostic, virtualPath)
                  << '\n';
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

runtime::BytecodeTransactionOutcome LowerEffects(
    const AlgorithmSemanticContextEffects& effects,
    const runtime::SemanticQueryContext& context,
    const world::AuthoritativeWorld& world
)
{
    return runtime::LowerSemanticContextEffects(effects,
        runtime::SemanticEffectContext{world, context.catalog, context.budget,
            world.Tick(), context.subject, context.roles});
}

void CheckContextEffectSequence(
    const authoring::BoundNativeInteraction& interaction,
    const FrozenRuntimeCatalog& catalog,
    runtime::KernelRuntime& kernelRuntime,
    const world::AuthoritativeWorld& world,
    EntityTypeId nodeType,
    const std::vector<EntityId>& entityIds
)
{
    const auto profile = StableComponentTypeId("dillen.test.query_scope_profile");
    const auto marked = catalog.ResolveComponentFieldSlot(profile, 1, "marked");
    if (!marked) return;
    parser::DiagnosticBag diagnostics;
    AlgorithmSemanticContextEffects compiled;
    if (!authoring::ResolveNativeInteractionEffectSequence(interaction, "go",
            catalog, compiled, diagnostics))
    {
        for (const auto& issue : diagnostics.All()) std::cerr << issue.message << '\n';
        Check(false, "native body and chosen option did not compile as one sequence");
        return;
    }
    AlgorithmExecutionPolicy policy;
    policy.instructionBudget = 512;
    runtime::AlgorithmExecutionBudget budget(policy);
    runtime::SemanticQueryContext context{
        kernelRuntime.Query(), kernelRuntime.Snapshot(), catalog, budget
    };
    context.subject = runtime::SemanticScopeSubject{
        AlgorithmSemanticScopeSubjectKind::Entity,
        nodeType.value, entityIds.front().value, {}
    };
    context.roles = {std::vector<MechanismReference>{
        {MechanismReferenceKind::Entity, nodeType.value, entityIds.back().value}}};
    const auto rootBefore = *context.query.Components().FindField(entityIds.front(), profile, *marked);
    const auto sourceBefore = *context.query.Components().FindField(entityIds.back(), profile, *marked);
    const auto lowered = LowerEffects(compiled, context, world);
    Check(lowered && lowered.commands.size() == 5,
        "body/option/nested condition did not share staged fields: " + lowered.message);
    if (!lowered || lowered.commands.size() != 5) return;
    const std::vector<std::int64_t> expectedValues{2, 3, 4, 5, 6};
    for (std::size_t index = 0; index < lowered.commands.size(); ++index)
    {
        const auto* command = std::get_if<ComponentSetFieldCommand>(&lowered.commands[index].payload);
        Check(command && command->value == MechanismValue(expectedValues[index])
                && command->owner == (index == 1 || index == 4 ? entityIds.back() : entityIds.front()),
            "contextual Effect lost authored order or explicit ROOT/FROM target");
    }
    Check(*context.query.Components().FindField(entityIds.front(), profile, *marked) == rootBefore
            && *context.query.Components().FindField(entityIds.back(), profile, *marked) == sourceBefore,
        "lowering contextual Effects changed the authority snapshot");
    const auto missingRole = context.roles;
    context.roles.clear();
    const auto failed = LowerEffects(compiled, context, world);
    Check(!failed && failed.commands.empty() && failed.sourceSpan.begin.source == 602,
        "a late missing role leaked preceding commands or lost the failure source");
    context.roles = missingRole;
    context.roles.front()->clear();
    const auto emptyRole = LowerEffects(compiled, context, world);
    Check(emptyRole && emptyRole.commands.size() == 3,
        "an explicitly empty optional role was treated as missing");
    context.roles = missingRole;
    context.roles.front()->push_back(context.roles.front()->front());
    const auto badCardinality = LowerEffects(compiled, context, world);
    Check(!badCardinality && badCardinality.commands.empty(),
        "invalid role cardinality leaked a partially lowered transaction");
    context.roles = missingRole;
    for (std::uint32_t limit = 1; limit <= 60; ++limit)
    {
        AlgorithmExecutionPolicy limitedPolicy;
        limitedPolicy.instructionBudget = limit;
        runtime::AlgorithmExecutionBudget tiny(limitedPolicy);
        runtime::SemanticQueryContext limitedContext{
            context.query, context.snapshot, catalog, tiny
        };
        limitedContext.subject = context.subject;
        limitedContext.roles = context.roles;
        const auto result = LowerEffects(compiled, limitedContext, world);
        Check(result ? result.commands.size() == 5 : result.commands.empty(),
            "budget interruption emitted a prefix of the contextual transaction");
    }
    auto readBack = interaction;
    readBack.fields[4].effect->effects.front().operand = CurrentComponentField(profile, "marked");
    AlgorithmSemanticContextEffects reads;
    Check(authoring::ResolveNativeInteractionEffectSequence(readBack, "go", catalog, reads, diagnostics),
        "contextual field-valued operand did not resolve");
    runtime::AlgorithmExecutionBudget readBudget(policy);
    runtime::SemanticQueryContext readContext{
        context.query, context.snapshot, catalog, readBudget
    };
    readContext.subject = context.subject;
    readContext.roles = context.roles;
    const auto readResult = LowerEffects(reads, readContext, world);
    Check(readResult && readResult.commands.size() == 5
            && std::get<ComponentSetFieldCommand>(readResult.commands[3].payload).value
                == MechanismValue(std::int64_t{4}),
        "Effect operand read the old snapshot instead of the staged field");
    auto optionOnly = *interaction.fields[4].effect;
    AlgorithmSemanticBuildReport report;
    Check(ResolveContextSemanticEffects(optionOnly, *interaction.subject, catalog, reads, report),
        "standalone option failed to resolve");
    const auto fresh = LowerEffects(reads, readContext, world);
    Check(fresh && fresh.commands.empty(),
        "staged fields escaped into a separate lowering invocation");
    for (const auto choice : {std::optional<std::string_view>{},
            std::optional<std::string_view>{"code"}, std::optional<std::string_view>{"missing"}})
        Check(!authoring::ResolveNativeInteractionEffectSequence(interaction, choice,
                catalog, reads, diagnostics) && !reads.resolved,
            "native Effect sequence silently chose an option or retained stale output");
    auto withoutChoice = interaction;
    withoutChoice.fields.pop_back();
    Check(authoring::ResolveNativeInteractionEffectSequence(withoutChoice, std::nullopt,
            catalog, reads, diagnostics), "an interaction without choices required a choice");
    auto reordered = interaction;
    std::swap(reordered.fields[3], reordered.fields[4]);
    Check(authoring::ResolveNativeInteractionEffectSequence(reordered, "go", catalog, reads, diagnostics),
        "choice identity depended on its source ordinal");
    const auto reorderedResult = LowerEffects(reads, readContext, world);
    Check(reorderedResult && reorderedResult.commands.size() == 5
            && std::get<ComponentSetFieldCommand>(reorderedResult.commands.front().payload).value
                == MechanismValue(std::int64_t{2}),
        "moving the chosen option before the body changed execution order");
    auto duplicate = interaction;
    duplicate.fields.push_back(duplicate.fields.back());
    Check(!authoring::ResolveNativeInteractionEffectSequence(duplicate, "go", catalog, reads, diagnostics)
            && !reads.resolved, "duplicate choice identity retained executable output");
    auto unsupported = *interaction.fields[3].effect;
    unsupported.effects.front().kind = AlgorithmSemanticEffectKind::CompatibilityInstruction;
    Check(!ResolveContextSemanticEffects(unsupported, *interaction.subject, catalog, reads, report)
            && !reads.resolved,
        "contextual writes admitted invocation-only legacy bytecode");
    const auto unresolved = LowerEffects(reads, readContext, world);
    Check(!unresolved && unresolved.commands.empty(), "unresolved contextual Effects were executable");
    readContext.subject.reset();
    const auto noSubject = LowerEffects(compiled, readContext, world);
    Check(!noSubject && noSubject.commands.empty(), "contextual Effects inferred an implicit subject");
    readContext.subject = context.subject;
    readContext.subject->type = StableEntityTypeId("sample.wrong").value;
    const auto wrongSubject = LowerEffects(compiled, readContext, world);
    Check(!wrongSubject && wrongSubject.commands.empty(), "contextual Effects accepted a wrong subject type");
    WorldTransaction transaction;
    transaction.commands = lowered.commands;
    auto rejected = transaction;
    rejected.commands.push_back(WorldCommand::SetComponentField(entityIds.front(), profile,
        *marked, MechanismValue(std::string("invalid"))));
    Check(!kernelRuntime.ApplyImmediate(rejected, 1),
        "invalid final command did not reject the whole transaction");
    Check(*kernelRuntime.Query().Components().FindField(entityIds.front(), profile, *marked) == rootBefore
            && *kernelRuntime.Query().Components().FindField(entityIds.back(), profile, *marked) == sourceBefore,
        "commit rejection published a partial staged transaction");
    Check(static_cast<bool>(kernelRuntime.ApplyImmediate(transaction, 1)),
        "valid contextual transaction failed authority commit");
    Check(*kernelRuntime.Query().Components().FindField(entityIds.front(), profile, *marked)
                == MechanismValue(std::int64_t{5})
            && *kernelRuntime.Query().Components().FindField(entityIds.back(), profile, *marked)
                == MechanismValue(std::int64_t{6}),
        "authority did not commit the staged ROOT/FROM values together");
}

void CheckContextMechanismWrites(
    const FrozenRuntimeCatalog& catalog,
    runtime::KernelRuntime& kernelRuntime,
    const world::AuthoritativeWorld& world
)
{
    const auto mechanism = StableMechanismTypeId("dillen.test.query_scope_controller");
    const auto& instances = kernelRuntime.Snapshot().FindByType(mechanism);
    Check(instances.size() == 1, "contextual Mechanism fixture has no unique instance");
    if (instances.size() != 1) return;
    const auto instance = instances.front();
    AlgorithmSemanticQuerySubject subject;
    subject.kind = AlgorithmSemanticScopeSubjectKind::MechanismInstance;
    subject.referenceKind = MechanismReferenceKind::MechanismInstance;
    subject.referenceType = mechanism.value;
    AlgorithmSemanticEffectBlock body;
    body.scope.root = AlgorithmSemanticScopeRootKind::Subject;
    AlgorithmSemanticEffect set;
    set.kind = AlgorithmSemanticEffectKind::SetMechanismField;
    set.fieldName = "ticks";
    set.operand = Constant(MechanismValue(std::int64_t{10}));
    body.effects.push_back(set);
    auto add = set;
    add.kind = AlgorithmSemanticEffectKind::AddMechanismField;
    add.operand = Constant(MechanismValue(std::int64_t{2}));
    body.effects.push_back(add);
    auto read = CurrentComponentField({}, "ticks");
    read.nodes.back().fieldKind = AlgorithmSemanticFieldKind::Mechanism;
    set.operand = read;
    body.effects.push_back(set);
    AlgorithmSemanticEffectBlock nested;
    nested.scope.root = AlgorithmSemanticScopeRootKind::Current;
    nested.trigger.emplace();
    nested.trigger->left = read;
    nested.trigger->right = Constant(MechanismValue(std::int64_t{12}));
    nested.effects.push_back(add);
    body.blocks.push_back(nested);
    AlgorithmSemanticBuildReport report;
    AlgorithmSemanticContextEffects compiled;
    Check(ResolveContextSemanticEffects(body, subject, catalog, compiled, report),
        "contextual Mechanism Set/Add sequence failed type resolution");
    AlgorithmExecutionPolicy policy;
    policy.instructionBudget = 256;
    runtime::AlgorithmExecutionBudget budget(policy);
    runtime::SemanticQueryContext context{
        kernelRuntime.Query(), kernelRuntime.Snapshot(), catalog, budget
    };
    context.subject = runtime::SemanticScopeSubject{
        subject.kind, mechanism.value, instance.value, {}
    };
    const auto result = LowerEffects(compiled, context, world);
    Check(result && result.commands.size() == 4,
        "Mechanism Set/Add/condition did not observe preceding staged writes: " + result.message);
    if (!result || result.commands.size() != 4) return;
    const auto& readCommand = std::get<MechanismCommand>(result.commands[2].payload);
    Check(std::get<MechanismSetFieldOperation>(readCommand.operation).value
            == MechanismValue(std::int64_t{12}),
        "Mechanism operand did not observe staged addition");
    const auto field = readCommand.operation.index() == 0
        ? std::get<MechanismSetFieldOperation>(readCommand.operation).field : MechanismFieldSlotId{};
    const auto before = *context.snapshot.FindField(instance, field);
    auto overflowing = body;
    overflowing.effects.front().operand = Constant(MechanismValue(std::numeric_limits<std::int64_t>::max()));
    Check(ResolveContextSemanticEffects(overflowing, subject, catalog, compiled, report),
        "overflow test failed to resolve");
    const auto failed = LowerEffects(compiled, context, world);
    Check(!failed && failed.commands.empty()
            && *context.snapshot.FindField(instance, field) == before,
        "overflowing staged addition leaked preceding commands or mutated authority");
    WorldTransaction transaction;
    transaction.commands = result.commands;
    Check(static_cast<bool>(kernelRuntime.ApplyImmediate(transaction, 1))
            && *kernelRuntime.Snapshot().FindField(instance, field) == MechanismValue(std::int64_t{14}),
        "staged Mechanism writes did not match the atomic committed result");
}

void CheckDenseRelationScopes()
{
    constexpr std::int64_t entityCount = 32;
    constexpr std::size_t hopCount = 4;
    constexpr std::uint32_t workLimit = 5000;
    constexpr std::uint64_t minimumEdgeWork = entityCount + (hopCount - 1) * entityCount * entityCount;
    const auto nodeType = StableEntityTypeId("dillen.test.dense_scope_node");
    const auto profileType = StableComponentTypeId("dillen.test.dense_scope_profile");
    const auto relationType = StableRelationTypeId("dillen.test.dense_scope_link");

    ComponentSchema profile;
    profile.type = profileType;
    profile.canonicalName = "dillen.test.dense_scope_profile";
    profile.version = 1;
    profile.fields.push_back(FieldSchema("rank", MechanismValueKind::Integer, MechanismValue(std::int64_t{0})));
    profile.fields.push_back(FieldSchema("marked", MechanismValueKind::Integer, MechanismValue(std::int64_t{0})));
    ComponentSchemaRegistry componentSchemas;
    if (componentSchemas.Register(std::move(profile)) != ComponentSchemaRegisterResult::Added)
    {
        Check(false, "dense Scope component schema did not register");
        return;
    }
    componentSchemas.Freeze();
    EntityDefinitionRegistry entities;
    std::vector<EntityId> entityIds;
    std::vector<std::uint64_t> expected;
    std::vector<std::uint64_t> expectedFiltered;
    for (std::int64_t rank = 1; rank <= entityCount; ++rank)
    {
        const auto entity = MakeEntity(nodeType, profileType,
            "dillen.test.dense_scope_node_" + std::to_string(rank), rank);
        if (entities.Declare(entity, componentSchemas) != EntityDefinitionDeclareResult::Added)
        {
            Check(false, "dense Scope entity did not declare");
            return;
        }
        const auto id = StableEntityId(entity.id);
        entityIds.push_back(id);
        expected.push_back(id.value);
        if (rank > entityCount / 2) expectedFiltered.push_back(id.value);
    }
    entities.Freeze();
    expected = Sorted(std::move(expected));
    expectedFiltered = Sorted(std::move(expectedFiltered));
    Check(expected.size() == 32 && std::adjacent_find(expected.begin(), expected.end()) == expected.end(),
        "dense Scope fixture must contain 32 unique stable Entity IDs");

    RelationSchema link;
    link.type = relationType;
    link.canonicalName = "dillen.test.dense_scope_link";
    link.version = 1;
    link.sourceType = nodeType;
    link.targetType = nodeType;
    link.allowSelf = true;
    RelationSchemaRegistry relationSchemas;
    if (relationSchemas.Register(link) != RelationSchemaRegisterResult::Added)
    {
        Check(false, "dense Scope relation schema did not register");
        return;
    }
    relationSchemas.Freeze();
    RelationDefinitionRegistry relations;
    relations.Freeze();
    MechanismSchemaRegistry mechanismSchemas;
    mechanismSchemas.Freeze();
    AlgorithmRegistry algorithms;
    algorithms.Freeze();
    MechanismDefinitionRegistry definitions;
    definitions.Freeze();
    MechanismSpawnDefinitionRegistry spawns;
    spawns.Freeze();
    RuntimeCapabilityContractRegistry capabilities;
    capabilities.Freeze();
    RulesetDefinition ruleset;
    ruleset.canonicalName = "dillen.test.dense_scope_ruleset";
    ruleset.id = StableRulesetId(ruleset.canonicalName);
    ruleset.version = 1;
    ruleset.requiredComponents.push_back({profileType, 1});
    ruleset.requiredRelations.push_back({relationType, 1});
    for (const auto& entity : entities.All()) ruleset.requiredEntityDefinitions.push_back(entity.id);
    PackageManifestRegistry manifests;
    manifests.Freeze();
    PackageLock packageLock;
    PackageLockReport packageReport;
    if (!PackageLockBuilder{}.Resolve(manifests, ruleset, packageLock, packageReport))
    {
        Check(false, "dense Scope package lock failed");
        return;
    }
    FrozenRuntimeCatalog catalog;
    RuntimeCompileReport compileReport;
    if (!RuntimeCompiler{}.Compile(ruleset, packageLock, mechanismSchemas, componentSchemas,
            relationSchemas, algorithms, definitions, entities, relations, spawns, capabilities,
            catalog, compileReport))
    {
        Check(false, "dense Scope catalog compilation failed");
        return;
    }
    world::AuthoritativeWorld world;
    world::InitialWorldBuildReport initialReport;
    if (!world::InitialWorldBuilder{}.Build(catalog, world, initialReport))
    {
        Check(false, "dense Scope initial world failed");
        return;
    }
    WorldTransaction connect;
    for (const auto source : entityIds)
        for (const auto target : entityIds)
            connect.commands.push_back(WorldCommand::AddRelation(relationType, source, target));
    Check(connect.commands.size() == 1024, "dense Scope fixture is not fully connected including self loops");
    if (!world::WorldTransactionExecutor{}.Apply(world, connect, catalog, world.Tick()))
    {
        Check(false, "dense Scope fixture connections failed");
        return;
    }
    runtime::KernelRuntime kernelRuntime(world, catalog);
    AlgorithmSemanticQuerySubject subject;
    subject.referenceType = nodeType.value;
    const runtime::SemanticScopeSubject root{
        AlgorithmSemanticScopeSubjectKind::Entity, nodeType.value, entityIds.front().value, {}};
    AlgorithmSemanticScope scope;
    scope.root = AlgorithmSemanticScopeRootKind::Subject;
    scope.name = "candidate";
    AlgorithmSemanticScopeStep step;
    step.relationType = relationType;
    scope.steps.assign(hopCount, step);
    const auto evaluate = [&](const AlgorithmSemanticScope& authored, std::uint32_t work)
    {
        AlgorithmSemanticScope resolved;
        std::uint32_t slots = 0;
        AlgorithmSemanticBuildReport report;
        if (!ResolveQuerySemanticScope(authored, subject, catalog, resolved, slots, report))
        {
            Check(false, "dense Scope failed type resolution");
            return std::make_pair(runtime::SemanticScopeResult{runtime::SemanticScopeStatus::Fault, {},
                "dense Scope failed type resolution"}, runtime::AlgorithmBudgetReport{});
        }
        AlgorithmExecutionPolicy policy;
        policy.instructionBudget = work;
        runtime::AlgorithmExecutionBudget budget(policy);
        runtime::SemanticQueryContext context{kernelRuntime.Query(), kernelRuntime.Snapshot(), catalog, budget};
        context.subject = root;
        const auto result = runtime::EvaluateSemanticScope(resolved, slots, context);
        return std::make_pair(result, budget.Report());
    };
    const auto checkIds = [&](const runtime::SemanticScopeResult& result,
                              const std::vector<std::uint64_t>& expectedIds, const std::string& message)
    {
        Check(result.status == runtime::SemanticScopeStatus::Ok, message + ": " + result.message);
        std::vector<std::uint64_t> actual;
        for (const auto& value : result.values)
        {
            Check(value.kind == AlgorithmSemanticScopeSubjectKind::Entity && value.type == nodeType.value,
                "dense Scope returned a mistyped subject");
            actual.push_back(value.id);
        }
        Check(actual == expectedIds, message + " changed unique stable-ID order or membership");
    };
    for (std::size_t repetition = 0; repetition < 2; ++repetition)
    {
        const auto [result, budget] = evaluate(scope, workLimit);
        checkIds(result, expected, "32^4-candidate Scope did not reduce to 32 subjects within 5000 work");
        Check(budget.status == runtime::AlgorithmBudgetStatus::Available
                && budget.instructionsConsumed >= minimumEdgeWork && budget.instructionsConsumed <= workLimit,
            "dense Scope must charge every traversed edge without expanding duplicate paths");
    }
    for (const std::uint32_t work : {1u, 32u, 64u, 1024u, 2048u, 3000u})
    {
        const auto [result, budget] = evaluate(scope, work);
        Check(result.status == runtime::SemanticScopeStatus::BudgetExceeded && result.values.empty()
                && budget.status == runtime::AlgorithmBudgetStatus::InstructionBudgetExceeded,
            "dense Scope budget " + std::to_string(work) + " did not fail atomically with BudgetExceeded");
    }
    auto filtered = scope;
    filtered.filters.push_back({CurrentComponentField(profileType, "rank"),
        Constant(MechanismValue(entityCount / 2)), AlgorithmCompareOperator::Greater, {}});
    checkIds(evaluate(filtered, workLimit).first, expectedFiltered,
        "dense Scope filter did not preserve the 16 matching unique subjects");
    auto incoming = scope;
    for (auto& incomingStep : incoming.steps) incomingStep.direction = AlgorithmRelationDirection::Incoming;
    checkIds(evaluate(incoming, workLimit).first, expected, "incoming dense Scope changed set semantics");

    const auto checkCount = [&](const AlgorithmSemanticScope& selected, std::int64_t expectedCount)
    {
        AlgorithmSemanticExpression expression;
        AlgorithmSemanticExpressionNode count;
        count.kind = AlgorithmSemanticExpressionKind::Aggregate;
        count.aggregate = std::make_shared<AlgorithmSemanticAggregate>();
        count.aggregate->scope = selected;
        count.aggregate->reducer = AlgorithmReduce::Count;
        expression.nodes.push_back(std::move(count));
        expression.root = 0;
        AlgorithmSemanticQueryExpression compiled;
        AlgorithmSemanticBuildReport report;
        if (!ResolveQuerySemanticExpression(expression, subject, catalog, compiled, report))
        {
            Check(false, "dense Scope count failed type resolution");
            return;
        }
        AlgorithmExecutionPolicy policy;
        policy.instructionBudget = workLimit;
        runtime::AlgorithmExecutionBudget budget(policy);
        runtime::SemanticQueryContext context{kernelRuntime.Query(), kernelRuntime.Snapshot(), catalog, budget};
        context.subject = root;
        const auto result = runtime::EvaluateSemanticExpression(compiled, context);
        Check(result.status == runtime::SemanticExpressionStatus::Ok && !result.budgetExceeded
                && result.value == MechanismValue(expectedCount),
            "dense Scope count changed membership or exceeded 5000 work: " + result.message);
    };
    checkCount(scope, entityCount);
    checkCount(filtered, entityCount / 2);
    AlgorithmSemanticScope collection;
    collection.root = AlgorithmSemanticScopeRootKind::Collection;
    collection.name = "item";
    collection.collection = Constant(MechanismValue(MechanismValue::List{
        MechanismValue(std::int64_t{7}), MechanismValue(std::int64_t{7}), MechanismValue(std::int64_t{9})}));
    checkCount(collection, 3);
}

void CheckGraphScopes(
    const FrozenRuntimeCatalog& catalog,
    const world::AuthoritativeWorld& source,
    EntityTypeId nodeType,
    const std::vector<EntityId>& entities
)
{
    auto world = source;
    const auto relation = StableRelationTypeId("dillen.test.query_scope_link");
    WorldTransaction connect;
    for (const auto [from, to] : std::vector<std::pair<std::size_t, std::size_t>>{{0, 1}, {0, 2}, {1, 3}, {2, 3}, {3, 0}})
        connect.commands.push_back(WorldCommand::AddRelation(relation, entities[from], entities[to]));
    Check(static_cast<bool>(world::WorldTransactionExecutor{}.Apply(world, connect, catalog, world.Tick())),
        "graph fixture connections failed");
    runtime::KernelRuntime runtime(world, catalog);
    const auto authoredGraph = syntax::ParseStructuredText(R"(
        scope = { root = graph name = path graph = {
            start = { scope_value = root }
            goal = { scope_value = destination }
            from = origin node_limit = 4 include_start = yes order = distance_desc
            neighbors = { root = current name = neighbor steps = { relation = { type = dillen.test.query_scope_link direction = both } } where = { not = { predicate = { literal = no } } } }
            cost = { field = { source = component component = dillen.test.query_scope_profile name = rank } }
        } }
    )", 905);
    AlgorithmSemanticScope parsedGraph;
    parser::DiagnosticBag graphDiagnostics;
    Check(authoredGraph.document.root.entries.size() == 1
            && authoring::ParseSemanticScopeNode(*authoredGraph.document.root.entries.front().value, parsedGraph, graphDiagnostics)
            && parsedGraph.graphGoal && parsedGraph.graphNeighbors.size() == 1 && parsedGraph.graphNodeLimit == 4
            && parsedGraph.graphOrder == AlgorithmSemanticGraphOrder::DistanceDescending
            && parsedGraph.graphNeighbors.front().steps.front().bidirectional
            && parsedGraph.graphNeighbors.front().predicates.size() == 1,
        "authored graph Scope did not use the shared parser");
    AlgorithmSemanticScope graph;
    graph.root = AlgorithmSemanticScopeRootKind::Graph;
    graph.graphStart = Constant(MechanismValue(MechanismReference{MechanismReferenceKind::Entity, nodeType.value, entities[0].value}));
    graph.graphGoal = Constant(MechanismValue(MechanismReference{MechanismReferenceKind::Entity, nodeType.value, entities[3].value}));
    graph.graphFrom = "origin";
    graph.graphNodeLimit = 4;
    graph.graphIncludeStart = true;
    AlgorithmSemanticScope neighbors;
    neighbors.root = AlgorithmSemanticScopeRootKind::Current;
    neighbors.name = "neighbor";
    AlgorithmSemanticScopeStep step;
    step.relationType = relation;
    neighbors.steps.push_back(step);
    graph.graphNeighbors.push_back(neighbors);
    graph.graphCost = CurrentComponentField(StableComponentTypeId("dillen.test.query_scope_profile"), "rank");
    const auto evaluate = [&](const AlgorithmSemanticScope& authored, std::uint32_t work = 512)
    {
        AlgorithmSemanticQuerySubject subject;
        subject.referenceType = nodeType.value;
        AlgorithmSemanticScope resolved;
        std::uint32_t slots = 0;
        AlgorithmSemanticBuildReport report;
        Check(ResolveQuerySemanticScope(authored, subject, catalog, resolved, slots, report), "graph failed type resolution");
        AlgorithmExecutionPolicy policy;
        policy.instructionBudget = work;
        runtime::AlgorithmExecutionBudget budget(policy);
        runtime::SemanticQueryContext context{runtime.Query(), runtime.Snapshot(), catalog, budget};
        return runtime::EvaluateSemanticScope(resolved, slots, context);
    };
    auto path = evaluate(graph);
    Check(path.status == runtime::SemanticScopeStatus::Ok && path.values.size() == 3
            && path.values[0].id == entities[0].value && path.values[1].id == entities[1].value
            && path.values[2].id == entities[3].value,
        "weighted graph path did not preserve path order or choose the lower cost branch: " + path.message);
    auto filteredGraph = graph;
    AlgorithmSemanticPredicate permitted;
    permitted.kind = AlgorithmSemanticPredicateKind::Not;
    AlgorithmSemanticPredicate excluded;
    excluded.kind = AlgorithmSemanticPredicateKind::Compare;
    excluded.left = CurrentComponentField(StableComponentTypeId("dillen.test.query_scope_profile"), "rank");
    const auto rankSlot = catalog.ResolveComponentFieldSlot(StableComponentTypeId("dillen.test.query_scope_profile"), 1, "rank");
    excluded.right = Constant(*runtime.Query().Components().FindField(entities[1],
        StableComponentTypeId("dillen.test.query_scope_profile"), *rankSlot));
    excluded.compare = AlgorithmCompareOperator::Equal;
    permitted.children.push_back(excluded);
    filteredGraph.graphNeighbors.front().predicates.push_back(permitted);
    const auto alternative = evaluate(filteredGraph);
    Check(alternative.status == runtime::SemanticScopeStatus::Ok && alternative.values.size() == 3
        && alternative.values[1].id == entities[2].value, "nested graph permission did not reroute around an excluded node");
    auto reachable = graph;
    reachable.graphGoal.reset();
    reachable.graphIncludeStart = false;
    auto closure = evaluate(reachable);
    std::vector<std::uint64_t> expected{entities[1].value, entities[2].value, entities[3].value};
    std::sort(expected.begin(), expected.end());
    Check(closure.status == runtime::SemanticScopeStatus::Ok && closure.values.size() == expected.size(),
        "graph closure failed to terminate or deduplicate a cycle");
    for (std::size_t index = 0; index < std::min(closure.values.size(), expected.size()); ++index)
        Check(closure.values[index].id == expected[index], "graph closure is not stably ordered");
    auto limited = graph;
    limited.graphNodeLimit = 2;
    auto exceeded = evaluate(limited);
    Check(exceeded.status != runtime::SemanticScopeStatus::Ok && exceeded.values.empty(), "graph node limit returned a partial path");
    auto starved = evaluate(graph, 1);
    Check(starved.status == runtime::SemanticScopeStatus::BudgetExceeded && starved.values.empty(), "graph bypassed execution budget");
    auto negative = graph;
    negative.graphCost = Constant(MechanismValue(std::int64_t{-1}));
    Check(evaluate(negative).status != runtime::SemanticScopeStatus::Ok, "graph accepted a negative edge cost");
    auto guided = graph;
    auto guidedCost = Constant(MechanismValue(std::int64_t{3}));
    guidedCost.nodes.push_back(Constant(MechanismValue(std::int64_t{14})).nodes.front());
    AlgorithmSemanticExpressionNode weights;
    weights.kind = AlgorithmSemanticExpressionKind::Object;
    weights.objectKeys = {"step", "first_visit_estimate"};
    weights.elements = {0, 1};
    guidedCost.nodes.push_back(weights);
    guidedCost.root = 2;
    guided.graphCost = guidedCost;
    const auto selected = evaluate(guided);
    Check(selected.status == runtime::SemanticScopeStatus::Ok && selected.values.size() == 3
            && selected.values[1].id == std::max(entities[1].value, entities[2].value)
            && selected.values[2].graphDistance == IntegerToInternal(6).scaled,
        "first-visit graph did not prefer later ties or included priority in the actual distance");
    guided.graphCost->nodes[1] = Constant(MechanismValue(std::int64_t{-1})).nodes.front();
    Check(evaluate(guided).status != runtime::SemanticScopeStatus::Ok, "graph accepted negative priority estimate");
    guided.graphCost = guidedCost;
    guided.graphGoal.reset();
    AlgorithmSemanticQuerySubject guidedSubject;
    guidedSubject.referenceType = nodeType.value;
    AlgorithmSemanticScope rejectedScope;
    std::uint32_t rejectedSlots = 0;
    AlgorithmSemanticBuildReport rejectedReport;
    Check(!ResolveQuerySemanticScope(guided, guidedSubject, catalog, rejectedScope, rejectedSlots, rejectedReport),
        "graph accepted a first-visit estimate without a goal");
    auto same = graph;
    same.graphGoal = graph.graphStart;
    auto identity = evaluate(same);
    Check(identity.status == runtime::SemanticScopeStatus::Ok && identity.values.size() == 1
            && identity.values.front().id == entities.front().value, "graph start equals goal is not an identity path");
    auto detached = graph;
    detached.graphNeighbors.front().filters.push_back({CurrentComponentField(
        StableComponentTypeId("dillen.test.query_scope_profile"), "rank"), Constant(MechanismValue(std::int64_t{9})),
        AlgorithmCompareOperator::Greater, {}});
    auto unreachable = evaluate(detached);
    Check(unreachable.status == runtime::SemanticScopeStatus::Empty && unreachable.values.empty(), "unreachable graph goal did not return Empty");
    auto undirected = graph;
    undirected.graphStart = graph.graphGoal;
    undirected.graphGoal = Constant(MechanismValue(MechanismReference{MechanismReferenceKind::Entity, nodeType.value, entities[1].value}));
    undirected.graphNeighbors.front().steps.front().bidirectional = true;
    const auto reverse = evaluate(undirected);
    Check(reverse.status == runtime::SemanticScopeStatus::Ok && reverse.values.size() == 2
        && reverse.values.front().id == entities[3].value && reverse.values.back().id == entities[1].value,
        "bidirectional graph did not traverse an incoming edge");
    auto zeroCost = graph;
    zeroCost.graphCost = Constant(MechanismValue(std::int64_t{0}));
    const auto zeroPath = evaluate(zeroCost);
    Check(zeroPath.status == runtime::SemanticScopeStatus::Ok && zeroPath.values.size() <= entities.size(),
        "zero-cost cycle did not terminate");

    const auto checkRows = [&](const runtime::SemanticScopeResult& result,
                              const std::vector<std::pair<std::uint64_t, std::int64_t>>& expectedRows,
                              const std::string& message)
    {
        bool matches = result.status == runtime::SemanticScopeStatus::Ok && result.values.size() == expectedRows.size();
        for (std::size_t index = 0; index < std::min(result.values.size(), expectedRows.size()); ++index)
            matches = matches && result.values[index].id == expectedRows[index].first
                && result.values[index].graphDistance == expectedRows[index].second;
        Check(matches, message + ": " + result.message);
    };
    const auto scaled = [](std::int64_t distance) { return IntegerToInternal(distance).scaled; };
    checkRows(path, {{entities[0].value, 0}, {entities[1].value, scaled(2)}, {entities[3].value, scaled(6)}},
        "path lost cumulative distances");
    auto ordered = graph;
    ordered.name = "route_node";
    ordered.graphGoal.reset();
    ordered.graphOrder = AlgorithmSemanticGraphOrder::DistanceAscending;
    checkRows(evaluate(ordered), {{entities[0].value, 0}, {entities[1].value, scaled(2)},
        {entities[2].value, scaled(3)}, {entities[3].value, scaled(6)}}, "ascending distance order was replaced by ID order");
    ordered.graphOrder = AlgorithmSemanticGraphOrder::DistanceDescending;
    checkRows(evaluate(ordered), {{entities[3].value, scaled(6)}, {entities[2].value, scaled(3)},
        {entities[1].value, scaled(2)}, {entities[0].value, 0}}, "descending distance order was replaced by ID order");
    auto orderedPath = graph;
    orderedPath.graphOrder = AlgorithmSemanticGraphOrder::DistanceDescending;
    checkRows(evaluate(orderedPath), {{entities[3].value, scaled(6)}, {entities[1].value, scaled(2)},
        {entities[0].value, 0}}, "explicit goal path ordering ignored distances");
    auto hops = ordered;
    hops.graphCost.reset();
    const auto tied = Sorted({entities[1].value, entities[2].value});
    for (const auto order : {AlgorithmSemanticGraphOrder::DistanceAscending, AlgorithmSemanticGraphOrder::DistanceDescending})
    {
        hops.graphOrder = order;
        std::vector<std::pair<std::uint64_t, std::int64_t>> expectedRows;
        if (order == AlgorithmSemanticGraphOrder::DistanceAscending)
            expectedRows = {{entities[0].value, 0}, {tied[0], scaled(1)}, {tied[1], scaled(1)}, {entities[3].value, scaled(2)}};
        else expectedRows = {{entities[3].value, scaled(2)}, {tied[0], scaled(1)}, {tied[1], scaled(1)}, {entities[0].value, 0}};
        checkRows(evaluate(hops), expectedRows, "equal hop distances did not use ascending stable IDs");
        auto zeroClosure = hops;
        zeroClosure.graphCost = Constant(MechanismValue(std::int64_t{0}));
        expectedRows.clear();
        for (const auto identity : Sorted({entities[0].value, entities[1].value, entities[2].value, entities[3].value}))
            expectedRows.emplace_back(identity, 0);
        checkRows(evaluate(zeroClosure), expectedRows, "zero-cost cycle or tie order depended on discovery order");
    }
    auto fractional = ordered;
    fractional.graphCost = Constant(MechanismValue(0.25));
    checkRows(evaluate(fractional), {{entities[3].value, 5000}, {tied[0], 2500}, {tied[1], 2500}, {entities[0].value, 0}},
        "fractional distances were truncated");
    AlgorithmSemanticExpression distance;
    AlgorithmSemanticExpressionNode distanceNode;
    distanceNode.kind = AlgorithmSemanticExpressionKind::GraphDistance;
    distance.nodes.push_back(distanceNode);
    distance.root = 0;
    auto postfiltered = ordered;
    postfiltered.filters.push_back({distance, Constant(MechanismValue(3.0)), AlgorithmCompareOperator::Greater, {}});
    checkRows(evaluate(postfiltered), {{entities[3].value, scaled(6)}},
        "distance postfilter pruned intermediate nodes or lost ordering");
    auto permittedOrdered = filteredGraph;
    permittedOrdered.graphGoal.reset();
    permittedOrdered.graphOrder = AlgorithmSemanticGraphOrder::DistanceDescending;
    checkRows(evaluate(permittedOrdered), {{entities[3].value, scaled(7)}, {entities[2].value, scaled(3)}, {entities[0].value, 0}},
        "neighbor filtering did not affect the shortest distance");
    for (const auto badCost : {MechanismValue(std::int64_t{-1}), MechanismValue(-0.00001),
             MechanismValue(std::numeric_limits<double>::infinity()), MechanismValue(std::numeric_limits<double>::quiet_NaN()),
             MechanismValue(std::numeric_limits<std::int64_t>::max()), MechanismValue(600000000000000.0)})
    {
        auto invalid = ordered;
        invalid.graphCost = Constant(badCost);
        const auto rejected = evaluate(invalid);
        Check(rejected.status == runtime::SemanticScopeStatus::Fault && rejected.values.empty(),
            "invalid or overflowing graph cost leaked partial results");
    }
    auto absentStart = ordered;
    absentStart.graphStart = Constant(MechanismValue(MechanismReference{MechanismReferenceKind::Entity, nodeType.value, 0}));
    const auto absentResult = evaluate(absentStart);
    Check(absentResult.status == runtime::SemanticScopeStatus::Fault && absentResult.values.empty(), "absent graph start was accepted");
    auto missingCost = ordered;
    AlgorithmSemanticExpression missing;
    missing.nodes = {Constant(MechanismValue(MechanismValue::Object{})).nodes.front(),
        Constant(MechanismValue(std::string("absent"))).nodes.front()};
    AlgorithmSemanticExpressionNode member;
    member.kind = AlgorithmSemanticExpressionKind::ObjectGet;
    member.target = 0;
    member.left = 1;
    member.memberKind = MechanismValueKind::Decimal;
    missing.nodes.push_back(member);
    missing.root = 2;
    missingCost.graphCost = missing;
    const auto missingResult = evaluate(missingCost);
    Check(missingResult.status == runtime::SemanticScopeStatus::Fault && missingResult.values.empty(),
        "missing graph cost defaulted to zero or returned a partial result");
    auto excludedStartLimit = ordered;
    excludedStartLimit.graphIncludeStart = false;
    excludedStartLimit.graphNodeLimit = 3;
    const auto nodeLimited = evaluate(excludedStartLimit);
    Check(nodeLimited.status == runtime::SemanticScopeStatus::Fault && nodeLimited.values.empty(),
        "excluded start stopped counting toward the node limit");
    auto singleton = same;
    singleton.graphNodeLimit = 1;
    checkRows(evaluate(singleton), {{entities[0].value, 0}}, "identity path lost its zero distance or exact node budget");
    singleton.graphIncludeStart = false;
    const auto emptyIdentity = evaluate(singleton);
    Check(emptyIdentity.status == runtime::SemanticScopeStatus::Empty && emptyIdentity.values.empty(),
        "excluded identity path was not empty");
    bool orderingBudgetObserved = false;
    auto defaultOrder = ordered;
    defaultOrder.graphOrder = AlgorithmSemanticGraphOrder::Default;
    for (std::uint32_t work = 1; work <= 256; ++work)
    {
        const auto result = evaluate(ordered, work);
        Check(result.status == runtime::SemanticScopeStatus::Ok
                ? result.values.size() == entities.size()
                : result.status == runtime::SemanticScopeStatus::BudgetExceeded && result.values.empty(),
            "graph instruction interruption returned a partial result");
        orderingBudgetObserved = orderingBudgetObserved
            || (result.status == runtime::SemanticScopeStatus::BudgetExceeded
                && evaluate(defaultOrder, work).status == runtime::SemanticScopeStatus::Ok);
    }
    Check(orderingBudgetObserved, "distance sorting consumed no instruction budget");

    QueryBindingDefinition query;
    query.subject = QuerySubjectKind::Entity;
    query.cardinality = QueryCardinality::Many;
    query.terminal = QueryTerminalKind::GraphDistance;
    AlgorithmSemanticScope root;
    root.root = AlgorithmSemanticScopeRootKind::Subject;
    AlgorithmSemanticScope current;
    current.root = AlgorithmSemanticScopeRootKind::Current;
    query.scopes = {root, ordered, current};
    CompiledQueryBinding compiledQuery;
    std::string queryMessage;
    Check(CompileQueryBinding(query, catalog, compiledQuery, queryMessage), "graph distance Query failed compilation: " + queryMessage);
    const auto ask = [&](const CompiledQueryBinding& compiled, std::uint32_t work = 2048) {
        AlgorithmExecutionPolicy policy;
        policy.instructionBudget = work;
        runtime::AlgorithmExecutionBudget budget(policy);
        return runtime::EvaluateQueryBinding(compiled, runtime.Query(), catalog,
            {QuerySubjectKind::Entity, entities.front().value}, budget);
    };
    const auto distances = ask(compiledQuery);
    const std::vector<std::uint64_t> descendingIds{entities[3].value, entities[2].value, entities[1].value, entities[0].value};
    const std::vector<double> descendingDistances{6.0, 3.0, 2.0, 0.0};
    Check(distances.status == runtime::QueryEvaluationStatus::Ok && distances.items.size() == entities.size()
        && distances.valueKind == MechanismValueKind::Decimal, "graph Query did not return Decimal distances");
    for (std::size_t index = 0; index < std::min(distances.items.size(), entities.size()); ++index)
        Check(distances.items[index].subject.id == descendingIds[index]
            && distances.items[index].value == MechanismValue(descendingDistances[index]),
            "Query chain reordered or detached distances from graph subjects");
    for (std::uint32_t work = 1; work <= 256; ++work)
    {
        const auto result = ask(compiledQuery, work);
        Check(result.status == runtime::QueryEvaluationStatus::Ok
                ? result.items.size() == entities.size()
                : result.status == runtime::QueryEvaluationStatus::BudgetExceeded && result.items.empty(),
            "graph distance Query leaked partially read terminals on budget failure");
    }
    query.scopes.front().root = AlgorithmSemanticScopeRootKind::EntityType;
    query.scopes.front().queryType = nodeType.value;
    Check(CompileQueryBinding(query, catalog, compiledQuery, queryMessage), "duplicate graph Query failed compilation");
    const auto deduplicated = ask(compiledQuery);
    Check(deduplicated.items.size() == entities.size(), "ordered graph chain retained duplicate subjects");
    for (std::size_t index = 0; index < std::min(deduplicated.items.size(), entities.size()); ++index)
        Check(deduplicated.items[index].subject.id == descendingIds[index], "ordered Query deduplication sorted by ID");
    query.scopes = {root, graph};
    query.terminal = QueryTerminalKind::ScopeValue;
    Check(CompileQueryBinding(query, catalog, compiledQuery, queryMessage), "path Query failed compilation");
    const auto queryPath = ask(compiledQuery);
    Check(queryPath.items.size() == path.values.size(), "path Query changed path length");
    for (std::size_t index = 0; index < std::min(queryPath.items.size(), path.values.size()); ++index)
        Check(queryPath.items[index].subject.id == path.values[index].id, "Query chain reordered the default path");
    query.terminal = QueryTerminalKind::GraphDistance;
    query.scopes = {root};
    Check(!CompileQueryBinding(query, catalog, compiledQuery, queryMessage), "non-graph Query accepted graph_distance");
    query.scopes.clear();
    Check(!CompileQueryBinding(query, catalog, compiledQuery, queryMessage), "unscoped Query accepted graph_distance");
    current.steps.push_back(step);
    query.scopes = {ordered, current};
    Check(!CompileQueryBinding(query, catalog, compiledQuery, queryMessage), "traversal incorrectly inherited graph distance metadata");
    query.scopes.clear();
    query.terminal = QueryTerminalKind::Expression;
    query.cardinality = QueryCardinality::ExactlyOne;
    AlgorithmSemanticExpression sum;
    AlgorithmSemanticExpressionNode aggregate;
    aggregate.kind = AlgorithmSemanticExpressionKind::Aggregate;
    aggregate.aggregate = std::make_shared<AlgorithmSemanticAggregate>();
    aggregate.aggregate->scope = ordered;
    aggregate.aggregate->value = distance;
    sum.nodes.push_back(aggregate);
    sum.root = 0;
    query.expression = sum;
    Check(CompileQueryBinding(query, catalog, compiledQuery, queryMessage), "graph distance aggregate Query failed compilation");
    const auto totalDistance = ask(compiledQuery);
    Check(totalDistance.status == runtime::QueryEvaluationStatus::Ok && totalDistance.items.size() == 1
        && totalDistance.items.front().value == MechanismValue(11.0), "Query expression did not reuse graph_distance");
    AlgorithmSemanticQuerySubject subject;
    subject.referenceType = nodeType.value;
    AlgorithmSemanticQueryExpression resolvedDistance;
    AlgorithmSemanticBuildReport report;
    const auto checkAggregateFrames = [&](const AlgorithmSemanticQueryExpression& compiled,
                                          const MechanismValue& expectedValue,
                                          const std::string& message)
    {
        const auto measure = [&](const AlgorithmSemanticQueryExpression& candidate)
        {
            AlgorithmExecutionPolicy policy;
            policy.instructionBudget = 2048;
            runtime::AlgorithmExecutionBudget budget(policy);
            runtime::SemanticQueryContext context{runtime.Query(), runtime.Snapshot(), catalog, budget};
            context.subject = runtime::SemanticScopeSubject{
                AlgorithmSemanticScopeSubjectKind::Entity, nodeType.value, entities.front().value, {}};
            const auto result = runtime::EvaluateSemanticExpression(candidate, context);
            return std::make_pair(result, budget.Report());
        };
        const auto [compactResult, compactBudget] = measure(compiled);
        Check(compactResult.status == runtime::SemanticExpressionStatus::Ok && !compactResult.budgetExceeded
                && compactResult.value == expectedValue,
            message + " changed its result or enclosing context: " + compactResult.message);
        auto padded = compiled;
        padded.contextSlotCount += 65536;
        const auto [paddedResult, paddedBudget] = measure(padded);
        Check(paddedResult.status == runtime::SemanticExpressionStatus::Ok && !paddedResult.budgetExceeded
                && paddedResult.value == expectedValue,
            message + " exhausted a fixed budget with unused context slots: " + paddedResult.message);
        Check(compactBudget.instructionsConsumed > 0
                && paddedBudget.instructionsConsumed == compactBudget.instructionsConsumed,
            message + " charged work for unused context slots");
    };
    if (compiledQuery.expression)
        checkAggregateFrames(*compiledQuery.expression, MechanismValue(11.0), "graph distance aggregate");

    auto nestedValue = sum;
    auto outerDistance = distanceNode;
    outerDistance.contextName = "outer_route";
    nestedValue.nodes.push_back(outerDistance);
    AlgorithmSemanticExpressionNode addDistance;
    addDistance.kind = AlgorithmSemanticExpressionKind::Binary;
    addDistance.binaryOperator = AlgorithmBinaryOperator::Add;
    addDistance.left = 0;
    addDistance.right = 1;
    nestedValue.nodes.push_back(addDistance);
    nestedValue.root = 2;
    auto outerAggregate = aggregate;
    outerAggregate.aggregate = std::make_shared<AlgorithmSemanticAggregate>(*aggregate.aggregate);
    outerAggregate.aggregate->scope.name = "outer_route";
    outerAggregate.aggregate->value = nestedValue;
    AlgorithmSemanticExpression nested;
    AlgorithmSemanticExpressionNode querySubject;
    querySubject.kind = AlgorithmSemanticExpressionKind::ScopeValue;
    nested.nodes = {querySubject, outerAggregate, querySubject};
    AlgorithmSemanticExpressionNode observed;
    observed.kind = AlgorithmSemanticExpressionKind::Object;
    observed.objectKeys = {"before", "total", "after"};
    observed.elements = {0, 1, 2};
    nested.nodes.push_back(observed);
    nested.root = 3;
    const auto subjectValue = MechanismValue(MechanismReference{
        MechanismReferenceKind::Entity, nodeType.value, entities.front().value});
    AlgorithmSemanticQueryExpression reusedFrames;
    const bool nestedResolved = ResolveQuerySemanticExpression(nested, subject, catalog, reusedFrames, report);
    Check(nestedResolved, "nested aggregate/graph failed resolution");
    if (nestedResolved)
    {
        auto& outerFrame = *reusedFrames.expression.nodes[1].aggregate;
        auto& innerFrame = *outerFrame.value.nodes[0].aggregate;
        innerFrame.scope.contextSlot = outerFrame.scope.contextSlot;
        innerFrame.value.nodes[innerFrame.value.root].contextSlot = outerFrame.scope.contextSlot;
        innerFrame.scope.graphFromSlot = reusedFrames.subject.contextSlot;
        innerFrame.scope.graphNeighbors.front().sourceContextSlot = reusedFrames.subject.contextSlot;
        checkAggregateFrames(reusedFrames, MechanismValue(MechanismValue::Object{
            {"before", subjectValue}, {"total", MechanismValue(55.0)}, {"after", subjectValue}}),
            "nested aggregate/graph reused outer frames");
    }

    Check(!ResolveQuerySemanticExpression(distance, subject, catalog, resolvedDistance, report),
        "graph_distance resolved outside a graph context");
    AlgorithmSemanticScope invalidResolved;
    std::uint32_t invalidSlots = 0;
    auto invalidOrder = ordered;
    invalidOrder.graphOrder = static_cast<AlgorithmSemanticGraphOrder>(99);
    Check(!ResolveQuerySemanticScope(invalidOrder, subject, catalog, invalidResolved, invalidSlots, report),
        "invalid graph order IR was accepted");

    const auto profile = StableComponentTypeId("dillen.test.query_scope_profile");
    AlgorithmSemanticEffectBlock mutation;
    mutation.scope = root;
    AlgorithmSemanticEffectBlock seed;
    seed.scope.root = AlgorithmSemanticScopeRootKind::EntityType;
    seed.scope.queryType = nodeType.value;
    AlgorithmSemanticEffect setRank;
    setRank.kind = AlgorithmSemanticEffectKind::SetComponentField;
    setRank.component = profile;
    setRank.fieldName = "rank";
    setRank.operand = Constant(MechanismValue(std::int64_t{1}));
    seed.effects.push_back(setRank);
    mutation.blocks.push_back(seed);
    AlgorithmSemanticEffectBlock walk;
    walk.scope = ordered;
    setRank.operand = Constant(MechanismValue(std::int64_t{50}));
    walk.effects.push_back(setRank);
    AlgorithmSemanticEffectBlock record;
    record.scope.root = AlgorithmSemanticScopeRootKind::Current;
    auto integralDistance = distance;
    integralDistance.nodes.front().contextName = "route_node";
    AlgorithmSemanticExpressionNode floor;
    floor.kind = AlgorithmSemanticExpressionKind::Floor;
    floor.left = integralDistance.root;
    integralDistance.root = static_cast<AlgorithmSemanticExpressionNodeId>(integralDistance.nodes.size());
    integralDistance.nodes.push_back(floor);
    AlgorithmSemanticEffect marker;
    marker.kind = AlgorithmSemanticEffectKind::SetComponentField;
    marker.component = profile;
    marker.fieldName = "marked";
    marker.operand = integralDistance;
    record.effects.push_back(marker);
    walk.blocks.push_back(record);
    mutation.blocks.push_back(walk);
    walk.effects.clear();
    mutation.blocks.push_back(walk);
    const auto lower = [&](const AlgorithmSemanticEffectBlock& authored, std::uint32_t work = 4096) {
        AlgorithmSemanticContextEffects compiled;
        AlgorithmSemanticBuildReport effectReport;
        Check(ResolveContextSemanticEffects(authored, subject, catalog, compiled, effectReport),
            "graph distance Effect did not resolve");
        AlgorithmExecutionPolicy policy;
        policy.instructionBudget = work;
        runtime::AlgorithmExecutionBudget budget(policy);
        runtime::SemanticEffectContext context{world, catalog, budget, world.Tick()};
        context.subject = runtime::SemanticScopeSubject{
            AlgorithmSemanticScopeSubjectKind::Entity, nodeType.value, entities.front().value, {}};
        return runtime::LowerSemanticContextEffects(compiled, context);
    };
    const auto lowered = lower(mutation);
    Check(lowered && lowered.commands.size() == 16, "graph distance transaction failed: " + lowered.message);
    const std::vector<std::uint64_t> stagedOrder{entities[3].value, tied[0], tied[1], entities[0].value};
    const std::vector<std::int64_t> stagedDistances{2, 1, 1, 0};
    if (lowered && lowered.commands.size() == 16)
    {
        for (std::size_t index = 0; index < stagedOrder.size(); ++index)
        {
            const auto* firstRead = std::get_if<ComponentSetFieldCommand>(&lowered.commands[5 + 2 * index].payload);
            const auto* secondRead = std::get_if<ComponentSetFieldCommand>(&lowered.commands[12 + index].payload);
            Check(firstRead && firstRead->owner.value == stagedOrder[index]
                && firstRead->value == MechanismValue(stagedDistances[index]),
                "graph ignored staged cost writes, lost named metadata, or changed an active traversal");
            Check(secondRead && secondRead->owner.value == stagedOrder[index]
                && secondRead->value == MechanismValue(stagedDistances[index] * 50),
                "next graph evaluation reused stale distances after staged writes");
        }
        auto committed = world;
        Check(static_cast<bool>(world::WorldTransactionExecutor{}.Apply(committed,
            WorldTransaction{lowered.commands}, catalog, world.Tick())), "distance transaction failed atomic commit");
    }
    auto invalidMutation = mutation;
    invalidMutation.blocks.back().scope.graphNodeLimit = 2;
    const auto rejectedMutation = lower(invalidMutation);
    Check(!rejectedMutation && rejectedMutation.commands.empty(), "late graph limit failure leaked earlier staged writes");
    for (const std::uint32_t work : {1u, 12u, 32u, 64u, 128u, 256u, 512u, 2048u})
    {
        const auto result = lower(mutation, work);
        Check(result ? result.commands.size() == 16 : result.commands.empty(),
            "distance transaction budget failure leaked staged writes");
    }
    for (std::size_t index = 0; index < entities.size(); ++index)
    {
        const auto* component = world.Components().Find(entities[index], profile);
        Check(component && component->values.at(rankSlot->value)
            == MechanismValue(static_cast<std::int64_t>(index + 1)), "distance evaluation mutated its input world");
    }
}

void CheckStagedWorldMutations(
    const FrozenRuntimeCatalog& catalog,
    const world::AuthoritativeWorld& world,
    EntityTypeId nodeType,
    const std::vector<EntityId>& entityIds
)
{
    const auto profile = StableComponentTypeId("dillen.test.query_scope_profile");
    const auto link = StableRelationTypeId("dillen.test.query_scope_link");
    const auto mechanism = StableMechanismTypeId("dillen.test.query_scope_controller");
    const auto stream = StableRngStreamId("sample.staged.random");
    AlgorithmSemanticQuerySubject subject;
    subject.referenceType = nodeType.value;
    AlgorithmSemanticContextRole role;
    role.schema.name = "target";
    role.schema.referenceKind = MechanismReferenceKind::Entity;
    role.schema.referenceType = nodeType.value;
    role.schema.minimumCount = 1;
    subject.roles.push_back(role);
    AlgorithmSemanticEffectBlock body;
    body.scope.root = AlgorithmSemanticScopeRootKind::Subject;
    body.scope.name = "root";
    body.sourceSpan.begin.source = 901;
    body.sourceSpan.end.source = 901;
    const auto appendEffect = [&body](AlgorithmSemanticEffect effect) {
        effect.sourceSpan = body.sourceSpan;
        body.sequence.push_back({AlgorithmSemanticEffectBlock::StepKind::Effect, body.effects.size()});
        body.effects.push_back(std::move(effect));
    };
    const auto appendBlock = [&body](AlgorithmSemanticEffectBlock block) {
        body.sequence.push_back({AlgorithmSemanticEffectBlock::StepKind::Block, body.blocks.size()});
        body.blocks.push_back(std::move(block));
    };
    AlgorithmSemanticEffectBlock victim;
    victim.scope.root = AlgorithmSemanticScopeRootKind::Role;
    victim.scope.role = "target";
    AlgorithmSemanticEffect remove;
    remove.kind = AlgorithmSemanticEffectKind::DestroyEntity;
    victim.effects.push_back(remove);
    appendBlock(victim);
    AlgorithmSemanticEffect marker;
    marker.kind = AlgorithmSemanticEffectKind::SetComponentField;
    marker.component = profile;
    marker.fieldName = "marked";
    marker.operand = Constant(MechanismValue(std::int64_t{999}));
    AlgorithmSemanticEffectBlock absent;
    absent.scope.root = AlgorithmSemanticScopeRootKind::EntityType;
    absent.scope.queryType = nodeType.value;
    absent.scope.filters.push_back({CurrentComponentField(profile, "rank"),
        Constant(MechanismValue(std::int64_t{4})), AlgorithmCompareOperator::Equal, {}});
    absent.effects.push_back(marker);
    appendBlock(absent);
    AlgorithmSemanticEffect create;
    create.kind = AlgorithmSemanticEffectKind::CreateEntity;
    create.entityDefinition = world.Entities().Find(entityIds.back())->definition;
    appendEffect(create);
    victim.effects.clear();
    marker.operand = Constant(MechanismValue(std::int64_t{10}));
    victim.effects.push_back(marker);
    AlgorithmSemanticEffect connect;
    connect.kind = AlgorithmSemanticEffectKind::AddRelation;
    connect.sourceContext = "root";
    connect.relationType = link;
    victim.effects.push_back(connect);
    appendBlock(victim);
    AlgorithmSemanticEffectBlock neighbors;
    neighbors.scope.root = AlgorithmSemanticScopeRootKind::Graph;
    neighbors.scope.graphStart = Constant(MechanismValue(MechanismReference{
        MechanismReferenceKind::Entity, nodeType.value, entityIds.front().value}));
    neighbors.scope.graphFrom = "predecessor";
    neighbors.scope.graphNodeLimit = 4;
    AlgorithmSemanticScope adjacent;
    adjacent.root = AlgorithmSemanticScopeRootKind::Current;
    AlgorithmSemanticScopeStep step;
    step.relationType = link;
    adjacent.steps.push_back(step);
    neighbors.scope.graphNeighbors.push_back(adjacent);
    marker.operand = Constant(MechanismValue(std::int64_t{20}));
    neighbors.effects.push_back(marker);
    appendBlock(neighbors);
    AlgorithmSemanticEffectBlock links;
    links.scope.root = AlgorithmSemanticScopeRootKind::RelationType;
    links.scope.queryType = link.value;
    remove.kind = AlgorithmSemanticEffectKind::RemoveRelation;
    links.effects.push_back(remove);
    appendBlock(links);
    neighbors.effects.front().operand = Constant(MechanismValue(std::int64_t{999}));
    appendBlock(neighbors);
    AlgorithmSemanticEffect random;
    random.kind = AlgorithmSemanticEffectKind::CreateRngStream;
    random.rngStream = stream;
    random.rngSeed = 42;
    appendEffect(random);
    random.kind = AlgorithmSemanticEffectKind::AdvanceRngStream;
    random.rngCount = 2;
    appendEffect(random);
    random.rngCount = 3;
    appendEffect(random);
    AlgorithmSemanticEffectBlock instance;
    instance.scope.root = AlgorithmSemanticScopeRootKind::MechanismType;
    instance.scope.queryType = mechanism.value;
    AlgorithmSemanticEffect lifecycle;
    lifecycle.kind = AlgorithmSemanticEffectKind::TransitionLifecycle;
    lifecycle.lifecycle = MechanismLifecycleState::Paused;
    instance.effects.push_back(lifecycle);
    lifecycle.lifecycle = MechanismLifecycleState::Active;
    instance.effects.push_back(lifecycle);
    AlgorithmSemanticEffect schedule;
    schedule.kind = AlgorithmSemanticEffectKind::ScheduleEvent;
    schedule.eventType = StableAlgorithmEventTypeId("sample.staged.delivery");
    schedule.dueTickOffset = 2;
    schedule.operand = Constant(MechanismValue(std::string("payload")));
    instance.effects.push_back(schedule);
    schedule.kind = AlgorithmSemanticEffectKind::CancelEventsByType;
    schedule.operand.reset();
    instance.effects.push_back(schedule);
    lifecycle.lifecycle = MechanismLifecycleState::Completed;
    instance.effects.push_back(lifecycle);
    remove.kind = AlgorithmSemanticEffectKind::DestroyMechanism;
    instance.effects.push_back(remove);
    appendBlock(instance);
    AlgorithmSemanticEffect spawn;
    spawn.kind = AlgorithmSemanticEffectKind::SpawnMechanism;
    spawn.spawn = catalog.SpawnDefinitions().front().id;
    appendEffect(spawn);
    instance.effects.clear();
    marker.kind = AlgorithmSemanticEffectKind::SetMechanismField;
    marker.fieldName = "ticks";
    marker.operand = Constant(MechanismValue(std::int64_t{7}));
    instance.effects.push_back(marker);
    appendBlock(instance);
    AlgorithmSemanticContextEffects compiled;
    AlgorithmSemanticBuildReport report;
    if (!ResolveContextSemanticEffects(body, subject, catalog, compiled, report))
    {
        for (const auto& issue : report.issues) std::cerr << issue.message << '\n';
        Check(false, "staged structural Effect sequence failed resolution");
        return;
    }
    AlgorithmExecutionPolicy policy;
    policy.instructionBudget = 2048;
    runtime::AlgorithmExecutionBudget budget(policy);
    runtime::SemanticEffectContext context{world, catalog, budget, world.Tick()};
    context.subject = runtime::SemanticScopeSubject{
        AlgorithmSemanticScopeSubjectKind::Entity, nodeType.value, entityIds.front().value, {}};
    context.roles = {std::vector<MechanismReference>{
        {MechanismReferenceKind::Entity, nodeType.value, entityIds.back().value}}};
    const auto lowered = runtime::LowerSemanticContextEffects(compiled, context);
    Check(lowered && lowered.commands.size() == 17,
        "topology, lifecycle, inbox or RNG reads missed staged changes: " + lowered.message);
    if (!lowered || lowered.commands.size() != 17) return;
    Check(world.Entities().Find(entityIds.back()) && world.Relations().FindByType(link).empty()
            && !world.RngStreams().Find(stream) && world.AlgorithmEvents().Empty(),
        "staged structural Effects modified the source world");
    auto committed = world;
    Check(static_cast<bool>(world::WorldTransactionExecutor{}.Apply(committed,
            WorldTransaction{lowered.commands}, catalog, world.Tick())),
        "staged structural commands could not commit atomically");
    const auto marked = catalog.ResolveComponentFieldSlot(profile, 1, "marked");
    const auto* victimState = committed.Components().Find(entityIds.back(), profile);
    Check(marked && victimState && victimState->values[marked->value]
                == MechanismValue(std::int64_t{20})
            && committed.Relations().FindByType(link).empty()
            && committed.RngStreams().Find(stream)->drawCount == 5
            && committed.AlgorithmEvents().Empty(),
        "committed structural state differs from staged observations");
    const auto& spawned = committed.Mechanisms().All().begin()->second;
    Check(spawned.lifecycle == MechanismLifecycleState::Created
            && spawned.values.front() == MechanismValue(std::int64_t{7}),
        "spawned Mechanism was invisible to the following Scope");
    auto failing = body;
    create.entityDefinition = world.Entities().Find(entityIds.front())->definition;
    create.sourceSpan = body.sourceSpan;
    failing.sequence.push_back({AlgorithmSemanticEffectBlock::StepKind::Effect, failing.effects.size()});
    failing.effects.push_back(create);
    AlgorithmSemanticContextEffects rejected;
    Check(ResolveContextSemanticEffects(failing, subject, catalog, rejected, report),
        "late runtime rejection fixture failed static resolution");
    const auto failed = runtime::LowerSemanticContextEffects(rejected, context);
    Check(!failed && failed.commands.empty() && failed.sourceSpan.begin.source == 901
            && !world.RngStreams().Find(stream),
        "late rejection leaked earlier structural commands or lost its source");
    for (std::uint32_t limit = 1; limit < 100; ++limit)
    {
        AlgorithmExecutionPolicy limitedPolicy;
        limitedPolicy.instructionBudget = limit;
        runtime::AlgorithmExecutionBudget tiny(limitedPolicy);
        runtime::SemanticEffectContext limited{world, catalog, tiny, world.Tick(),
            context.subject, context.roles};
        const auto result = runtime::LowerSemanticContextEffects(compiled, limited);
        Check(result ? result.commands.size() == 17 : result.commands.empty(),
            "budget interruption returned partial structural mutations");
    }
    context.tick = world.Tick() - 1;
    const auto regressed = runtime::LowerSemanticContextEffects(compiled, context);
    Check(!regressed && regressed.commands.empty(), "staged world accepted tick regression");
}

void CheckRelatedFieldQueries(
    const parser::ParserRegistry& parsers,
    const FrozenRuntimeCatalog& catalog,
    runtime::KernelRuntime& kernelRuntime,
    EntityTypeId nodeType,
    const std::vector<EntityId>& entityIds
)
{
    std::vector<AlgorithmSemanticQueryPredicate> predicates;
    if (parsers.All().empty() || !parsers.All().front().parseSource)
    {
        Check(false, "related field Query parser is not registered");
        return;
    }

    for (const auto* clause : {"related_rank = 4", "related_source_rank = 1", "not = { related_rank = 4 }"})
    {
        parser::DiagnosticBag diagnostics;
        parser::ParseArtifact artifact;
        const auto source = std::make_shared<const parser::SourceBuffer>(
            603, "sample/related.txt", "sample/related.txt",
            std::string("scene = { code = related gate = { ") + clause + " } }");

        if (!parsers.All().front().parseSource(source, diagnostics, artifact))
        {
            PrintParserDiagnostics(diagnostics, source->VirtualPath());
            Check(false, "related field source failed to parse");
            return;
        }
        const auto* document = artifact.As<std::shared_ptr<parser::NativeSourceDocument>>();
        std::vector<authoring::BoundNativeInteraction> bound;
        if (!document || !authoring::BindNativeSourceDocument(**document, bound, diagnostics)
            || !authoring::ResolveNativeInteractionPredicates(bound, catalog, diagnostics))
        {
            PrintParserDiagnostics(diagnostics, source->VirtualPath());
            Check(false, "related field predicate failed binding or Schema resolution");
            return;
        }
        predicates.push_back(*bound.front().fields[1].resolvedPredicate);
    }
    const auto link = StableRelationTypeId("dillen.test.query_scope_link");
    WorldTransaction add;
    add.commands.push_back(WorldCommand::AddRelation(link, entityIds.front(), entityIds.back()));
    if (!kernelRuntime.ApplyImmediate(add, 1))
    {
        Check(false, "related field authority fixture failed to add its relation");
        return;
    }
    AlgorithmExecutionPolicy policy;
    policy.instructionBudget = 128;
    const auto evaluate = [&](std::size_t predicate, std::optional<std::size_t> subject) {
        runtime::AlgorithmExecutionBudget budget(policy);
        runtime::SemanticQueryContext context{
            kernelRuntime.Query(), kernelRuntime.Snapshot(), catalog, budget
        };
        if (subject) context.subject = runtime::SemanticScopeSubject{
            AlgorithmSemanticScopeSubjectKind::Entity, nodeType.value, entityIds[*subject].value, {}};
        return runtime::EvaluateSemanticPredicate(predicates[predicate], context);
    };
    const auto relationCount = kernelRuntime.Query().Relations().Size();
    for (std::size_t index = 0; index < entityIds.size(); ++index)
    {
        Check(evaluate(0, index).outcome == (index == 0
                ? AlgorithmSemanticPredicateOutcome::Match : AlgorithmSemanticPredicateOutcome::NoMatch),
            "outgoing related field predicate read ROOT rather than the reached endpoint");
        Check(evaluate(1, index).outcome == (index + 1 == entityIds.size()
                ? AlgorithmSemanticPredicateOutcome::Match : AlgorithmSemanticPredicateOutcome::NoMatch),
            "incoming related field predicate followed the wrong authority direction");
        Check(evaluate(2, index).outcome == (index == 0
                ? AlgorithmSemanticPredicateOutcome::NoMatch : AlgorithmSemanticPredicateOutcome::Match),
            "negated related field predicate did not negate the complete membership test");
    }
    Check(evaluate(0, std::nullopt).outcome == AlgorithmSemanticPredicateOutcome::Missing
            && kernelRuntime.Query().Relations().Size() == relationCount,
        "related field query hid a missing subject or changed the authority");
    WorldTransaction remove;
    remove.commands.push_back(WorldCommand::RemoveRelation(StableRelationId(link, entityIds.front(), entityIds.back())));
    Check(static_cast<bool>(kernelRuntime.ApplyImmediate(remove, 1)), "related field fixture failed cleanup");
    Check(evaluate(0, 0).outcome == AlgorithmSemanticPredicateOutcome::NoMatch,
        "related field query retained a second copy of removed authority relations");
}

void CheckNativePredicateQuery(
    const FrozenRuntimeCatalog& catalog,
    runtime::KernelRuntime& kernelRuntime,
    const world::AuthoritativeWorld& world,
    EntityTypeId nodeType,
    const std::vector<EntityId>& entityIds
)
{
    parser::TemplateRegistry layoutTemplates;
    parser::ParserRegistry layoutParsers;
    if (!parser::RegisterSourceLayoutFrontend(layoutTemplates, layoutParsers))
    {
        Check(false, "native Query layout frontend did not register");
        return;
    }
    const auto* frontend = layoutParsers.Find(parser::kSourceLayoutParser);
    parser::DiagnosticBag diagnostics;
    parser::ParseArtifact layoutArtifact;
    const auto layoutSource = std::make_shared<const parser::SourceBuffer>(
        601, "sample/source_layout.dsource",
        "sample/source_layout.dsource", R"(source_layout = {
        binding = {
            name = sample.query pattern = sample/**/*.txt content_type = sample.query
            interaction = {
                item_path = scene identity = field:code
                subject_type = dillen.test.query_scope_node
                predicate = gate logical_all = and logical_any = or logical_not = not
                predicate = source_gate
                effect = action
                choice = option
                choice_identity = field:code
                choice_data = label
                context_role = {
                    name = source entity_type = dillen.test.query_scope_node
                    cardinality = zero_or_one missing = missing
                }
            }
            operator = {
                name = rank role = predicate argument_type = integer
                field_source = component component = dillen.test.query_scope_profile
                field = rank compare = source
            }
            operator = {
                name = minimum_rank role = predicate argument_type = integer
                field_source = component component = dillen.test.query_scope_profile
                field = rank compare = source assignment_compare = ge
            }
            operator = {
                name = related_rank role = predicate argument_type = integer
                operation = related_field relation = dillen.test.query_scope_link direction = outgoing
                field_source = component component = dillen.test.query_scope_profile
                field = rank compare = eq
            }
            operator = {
                name = related_source_rank role = predicate argument_type = integer
                operation = related_field relation = dillen.test.query_scope_link direction = incoming
                field_source = component component = dillen.test.query_scope_profile
                field = rank compare = eq
            }
            operator = {
                name = current_matches role = predicate_scope
                root = subject quantifier = exists
            }
            operator = {
                name = FROM role = predicate_scope
                root = role role_name = source quantifier = exists
            }
            operator = {
                name = FROM role = effect_scope root = role role_name = source
            }
            operator = {
                name = mark role = effect argument_type = integer
                operation = set_component_field component = dillen.test.query_scope_profile
                field = marked
            }
            operator = {
                name = marked role = predicate argument_type = integer
                field_source = component component = dillen.test.query_scope_profile
                field = marked compare = source
            }
            operator = { name = limit role = effect_filter }
        }
    })");
    if (!frontend || !frontend->parseSource
        || !frontend->parseSource(layoutSource, diagnostics, layoutArtifact))
    {
        PrintParserDiagnostics(diagnostics, layoutSource->VirtualPath());
        Check(false, "native Query layout failed to parse");
        return;
    }
    const auto* bindings = layoutArtifact.As<
        std::vector<parser::NativeSourceBinding>>();
    parser::TemplateRegistry templates;
    parser::ParserRegistry parsers;
    if (!bindings || !parser::RegisterNativeSourceBindings(
            *bindings, templates, parsers, diagnostics))
    {
        PrintParserDiagnostics(diagnostics, layoutSource->VirtualPath());
        Check(false, "native Query source frontend failed to register");
        return;
    }
    if (parsers.All().empty() || !parsers.All().front().parseSource)
    {
        Check(false, "native Query source parser is not registered");
        return;
    }
    const auto source = std::make_shared<const parser::SourceBuffer>(
        602, "sample/story.txt", "sample/story.txt",
        R"(scene = { code = test gate = {
            rank > 2
            or = { rank = 3 rank = 4 }
            not = { rank = 2 }
            current_matches = { rank > 2 }
            minimum_rank = 3
            minimum_rank < 5
            not = { minimum_rank < 3 }
        } source_gate = { FROM = { rank > 2 } }
        action = { mark = 2 FROM = { mark = 3 } mark = 4 }
        option = { code = go label = "Choose" limit = { marked = 4 }
            mark = 5 FROM = { limit = { marked = 3 } mark = 6 } }
        })");
    
    parser::ParseArtifact artifact;
    parser::DiagnosticBag parseDiagnostics;
    const auto& selectedParser = parsers.All().front();
    const bool parsed = selectedParser.parseSource(
        source, parseDiagnostics, artifact);

    if (!parsed || parseDiagnostics.HasErrors())
    {
        std::cerr << "[native query parser] parser=" << selectedParser.name
                  << " source=" << source->VirtualPath()
                  << " id=" << source->Id()
                  << " bytes=" << source->Bytes().size() << '\n';
        PrintParserDiagnostics(parseDiagnostics, source->VirtualPath());
        Check(false, "native Query document failed to parse");
        return;
    }

    const auto* document = artifact.As<std::shared_ptr<parser::NativeSourceDocument>>();
    std::vector<authoring::BoundNativeInteraction> interactions;
    if (!document || !authoring::BindNativeSourceDocument(
            **document, interactions, diagnostics)
        || interactions.size() != 1 || !interactions.front().subject
        || interactions.front().fields.size() != 5
        || !interactions.front().fields[1].predicate)
    {
        Check(false, "native Query leaves did not bind");
        return;
    }
    if (!authoring::ResolveNativeInteractionPredicates(
            interactions, catalog, diagnostics)
        || !interactions.front().fields[1].resolvedPredicate)
    {
        for (const auto& issue : diagnostics.All())
            std::cerr << issue.message << '\n';
        Check(false, "native Query predicate did not resolve against the Catalog");
        return;
    }
    const auto& interaction = interactions.front();
    const auto& predicate = *interaction.fields[1].predicate;
    auto resolved = *interaction.fields[1].resolvedPredicate;
    AlgorithmSemanticBuildReport report;
    auto effectInteractions = interactions;
    Check(authoring::ResolveNativeInteractionEffects(effectInteractions, catalog, diagnostics),
        "native Effect fields did not type-resolve against the Catalog");
    const auto& body = effectInteractions.front().fields[3].resolvedEffect;
    const auto& choice = effectInteractions.front().fields[4].resolvedEffect;
    Check(body && body->resolved && choice && choice->resolved
            && body->block.sequence.size() == 3
            && body->block.blocks.front().scope.contextRole
            && body->block.blocks.front().scope.roleSlot.value == 0
            && body->block.effects.front().resolved,
        "native body/choice Effect resolution lost order, roles or field slots");
    effectInteractions.front().fields[3].effect->effects.front().fieldName = "absent";
    parser::DiagnosticBag effectDiagnostics;
    Check(!authoring::ResolveNativeInteractionEffects(effectInteractions, catalog, effectDiagnostics)
            && !effectInteractions.front().fields[3].resolvedEffect
            && !effectInteractions.front().fields[4].resolvedEffect
            && !effectDiagnostics.All().empty()
            && effectDiagnostics.All().front().span.begin.source == 602,
        "invalid native Effect retained executable output or lost its source");
    AlgorithmExecutionPolicy policy;
    policy.instructionBudget = 128;
    for (std::size_t index = 0; index < entityIds.size(); ++index)
    {
        runtime::AlgorithmExecutionBudget budget(policy);
        runtime::SemanticQueryContext context{
            kernelRuntime.Query(), kernelRuntime.Snapshot(), catalog, budget
        };
        context.subject = runtime::SemanticScopeSubject{
            AlgorithmSemanticScopeSubjectKind::Entity,
            nodeType.value, entityIds[index].value, {}
        };
        const auto result = runtime::EvaluateSemanticPredicate(resolved, context);
        Check(result.outcome == (index >= 2
                ? AlgorithmSemanticPredicateOutcome::Match
                : AlgorithmSemanticPredicateOutcome::NoMatch),
            "native Query returned the wrong eligibility: " + result.message);
        Check(!result.budgetExceeded, "native Query unexpectedly exhausted its budget");
    }
    runtime::AlgorithmExecutionBudget budget(policy);
    runtime::SemanticQueryContext context{
        kernelRuntime.Query(), kernelRuntime.Snapshot(), catalog, budget
    };
    Check(runtime::EvaluateSemanticPredicate(resolved, context).outcome
            == AlgorithmSemanticPredicateOutcome::Missing,
        "native Query without an explicit subject did not report Missing");
    context.subject = runtime::SemanticScopeSubject{
        AlgorithmSemanticScopeSubjectKind::Entity, nodeType.value, 0, {}
    };
    Check(runtime::EvaluateSemanticPredicate(resolved, context).outcome
            == AlgorithmSemanticPredicateOutcome::Missing,
        "native Query accepted a subject absent from the snapshot");
    context.subject->id = entityIds.front().value;
    context.subject->type = StableEntityTypeId("sample.wrong").value;
    Check(runtime::EvaluateSemanticPredicate(resolved, context).outcome
            == AlgorithmSemanticPredicateOutcome::Fault,
        "native Query accepted a subject of the wrong type");
    context.subject->type = nodeType.value;
    const auto& rolePredicate = *interaction.fields[2].resolvedPredicate;
    Check(runtime::EvaluateSemanticPredicate(rolePredicate, context).outcome
            == AlgorithmSemanticPredicateOutcome::Missing,
        "omitted explicit role did not preserve Missing");
    context.roles = {std::vector<MechanismReference>{
        {MechanismReferenceKind::Entity, nodeType.value, entityIds.back().value}}};
    Check(runtime::EvaluateSemanticPredicate(rolePredicate, context).outcome
            == AlgorithmSemanticPredicateOutcome::Match,
        "FROM did not use the explicit source instead of ROOT");
    context.roles[0]->front().value = entityIds.front().value;
    Check(runtime::EvaluateSemanticPredicate(rolePredicate, context).outcome
            == AlgorithmSemanticPredicateOutcome::NoMatch,
        "source role field read did not change with the supplied source");
    context.roles[0]->push_back(context.roles[0]->front());
    Check(runtime::EvaluateSemanticPredicate(rolePredicate, context).outcome
            == AlgorithmSemanticPredicateOutcome::Fault,
        "source role silently accepted too many references");
    context.roles[0]->resize(1);
    context.roles[0]->front().type = StableEntityTypeId("sample.wrong").value;
    Check(runtime::EvaluateSemanticPredicate(rolePredicate, context).outcome
            == AlgorithmSemanticPredicateOutcome::Fault,
        "source role accepted a reference of the wrong type");
    context.roles[0]->front().type = nodeType.value;
    context.roles[0]->front().value = 0;
    Check(runtime::EvaluateSemanticPredicate(rolePredicate, context).outcome
            == AlgorithmSemanticPredicateOutcome::Missing,
        "dangling source role did not follow its missing policy");
    context.roles[0]->clear();
    Check(runtime::EvaluateSemanticPredicate(rolePredicate, context).outcome
            == AlgorithmSemanticPredicateOutcome::NoMatch,
        "present empty source role was confused with an omitted role");
    context.roles.clear();
    for (const auto missingPolicy : {AlgorithmSemanticRoleMissingPolicy::Empty,
            AlgorithmSemanticRoleMissingPolicy::Fault})
    {
        auto contract = *interaction.subject;
        contract.roles.front().missing = missingPolicy;
        AlgorithmSemanticQueryPredicate roleQuery;
        Check(ResolveQuerySemanticPredicate(*interaction.fields[2].predicate,
                contract, catalog, roleQuery, report),
            "explicit missing policy did not resolve");
        Check(runtime::EvaluateSemanticPredicate(roleQuery, context).outcome
                == (missingPolicy == AlgorithmSemanticRoleMissingPolicy::Empty
                    ? AlgorithmSemanticPredicateOutcome::NoMatch
                    : AlgorithmSemanticPredicateOutcome::Fault),
            "explicit role missing policy was not applied");
    }
    auto manyContract = *interaction.subject;
    manyContract.roles.front().schema.maximumCount.reset();
    AlgorithmSemanticScope roleScope;
    roleScope.root = AlgorithmSemanticScopeRootKind::Role;
    roleScope.role = "source";
    AlgorithmSemanticScope resolvedRole;
    std::uint32_t roleSlots = 0;
    Check(ResolveQuerySemanticScope(roleScope, manyContract, catalog,
            resolvedRole, roleSlots, report), "many source role did not resolve");
    context.roles = {std::vector<MechanismReference>{
        {MechanismReferenceKind::Entity, nodeType.value, entityIds.back().value},
        {MechanismReferenceKind::Entity, nodeType.value, entityIds.front().value},
        {MechanismReferenceKind::Entity, nodeType.value, entityIds.back().value}}};
    const auto roleValues = runtime::EvaluateSemanticScope(resolvedRole, roleSlots, context);
    Check(roleValues.status == runtime::SemanticScopeStatus::Ok
            && roleValues.values.size() == 2
            && roleValues.values[0].id < roleValues.values[1].id,
        "many source role did not use stable deduplicated iteration");
    context.roles.clear();
    auto invalidContract = *interaction.subject;
    invalidContract.roles.push_back(invalidContract.roles.front());
    Check(!ResolveQuerySemanticScope(roleScope, invalidContract, catalog,
            resolvedRole, roleSlots, report),
        "duplicate explicit role contract was accepted");
    roleScope.role = "undeclared";
    Check(!ResolveQuerySemanticScope(roleScope, *interaction.subject, catalog,
            resolvedRole, roleSlots, report),
        "undeclared explicit role was accepted");
    policy.instructionBudget = 1;
    runtime::AlgorithmExecutionBudget tiny(policy);
    runtime::SemanticQueryContext limited{
        kernelRuntime.Query(), kernelRuntime.Snapshot(), catalog, tiny
    };
    limited.subject = context.subject;
    const auto exhausted = runtime::EvaluateSemanticPredicate(resolved, limited);
    Check(exhausted.outcome == AlgorithmSemanticPredicateOutcome::Fault
            && exhausted.budgetExceeded,
        "native Query budget failure became ordinary ineligibility");
    auto invalid = predicate;
    invalid.children.front().left.nodes.back().fieldName = "absent";
    Check(!ResolveQuerySemanticPredicate(invalid, *interaction.subject,
            catalog, resolved, report) && !resolved.resolved
            && !report.issues.empty()
            && report.issues.front().sourceSpan.begin.source == 602,
        "native Query unresolved field lost its failure or source span");
    Check(runtime::EvaluateSemanticPredicate(resolved, context).outcome
            == AlgorithmSemanticPredicateOutcome::Fault,
        "unresolved native Query was executed");
    invalid = predicate;
    invalid.kind = AlgorithmSemanticPredicateKind::RngModuloEquals;
    Check(!ResolveQuerySemanticPredicate(invalid, *interaction.subject,
            catalog, resolved, report),
        "a read-only Query accepted an implicit RNG dependency");
    interactions.front().fields[1].predicate->children.front()
        .left.nodes.back().fieldName = "absent";
    Check(!authoring::ResolveNativeInteractionPredicates(
            interactions, catalog, diagnostics)
            && !interactions.front().fields[1].resolvedPredicate,
        "failed native predicate rebinding retained a previously executable Query");
    CheckRelatedFieldQueries(parsers, catalog, kernelRuntime, nodeType, entityIds);
    CheckContextEffectSequence(interaction, catalog, kernelRuntime, world, nodeType, entityIds);
}

}

namespace {

StaticDefinitionSchema ProjectionSchema()
{
    StaticDefinitionSchema schema;
    schema.canonicalName = "dillen.test.projected_record";
    schema.type = StableStaticDefinitionTypeId(schema.canonicalName);
    schema.version = 1;
    const auto field = [](const char* name, MechanismValueKind kind) {
        StaticDefinitionFieldSchema result;
        result.name = name;
        result.value.kind = kind;
        return result;
    };
    schema.fields = {field("count", MechanismValueKind::Integer),
        field("ratio", MechanismValueKind::Decimal), field("enabled", MechanismValueKind::Boolean),
        field("label", MechanismValueKind::String), field("absent", MechanismValueKind::Decimal)};
    for (std::size_t index = 0; index < 256; ++index)
    {
        auto unused = field("unused", MechanismValueKind::Integer);
        unused.name += std::to_string(index);
        schema.fields.push_back(std::move(unused));
    }
    auto defaulted = field("defaulted", MechanismValueKind::Integer);
    defaulted.defaultValue = MechanismValue(std::int64_t{9});
    schema.fields.push_back(defaulted);
    auto rows = field("rows", MechanismValueKind::List);
    rows.value.listElement = std::make_unique<StaticDefinitionValueSchema>();
    rows.value.listElement->kind = MechanismValueKind::Object;
    auto link = field("link", MechanismValueKind::Reference);
    link.value.referenceType = schema.type;
    rows.value.listElement->objectFields = {field("quantity", MechanismValueKind::Decimal), link};
    schema.fields.push_back(rows);
    auto wide = field("wide", MechanismValueKind::Object);
    for (std::size_t index = 0; index < 256; ++index)
    {
        auto member = field("member", MechanismValueKind::Integer);
        member.name += std::to_string(index);
        wide.value.objectFields.push_back(member);
    }
    schema.fields.push_back(wide);
    auto deep = field("deep", MechanismValueKind::List);
    auto* level = &deep.value;
    for (std::size_t depth = 0; depth < 64; ++depth)
    {
        level->kind = MechanismValueKind::List;
        level->listElement = std::make_unique<StaticDefinitionValueSchema>();
        level = level->listElement.get();
    }
    level->kind = MechanismValueKind::Integer;
    schema.fields.push_back(std::move(deep));
    return schema;
}

std::vector<StaticDefinition> ProjectionDefinitions()
{
    const auto type = StableStaticDefinitionTypeId("dillen.test.projected_record");
    const auto make = [&](const char* suffix, MechanismValue::Object fields) {
        StaticDefinition result;
        result.canonicalName = std::string("dillen.test.projection.") + suffix;
        result.type = type;
        result.id = StableStaticDefinitionId(type, result.canonicalName);
        result.schemaVersion = 1;
        result.source.sourceName = "semantic_query_scope_probe";
        result.fields = std::move(fields);
        return result;
    };
    const auto link = MechanismValue(MakeStaticDefinitionReference(type,
        StableStaticDefinitionId(type, "dillen.test.projection.basic")));
    MechanismValue::Object basic{
        {"count", MechanismValue(std::int64_t{3})}, {"ratio", MechanismValue(0.125)},
        {"enabled", MechanismValue(true)}, {"label", MechanismValue("kept")},
        {"rows", MechanismValue(MechanismValue::List{
            MechanismValue(MechanismValue::Object{{"quantity", MechanismValue(std::int64_t{-2})}, {"link", link}}),
            MechanismValue(MechanismValue::Object{{"quantity", MechanismValue(1.25)}, {"link", link}})})}};
    MechanismValue::Object wide;
    for (std::size_t index = 0; index < 256; ++index)
        wide.emplace("member" + std::to_string(index), MechanismValue(static_cast<std::int64_t>(index)));
    MechanismValue deep(std::int64_t{1});
    for (std::size_t depth = 0; depth < 64; ++depth)
        deep = MechanismValue(MechanismValue::List{std::move(deep)});
    MechanismValue::List many;
    for (std::int64_t index = 0; index < 512; ++index)
        many.emplace_back(MechanismValue::Object{{"quantity", MechanismValue(index)}, {"link", link}});
    return {make("basic", std::move(basic)),
        make("wide", {{"wide", MechanismValue(std::move(wide))}}),
        make("many", {{"rows", MechanismValue(std::move(many))}}),
        make("long", {{"label", MechanismValue(std::string(8192, 'x'))}}),
        make("overflow", {{"count", MechanismValue(std::numeric_limits<std::int64_t>::max())}}),
        make("range", {{"ratio", MechanismValue(1.0e16)}}),
        make("precision", {{"ratio", MechanismValue(0.123456)}}),
        make("deep", {{"deep", std::move(deep)}})};
}

bool ParseProjectionExpression(const std::string& expression, AlgorithmSemanticExpression& output)
{
    parser::SourceBuffer source(811, "projection.dalgorithm", "projection.dalgorithm",
        "algorithm_descriptor = { name = dillen.test.projection version = 1 backend = declarative "
        "entry_points = { tick } semantic_program = { tick = { effect_block = { "
        "scope = { root = subject } effects = { set_component_field = { "
        "component = dillen.test.query_scope_profile field = projected value = " + expression + " } } } } } }");
    parser::DiagnosticBag diagnostics;
    parser::ParserCursor cursor(source, diagnostics);
    parser::ParseArtifact artifact;
    if (!authoring::ParseAlgorithmDescriptor(cursor, artifact) || diagnostics.HasErrors()) return false;
    const auto* document = artifact.As<authoring::AlgorithmDescriptorDocument>();
    if (!document || !document->value.semanticProgram) return false;
    output = *document->value.semanticProgram->stages.begin()->second.front().effectBlock.effects.front().operand;
    return true;
}

void CheckCollectAggregate(const FrozenRuntimeCatalog& catalog, runtime::KernelRuntime& kernelRuntime,
    const world::AuthoritativeWorld& world, EntityTypeId nodeType, EntityId entity)
{
    AlgorithmSemanticQuerySubject subject;
    subject.referenceType = nodeType.value;
    const std::string scope = "scope = { root = collection name = item collection = "
        "{ integer_range = { begin = 0 end = 128 } } } ";
    const std::string value = "{ object = { field = { name = ordinal value = "
        "{ object_get = { object = { scope_value = item } key = value value_kind = integer } } } "
        "field = { name = marker value = kept } } }";
    const std::string text = "{ aggregate = { " + scope + "reduce = collect missing = fault value = " + value + " } }";
    const auto compile = [&](const std::string& source, AlgorithmSemanticQueryExpression& compiled) {
        AlgorithmSemanticExpression expression;
        AlgorithmSemanticBuildReport report;
        return ParseProjectionExpression(source, expression)
            && ResolveQuerySemanticExpression(expression, subject, catalog, compiled, report);
    };
    const auto evaluate = [&](const AlgorithmSemanticQueryExpression& compiled, std::uint32_t work = 4096) {
        AlgorithmExecutionPolicy policy;
        policy.instructionBudget = work;
        runtime::AlgorithmExecutionBudget budget(policy);
        runtime::SemanticQueryContext context{kernelRuntime.Query(), kernelRuntime.Snapshot(), catalog, budget};
        context.subject = runtime::SemanticScopeSubject{AlgorithmSemanticScopeSubjectKind::Entity,
            nodeType.value, entity.value, {}};
        return runtime::EvaluateSemanticExpression(compiled, context);
    };
    AlgorithmSemanticQueryExpression compiled;
    if (!compile(text, compiled))
    {
        Check(false, "collect aggregate did not parse/resolve");
        return;
    }
    for (const auto& test : std::vector<std::pair<std::string, std::int64_t>>{
        {"{ binary = { left = 9007199254740991 op = add right = 2 } }", 9007199254740993LL},
        {"{ binary = { left = 140737488355327 op = mul right = 32768 } }", 4611686018427355136LL},
        {"{ binary = { left = -9223372036854775808 op = mul right = 1 } }", INT64_MIN},
        {"{ aggregate = { scope = { root = collection name = item collection = { integer_range = { begin = 0 end = 2 } } } reduce = sum value = 4503599627370497 } }", 9007199254740994LL},
        {"{ aggregate = { scope = { root = subject where = { compare = { left = 9007199254740993 op = gt right = 9007199254740992 } } } reduce = count } }", 1}})
    {
        AlgorithmSemanticQueryExpression numeric;
        Check(compile(test.first, numeric) && evaluate(numeric).value == MechanismValue(test.second),
            "Integer arithmetic lost its full int64 range: " + test.first);
    }
    for (const auto& source : {
        "{ binary = { left = 9223372036854775807 op = add right = 1 } }",
        "{ binary = { left = -9223372036854775808 op = mul right = -1 } }",
        "{ binary = { left = 9223372036854775807 op = mul right = 2 } }",
        "{ aggregate = { scope = { root = collection name = item collection = { integer_range = { begin = 0 end = 2 } } } reduce = sum value = 9223372036854775807 } }"})
    {
        AlgorithmSemanticQueryExpression numeric;
        Check(compile(source, numeric) && evaluate(numeric).status == runtime::SemanticExpressionStatus::Fault,
            "Integer overflow was accepted");
    }
    const auto extremumSource = [](const std::string& items, const std::string& reducer,
        const std::string& kind, const std::string& missingPolicy = "fault", const std::string& key = "value") {
        return "{ aggregate = { scope = { root = collection name = item collection = { list = { "
            + items + " } } } reduce = " + reducer + " missing = " + missingPolicy
            + " value = { object_get = { object = { scope_value = item } key = " + key
            + " value_kind = " + kind + " } } } }";
    };
    for (const std::string reducer : {"min", "max"})
    {
        const bool minimum = reducer == "min";
        const std::string utf8 = "\xC3\xA9";
        for (const auto& sample : std::vector<std::pair<std::string, std::string>>{
            {R"(item = "path/z" item = "path/a" item = "path/z")", minimum ? "path/a" : "path/z"},
            {R"(item = "path/a" item = "path/z")", minimum ? "path/a" : "path/z"},
            {R"(item = "a" item = "aa")", minimum ? "a" : "aa"},
            {R"(item = "" item = "a")", minimum ? "" : "a"},
            {"item = \"z\" item = \"" + utf8 + "\"", minimum ? "z" : utf8}})
        {
            AlgorithmSemanticQueryExpression extremum;
            const bool resolved = compile(extremumSource(sample.first, reducer, "string"), extremum);
            Check(resolved, "String " + reducer + " aggregate did not parse/resolve");
            if (!resolved) continue;
            const auto result = evaluate(extremum);
            Check(extremum.expression.nodes[extremum.expression.root].type.valueKind == MechanismValueKind::String
                && result.status == runtime::SemanticExpressionStatus::Ok
                && result.value == MechanismValue(sample.second),
                "String " + reducer + " lost its type, source-order independence or unsigned UTF-8 byte order");
        }
        for (const std::string missingPolicy : {"fault", "skip"})
        {
            AlgorithmSemanticQueryExpression emptyExtremum;
            const bool emptyResolved = compile(extremumSource("", reducer, "string", missingPolicy), emptyExtremum);
            Check(emptyResolved, "empty String aggregate did not resolve");
            if (!emptyResolved) continue;
            const auto emptyResult = evaluate(emptyExtremum);
            Check(emptyResult.status == runtime::SemanticExpressionStatus::Empty
                && emptyResult.value.Kind() == MechanismValueKind::Null,
                "empty String aggregate returned a fabricated empty String");
            AlgorithmSemanticQueryExpression missingExtremum;
            const bool missingResolved = compile(
                extremumSource(R"(item = "path/a")", reducer, "string", missingPolicy, "absent"), missingExtremum);
            Check(missingResolved, "missing String aggregate did not resolve");
            if (!missingResolved) continue;
            const auto missingResult = evaluate(missingExtremum);
            Check(missingResult.status == (missingPolicy == "skip" ? runtime::SemanticExpressionStatus::Empty
                : runtime::SemanticExpressionStatus::Fault) && missingResult.value.Kind() == MechanismValueKind::Null,
                "String aggregate changed missing=skip/fault behavior");
        }
        for (const std::string kind : {"string", "integer"})
            for (const auto* items : {R"(item = "path/a" item = 7)", R"(item = 7 item = "path/a")"})
            {
                AlgorithmSemanticQueryExpression mixedExtremum;
                const bool mixedResolved = compile(extremumSource(items, reducer, kind, "skip"), mixedExtremum);
                Check(mixedResolved, "mixed aggregate failed before runtime member validation");
                if (!mixedResolved) continue;
                const auto mixed = evaluate(mixedExtremum);
                Check(mixed.status == runtime::SemanticExpressionStatus::Fault
                    && mixed.value.Kind() == MechanismValueKind::Null,
                    "aggregate coerced/skipped mixed String/numeric members or returned a partial extremum");
            }
        AlgorithmSemanticQueryExpression integerExtremum, decimalExtremum, invalidExtremum;
        Check(compile(extremumSource("item = -9223372036854775808 item = 9223372036854775807",
            reducer, "integer"), integerExtremum)
            && evaluate(integerExtremum).value == MechanismValue(minimum ? INT64_MIN : INT64_MAX),
            "String aggregate support changed full-range Integer min/max");
        Check(compile(extremumSource("item = 1.5 item = -2.25", reducer, "decimal"), decimalExtremum)
            && evaluate(decimalExtremum).value == MechanismValue(minimum ? -2.25 : 1.5),
            "String aggregate support changed Decimal min/max");
        Check(!compile(extremumSource("item = yes item = no", reducer, "boolean"), invalidExtremum),
            "min/max incorrectly accepted Boolean values");
    }
    AlgorithmSemanticQueryExpression invalidStringSum;
    Check(!compile(extremumSource(R"(item = "path/a")", "sum", "string"), invalidStringSum),
        "String aggregate support incorrectly enabled String sum");
    MechanismValue::List expected;
    for (std::int64_t ordinal = 0; ordinal < 128; ++ordinal)
        expected.emplace_back(MechanismValue::Object{{"ordinal", MechanismValue(ordinal)}, {"marker", MechanismValue("kept")}});
    const auto collected = evaluate(compiled);
    Check(collected.status == runtime::SemanticExpressionStatus::Ok && collected.value == MechanismValue(expected),
        "collect failed its linear budget, structured values or stable order");
    const auto starved = evaluate(compiled, 128);
    Check(starved.status == runtime::SemanticExpressionStatus::Fault && starved.budgetExceeded
        && starved.value.Kind() == MechanismValueKind::Null, "collect budget interruption returned a prefix");
    AlgorithmSemanticQueryExpression empty;
    Check(compile("{ aggregate = { scope = { root = collection name = item collection = { list = {} } } "
        "reduce = collect value = { scope_value = item } } }", empty)
        && evaluate(empty).value == MechanismValue(MechanismValue::List{}), "empty collect did not return an empty List");
    AlgorithmSemanticExpression exact;
    AlgorithmSemanticExpressionNode selectedValue;
    selectedValue.kind = AlgorithmSemanticExpressionKind::ScopeValue;
    selectedValue.contextName = "selected";
    AlgorithmSemanticExpression selectedExpression;
    selectedExpression.nodes.push_back(selectedValue);
    selectedExpression.root = 0;
    AlgorithmSemanticExpressionNode exactCollect;
    exactCollect.kind = AlgorithmSemanticExpressionKind::Aggregate;
    exactCollect.aggregate = std::make_shared<AlgorithmSemanticAggregate>();
    exactCollect.aggregate->scope.root = AlgorithmSemanticScopeRootKind::EntityType;
    exactCollect.aggregate->scope.queryType = nodeType.value;
    exactCollect.aggregate->scope.name = "selected";
    exactCollect.aggregate->reducer = AlgorithmReduce::Collect;
    exactCollect.aggregate->value = selectedExpression;
    const MechanismValue selectedReference(MechanismReference{MechanismReferenceKind::Entity, nodeType.value, entity.value});
    AlgorithmSemanticPredicate exactPredicate;
    exactPredicate.kind = AlgorithmSemanticPredicateKind::Compare;
    exactPredicate.compare = AlgorithmCompareOperator::Equal;
    exactPredicate.left = selectedExpression;
    exactPredicate.right = Constant(selectedReference);
    exactCollect.aggregate->scope.predicates.push_back(exactPredicate);
    exact.nodes.push_back(exactCollect);
    exact.root = 0;
    AlgorithmSemanticQueryExpression exactCompiled;
    AlgorithmSemanticBuildReport exactReport;
    Check(ResolveQuerySemanticExpression(exact, subject, catalog, exactCompiled, exactReport)
        && evaluate(exactCompiled).value == MechanismValue(MechanismValue::List{selectedReference}),
        "exact typed Entity selection did not retain its matching reference");
    std::swap(exact.nodes[0].aggregate->scope.predicates[0].left, exact.nodes[0].aggregate->scope.predicates[0].right);
    Check(ResolveQuerySemanticExpression(exact, subject, catalog, exactCompiled, exactReport)
        && evaluate(exactCompiled).value == MechanismValue(MechanismValue::List{selectedReference}),
        "exact typed Entity selection depends on comparison direction");
    exact.nodes[0].aggregate->scope.predicates[0].left = Constant(MechanismValue(MechanismReference{
        MechanismReferenceKind::Entity, nodeType.value, 0}));
    Check(ResolveQuerySemanticExpression(exact, subject, catalog, exactCompiled, exactReport)
        && evaluate(exactCompiled).value == MechanismValue(MechanismValue::List{}),
        "exact typed Entity selection fabricated a missing Entity");
    const std::string missing = "{ object_get = { object = { object = {} } key = absent value_kind = integer } }";
    AlgorithmSemanticQueryExpression missingFault, missingSkip;
    Check(compile("{ aggregate = { " + scope + "reduce = collect missing = fault value = " + missing + " } }", missingFault)
        && evaluate(missingFault).status == runtime::SemanticExpressionStatus::Fault,
        "collect missing=fault silently skipped a missing item");
    Check(compile("{ aggregate = { " + scope + "reduce = collect missing = skip value = " + missing + " } }", missingSkip)
        && evaluate(missingSkip).value == MechanismValue(MechanismValue::List{}),
        "collect missing=skip retained an absent item");
    AlgorithmSemanticExpression malformed;
    Check(!ParseProjectionExpression("{ aggregate = { " + scope + "reduce = collect } }", malformed),
        "collect without a projection was accepted");
    AlgorithmSemanticExpression authored;
    Check(ParseProjectionExpression(text, authored), "collect clone source did not parse");
    AlgorithmSemanticQueryExpression first, second;
    AlgorithmSemanticBuildReport report;
    Check(ResolveQuerySemanticExpression(authored, subject, catalog, first, report)
        && ResolveQuerySemanticExpression(authored, subject, catalog, second, report), "collect clone did not resolve");
    Check(authored.nodes[authored.root].aggregate != first.expression.nodes[first.expression.root].aggregate
        && first.expression.nodes[first.expression.root].aggregate != second.expression.nodes[second.expression.root].aggregate,
        "collect resolution shares a mutable aggregate with another compilation");
    AlgorithmSemanticExpression stagedProjection;
    Check(ParseProjectionExpression("{ object = { field = { name = items value = { aggregate = { "
        "scope = { root = subject name = selected } reduce = collect value = { field = { source = component "
        "component = dillen.test.query_scope_profile name = rank context = selected } } } } } } }", stagedProjection),
        "staged collect did not parse");
    AlgorithmSemanticEffectBlock block;
    block.scope.root = AlgorithmSemanticScopeRootKind::Subject;
    AlgorithmSemanticEffect write;
    write.kind = AlgorithmSemanticEffectKind::SetComponentField;
    write.component = StableComponentTypeId("dillen.test.query_scope_profile");
    write.fieldName = "rank";
    write.operand = Constant(MechanismValue(std::int64_t{7}));
    block.effects.push_back(write);
    write.fieldName = "projected";
    write.operand = stagedProjection;
    block.effects.push_back(write);
    AlgorithmSemanticContextEffects effects;
    Check(ResolveContextSemanticEffects(block, subject, catalog, effects, report), "staged collect failed resolution");
    AlgorithmExecutionPolicy policy;
    policy.instructionBudget = 4096;
    runtime::AlgorithmExecutionBudget budget(policy);
    runtime::SemanticEffectContext context{world, catalog, budget, world.Tick(),
        runtime::SemanticScopeSubject{AlgorithmSemanticScopeSubjectKind::Entity, nodeType.value, entity.value, {}}, {}};
    const auto revision = world.Revision();
    const auto lowered = runtime::LowerSemanticContextEffects(effects, context);
    const auto* projected = lowered.commands.size() == 2
        ? std::get_if<ComponentSetFieldCommand>(&lowered.commands.back().payload) : nullptr;
    Check(lowered && projected && projected->value == MechanismValue(MechanismValue::Object{
        {"items", MechanismValue(MechanismValue::List{MechanismValue(std::int64_t{7})})}})
        && world.Revision() == revision, "collect missed staged writes or mutated the live world during lowering");
    const auto fingerprint = [&](const std::string& source) {
        source::SourceMap map;
        Check(map.RegisterDocument({811, source::SourceDocumentKind::Authored, "collect.dalgorithm", "collect",
            source::ComputeSourceContentDigest(source), static_cast<std::uint64_t>(source.size())})
            == source::SourceDocumentRegisterResult::Added, "collect source registration failed");
        SourceLock lock;
        std::string message;
        Check(SourceLockBuilder{}.Build({}, lock, message, &map), "collect Source Lock failed");
        RulesetDefinition ruleset;
        ruleset.canonicalName = "dillen.test.collect_lock";
        ruleset.id = StableRulesetId(ruleset.canonicalName);
        ruleset.version = 1;
        return ComputeRulesetFingerprint(ruleset, catalog.LockedPackages(), lock);
    };
    Check(fingerprint(text) != fingerprint("{ aggregate = { " + scope + "reduce = count } }")
        && fingerprint(text) != fingerprint("{ aggregate = { " + scope + "reduce = collect missing = skip value = " + value + " } }"),
        "collect reducer or missing policy was absent from the Source Lock");
}

// A typed root whose only condition is "this candidate equals one value" is
// answered by lookup rather than by comparing every candidate. The shortcut is
// only allowed to be faster: answer, instructions charged and the point where
// a short budget fails must all be the walk's. Each control variant appends an
// always-true condition, which defeats the shortcut and adds a known cost that
// only the matching candidate pays -- so the walk itself is the reference.
void CheckIdentityLookups(const FrozenRuntimeCatalog& catalog, runtime::KernelRuntime& kernelRuntime,
    EntityTypeId nodeType, ComponentTypeId profileType, const std::vector<EntityId>& entities)
{
    AlgorithmSemanticQuerySubject subject;
    subject.referenceType = nodeType.value;
    const runtime::SemanticScopeSubject rootSubject{
        AlgorithmSemanticScopeSubjectKind::Entity, nodeType.value, entities.front().value, {}};
    const auto self = [] {
        AlgorithmSemanticExpression expression;
        AlgorithmSemanticExpressionNode node;
        node.kind = AlgorithmSemanticExpressionKind::ScopeValue;
        node.contextName = "candidate";
        expression.nodes.push_back(std::move(node));
        expression.root = 0;
        return expression;
    }();
    const auto compare = [](AlgorithmSemanticExpression left, AlgorithmSemanticExpression right) {
        AlgorithmSemanticPredicate predicate;
        predicate.kind = AlgorithmSemanticPredicateKind::Compare;
        predicate.compare = AlgorithmCompareOperator::Equal;
        predicate.left = std::move(left);
        predicate.right = std::move(right);
        return predicate;
    };
    const auto one = [] { return Constant(MechanismValue(std::int64_t{1})); };
    const auto build = [&](AlgorithmSemanticScopeRootKind root, const MechanismValue& target,
                           bool where, bool selfOnLeft, bool control) {
        AlgorithmSemanticScope scope;
        scope.root = root;
        scope.name = "candidate";
        if (root == AlgorithmSemanticScopeRootKind::StaticDefinitionType)
            scope.staticDefinitionType = StableStaticDefinitionTypeId("dillen.test.projected_record");
        else
            scope.queryType = root == AlgorithmSemanticScopeRootKind::EntityType ? nodeType.value : profileType.value;
        auto identity = selfOnLeft ? compare(self, Constant(target)) : compare(Constant(target), self);
        if (where)
        {
            scope.predicates.push_back(std::move(identity));
            if (control) scope.predicates.push_back(compare(one(), one()));
        }
        else
        {
            scope.filters.push_back({identity.left, identity.right, AlgorithmCompareOperator::Equal, {}});
            if (control) scope.filters.push_back({one(), one(), AlgorithmCompareOperator::Equal, {}});
        }
        return scope;
    };
    struct Outcome
    {
        runtime::SemanticScopeResult result;
        runtime::AlgorithmBudgetReport budget;
    };
    const auto evaluate = [&](const AlgorithmSemanticScope& authored, std::uint32_t work) {
        AlgorithmSemanticScope resolved;
        std::uint32_t slots = 0;
        AlgorithmSemanticBuildReport report;
        if (!ResolveQuerySemanticScope(authored, subject, catalog, resolved, slots, report))
        {
            Check(false, "identity Scope failed type resolution");
            return Outcome{};
        }
        AlgorithmExecutionPolicy policy;
        policy.instructionBudget = work;
        runtime::AlgorithmExecutionBudget budget(policy);
        runtime::SemanticQueryContext context{kernelRuntime.Query(), kernelRuntime.Snapshot(), catalog, budget};
        context.subject = rootSubject;
        Outcome outcome{runtime::EvaluateSemanticScope(resolved, slots, context), {}};
        outcome.budget = budget.Report();
        return outcome;
    };
    // The same lookup inside an Aggregate, whose frame checkpoint makes the
    // walk charge one more instruction for saving the Scope's frame.
    const auto evaluateCount = [&](const AlgorithmSemanticScope& scope, std::uint32_t work) {
        AlgorithmSemanticExpression expression;
        AlgorithmSemanticExpressionNode count;
        count.kind = AlgorithmSemanticExpressionKind::Aggregate;
        count.aggregate = std::make_shared<AlgorithmSemanticAggregate>();
        count.aggregate->scope = scope;
        count.aggregate->reducer = AlgorithmReduce::Count;
        expression.nodes.push_back(std::move(count));
        expression.root = 0;
        AlgorithmSemanticQueryExpression compiled;
        AlgorithmSemanticBuildReport report;
        if (!ResolveQuerySemanticExpression(expression, subject, catalog, compiled, report))
        {
            Check(false, "identity count failed type resolution");
            return std::make_pair(runtime::SemanticExpressionResult{}, runtime::AlgorithmBudgetReport{});
        }
        AlgorithmExecutionPolicy policy;
        policy.instructionBudget = work;
        runtime::AlgorithmExecutionBudget budget(policy);
        runtime::SemanticQueryContext context{kernelRuntime.Query(), kernelRuntime.Snapshot(), catalog, budget};
        context.subject = rootSubject;
        auto result = runtime::EvaluateSemanticExpression(compiled, context);
        return std::make_pair(std::move(result), budget.Report());
    };
    const auto recordType = StableStaticDefinitionTypeId("dillen.test.projected_record");
    const auto entity = [&](std::uint64_t id) {
        return MechanismValue(MechanismReference{MechanismReferenceKind::Entity, nodeType.value, id});
    };
    const auto record = [&](const char* name) {
        return MechanismValue(MakeStaticDefinitionReference(recordType,
            StableStaticDefinitionId(recordType, std::string("dillen.test.projection.") + name)));
    };
    struct Target
    {
        AlgorithmSemanticScopeRootKind root;
        MechanismValue value;
        bool matches;
        // `where` compares are type-checked when they resolve; filters are
        // not, so only a filter can carry a reference of another type.
        bool sameType;
        std::string label;
    };
    std::vector<Target> targets;
    for (const auto root : {AlgorithmSemanticScopeRootKind::EntityType, AlgorithmSemanticScopeRootKind::ComponentOwners})
    {
        const std::string name = root == AlgorithmSemanticScopeRootKind::EntityType ? "entity_type" : "component_owners";
        targets.push_back({root, entity(entities.front().value), true, true, name + " first"});
        targets.push_back({root, entity(entities[2].value), true, true, name + " middle"});
        targets.push_back({root, entity(entities.back().value), true, true, name + " last"});
        targets.push_back({root, entity(0), false, true, name + " absent"});
        targets.push_back({root, MechanismValue(MechanismReference{MechanismReferenceKind::Entity,
            nodeType.value + 1, entities[1].value}), false, false, name + " mistyped reference"});
        targets.push_back({root, record("basic"), false, false, name + " other reference kind"});
    }
    const auto definitions = AlgorithmSemanticScopeRootKind::StaticDefinitionType;
    targets.push_back({definitions, record("basic"), true, true, "static_definition_type basic"});
    targets.push_back({definitions, record("deep"), true, true, "static_definition_type deep"});
    targets.push_back({definitions, entity(entities.front().value), false, false,
        "static_definition_type entity reference"});
    for (const auto& target : targets)
        for (const bool where : {false, true})
            for (const bool selfOnLeft : {true, false})
            {
                if (where && !target.sameType) continue;
                const std::string label = target.label + (where ? " where" : " filter")
                    + (selfOnLeft ? " self-left" : " self-right");
                const auto identity = build(target.root, target.value, where, selfOnLeft, false);
                const auto control = build(target.root, target.value, where, selfOnLeft, true);
                const auto fast = evaluate(identity, 1u << 20);
                const auto walked = evaluate(control, 1u << 20);
                const auto expected = target.matches ? runtime::SemanticScopeStatus::Ok : runtime::SemanticScopeStatus::Empty;
                Check(fast.result.status == expected && walked.result.status == expected,
                    label + " changed its outcome: " + fast.result.message + walked.result.message);
                Check(fast.result.values.size() == (target.matches ? 1u : 0u)
                        && walked.result.values.size() == fast.result.values.size()
                        && (!target.matches || (fast.result.values.front().id == walked.result.values.front().id
                            && fast.result.values.front().type == walked.result.values.front().type
                            && fast.result.values.front().kind == walked.result.values.front().kind)),
                    label + " selected a different subject than the walk");
                const std::uint64_t extra = target.matches ? (where ? 3 : 2) : 0;
                Check(walked.budget.instructionsConsumed == fast.budget.instructionsConsumed + extra,
                    label + " charged " + std::to_string(fast.budget.instructionsConsumed)
                        + " instructions; the walk charges " + std::to_string(walked.budget.instructionsConsumed - extra));
                const auto exact = static_cast<std::uint32_t>(fast.budget.instructionsConsumed);
                const auto enough = evaluate(identity, exact);
                const auto shortBy = evaluate(identity, exact - 1);
                Check(enough.result.status == expected && enough.budget.instructionsConsumed == exact,
                    label + " failed with exactly the walk's budget");
                Check(shortBy.result.status == runtime::SemanticScopeStatus::BudgetExceeded && shortBy.result.values.empty(),
                    label + " did not fail like the walk one instruction short");
                const auto [counted, countBudget] = evaluateCount(identity, 1u << 20);
                const auto [controlCount, controlBudget] = evaluateCount(control, 1u << 20);
                Check(counted.status == runtime::SemanticExpressionStatus::Ok
                        && counted.value == MechanismValue(static_cast<std::int64_t>(target.matches ? 1 : 0))
                        && controlCount.value == counted.value,
                    label + " counted differently inside an Aggregate");
                Check(controlBudget.instructionsConsumed == countBudget.instructionsConsumed + extra,
                    label + " charged a different frame-checkpoint cost than the walk");
            }
    // A compared value the walk cannot compare with a reference faults on its
    // first candidate; the lookup must not turn that into an empty answer.
    auto numeric = build(AlgorithmSemanticScopeRootKind::EntityType, MechanismValue(std::int64_t{5}), false, true, false);
    Check(evaluate(numeric, 1u << 20).result.status == runtime::SemanticScopeStatus::Fault,
        "identity lookup hid the fault of an undefined comparison");
}

AlgorithmSemanticExpression ContextConditionExpression(const std::string& identity,
    const std::string& predicate = {}, const std::string& roles = {})
{
    AlgorithmSemanticExpression expression;
    Check(ParseProjectionExpression("{ context_condition = { namespace = dillen.test.conditions identity = "
        + identity + " subject = { scope_value = { } } "
        + (predicate.empty() ? std::string{} : "predicate = " + predicate) + " " + roles + " } }", expression),
        "context_condition expression did not parse");
    return expression;
}

AlgorithmSemanticPredicate ContextConditionPredicate(const std::string& identity,
    const std::string& predicate = {})
{
    AlgorithmSemanticPredicate result;
    result.kind = AlgorithmSemanticPredicateKind::Compare;
    result.left = ContextConditionExpression(identity, predicate);
    result.right = Constant(MechanismValue(true));
    return result;
}

std::vector<ContextProgramDefinition> ContextConditions(EntityTypeId type, ComponentTypeId component)
{
    ContextProgramDefinition ready;
    ready.canonicalName = "dillen.test.conditions::ready";
    ready.id = StableContextProgramId(ready.canonicalName);
    ready.subject.referenceType = type.value;
    ready.precondition.kind = AlgorithmSemanticPredicateKind::Compare;
    ready.precondition.left = CurrentComponentField(component, "rank");
    ready.precondition.right = Constant(MechanismValue(std::int64_t{0}));
    ready.precondition.compare = AlgorithmCompareOperator::Greater;
    ready.entries.emplace_back();
    ready.entries.front().effects.scope.root = AlgorithmSemanticScopeRootKind::Subject;
    ContextProgramDefinition::Predicate changed;
    changed.name = "changed";
    changed.id = StableContextPredicateId(ready.id, changed.name);
    changed.predicate.kind = AlgorithmSemanticPredicateKind::Compare;
    changed.predicate.left = CurrentComponentField(component, "marked");
    changed.predicate.right = Constant(MechanismValue(std::int64_t{9}));
    ready.predicates.push_back(changed);
    ContextProgramDefinition::Predicate nested;
    nested.name = "nested";
    nested.id = StableContextPredicateId(ready.id, nested.name);
    nested.predicate = ContextConditionPredicate("ready", "changed");
    ready.predicates.push_back(nested);
    ContextProgramDefinition::Predicate missing;
    missing.name = "missing";
    missing.id = StableContextPredicateId(ready.id, missing.name);
    missing.predicate.kind = AlgorithmSemanticPredicateKind::Compare;
    missing.predicate.left = CurrentComponentField(component, "definition_target");
    missing.predicate.right = missing.predicate.left;
    ready.predicates.push_back(missing);
    ContextProgramDefinition::Predicate empty;
    empty.name = "empty";
    empty.id = StableContextPredicateId(ready.id, empty.name);
    empty.predicate.kind = AlgorithmSemanticPredicateKind::Compare;
    AlgorithmSemanticExpressionNode aggregate;
    aggregate.kind = AlgorithmSemanticExpressionKind::Aggregate;
    aggregate.aggregate = std::make_shared<AlgorithmSemanticAggregate>();
    aggregate.aggregate->scope.root = AlgorithmSemanticScopeRootKind::EntityType;
    aggregate.aggregate->scope.queryType = type.value;
    AlgorithmSemanticPredicate exclude;
    exclude.kind = AlgorithmSemanticPredicateKind::Literal;
    exclude.literal = false;
    aggregate.aggregate->scope.predicates.push_back(exclude);
    aggregate.aggregate->value = CurrentComponentField(component, "rank");
    aggregate.aggregate->reducer = AlgorithmReduce::Minimum;
    empty.predicate.left.nodes.push_back(aggregate);
    empty.predicate.left.root = 0;
    empty.predicate.right = Constant(MechanismValue(std::int64_t{0}));
    ready.predicates.push_back(empty);
    ContextProgramDefinition::Predicate faulty;
    faulty.name = "faulty";
    faulty.id = StableContextPredicateId(ready.id, faulty.name);
    faulty.predicate = ContextConditionPredicate("absent");
    auto& faultSpan = faulty.predicate.left.nodes[faulty.predicate.left.root].sourceSpan;
    faultSpan.begin.source = 812;
    faultSpan.end.source = 812;
    ready.predicates.push_back(faulty);
    ContextProgramDefinition cycle;
    cycle.canonicalName = "dillen.test.conditions::cycle";
    cycle.id = StableContextProgramId(cycle.canonicalName);
    cycle.subject = ready.subject;
    cycle.precondition = ContextConditionPredicate("cycle");
    cycle.entries = ready.entries;
    ContextProgramDefinition role;
    role.canonicalName = "dillen.test.conditions::role";
    role.id = StableContextProgramId(role.canonicalName);
    role.subject = ready.subject;
    AlgorithmSemanticContextRole observer;
    observer.schema.name = "observer";
    observer.schema.referenceKind = MechanismReferenceKind::Entity;
    observer.schema.referenceType = type.value;
    observer.schema.minimumCount = 1;
    observer.schema.maximumCount = 1;
    observer.missing = AlgorithmSemanticRoleMissingPolicy::Fault;
    role.subject.roles.push_back(observer);
    role.precondition.kind = AlgorithmSemanticPredicateKind::Exists;
    role.precondition.scope.emplace();
    role.precondition.scope->root = AlgorithmSemanticScopeRootKind::Role;
    role.precondition.scope->role = "observer";
    AlgorithmSemanticPredicate yes;
    yes.kind = AlgorithmSemanticPredicateKind::Literal;
    yes.literal = true;
    role.precondition.children.push_back(yes);
    role.entries = ready.entries;
    ContextProgramDefinition optional = role;
    optional.canonicalName = "dillen.test.conditions::optional";
    optional.id = StableContextProgramId(optional.canonicalName);
    optional.subject.roles.front().missing = AlgorithmSemanticRoleMissingPolicy::Missing;
    ContextProgramDefinition invoked = role;
    invoked.canonicalName = "dillen.test.conditions::invoked";
    invoked.id = StableContextProgramId(invoked.canonicalName);
    invoked.precondition = changed.predicate;
    AlgorithmSemanticEffect write;
    write.kind = AlgorithmSemanticEffectKind::SetComponentField;
    write.component = component;
    write.fieldName = "marked";
    write.operand = Constant(MechanismValue(std::int64_t{42}));
    invoked.entries.front().effects.effects.push_back(write);
    auto named = invoked;
    named.canonicalName = "dillen.test.conditions::named";
    named.id = StableContextProgramId(named.canonicalName);
    named.entries.front().name = "selected";
    named.entries.front().id = StableContextEntryId(named.id, "selected");
    auto faultyInvocation = invoked;
    faultyInvocation.canonicalName = "dillen.test.conditions::faulty_invocation";
    faultyInvocation.id = StableContextProgramId(faultyInvocation.canonicalName);
    faultyInvocation.precondition = faulty.predicate;
    auto randomized = invoked;
    randomized.canonicalName = "dillen.test.conditions::randomized_invocation";
    randomized.id = StableContextProgramId(randomized.canonicalName);
    AlgorithmSemanticEffect random;
    random.kind = AlgorithmSemanticEffectKind::CreateRngStream;
    random.rngStream = StableRngStreamId("sample.context.invocation");
    random.rngSeed = 42;
    randomized.entries.front().effects.effects.push_back(random);
    random.kind = AlgorithmSemanticEffectKind::AdvanceRngStream;
    random.rngCount = 3;
    randomized.entries.front().effects.effects.push_back(random);
    ContextProgramDefinition recursive = ready;
    recursive.canonicalName = "dillen.test.conditions::recursive_effect";
    recursive.id = StableContextProgramId(recursive.canonicalName);
    recursive.predicates.clear();
    recursive.precondition = yes;
    AlgorithmSemanticEffect call;
    call.kind = AlgorithmSemanticEffectKind::InvokeContext;
    call.contextNamespace = "dillen.test.conditions";
    call.operand = Constant(MechanismValue(std::string("recursive_effect")));
    recursive.entries.front().effects.effects.push_back(call);
    return {ready, cycle, role, optional, invoked, named, faultyInvocation, randomized, recursive};
}

void CheckContextInvocations(const FrozenRuntimeCatalog& catalog, const world::AuthoritativeWorld& world,
    EntityTypeId nodeType, EntityId entity)
{
    const auto profile = StableComponentTypeId("dillen.test.query_scope_profile");
    AlgorithmSemanticQuerySubject subject;
    subject.referenceType = nodeType.value;
    AlgorithmSemanticEffectBlock block;
    block.scope.root = AlgorithmSemanticScopeRootKind::Subject;
    block.scope.name = "caller";
    AlgorithmSemanticEffect write;
    write.kind = AlgorithmSemanticEffectKind::SetComponentField;
    write.component = profile;
    write.fieldName = "marked";
    write.operand = Constant(MechanismValue(std::int64_t{9}));
    block.effects.push_back(write);
    AlgorithmSemanticEffect call;
    call.kind = AlgorithmSemanticEffectKind::InvokeContext;
    call.contextNamespace = "dillen.test.conditions";
    call.operand = Constant(MechanismValue(std::string("invoked")));
    AlgorithmSemanticExpression reference;
    AlgorithmSemanticExpressionNode current;
    current.kind = AlgorithmSemanticExpressionKind::ScopeValue;
    current.contextName = "caller";
    reference.nodes.push_back(current);
    reference.root = 0;
    call.invocationRoles.emplace("observer", reference);
    block.effects.push_back(call);
    write.operand = CurrentComponentField(profile, "marked");
    block.effects.push_back(write);
    const auto lower = [&](const AlgorithmSemanticEffectBlock& source, std::uint32_t work = 10000) {
        AlgorithmSemanticContextEffects effects;
        AlgorithmSemanticBuildReport report;
        Check(ResolveContextSemanticEffects(source, subject, catalog, effects, report), "invoke_context failed resolution");
        AlgorithmExecutionPolicy policy;
        policy.instructionBudget = work;
        runtime::AlgorithmExecutionBudget budget(policy);
        runtime::SemanticEffectContext context{world, catalog, budget, world.Tick(),
            runtime::SemanticScopeSubject{AlgorithmSemanticScopeSubjectKind::Entity, nodeType.value, entity.value, {}}, {}};
        return runtime::LowerSemanticContextEffects(effects, context);
    };
    const auto revision = world.Revision();
    const auto successful = lower(block);
    const auto* last = successful.commands.size() == 3
        ? std::get_if<ComponentSetFieldCommand>(&successful.commands.back().payload) : nullptr;
    Check(successful && last && last->value == MechanismValue(std::int64_t{42}),
        "synchronous invocation missed prior writes, duplicated its commands or lost returned writes");
    auto selected = block;
    selected.effects[1].operand = Constant(MechanismValue(std::string("named")));
    selected.effects[1].invocationEntry = "selected";
    Check(static_cast<bool>(lower(selected)), "explicit Context entry did not execute");
    auto faulty = block;
    faulty.effects[1].operand = Constant(MechanismValue(std::string("faulty_invocation")));
    const auto fault = lower(faulty);
    Check(!fault && fault.commands.empty() && fault.sourceSpan.begin.source == 812
        && fault.message.find("faulty_invocation") != std::string::npos,
        "synchronous precondition Fault lost the callee source or invocation identity");
    auto randomized = block;
    randomized.effects[1].operand = Constant(MechanismValue(std::string("randomized_invocation")));
    const auto generated = lower(randomized);
    Check(generated && generated.commands.size() == 5, "nested invocation duplicated RNG commands");
    auto committed = world;
    Check(static_cast<bool>(world::WorldTransactionExecutor{}.Apply(committed,
        WorldTransaction{generated.commands}, catalog, world.Tick())), "nested RNG commands could not commit");
    const auto stream = StableRngStreamId("sample.context.invocation");
    const auto* savedStream = committed.RngStreams().Find(stream);
    Check(savedStream && savedStream->drawCount == 3 && !world.RngStreams().Find(stream),
        "nested RNG advancement was duplicated or escaped its staging world");
    randomized.effects.push_back(faulty.effects[1]);
    const auto rolledBack = lower(randomized);
    Check(!rolledBack && rolledBack.commands.empty() && rolledBack.sourceSpan.begin.source == 812
        && !world.RngStreams().Find(stream), "late nested failure leaked writes or RNG advancement");
    for (const auto& identity : {"absent", "recursive_effect"})
    {
        auto invalid = block;
        invalid.effects[1].operand = Constant(MechanismValue(std::string(identity)));
        invalid.effects[1].invocationRoles.clear();
        const auto rejected = lower(invalid);
        Check(!rejected && rejected.commands.empty(), "unknown or recursive invocation leaked prior writes");
        if (std::string(identity) == "recursive_effect")
            Check(rejected.message.find("depth limit") != std::string::npos, "recursive invocation was not bounded");
    }
    for (int variant = 0; variant < 6; ++variant)
    {
        auto invalid = block;
        if (variant == 0) invalid.effects[1].invocationRoles.clear();
        if (variant == 1) invalid.effects[1].invocationRoles.emplace("unknown", reference);
        if (variant == 2) invalid.effects[1].invocationEntry = "absent";
        if (variant == 3) invalid.effects.front().operand = Constant(MechanismValue(std::int64_t{8}));
        if (variant == 4) invalid.effects[1].invocationRoles["observer"] = Constant(MechanismValue(
            MechanismReference{MechanismReferenceKind::Entity, nodeType.value, 0}));
        const auto rejected = lower(invalid, variant == 5 ? 2 : 10000);
        Check(!rejected && rejected.commands.empty(), "invalid invocation contract or budget leaked staged writes");
    }
    Check(world.Revision() == revision, "invocation lowering mutated the authoritative world");
}

void CheckContextConditions(const FrozenRuntimeCatalog& catalog, runtime::KernelRuntime& kernelRuntime,
    const world::AuthoritativeWorld& world, EntityTypeId nodeType, EntityId entity)
{
    const auto profile = StableComponentTypeId("dillen.test.query_scope_profile");
    AlgorithmSemanticQuerySubject subject;
    subject.referenceType = nodeType.value;
    const auto resolve = [&](const AlgorithmSemanticExpression& expression, AlgorithmSemanticQueryExpression& output) {
        AlgorithmSemanticBuildReport report;
        return ResolveQuerySemanticExpression(expression, subject, catalog, output, report);
    };
    const auto evaluate = [&](const AlgorithmSemanticQueryExpression& expression, std::uint32_t work = 10000) {
        AlgorithmExecutionPolicy policy;
        policy.instructionBudget = work;
        runtime::AlgorithmExecutionBudget budget(policy);
        runtime::SemanticQueryContext context{kernelRuntime.Query(), kernelRuntime.Snapshot(), catalog, budget};
        context.subject = runtime::SemanticScopeSubject{AlgorithmSemanticScopeSubjectKind::Entity,
            nodeType.value, entity.value, {}};
        context.roles = {std::vector<MechanismReference>{{MechanismReferenceKind::Entity, nodeType.value, entity.value}}};
        return runtime::EvaluateSemanticExpression(expression, context);
    };
    const auto revision = world.Revision();
    auto expression = ContextConditionExpression("ready");
    AlgorithmSemanticQueryExpression compiled;
    Check(resolve(expression, compiled), "context_condition did not resolve");
    const auto positive = evaluate(compiled);
    Check(positive.status == runtime::SemanticExpressionStatus::Ok && positive.value == MechanismValue(true),
        "composed context precondition was not true");
    const auto dynamic = ContextConditionExpression(R"({ object_get = {
        object = { object = { field = { name = identity value = ready } } }
        key = identity value_kind = string
    } })");
    Check(resolve(dynamic, compiled) && evaluate(compiled).value == MechanismValue(true),
        "computed String identity did not select the frozen program");
    Check(resolve(ContextConditionExpression("ready", "changed"), compiled)
        && evaluate(compiled).value == MechanismValue(false), "named predicate did not return false");
    Check(resolve(ContextConditionExpression("ready", "missing"), compiled)
        && evaluate(compiled).status == runtime::SemanticExpressionStatus::Missing,
        "callee missing field was converted to false");
    Check(resolve(ContextConditionExpression("ready", "empty"), compiled)
        && evaluate(compiled).status == runtime::SemanticExpressionStatus::Empty,
        "callee empty aggregate was converted to false or Missing");
    Check(resolve(ContextConditionExpression("ready", "faulty"), compiled), "nested Fault fixture did not resolve");
    const auto nestedFault = evaluate(compiled);
    Check(nestedFault.status == runtime::SemanticExpressionStatus::Fault
        && nestedFault.sourceSpan.begin.source == 812
        && nestedFault.message.find("dillen.test.conditions::ready") != std::string::npos,
        "nested condition Fault lost the callee source or call identity");
    Check(resolve(ContextConditionExpression("optional"), compiled)
        && evaluate(compiled).status == runtime::SemanticExpressionStatus::Missing,
        "callee inherited an undeclared caller role or erased Missing");
    AlgorithmSemanticQueryExpression firstCopy;
    Check(resolve(expression, firstCopy), "condition copy did not resolve");
    auto secondCopy = firstCopy;
    secondCopy.expression.nodes[secondCopy.expression.root].contextPredicate = "changed";
    Check(evaluate(firstCopy).value == MechanismValue(true) && evaluate(secondCopy).value == MechanismValue(false),
        "resolved condition cloning shared mutable predicate names");
    for (const auto& invalid : {ContextConditionExpression("absent"),
            ContextConditionExpression("ready", "absent"), ContextConditionExpression("role"),
            ContextConditionExpression("ready", {}, "roles = { unknown = { scope_value = { } } }"),
            ContextConditionExpression("role", {}, "roles = { observer = { list = { } } }"),
            ContextConditionExpression("role", {}, "roles = { observer = { list = { item = 1 } } }")})
    {
        Check(resolve(invalid, compiled), "runtime condition fault fixture did not resolve");
        const auto failed = evaluate(compiled);
        Check(failed.status == runtime::SemanticExpressionStatus::Fault
            && failed.value.Kind() == MechanismValueKind::Null && failed.sourceSpan.begin.source == 811,
            "bad frozen condition contract did not Fault at its call source");
    }
    for (const auto& roles : {"roles = { observer = { scope_value = { } } }",
            "roles = { observer = { list = { item = { scope_value = { } } } } }"})
    {
        Check(resolve(ContextConditionExpression("role", {}, roles), compiled)
            && evaluate(compiled).value == MechanismValue(true), "explicit condition role did not bind");
    }
    auto dangling = ContextConditionExpression("ready");
    auto& target = dangling.nodes[dangling.nodes[dangling.root].target];
    target.kind = AlgorithmSemanticExpressionKind::Constant;
    target.constant = MechanismValue(MechanismReference{MechanismReferenceKind::Entity, nodeType.value, 0});
    Check(resolve(dangling, compiled) && evaluate(compiled).status == runtime::SemanticExpressionStatus::Fault,
        "dangling subject was not a Fault");
    target.constant = MechanismValue(MechanismReference{MechanismReferenceKind::Entity, nodeType.value + 1, entity.value});
    Check(resolve(dangling, compiled) && evaluate(compiled).status == runtime::SemanticExpressionStatus::Fault,
        "wrong subject type was not a Fault");
    auto invalidRole = ContextConditionExpression("role", {}, "roles = { observer = { scope_value = { } } }");
    auto& roleOperand = invalidRole.nodes[invalidRole.nodes[invalidRole.root].elements.front()];
    roleOperand.kind = AlgorithmSemanticExpressionKind::Constant;
    for (const auto& reference : {MechanismReference{MechanismReferenceKind::Entity, nodeType.value, 0},
            MechanismReference{MechanismReferenceKind::Entity, nodeType.value + 1, entity.value}})
    {
        roleOperand.constant = MechanismValue(reference);
        Check(resolve(invalidRole, compiled) && evaluate(compiled).status == runtime::SemanticExpressionStatus::Fault,
            "dangling or wrong-type role was not a Fault");
    }
    Check(resolve(ContextConditionExpression("cycle"), compiled), "recursive condition did not resolve");
    const auto recursive = evaluate(compiled);
    Check(recursive.status == runtime::SemanticExpressionStatus::Fault
        && recursive.message.find("depth limit") != std::string::npos && !recursive.budgetExceeded,
        "recursive condition did not stop at its depth bound");
    const auto starved = evaluate(compiled, 20);
    Check(starved.status == runtime::SemanticExpressionStatus::Fault && starved.budgetExceeded,
        "recursive condition bypassed shared instruction budget");
    Check(world.Revision() == revision, "read-only condition changed the authoritative world");
    for (const auto& invalid : {"{ context_condition = { namespace = test subject = { scope_value = { } } } }",
            "{ context_condition = { namespace = test identity = x subject = { scope_value = { } } predicate = \"\" } }",
            "{ context_condition = { namespace = test identity = x subject = { scope_value = { } } roles = { source = 1 source = 2 } } }"})
    {
        AlgorithmSemanticExpression rejected;
        Check(!ParseProjectionExpression(invalid, rejected), "malformed condition syntax was accepted");
    }
    auto mistyped = expression;
    auto& identity = mistyped.nodes[mistyped.nodes[mistyped.root].left];
    identity.constant = MechanismValue(std::int64_t{1});
    Check(!resolve(mistyped, compiled), "non-String condition identity resolved");
    auto copied = expression;
    copied.nodes[copied.root].contextNamespace = "other";
    Check(expression.nodes[expression.root].contextNamespace == "dillen.test.conditions",
        "condition cloning aliased namespace storage");
    AlgorithmSemanticEffectBlock block;
    block.scope.root = AlgorithmSemanticScopeRootKind::Subject;
    block.scope.name = "caller";
    AlgorithmSemanticEffect write;
    write.kind = AlgorithmSemanticEffectKind::SetComponentField;
    write.component = profile;
    write.fieldName = "marked";
    write.operand = Constant(MechanismValue(std::int64_t{9}));
    block.effects.push_back(write);
    AlgorithmSemanticEffectBlock checked;
    checked.scope.root = AlgorithmSemanticScopeRootKind::Named;
    checked.scope.contextName = "caller";
    checked.trigger = ContextConditionPredicate("ready", "nested");
    write.fieldName = "projected";
    AlgorithmSemanticExpression object;
    AlgorithmSemanticExpressionNode root;
    root.kind = AlgorithmSemanticExpressionKind::Object;
    root.objectKeys = {"current", "caller"};
    root.elements = {0, 1};
    AlgorithmSemanticExpressionNode current;
    current.kind = AlgorithmSemanticExpressionKind::ScopeValue;
    object.nodes.push_back(current);
    current.contextName = "caller";
    object.nodes.push_back(current);
    object.nodes.push_back(root);
    object.root = 2;
    write.operand = object;
    checked.effects.push_back(write);
    block.blocks.push_back(checked);
    block.sequence = {{AlgorithmSemanticEffectBlock::StepKind::Effect, 0},
        {AlgorithmSemanticEffectBlock::StepKind::Block, 0}};
    const auto lower = [&](const AlgorithmSemanticEffectBlock& source, std::uint32_t work) {
        AlgorithmSemanticContextEffects effects;
        AlgorithmSemanticBuildReport report;
        Check(ResolveContextSemanticEffects(source, subject, catalog, effects, report), "condition Effect did not resolve");
        AlgorithmExecutionPolicy policy;
        policy.instructionBudget = work;
        runtime::AlgorithmExecutionBudget budget(policy);
        runtime::SemanticEffectContext context{world, catalog, budget, world.Tick(),
            runtime::SemanticScopeSubject{AlgorithmSemanticScopeSubjectKind::Entity, nodeType.value, entity.value, {}}, {}};
        return runtime::LowerSemanticContextEffects(effects, context);
    };
    const auto lowered = lower(block, 10000);
    const auto* observed = lowered.commands.size() == 2
        ? std::get_if<ComponentSetFieldCommand>(&lowered.commands.back().payload) : nullptr;
    const MechanismValue expectedReference(MechanismReference{MechanismReferenceKind::Entity, nodeType.value, entity.value});
    Check(lowered && observed && observed->value == MechanismValue(MechanismValue::Object{
        {"current", expectedReference}, {"caller", expectedReference}}),
        "nested condition missed staged writes or corrupted caller Scope");
    Check(world.Revision() == revision, "condition lowering mutated the live world");
    block.blocks.front().trigger = ContextConditionPredicate("absent");
    const auto failed = lower(block, 10000);
    Check(!failed && failed.commands.empty() && failed.sourceSpan.begin.source == 811,
        "late condition Fault leaked an earlier write or lost source provenance");
    block.blocks.front().trigger = ContextConditionPredicate("cycle");
    const auto budgetFailure = lower(block, 20);
    Check(!budgetFailure && budgetFailure.commands.empty(), "condition budget exhaustion leaked staged Effects");
    const auto fingerprint = [&](const std::string& bytes) {
        source::SourceMap map;
        Check(map.RegisterDocument({811, source::SourceDocumentKind::Authored, "condition.dsource", "condition",
            source::ComputeSourceContentDigest(bytes), static_cast<std::uint64_t>(bytes.size())})
            == source::SourceDocumentRegisterResult::Added, "condition source registration failed");
        SourceLock lock;
        std::string message;
        Check(SourceLockBuilder{}.Build({}, lock, message, &map), "condition source lock failed");
        RulesetDefinition ruleset;
        ruleset.canonicalName = "dillen.test.condition_lock";
        ruleset.id = StableRulesetId(ruleset.canonicalName);
        ruleset.version = 1;
        return ComputeRulesetFingerprint(ruleset, catalog.LockedPackages(), lock);
    };
    for (const auto& changed : {"namespace = other", "identity = other", "predicate = other", "roles = { source = x }",
            "subject = other", "missing_predicate_true = potential", "empty_predicate_true = potential"})
        Check(fingerprint("condition") != fingerprint(std::string("condition ") + changed),
            "source lock did not cover condition arguments or predicate defaults");
}

void CheckDefinitionFields(const FrozenRuntimeCatalog& catalog, runtime::KernelRuntime& kernelRuntime,
    const world::AuthoritativeWorld& world, EntityTypeId nodeType, EntityId entity)
{
    const auto targetText = [](const char* suffix) {
        return std::string("{ constant = { reference = { type = dillen.test.projected_record name = dillen.test.projection.")
            + suffix + " } } }";
    };
    const auto projectionText = [&](const char* suffix, const std::string& mode) {
        return "{ definition_fields = { target = " + targetText(suffix) + " " + mode + " } }";
    };
    const auto keyedText = [&](const char* suffix, const std::string& key) {
        return "{ definition_fields = { target = " + targetText(suffix) + " key = " + key + " numeric = decimal } }";
    };
    AlgorithmSemanticQuerySubject subject;
    subject.referenceType = nodeType.value;
    const auto evaluate = [&](const AlgorithmSemanticQueryExpression& compiled, std::uint32_t work = 32768) {
        AlgorithmExecutionPolicy policy;
        policy.instructionBudget = work;
        runtime::AlgorithmExecutionBudget budget(policy);
        runtime::SemanticQueryContext context{kernelRuntime.Query(), kernelRuntime.Snapshot(), catalog, budget};
        context.subject = runtime::SemanticScopeSubject{AlgorithmSemanticScopeSubjectKind::Entity,
            nodeType.value, entity.value, {}};
        return runtime::EvaluateSemanticExpression(compiled, context);
    };
    const auto resolve = [&](const AlgorithmSemanticExpression& expression, AlgorithmSemanticQueryExpression& output) {
        AlgorithmSemanticBuildReport report;
        return ResolveQuerySemanticExpression(expression, subject, catalog, output, report);
    };
    AlgorithmSemanticExpression preserve, decimal;
    Check(ParseProjectionExpression(projectionText("basic", ""), preserve), "definition_fields default mode did not parse");
    Check(ParseProjectionExpression(projectionText("basic", "numeric = decimal"), decimal), "definition_fields decimal mode did not parse");
    if (preserve.nodes.empty() || decimal.nodes.empty()) return;
    Check(preserve.nodes[preserve.root].definitionNumeric == AlgorithmSemanticDefinitionNumeric::Preserve
        && decimal.nodes[decimal.root].definitionNumeric == AlgorithmSemanticDefinitionNumeric::Decimal,
        "definition_fields parser lost its numeric mode");
    AlgorithmSemanticExpression invalid;
    AlgorithmSemanticExpression explicitPreserve;
    Check(ParseProjectionExpression(projectionText("basic", "numeric = preserve"), explicitPreserve)
        && explicitPreserve.nodes[explicitPreserve.root].definitionNumeric == AlgorithmSemanticDefinitionNumeric::Preserve,
        "explicit preserve mode did not parse");
    for (const auto& text : {projectionText("basic", "numeric = unknown"),
            projectionText("basic", "numeric = decimal numeric = preserve"),
            projectionText("basic", "default = 0"),
            std::string("{ definition_fields = { numeric = decimal } }")})
        Check(!ParseProjectionExpression(text, invalid), "definition_fields accepted invalid properties");
    AlgorithmSemanticQueryExpression compiledPreserve, compiledDecimal;
    Check(resolve(preserve, compiledPreserve) && resolve(decimal, compiledDecimal), "definition_fields did not resolve");
    if (!compiledPreserve.resolved || !compiledDecimal.resolved) return;
    auto expected = ProjectionDefinitions().front().fields;
    expected.emplace("defaulted", MechanismValue(std::int64_t{9}));
    const auto preserved = evaluate(compiledPreserve);
    Check(preserved.status == runtime::SemanticExpressionStatus::Ok && preserved.value == MechanismValue(expected),
        "definition_fields preserve changed nested values, references or schema defaults: " + preserved.message);
    expected["count"] = MechanismValue(3.0);
    expected["defaulted"] = MechanismValue(9.0);
    std::get<MechanismValue::Object>(std::get<MechanismValue::List>(expected.at("rows").data).front().data)
        .at("quantity") = MechanismValue(-2.0);
    const auto promoted = evaluate(compiledDecimal);
    Check(promoted.status == runtime::SemanticExpressionStatus::Ok && promoted.value == MechanismValue(expected),
        "definition_fields decimal did not recursively promote mixed numeric values: " + promoted.message);
    const auto compileKey = [&](const char* suffix, const std::string& key) {
        AlgorithmSemanticExpression authored;
        AlgorithmSemanticQueryExpression compiled;
        Check(ParseProjectionExpression(keyedText(suffix, key), authored) && resolve(authored, compiled),
            "single-field projection did not parse or resolve");
        return compiled;
    };
    for (const auto& key : {"count", "rows", "enabled", "label", "defaulted"})
    {
        const auto result = evaluate(compileKey("basic", key));
        Check(result.status == runtime::SemanticExpressionStatus::Ok
            && result.value == MechanismValue(MechanismValue::Object{{key, expected.at(key)}}),
            "single-field projection changed the value or included unselected fields");
    }
    for (const auto& key : {"absent", "undeclared", "\"\""})
    {
        const auto result = evaluate(compileKey("basic", key), 64);
        Check(result.status == runtime::SemanticExpressionStatus::Ok
            && result.value == MechanismValue(MechanismValue::Object{}),
            "absent or unknown projection key did not return an empty Object");
    }
    const auto dynamicKey = compileKey("basic",
        "{ object_get = { object = { constant = { object = { selected = count } } } "
        "key = selected value_kind = string } }");
    Check(evaluate(dynamicKey).value == MechanismValue(MechanismValue::Object{{"count", MechanismValue(3.0)}}),
        "single-field projection did not evaluate its dynamic String key");
    for (const auto& suffix : {"wide", "many", "long", "overflow", "range", "precision", "deep"})
    {
        const auto result = evaluate(compileKey(suffix, "defaulted"), 64);
        Check(result.status == runtime::SemanticExpressionStatus::Ok
            && result.value == MechanismValue(MechanismValue::Object{{"defaulted", MechanismValue(9.0)}}),
            "keyed projection scanned the wide Schema or copied/validated unselected fields");
    }
    for (const auto& selected : {std::make_pair("wide", "wide"),
            std::make_pair("many", "rows"), std::make_pair("long", "label")})
    {
        const auto compiled = compileKey(selected.first, selected.second);
        const auto limited = evaluate(compiled, 64);
        Check(limited.budgetExceeded && limited.status == runtime::SemanticExpressionStatus::Fault
            && limited.value.Kind() == MechanismValueKind::Null,
            "keyed projection copied a large selected subtree without charging work");
        Check(evaluate(compiled).status == runtime::SemanticExpressionStatus::Ok,
            "keyed projection failed with sufficient subtree budget");
    }
    const auto longKey = evaluate(compileKey("basic", std::string(8192, 'x')), 64);
    Check(longKey.budgetExceeded && longKey.value.Kind() == MechanismValueKind::Null,
        "unknown projection key bypassed String lookup budget");
    AlgorithmSemanticExpression badKey;
    AlgorithmSemanticQueryExpression rejectedKey;
    Check(ParseProjectionExpression(keyedText("basic", "7"), badKey)
        && !resolve(badKey, rejectedKey), "non-String projection key resolved");
    Check(!ParseProjectionExpression(projectionText("basic", "key = count key = ratio"), badKey),
        "duplicate projection key was accepted");
    auto forgedKey = compileKey("basic", "count");
    forgedKey.expression.nodes[forgedKey.expression.nodes[forgedKey.expression.root].left].constant = MechanismValue(std::int64_t{7});
    const auto keyFault = evaluate(forgedKey);
    Check(keyFault.status == runtime::SemanticExpressionStatus::Fault && keyFault.value.Kind() == MechanismValueKind::Null,
        "wrong runtime key type did not Fault without a partial result");
    auto missingDefinition = compileKey("basic", "undeclared");
    const auto missingReferenceNode = missingDefinition.expression.nodes[missingDefinition.expression.root].target;
    std::get<MechanismReference>(missingDefinition.expression.nodes[missingReferenceNode].constant.data).value = 0;
    Check(evaluate(missingDefinition).status == runtime::SemanticExpressionStatus::Fault,
        "unknown projection key concealed a dangling Definition");
    AlgorithmSemanticExpression dynamicTarget;
    AlgorithmSemanticQueryExpression compiledDynamic;
    Check(ParseProjectionExpression("{ definition_fields = { target = { object_get = { "
        "object = { object = { field = { name = chosen value = " + targetText("basic")
        + " } } } key = chosen value_kind = reference reference_kind = static_definition "
        "reference_type = dillen.test.projected_record } } numeric = decimal } }", dynamicTarget)
        && resolve(dynamicTarget, compiledDynamic) && evaluate(compiledDynamic).value == promoted.value,
        "projection did not accept a dynamically selected typed Definition reference");
    auto detached = promoted.value;
    if (auto* object = std::get_if<MechanismValue::Object>(&detached.data)) object->clear();
    Check(evaluate(compiledPreserve).value == preserved.value, "projection mutated the frozen Definition");
    QueryBindingDefinition query;
    query.subject = QuerySubjectKind::Entity;
    query.terminal = QueryTerminalKind::Expression;
    query.expression = decimal;
    CompiledQueryBinding binding;
    std::string bindingMessage;
    Check(CompileQueryBinding(query, catalog, binding, bindingMessage),
        "projection Presentation Query failed compilation: " + bindingMessage);
    AlgorithmExecutionPolicy queryPolicy;
    queryPolicy.instructionBudget = 32768;
    runtime::AlgorithmExecutionBudget queryBudget(queryPolicy);
    const auto presented = runtime::EvaluateQueryBinding(binding, kernelRuntime.Query(), catalog,
        {QuerySubjectKind::Entity, entity.value}, queryBudget);
    Check(presented.status == runtime::QueryEvaluationStatus::Ok && presented.items.size() == 1
        && presented.items.front().value == promoted.value, "Presentation binding did not share the projection evaluator");

    AlgorithmSemanticExpression missingField;
    Check(ParseProjectionExpression("{ object_get = { object = " + projectionText("basic", "")
        + " key = absent value_kind = decimal } }", missingField), "projection Object member did not parse");
    AlgorithmSemanticQueryExpression compiledMissing;
    Check(resolve(missingField, compiledMissing)
        && evaluate(compiledMissing).status == runtime::SemanticExpressionStatus::Missing,
        "absent projected field silently became zero");
    const auto profile = StableComponentTypeId("dillen.test.query_scope_profile");
    auto missingTarget = CurrentComponentField(profile, "definition_target");
    auto projection = preserve.nodes[preserve.root];
    projection.target = missingTarget.root;
    missingTarget.root = static_cast<AlgorithmSemanticExpressionNodeId>(missingTarget.nodes.size());
    missingTarget.nodes.push_back(projection);
    Check(resolve(missingTarget, compiledMissing)
        && evaluate(compiledMissing).status == runtime::SemanticExpressionStatus::Missing,
        "missing typed Definition target did not propagate Missing");

    for (const auto& suffix : {"overflow", "range", "precision", "deep"})
    {
        AlgorithmSemanticExpression expression;
        AlgorithmSemanticQueryExpression compiled;
        Check(ParseProjectionExpression(projectionText(suffix, "numeric = decimal"), expression)
            && resolve(expression, compiled), "numeric/depth projection fixture did not resolve");
        const auto result = evaluate(compiled);
        Check(result.status == runtime::SemanticExpressionStatus::Fault
            && result.value.Kind() == MechanismValueKind::Null, "invalid projection leaked a result");
    }
    AlgorithmSemanticExpression preservedOverflow;
    AlgorithmSemanticQueryExpression compiledOverflow;
    Check(ParseProjectionExpression(projectionText("overflow", ""), preservedOverflow)
        && resolve(preservedOverflow, compiledOverflow)
        && evaluate(compiledOverflow).status == runtime::SemanticExpressionStatus::Ok,
        "preserve mode incorrectly imposed Decimal limits on an Integer");
    for (const auto& suffix : {"wide", "many", "long"})
    {
        AlgorithmSemanticExpression expression;
        AlgorithmSemanticQueryExpression compiled;
        Check(ParseProjectionExpression(projectionText(suffix, "numeric = decimal"), expression)
            && resolve(expression, compiled), "large projection did not resolve");
        const auto limited = evaluate(compiled, 64);
        Check(limited.status == runtime::SemanticExpressionStatus::Fault && limited.budgetExceeded
            && limited.value.Kind() == MechanismValueKind::Null, "large Object/List/String bypassed the work budget");
        Check(evaluate(compiled).status == runtime::SemanticExpressionStatus::Ok,
            "large projection failed with sufficient budget");
    }
    for (std::uint32_t work = 1; work < 256; ++work)
    {
        const auto result = evaluate(compiledDecimal, work);
        Check(result.status == runtime::SemanticExpressionStatus::Ok
                ? result.value == promoted.value
                : result.budgetExceeded && result.value.Kind() == MechanismValueKind::Null,
            "interrupted projection returned a partial Object");
    }
    const auto targetIndex = compiledPreserve.expression.nodes[compiledPreserve.expression.root].target;
    for (const auto& bad : {MechanismReference{MechanismReferenceKind::Entity, nodeType.value, entity.value},
            MechanismReference{MechanismReferenceKind::StaticDefinition, 0, 1},
            MechanismReference{MechanismReferenceKind::StaticDefinition,
                StableStaticDefinitionTypeId("dillen.test.projected_record").value, 0}})
    {
        auto forged = compiledPreserve;
        forged.expression.nodes[targetIndex].constant = MechanismValue(bad);
        const auto result = evaluate(forged);
        Check(result.status == runtime::SemanticExpressionStatus::Fault
            && result.value.Kind() == MechanismValueKind::Null, "invalid Definition reference was not a Fault");
    }
    auto mistyped = preserve;
    mistyped.nodes[mistyped.nodes[mistyped.root].target].constant = MechanismValue(std::int64_t{1});
    Check(!resolve(mistyped, compiledMissing), "untyped non-reference projection resolved");
    mistyped = preserve;
    mistyped.nodes[mistyped.root].definitionNumeric = static_cast<AlgorithmSemanticDefinitionNumeric>(99);
    Check(!resolve(mistyped, compiledMissing), "invalid projection mode resolved");
    for (const auto& reference : {MechanismReference{MechanismReferenceKind::Entity, nodeType.value, entity.value},
            MechanismReference{MechanismReferenceKind::StaticDefinition, 0, 1},
            MechanismReference{MechanismReferenceKind::StaticDefinition,
                StableStaticDefinitionTypeId("dillen.test.undeclared_projection").value, 1}})
    {
        mistyped = preserve;
        mistyped.nodes[mistyped.nodes[mistyped.root].target].constant = MechanismValue(reference);
        Check(!resolve(mistyped, compiledMissing), "wrong-kind, untyped or undeclared target resolved");
    }

    AlgorithmSemanticEffectBlock block;
    block.scope.root = AlgorithmSemanticScopeRootKind::Subject;
    AlgorithmSemanticEffect write;
    write.kind = AlgorithmSemanticEffectKind::SetComponentField;
    write.component = profile;
    write.fieldName = "projected";
    write.operand = decimal;
    block.effects.push_back(write);
    AlgorithmSemanticContextEffects effects;
    AlgorithmSemanticBuildReport report;
    Check(ResolveContextSemanticEffects(block, subject, catalog, effects, report), "projection Effect did not resolve");
    const auto lower = [&](const AlgorithmSemanticContextEffects& effect, std::uint32_t work) {
        AlgorithmExecutionPolicy policy;
        policy.instructionBudget = work;
        runtime::AlgorithmExecutionBudget budget(policy);
        runtime::SemanticEffectContext context{world, catalog, budget, world.Tick(),
            runtime::SemanticScopeSubject{AlgorithmSemanticScopeSubjectKind::Entity, nodeType.value, entity.value, {}}, {}};
        return runtime::LowerSemanticContextEffects(effect, context);
    };
    const auto lowered = lower(effects, 32768);
    const auto* command = lowered.commands.size() == 1
        ? std::get_if<ComponentSetFieldCommand>(&lowered.commands.front().payload) : nullptr;
    Check(lowered && command && command->value == promoted.value, "Query and Effect projection disagree");
    AlgorithmSemanticExpression keyedOperand;
    Check(ParseProjectionExpression(keyedText("basic", "count"), keyedOperand), "keyed Effect operand did not parse");
    auto keyedBlock = block;
    keyedBlock.effects.front().operand = keyedOperand;
    AlgorithmSemanticContextEffects keyedEffects;
    Check(ResolveContextSemanticEffects(keyedBlock, subject, catalog, keyedEffects, report),
        "keyed projection Effect did not resolve");
    const auto keyedLowered = lower(keyedEffects, 64);
    const auto* keyedCommand = keyedLowered.commands.size() == 1
        ? std::get_if<ComponentSetFieldCommand>(&keyedLowered.commands.front().payload) : nullptr;
    Check(keyedLowered && keyedCommand
        && keyedCommand->value == MechanismValue(MechanismValue::Object{{"count", MechanismValue(3.0)}}),
        "single-field Effect and Query projection disagree");
    for (std::uint32_t work = 1; work < 256; ++work)
    {
        const auto result = lower(effects, work);
        const auto* written = result.commands.size() == 1
            ? std::get_if<ComponentSetFieldCommand>(&result.commands.front().payload) : nullptr;
        Check(result ? written && written->value == promoted.value : result.commands.empty(),
            "budget failure emitted partial projection Effects");
    }
    write.operand = missingTarget;
    block.effects.push_back(write);
    Check(ResolveContextSemanticEffects(block, subject, catalog, effects, report), "late missing projection did not resolve");
    const auto failed = lower(effects, 32768);
    Check(!failed && failed.commands.empty(), "late projection failure leaked an earlier write");

    const auto fingerprint = [&](const std::string& text) {
        source::SourceMap sourceMap;
        Check(sourceMap.RegisterDocument({811, source::SourceDocumentKind::Authored,
            "projection.dalgorithm", "projection", source::ComputeSourceContentDigest(text),
            static_cast<std::uint64_t>(text.size())}) == source::SourceDocumentRegisterResult::Added,
            "projection source did not register");
        SourceLock lock;
        std::string message;
        Check(SourceLockBuilder{}.Build({}, lock, message, &sourceMap), "projection Source Lock failed");
        RulesetDefinition ruleset;
        ruleset.canonicalName = "dillen.test.projection_fingerprint";
        ruleset.id = StableRulesetId(ruleset.canonicalName);
        ruleset.version = 1;
        return ComputeRulesetFingerprint(ruleset, catalog.LockedPackages(), lock);
    };
    const auto preserveFingerprint = fingerprint(projectionText("basic", "numeric = preserve"));
    Check(preserveFingerprint != fingerprint(projectionText("basic", "numeric = decimal"))
        && preserveFingerprint != fingerprint(projectionText("wide", "numeric = preserve")),
        "frozen source fingerprint ignored projection mode or target");
    Check(fingerprint(keyedText("basic", "count")) != fingerprint(keyedText("basic", "ratio"))
        && fingerprint(keyedText("basic", "count")) != fingerprint(projectionText("basic", "numeric = decimal")),
        "frozen source fingerprint ignored projection key bytes or key presence");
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
    profile.fields.push_back(FieldSchema("projected", MechanismValueKind::Object,
        MechanismValue(MechanismValue::Object{})));
    MechanismFieldSchema definitionTarget;
    definitionTarget.name = "definition_target";
    definitionTarget.kind = MechanismValueKind::Reference;
    definitionTarget.referenceKind = MechanismReferenceKind::StaticDefinition;
    definitionTarget.referenceType = StableStaticDefinitionTypeId("dillen.test.projected_record").value;
    profile.fields.push_back(definitionTarget);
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
    RelationSchema link;
    link.type = StableRelationTypeId("dillen.test.query_scope_link");
    link.canonicalName = "dillen.test.query_scope_link";
    link.version = 1;
    link.sourceType = nodeType;
    link.targetType = nodeType;
    if (relationSchemas.Register(link) != RelationSchemaRegisterResult::Added) return 7;
    relationSchemas.Freeze();
    RelationDefinitionRegistry relations;
    relations.Freeze();
    StaticDefinitionSchemaRegistry staticSchemas;
    if (staticSchemas.Register(ProjectionSchema()) != StaticDefinitionSchemaRegisterResult::Added) return 7;
    staticSchemas.Freeze();
    StaticDefinitionRegistry staticDefinitions;
    for (auto definition : ProjectionDefinitions())
        if (staticDefinitions.Declare(std::move(definition), staticSchemas) != StaticDefinitionDeclareResult::Added) return 7;
    StaticDefinitionFreezeReport staticReport;
    if (!staticDefinitions.Freeze(staticReport)) return 7;
    RuntimeCapabilityContractRegistry capabilities;
    capabilities.Freeze();

    ContextProgramRegistry contextPrograms;
    const auto contextDefinitions = ContextConditions(nodeType, profileType);
    for (const auto& program : contextDefinitions)
        if (contextPrograms.Register(program) != ContextProgramRegisterResult::Added) return 7;
    contextPrograms.Freeze();

    RulesetDefinition ruleset;
    ruleset.id = StableRulesetId("dillen.test.query_scope_ruleset");
    ruleset.canonicalName = "dillen.test.query_scope_ruleset";
    ruleset.version = 1;
    for (const auto& program : contextDefinitions) ruleset.requiredContextPrograms.push_back(program.id);
    ruleset.requiredComponents.push_back({profileType, 1});
    ruleset.requiredRelations.push_back({link.type, 1});
    ruleset.requiredSchemas.push_back({mechanismType, 1});
    ruleset.requiredAlgorithms.push_back({algorithmId, 1});
    ruleset.requiredDefinitions.push_back(definitionId);
    ruleset.requiredMechanismSpawns.push_back(spawnId);
    for (const auto& definition : staticDefinitions.All()) ruleset.requiredStaticDefinitions.push_back(definition.id);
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
            compileReport, nullptr, &contextPrograms))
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

    CheckNativePredicateQuery(catalog, kernelRuntime, world, nodeType, entityIds);
    CheckContextMechanismWrites(catalog, kernelRuntime, world);
    CheckStagedWorldMutations(catalog, world, nodeType, entityIds);
    CheckGraphScopes(catalog, world, nodeType, entityIds);
    CheckDenseRelationScopes();
    CheckDefinitionFields(catalog, kernelRuntime, world, nodeType, entityIds.front());
    CheckCollectAggregate(catalog, kernelRuntime, world, nodeType, entityIds.front());
    CheckIdentityLookups(catalog, kernelRuntime, nodeType, profileType, entityIds);
    CheckContextConditions(catalog, kernelRuntime, world, nodeType, entityIds.front());
    CheckContextInvocations(catalog, world, nodeType, entityIds.front());

    if (failures != 0)
    {
        std::cerr << "semantic query scope: " << failures << " failure(s)\n";
        return 16;
    }
    std::cout << "semantic query scope: passed (one Scope, two callers, "
              << expected.size() << " subjects both times)\n";
    return 0;
}
