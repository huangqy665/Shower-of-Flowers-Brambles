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
#include "native_semantic_binding.hpp"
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
    neighbors.scope.root = AlgorithmSemanticScopeRootKind::Subject;
    AlgorithmSemanticScopeStep step;
    step.relationType = link;
    neighbors.scope.steps.push_back(step);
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
    for (const auto* clause : {"related_rank = 4", "related_source_rank = 1", "not = { related_rank = 4 }"})
    {
        parser::DiagnosticBag diagnostics;
        parser::ParseArtifact artifact;
        const parser::SourceBuffer source(603, "sample/related.txt", "sample/related.txt",
            std::string("scene = { code = related gate = { ") + clause + " } }");
        if (!parsers.All().front().parseSource(source, diagnostics, artifact))
        {
            Check(false, "related field source failed to parse");
            return;
        }
        const auto* document = artifact.As<std::shared_ptr<parser::NativeSourceDocument>>();
        std::vector<authoring::BoundNativeInteraction> bound;
        if (!document || !authoring::BindNativeSourceDocument(**document, bound, diagnostics)
            || !authoring::ResolveNativeInteractionPredicates(bound, catalog, diagnostics))
        {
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
    Check(parser::RegisterSourceLayoutFrontend(layoutTemplates, layoutParsers),
        "native Query layout frontend did not register");
    const auto* frontend = layoutParsers.Find(parser::kSourceLayoutParser);
    parser::DiagnosticBag diagnostics;
    parser::ParseArtifact layoutArtifact;
    const parser::SourceBuffer layoutSource(601, "sample/source_layout.dsource",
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
    if (!frontend || !frontend->parseSource(
            layoutSource, diagnostics, layoutArtifact))
    {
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
        Check(false, "native Query source frontend failed to register");
        return;
    }
    const parser::SourceBuffer source(602, "sample/story.txt", "sample/story.txt",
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
    if (!parsers.All().front().parseSource(source, diagnostics, artifact))
    {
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
    ruleset.requiredRelations.push_back({link.type, 1});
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

    CheckNativePredicateQuery(catalog, kernelRuntime, world, nodeType, entityIds);
    CheckContextMechanismWrites(catalog, kernelRuntime, world);
    CheckStagedWorldMutations(catalog, world, nodeType, entityIds);

    if (failures != 0)
    {
        std::cerr << "semantic query scope: " << failures << " failure(s)\n";
        return 16;
    }
    std::cout << "semantic query scope: passed (one Scope, two callers, "
              << expected.size() << " subjects both times)\n";
    return 0;
}
