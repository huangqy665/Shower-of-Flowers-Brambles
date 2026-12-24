#include <algorithm>
#include <iostream>
#include <memory>
#include <set>
#include <string_view>
#include <tuple>

#include "context_program.hpp"
#include "execution_profile.hpp"
#include "initial_world_builder.hpp"
#include "kernel_runtime.hpp"
#include "parallel_block_history.hpp"
#include "runtime_compiler.hpp"
#include "ruleset_composition.hpp"
#include "context_call.hpp"
#include "runtime_persistence.hpp"
#include "worker_pool.hpp"
#include "world_read_log.hpp"

namespace {

using namespace dillen;
using namespace dillen::kernel;

bool Compile(const RulesetDefinition& ruleset, const ContextProgramRegistry* programs,
    FrozenRuntimeCatalog& output, RuntimeCompileReport& report,
    const std::vector<SourceLockEntry>& sourceEntries = {}, const ComponentSchema* componentSchema = nullptr,
    const std::vector<std::string>& additionalEntities = {})
{
    ComponentSchemaRegistry components;
    if (componentSchema && components.Register(*componentSchema) != ComponentSchemaRegisterResult::Added) return false;
    components.Freeze();
    EntityDefinitionRegistry entities;
    EntityDefinition item;
    item.type = StableEntityTypeId("editor.item");
    item.canonicalName = "editor.first";
    item.source.sourceName = "context_program_probe";
    item.id = StableEntityDefinitionId(item.type, item.canonicalName);
    if (componentSchema) item.components.push_back({componentSchema->type, componentSchema->version, {}});
    if (entities.Declare(item, components) != EntityDefinitionDeclareResult::Added) return false;
    for (const auto& name : additionalEntities)
    {
        item.canonicalName = name;
        item.id = StableEntityDefinitionId(item.type, item.canonicalName);
        if (entities.Declare(item, components) != EntityDefinitionDeclareResult::Added) return false;
    }
    entities.Freeze();
    MechanismSchemaRegistry schemas;
    schemas.Freeze();
    RelationSchemaRegistry relationSchemas;
    relationSchemas.Freeze();
    StaticDefinitionSchemaRegistry staticSchemas;
    StaticDefinitionSchema filterSchema;
    filterSchema.canonicalName = "editor.filter";
    filterSchema.type = StableStaticDefinitionTypeId(filterSchema.canonicalName);
    filterSchema.version = 1;
    StaticDefinitionFieldSchema enabled;
    enabled.name = "enabled";
    enabled.value.kind = MechanismValueKind::Boolean;
    enabled.defaultValue = MechanismValue(true);
    filterSchema.fields.push_back(enabled);
    if (staticSchemas.Register(filterSchema) != StaticDefinitionSchemaRegisterResult::Added) return false;
    staticSchemas.Freeze();
    StaticDefinitionRegistry staticDefinitions;
    StaticDefinition filter;
    filter.type = filterSchema.type;
    filter.canonicalName = "editor.visible";
    filter.id = StableStaticDefinitionId(filter.type, filter.canonicalName);
    filter.schemaVersion = 1;
    filter.source.sourceName = "context_program_probe";
    if (staticDefinitions.Declare(filter, staticSchemas) != StaticDefinitionDeclareResult::Added) return false;
    StaticDefinitionFreezeReport staticReport;
    if (!staticDefinitions.Freeze(staticReport)) return false;
    AlgorithmRegistry algorithms;
    algorithms.Freeze();
    MechanismDefinitionRegistry definitions;
    definitions.Freeze();
    RelationDefinitionRegistry relations;
    relations.Freeze();
    MechanismSpawnDefinitionRegistry spawns;
    spawns.Freeze();
    RuntimeCapabilityContractRegistry capabilities;
    capabilities.Freeze();
    PackageManifestRegistry manifests;
    manifests.Freeze();
    PackageLock packages;
    PackageLockReport packageReport;
    SourceLock sources;
    std::string message;
    auto lockRuleset = ruleset;
    lockRuleset.requiredContextPrograms.clear();
    lockRuleset.requiredContextNamespaces.clear();
    if (!PackageLockBuilder{}.Resolve(manifests, lockRuleset, packages, packageReport)
        || !SourceLockBuilder{}.Build(sourceEntries, sources, message)) return false;
    return RuntimeCompiler{}.Compile(ruleset, packages, sources, schemas, components,
        relationSchemas, staticSchemas, algorithms, definitions, entities, relations,
        staticDefinitions, spawns, capabilities, output, report, nullptr, programs);
}

bool CheckTypedInputs()
{
    ComponentSchema state;
    state.canonicalName = "editor.inputs";
    state.type = StableComponentTypeId(state.canonicalName);
    state.version = 1;
    MechanismFieldSchema field;
    field.name = "quantity";
    field.kind = MechanismValueKind::Integer;
    field.defaultValue = MechanismValue(std::int64_t{0});
    state.fields.push_back(field);
    field.defaultValue.reset();
    field.required = true;
    field.minimumNumber = 0;
    field.maximumNumber = 100;
    ContextProgramDefinition definition;
    definition.canonicalName = "editor::input";
    definition.id = StableContextProgramId(definition.canonicalName);
    definition.subject.referenceType = StableEntityTypeId("editor.item").value;
    definition.subject.inputs.push_back(field);
    definition.precondition.kind = AlgorithmSemanticPredicateKind::Literal;
    definition.precondition.literal = true;
    definition.entries.emplace_back();
    auto& block = definition.entries.front().effects;
    block.scope.root = AlgorithmSemanticScopeRootKind::Subject;
    AlgorithmSemanticEffect write;
    write.kind = AlgorithmSemanticEffectKind::SetComponentField;
    write.component = state.type;
    write.fieldName = "quantity";
    write.operand.emplace();
    write.operand->root = 0;
    write.operand->nodes.emplace_back();
    write.operand->nodes.front().kind = AlgorithmSemanticExpressionKind::InputParameter;
    write.operand->nodes.front().fieldName = "quantity";
    block.effects.push_back(write);
    ContextProgramRegistry programs;
    if (programs.Register(definition) != ContextProgramRegisterResult::Added) return false;
    programs.Freeze();
    RulesetDefinition ruleset;
    ruleset.canonicalName = "editor.inputs.root";
    ruleset.id = StableRulesetId(ruleset.canonicalName);
    ruleset.version = 1;
    ruleset.requiredContextPrograms = {definition.id};
    const auto entity = StableEntityDefinitionId(StableEntityTypeId("editor.item"), "editor.first");
    ruleset.requiredEntityDefinitions = {entity};
    FrozenRuntimeCatalog catalog;
    RuntimeCompileReport report;
    if (!Compile(ruleset, &programs, catalog, report, {}, &state))
    {
        for (const auto& issue : report.issues) std::cerr << issue.message << '\n';
        return false;
    }
    world::AuthoritativeWorld world;
    world::InitialWorldBuildReport initial;
    if (!world::InitialWorldBuilder{}.Build(catalog, world, initial)) return false;
    runtime::KernelRuntime runtime(world, catalog);
    runtime::SemanticEffectArguments arguments;
    arguments.subject = runtime::SemanticScopeSubject{AlgorithmSemanticScopeSubjectKind::Entity,
        StableEntityTypeId("editor.item").value, StableEntityId(entity).value, {}};
    AlgorithmExecutionPolicy policy;
    policy.instructionBudget = 500;
    const auto* compiled = catalog.FindContextProgram(definition.id);
    for (const auto number : {12, 97})
    {
        arguments.inputs = {{"quantity", MechanismValue(std::int64_t{number})}};
        if (!runtime.ApplyContextProgram(definition.id, {}, arguments, 0, policy)
            || compiled != catalog.FindContextProgram(definition.id)) return false;
    }
    const auto revision = world.Revision();
    for (const auto& invalid : std::vector<MechanismValue::Object>{ {},
        {{"quantity", MechanismValue("12")}}, {{"quantity", MechanismValue(std::int64_t{101})}},
        {{"quantity", MechanismValue(std::int64_t{1})}, {"unknown", MechanismValue(true)}} })
    {
        arguments.inputs = invalid;
        if (runtime.ApplyContextProgram(definition.id, {}, arguments, 0, policy)
            || world.Revision() != revision) return false;
    }
    arguments.inputs = {{"quantity", MechanismValue(std::int64_t{23})}};
    WorldCommand queued;
    if (!runtime.PrepareContextCall(definition.id, arguments, 0, queued)) return false;
    WorldTransaction transaction;
    transaction.commands.push_back(queued);
    if (!runtime.ApplyImmediate(transaction, 0)) return false;
    std::vector<std::uint8_t> saved;
    if (!persistence::RuntimePersistenceService{}.Save(runtime, saved)
        || !persistence::RuntimePersistenceService{}.Load(runtime, saved)) return false;
    const auto pending = runtime.PendingContextCalls();
    if (pending.size() != 1 || pending.front().arguments.inputs != arguments.inputs
        || !runtime.ApplyContextCall(pending.front().sequence, {}, policy)
        || !runtime.PendingContextCalls().empty()) return false;
    arguments.inputs = {};
    return !runtime.PrepareContextCall(definition.id, arguments, 0, queued);
}

bool CheckRequiredPostcondition()
{
    ComponentSchema state;
    state.canonicalName = "editor.assertions";
    state.type = StableComponentTypeId(state.canonicalName);
    state.version = 1;
    MechanismFieldSchema field;
    field.name = "quantity";
    field.kind = MechanismValueKind::Integer;
    field.defaultValue = MechanismValue(std::int64_t{0});
    state.fields.push_back(field);
    ContextProgramDefinition definition;
    definition.canonicalName = "editor::assertions";
    definition.id = StableContextProgramId(definition.canonicalName);
    definition.subject.referenceType = StableEntityTypeId("editor.item").value;
    definition.precondition.kind = AlgorithmSemanticPredicateKind::Literal;
    definition.precondition.literal = true;
    for (const bool accepted : {false, true})
    {
        ContextEntryDefinition entry;
        entry.name = accepted ? "accept" : "reject";
        entry.id = StableContextEntryId(definition.id, entry.name);
        entry.effects.scope.root = AlgorithmSemanticScopeRootKind::Subject;
        AlgorithmSemanticEffect write;
        write.kind = AlgorithmSemanticEffectKind::SetComponentField;
        write.component = state.type;
        write.fieldName = "quantity";
        write.operand.emplace();
        write.operand->nodes.emplace_back();
        write.operand->nodes.front().constant = MechanismValue(std::int64_t{7});
        write.operand->root = 0;
        entry.effects.effects.push_back(write);
        AlgorithmSemanticEffectBlock assertion;
        assertion.scope.root = AlgorithmSemanticScopeRootKind::Current;
        assertion.requireTrigger = true;
        assertion.trigger.emplace();
        assertion.trigger->kind = AlgorithmSemanticPredicateKind::Literal;
        assertion.trigger->literal = accepted;
        entry.effects.blocks.push_back(std::move(assertion));
        entry.effects.sequence = {{AlgorithmSemanticEffectBlock::StepKind::Effect, 0},
            {AlgorithmSemanticEffectBlock::StepKind::Block, 0}};
        definition.entries.push_back(std::move(entry));
    }
    ContextProgramRegistry programs;
    if (programs.Register(definition) != ContextProgramRegisterResult::Added) return false;
    programs.Freeze();
    RulesetDefinition ruleset;
    ruleset.canonicalName = "editor.assertions.root";
    ruleset.id = StableRulesetId(ruleset.canonicalName);
    ruleset.version = 1;
    ruleset.requiredContextPrograms = {definition.id};
    const auto entity = StableEntityDefinitionId(StableEntityTypeId("editor.item"), "editor.first");
    ruleset.requiredEntityDefinitions = {entity};
    FrozenRuntimeCatalog catalog;
    RuntimeCompileReport report;
    if (!Compile(ruleset, &programs, catalog, report, {}, &state)) return false;
    world::AuthoritativeWorld world;
    world::InitialWorldBuildReport initial;
    if (!world::InitialWorldBuilder{}.Build(catalog, world, initial)) return false;
    runtime::KernelRuntime runtime(world, catalog);
    runtime::SemanticEffectArguments arguments;
    arguments.subject = runtime::SemanticScopeSubject{AlgorithmSemanticScopeSubjectKind::Entity,
        StableEntityTypeId("editor.item").value, StableEntityId(entity).value, {}};
    const auto slot = catalog.ResolveComponentFieldSlot(state.type, 1, "quantity");
    if (!slot) return false;
    std::vector<std::uint8_t> before, after;
    persistence::RuntimePersistenceService persistence;
    if (!persistence.Save(runtime, before)) return false;
    const auto revision = world.Revision();
    const auto eventCount = runtime.Events().Size();
    AlgorithmExecutionPolicy policy;
    policy.instructionBudget = 500;
    const auto rejected = runtime.ApplyContextProgram(definition.id, StableContextEntryId(definition.id, "reject"), arguments, 0, policy);
    if (rejected.status != runtime::SemanticTransactionStatus::EffectsRejected || rejected.commit
        || world.Revision() != revision || runtime.Events().Size() != eventCount
        || !persistence.Save(runtime, after) || before != after
        || *runtime.Query().Components().FindField(StableEntityId(entity), state.type, *slot) != MechanismValue(std::int64_t{0})) return false;
    return runtime.ApplyContextProgram(definition.id, StableContextEntryId(definition.id, "accept"), arguments, 0, policy)
        && *runtime.Query().Components().FindField(StableEntityId(entity), state.type, *slot) == MechanismValue(std::int64_t{7});
}

bool CheckIndexedScopeWrites(const runtime::KernelRuntime& engine, const WorkerPool& workers,
    const ComponentSchema& state, const AlgorithmSemanticEffectBlock& all, const AlgorithmExecutionPolicy& policy)
{
    using Root = AlgorithmSemanticScopeRootKind;
    AlgorithmSemanticProgram source;
    source.readOwnWrites = true;
    auto& steps = source.stages[AlgorithmEntryPoint::Tick];
    const auto roundTrip = [&](Root root, const MechanismFieldSchema& field, MechanismValue replacement) {
        AlgorithmSemanticStatement step;
        auto& block = step.effectBlock;
        block.scope.root = root;
        block.scope.queryType = root == Root::EntityType ? all.scope.queryType : state.type.value;
        auto& filter = block.scope.filters.emplace_back();
        filter.left.root = 1;
        filter.left.nodes.emplace_back().kind = AlgorithmSemanticExpressionKind::ScopeValue;
        auto& read = filter.left.nodes.emplace_back();
        read.kind = AlgorithmSemanticExpressionKind::Field;
        read.fieldKind = AlgorithmSemanticFieldKind::Component;
        read.target = 0;
        read.component = state.type;
        read.fieldName = field.name;
        filter.right.root = 0;
        filter.right.nodes.emplace_back().constant = *field.defaultValue;
        auto& write = block.effects.emplace_back();
        write.kind = AlgorithmSemanticEffectKind::SetComponentField;
        write.component = state.type;
        write.fieldName = field.name;
        write.operand = filter.right;
        write.operand->nodes.front().constant = std::move(replacement);
        block.minimumMatches = all.minimumMatches;
        block.trigger = all.trigger;
        steps.push_back(step);
        block.trigger.reset();
        block.minimumMatches = 0;
        block.maximumMatches = 0;
        steps.push_back(step);
        block.minimumMatches = all.minimumMatches;
        block.maximumMatches.reset();
        std::swap(filter.right, *write.operand);
        steps.push_back(std::move(step));
    };
    roundTrip(Root::EntityType, state.fields.front(), MechanismValue(std::int64_t{42}));
    roundTrip(Root::ComponentOwners, state.fields.back(), MechanismValue("changed"));

    AlgorithmSemanticProgram indexed, scan;
    AlgorithmSemanticBuildReport report;
    CompiledMechanismLayout layout;
    if (!ResolveAlgorithmSemanticProgram(source, layout, engine.Catalog(), indexed, report)) return false;
    for (auto& step : steps)
    {
        auto& filter = step.effectBlock.scope.filters.front();
        std::swap(filter.left, filter.right);
    }
    if (!ResolveAlgorithmSemanticProgram(source, layout, engine.Catalog(), scan, report)) return false;
    const auto execute = [&](const AlgorithmSemanticProgram& program, const WorkerPool* pool,
                             runtime::AlgorithmExecutionBudget& budget) {
        MechanismInstance instance;
        instance.lifecycle = MechanismLifecycleState::Active;
        auto lifecycle = instance.lifecycle;
        std::vector<MechanismValue> locals;
        std::vector<CapabilityBindingSlotId> capabilities;
        runtime::AlgorithmInvocationContext invocation{runtime::AlgorithmRuntimeStage::Tick, engine.Query().Tick(),
            instance, engine.Query(), engine.Snapshot(), engine.RngSnapshot(), engine.Catalog(), capabilities,
            nullptr, nullptr, nullptr, budget, nullptr, pool};
        return runtime::ExecuteSemanticAlgorithmStage(program, AlgorithmEntryPoint::Tick, invocation, locals, lifecycle);
    };
    runtime::AlgorithmExecutionBudget scanBudget(policy);
    const auto expected = execute(scan, nullptr, scanBudget);
    if (!expected || expected.commands.size() != 4 * all.minimumMatches) return false;
    for (const auto limit : {static_cast<std::uint32_t>(4 * all.minimumMatches),
             static_cast<std::uint32_t>(scanBudget.Report().instructionsConsumed - 1)})
    {
        auto limited = policy;
        limited.instructionBudget = limit;
        runtime::AlgorithmExecutionBudget walkBudget(limited), indexBudget(limited);
        const auto walked = execute(scan, nullptr, walkBudget);
        const auto lookedUp = execute(indexed, nullptr, indexBudget);
        if (walked || lookedUp || walked.status != lookedUp.status
            || walkBudget.Status() != runtime::AlgorithmBudgetStatus::InstructionBudgetExceeded
            || indexBudget.Status() != walkBudget.Status()
            || indexBudget.Report().instructionsConsumed != walkBudget.Report().instructionsConsumed
            || !walked.commands.empty() || !lookedUp.commands.empty()) return false;
    }
    std::uint64_t replays = 0;
    runtime::ExecutionProfileSession trace([&](const runtime::ExecutionProfileRecord& record) {
        if (!record.begin && std::string_view(record.stage) == "parallel_chunks_replayed") replays += record.subject;
    });
    for (const bool parallel : {false, true})
    {
        runtime::AlgorithmExecutionBudget budget(policy);
        WorldReadLog reads;
        WorldReadScope observe(&reads);
        const auto actual = execute(indexed, parallel ? &workers : nullptr, budget);
        if (!actual || actual.commands.size() != expected.commands.size()
            || budget.Report().instructionsConsumed != scanBudget.Report().instructionsConsumed) return false;
        for (const auto& field : state.fields)
        {
            const auto slot = engine.Catalog().ResolveComponentFieldSlot(state.type, state.version, field.name);
            if (!slot) return false;
            const auto column = DigestWorldAccess(WorldAccessKind::ComponentColumn, state.type.value, 0, slot->value);
            if (std::find(reads.reads.begin(), reads.reads.end(), column) == reads.reads.end()) return false;
        }
        for (std::size_t index = 0; index < expected.commands.size(); ++index)
        {
            const auto* left = std::get_if<ComponentSetFieldCommand>(&expected.commands[index].payload);
            const auto* right = std::get_if<ComponentSetFieldCommand>(&actual.commands[index].payload);
            if (!left || !right || left->owner != right->owner || left->component != right->component
                || left->field != right->field || left->value.Read() != right->value.Read()) return false;
        }
    }
    return replays != 0;
}

bool CheckParallelInputs()
{
    using History = runtime::ParallelBlockHistory;
    if (History::WorthStarting(5, 64, 16) || History::WorthStarting(5, 100000, 16)
        || !History::WorthStarting(200, 56, 16) || History::WorthContinuing(200, 16, 4000)
        || !History::WorthContinuing(200, 16, 1800)) return false;
    constexpr std::size_t entityCount = 64;
    const auto entityType = StableEntityTypeId("editor.item");
    const auto firstEntity = StableEntityDefinitionId(entityType, "editor.first");
    ComponentSchema state;
    state.canonicalName = "editor.parallel_inputs";
    state.type = StableComponentTypeId(state.canonicalName);
    state.version = 1;
    MechanismFieldSchema quantity;
    quantity.name = "quantity";
    quantity.kind = MechanismValueKind::Integer;
    quantity.defaultValue = MechanismValue(std::int64_t{0});
    state.fields.push_back(quantity);
    MechanismFieldSchema label;
    label.name = "label";
    label.kind = MechanismValueKind::String;
    label.defaultValue = MechanismValue("initial");
    state.fields.push_back(label);
    quantity.defaultValue.reset();
    quantity.required = true;
    ContextProgramDefinition definition;
    definition.canonicalName = "editor::parallel_inputs";
    definition.id = StableContextProgramId(definition.canonicalName);
    definition.subject.referenceType = entityType.value;
    definition.subject.inputs.push_back(quantity);
    definition.precondition.kind = AlgorithmSemanticPredicateKind::Literal;
    definition.precondition.literal = true;
    auto& independent = definition.entries.emplace_back();
    independent.name = "independent";
    const auto independentId = independent.id = StableContextEntryId(definition.id, independent.name);
    auto& block = independent.effects;
    block.scope.root = AlgorithmSemanticScopeRootKind::EntityType;
    block.scope.queryType = entityType.value;
    block.minimumMatches = static_cast<std::uint32_t>(entityCount);
    constexpr std::int64_t scanCount = 512;
    auto& scan = block.trigger.emplace();
    scan.kind = AlgorithmSemanticPredicateKind::Compare;
    scan.compare = AlgorithmCompareOperator::Equal;
    scan.left.root = scan.right.root = 0;
    auto& count = scan.left.nodes.emplace_back();
    count.kind = AlgorithmSemanticExpressionKind::Aggregate;
    count.aggregate = std::make_shared<AlgorithmSemanticAggregate>();
    count.aggregate->reducer = AlgorithmReduce::Count;
    auto& scanScope = count.aggregate->scope;
    scanScope.root = AlgorithmSemanticScopeRootKind::Collection;
    auto& collection = scanScope.collection.emplace();
    collection.root = 0;
    collection.nodes.emplace_back().constant = MechanismValue(MechanismValue::List(scanCount, MechanismValue(true)));
    scanScope.predicates.emplace_back().kind = AlgorithmSemanticPredicateKind::Literal;
    scanScope.predicates.back().literal = true;
    scan.right.nodes.emplace_back().constant = MechanismValue(scanCount);
    AlgorithmSemanticEffect write;
    write.kind = AlgorithmSemanticEffectKind::SetComponentField;
    write.component = state.type;
    write.fieldName = quantity.name;
    write.operand.emplace();
    write.operand->root = 0;
    write.operand->nodes.emplace_back();
    write.operand->nodes.front().kind = AlgorithmSemanticExpressionKind::InputParameter;
    write.operand->nodes.front().fieldName = quantity.name;
    block.effects.push_back(write);
    ContextEntryDefinition accumulate;
    accumulate.name = "accumulate";
    accumulate.id = StableContextEntryId(definition.id, accumulate.name);
    accumulate.effects.scope = block.scope;
    accumulate.effects.trigger = block.trigger;
    auto& subject = accumulate.effects.blocks.emplace_back();
    subject.scope.root = AlgorithmSemanticScopeRootKind::Subject;
    auto& increment = subject.effects.emplace_back(write);
    auto& operand = *increment.operand;
    operand.nodes.assign(4, AlgorithmSemanticExpressionNode{});
    operand.nodes[0].kind = AlgorithmSemanticExpressionKind::ScopeValue;
    operand.nodes[1].kind = AlgorithmSemanticExpressionKind::Field;
    operand.nodes[1].target = 0;
    operand.nodes[1].fieldKind = AlgorithmSemanticFieldKind::Component;
    operand.nodes[1].component = state.type;
    operand.nodes[1].fieldName = quantity.name;
    operand.nodes[2].constant = MechanismValue(std::int64_t{1});
    operand.nodes[3].kind = AlgorithmSemanticExpressionKind::Binary;
    operand.nodes[3].binaryOperator = AlgorithmBinaryOperator::Add;
    operand.nodes[3].left = 1;
    operand.nodes[3].right = 2;
    operand.root = 3;
    const AlgorithmSourceSpan faultSpan{{954, 12, 2, 1}, {954, 20, 2, 9}};
    subject.sourceSpan = increment.sourceSpan = faultSpan;
    for (auto& node : operand.nodes) node.sourceSpan = faultSpan;
    subject.requireTrigger = true;
    auto& limit = subject.trigger.emplace();
    limit.kind = AlgorithmSemanticPredicateKind::Compare;
    limit.compare = AlgorithmCompareOperator::Less;
    limit.sourceSpan = faultSpan;
    limit.left = operand;
    limit.left.nodes.resize(2);
    limit.left.root = 1;
    limit.right = *write.operand;
    limit.right.nodes.front().sourceSpan = faultSpan;
    const auto accumulateId = accumulate.id;
    definition.entries.push_back(std::move(accumulate));
    ContextProgramRegistry programs;
    if (programs.Register(definition) != ContextProgramRegisterResult::Added) return false;
    programs.Freeze();
    RulesetDefinition ruleset;
    ruleset.canonicalName = "editor.parallel_inputs.root";
    ruleset.id = StableRulesetId(ruleset.canonicalName);
    ruleset.version = 1;
    ruleset.requiredContextPrograms = {definition.id};
    ruleset.requiredEntityDefinitions = {firstEntity};
    std::vector<std::string> additionalEntities;
    for (std::size_t index = 1; index < entityCount; ++index)
    {
        additionalEntities.push_back("editor.parallel_" + std::to_string(index));
        ruleset.requiredEntityDefinitions.push_back(StableEntityDefinitionId(entityType, additionalEntities.back()));
    }
    FrozenRuntimeCatalog catalog;
    RuntimeCompileReport report;
    if (!Compile(ruleset, &programs, catalog, report, {}, &state, additionalEntities)) return false;
    const auto slot = catalog.ResolveComponentFieldSlot(state.type, state.version, quantity.name);
    const auto* compiled = catalog.FindContextProgram(definition.id);
    if (!slot || !compiled) return false;
    world::AuthoritativeWorld serialWorld;
    world::AuthoritativeWorld parallelWorld;
    world::InitialWorldBuildReport initial;
    if (!world::InitialWorldBuilder{}.Build(catalog, serialWorld, initial)
        || !world::InitialWorldBuilder{}.Build(catalog, parallelWorld, initial)
        || serialWorld.Entities().FindByType(entityType).size() != entityCount
        || parallelWorld.Entities().FindByType(entityType).size() != entityCount) return false;
    WorkerPool serialWorkers(1);
    WorkerPool parallelWorkers(4);
    runtime::KernelRuntime serialRuntime(serialWorld, catalog);
    runtime::KernelRuntime parallelRuntime(parallelWorld, catalog);
    serialRuntime.SetWorkerPool(&serialWorkers);
    parallelRuntime.SetWorkerPool(&parallelWorkers);
    runtime::SemanticEffectArguments arguments;
    arguments.subject = runtime::SemanticScopeSubject{AlgorithmSemanticScopeSubjectKind::Entity,
        entityType.value, StableEntityId(firstEntity).value, {}};
    AlgorithmExecutionPolicy policy;
    policy.instructionBudget = 2000000;
    if (!CheckIndexedScopeWrites(serialRuntime, parallelWorkers, state, definition.entries.front().effects, policy))
    {
        std::cerr << "Indexed scope writes differ from a literal scan\n";
        return false;
    }
    persistence::RuntimePersistenceService persistence;
    std::uint64_t replays = 0, tail = 0, batches = 0;
    const auto applyParallel = [&](std::optional<ContextEntryId> entry) {
        runtime::ExecutionProfileSession trace([&](const runtime::ExecutionProfileRecord& record) {
            if (record.begin) return;
            const std::string_view stage(record.stage);
            if (stage == "parallel_batch") ++batches;
            if (stage == "parallel_chunks_replayed") replays += record.subject;
            if (stage == "parallel_conflict_backoff") tail += record.subject;
        });
        return parallelRuntime.ApplyContextProgram(definition.id, entry, arguments, 0, policy);
    };
    for (const auto amount : {12, 97})
    {
        arguments.inputs = {{quantity.name, MechanismValue(std::int64_t{amount})}};
        const auto serial = serialRuntime.ApplyContextProgram(definition.id, independentId, arguments, 0, policy);
        const auto parallel = applyParallel(independentId);
        if (!serial || !parallel || serial.status != parallel.status
            || serial.precondition.outcome != parallel.precondition.outcome
            || serial.budget.status != parallel.budget.status
            || serial.budget.instructionsConsumed != parallel.budget.instructionsConsumed
            || serial.effects.commands.size() != parallel.effects.commands.size()
            || serialWorld.Revision() != parallelWorld.Revision()
            || compiled != catalog.FindContextProgram(definition.id)) return false;
        for (const auto entityDefinition : ruleset.requiredEntityDefinitions)
        {
            const auto entity = StableEntityId(entityDefinition);
            const auto* serialState = serialWorld.Components().Find(entity, state.type);
            const auto* parallelState = parallelWorld.Components().Find(entity, state.type);
            if (!serialState || !parallelState
                || serialState->values[slot->value] != MechanismValue(std::int64_t{amount})
                || parallelState->values[slot->value] != serialState->values[slot->value]) return false;
        }
        std::vector<std::uint8_t> serialSave;
        std::vector<std::uint8_t> parallelSave;
        if (!persistence.Save(serialRuntime, serialSave) || !persistence.Save(parallelRuntime, parallelSave)
            || serialSave != parallelSave) return false;
    }
    if (!replays || tail) return false;
    std::int64_t expected = 97;
    arguments.inputs = {{quantity.name, MechanismValue(std::int64_t{1000})}};
    std::uint32_t completeWork = 0;
    for (const bool cold : {true, false})
    {
        replays = tail = 0;
        const auto serial = serialRuntime.ApplyContextProgram(definition.id, accumulateId, arguments, 0, policy);
        const auto parallel = applyParallel(accumulateId);
        if (!serial || !parallel || serial.budget.instructionsConsumed != parallel.budget.instructionsConsumed
            || serial.effects.commands.size() != entityCount || parallel.effects.commands.size() != entityCount
            || (cold ? tail < entityCount / 2 || tail >= entityCount : tail || replays)) return false;
        completeWork = static_cast<std::uint32_t>(serial.budget.instructionsConsumed);
        for (std::size_t index = 0; index < entityCount; ++index)
        {
            const auto* left = std::get_if<ComponentSetFieldCommand>(&serial.effects.commands[index].payload);
            const auto* right = std::get_if<ComponentSetFieldCommand>(&parallel.effects.commands[index].payload);
            if (!left || !right || left->owner != StableEntityId(firstEntity) || right->owner != left->owner
                || right->component != left->component || right->field != left->field
                || left->value.Read() != MechanismValue(++expected) || right->value.Read() != left->value.Read())
                return false;
        }
        std::vector<std::uint8_t> serialSave, parallelSave;
        if (!persistence.Save(serialRuntime, serialSave) || !persistence.Save(parallelRuntime, parallelSave)
            || serialSave != parallelSave) return false;
    }
    std::vector<std::uint8_t> before;
    if (!persistence.Save(serialRuntime, before) || completeWork < 2) return false;
    for (const std::size_t rejectAfter : {std::size_t{1}, entityCount / 2, entityCount})
    {
        const bool exhaustBudget = rejectAfter == entityCount;
        const auto limitValue = exhaustBudget ? std::int64_t{1000} : expected + static_cast<std::int64_t>(rejectAfter);
        arguments.inputs = {{quantity.name, MechanismValue(limitValue)}};
        if (exhaustBudget) policy.instructionBudget = completeWork - 1;
        tail = batches = 0;
        const auto serial = serialRuntime.ApplyContextProgram(definition.id, accumulateId, arguments, 0, policy);
        const auto parallel = applyParallel(accumulateId);
        const auto location = [](const auto& point) { return std::tie(point.source, point.offset, point.line, point.column); };
        if (serial.status != runtime::SemanticTransactionStatus::EffectsRejected || parallel.status != serial.status
            || serial.commit || parallel.commit || (rejectAfter == 1 ? batches != 0 : tail == 0)
            || serial.effects.status != parallel.effects.status
            || (serial.effects.status == runtime::BytecodeTransactionStatus::InstructionBudgetExceeded) != exhaustBudget
            || serial.budget.status != parallel.budget.status || serial.budget.instructionsConsumed != parallel.budget.instructionsConsumed
            || serial.effects.message != parallel.effects.message || !serial.effects.commands.empty() || !parallel.effects.commands.empty()
            || serial.effects.sourceSpan.begin.source != faultSpan.begin.source
            || location(serial.effects.sourceSpan.begin) != location(parallel.effects.sourceSpan.begin)
            || location(serial.effects.sourceSpan.end) != location(parallel.effects.sourceSpan.end)) return false;
        std::vector<std::uint8_t> serialSave, parallelSave;
        if (!persistence.Save(serialRuntime, serialSave) || !persistence.Save(parallelRuntime, parallelSave)
            || serialSave != before || parallelSave != before) return false;
    }
    return true;
}

bool CheckInputListBudget()
{
    const auto entityType = StableEntityTypeId("editor.item");
    const auto entityDefinition = StableEntityDefinitionId(entityType, "editor.first");
    const auto entity = StableEntityId(entityDefinition);
    ComponentSchema state;
    state.canonicalName = "editor.list_inputs";
    state.type = StableComponentTypeId(state.canonicalName);
    state.version = 1;
    MechanismFieldSchema quantity;
    quantity.name = "quantity";
    quantity.kind = MechanismValueKind::Integer;
    quantity.defaultValue = MechanismValue(std::int64_t{0});
    state.fields.push_back(quantity);
    MechanismFieldSchema input;
    input.name = "values";
    input.kind = MechanismValueKind::List;
    input.listElementKind = MechanismValueKind::Integer;
    input.required = true;
    ContextProgramDefinition definition;
    definition.canonicalName = "editor::list_inputs";
    definition.id = StableContextProgramId(definition.canonicalName);
    definition.subject.referenceType = entityType.value;
    definition.subject.inputs.push_back(input);
    definition.precondition.kind = AlgorithmSemanticPredicateKind::Literal;
    definition.precondition.literal = true;
    definition.entries.emplace_back();
    auto& block = definition.entries.front().effects;
    block.scope.root = AlgorithmSemanticScopeRootKind::Subject;
    AlgorithmSemanticEffect write;
    write.kind = AlgorithmSemanticEffectKind::SetComponentField;
    write.component = state.type;
    write.fieldName = quantity.name;
    write.operand.emplace();
    write.operand->root = 0;
    write.operand->nodes.emplace_back();
    write.operand->nodes.front().constant = MechanismValue(std::int64_t{1});
    block.effects.push_back(write);
    ContextProgramRegistry programs;
    if (programs.Register(definition) != ContextProgramRegisterResult::Added) return false;
    programs.Freeze();
    RulesetDefinition ruleset;
    ruleset.canonicalName = "editor.list_inputs.root";
    ruleset.id = StableRulesetId(ruleset.canonicalName);
    ruleset.version = 1;
    ruleset.requiredContextPrograms = {definition.id};
    ruleset.requiredEntityDefinitions = {entityDefinition};
    FrozenRuntimeCatalog catalog;
    RuntimeCompileReport report;
    if (!Compile(ruleset, &programs, catalog, report, {}, &state)) return false;
    const auto slot = catalog.ResolveComponentFieldSlot(state.type, state.version, quantity.name);
    if (!slot) return false;
    world::AuthoritativeWorld world;
    world::InitialWorldBuildReport initial;
    if (!world::InitialWorldBuilder{}.Build(catalog, world, initial)) return false;
    runtime::KernelRuntime runtime(world, catalog);
    runtime::SemanticEffectArguments arguments;
    arguments.subject = runtime::SemanticScopeSubject{AlgorithmSemanticScopeSubjectKind::Entity,
        entityType.value, entity.value, {}};
    MechanismValue::List values;
    for (std::size_t index = 0; index < 256; ++index) values.emplace_back(std::int64_t{1});
    arguments.inputs = {{input.name, MechanismValue(std::move(values))}};
    const auto revision = world.Revision();
    persistence::RuntimePersistenceService persistence;
    std::vector<std::uint8_t> before;
    if (!persistence.Save(runtime, before)) return false;
    AlgorithmExecutionPolicy enough;
    enough.instructionBudget = 4096;
    if (runtime.CheckContextProgram(definition.id, arguments, enough).outcome
        != AlgorithmSemanticPredicateOutcome::Match) return false;
    for (const auto limit : {1U, 16U, 256U})
    {
        AlgorithmExecutionPolicy limited;
        limited.instructionBudget = limit;
        const auto checked = runtime.CheckContextProgram(definition.id, arguments, limited);
        if (checked.outcome != AlgorithmSemanticPredicateOutcome::Fault || !checked.budgetExceeded) return false;
        const auto rejected = runtime.ApplyContextProgram(definition.id, {}, arguments, 0, limited);
        if (rejected.status != runtime::SemanticTransactionStatus::PreconditionRejected
            || rejected.precondition.outcome != AlgorithmSemanticPredicateOutcome::Fault
            || !rejected.precondition.budgetExceeded || rejected.commit || !rejected.effects.commands.empty()
            || rejected.budget.status != runtime::AlgorithmBudgetStatus::InstructionBudgetExceeded
            || rejected.budget.instructionsConsumed != 1
            || world.Revision() != revision) return false;
    }
    const auto* record = world.Components().Find(entity, state.type);
    if (!record || record->values[slot->value] != MechanismValue(std::int64_t{0})) return false;
    std::vector<std::uint8_t> after;
    return persistence.Save(runtime, after) && before == after;
}

bool CheckCallClosure()
{
    const auto type = StableEntityTypeId("editor.item");
    ContextProgramDefinition first;
    first.canonicalName = "editor::chain_a";
    first.id = StableContextProgramId(first.canonicalName);
    first.subject.referenceType = type.value;
    first.precondition.kind = AlgorithmSemanticPredicateKind::Literal;
    first.entries.emplace_back();
    first.entries.front().effects.scope.root = AlgorithmSemanticScopeRootKind::Subject;
    AlgorithmSemanticEffect call;
    call.kind = AlgorithmSemanticEffectKind::CallContext;
    call.contextNamespace = "editor";
    call.dueTickOffset = 0;
    call.operand.emplace();
    call.operand->nodes.emplace_back();
    call.operand->root = 0;
    call.operand->nodes.front().constant = MechanismValue("chain_b");
    first.entries.front().effects.effects.push_back(call);
    auto second = first;
    second.canonicalName = "editor::chain_b";
    second.id = StableContextProgramId(second.canonicalName);
    second.entries.front().effects.effects.front().operand->nodes.front().constant = MechanismValue("chain_a");
    ContextProgramRegistry programs;
    if (programs.Register(first) != ContextProgramRegisterResult::Added
        || programs.Register(second) != ContextProgramRegisterResult::Added) return false;
    programs.Freeze();
    RulesetDefinition ruleset;
    ruleset.id = StableRulesetId("editor.call_closure");
    ruleset.canonicalName = "editor.call_closure";
    ruleset.version = 1;
    const auto definition = StableEntityDefinitionId(type, "editor.first");
    ruleset.requiredEntityDefinitions = {definition};
    ruleset.requiredContextPrograms = {first.id, second.id};
    FrozenRuntimeCatalog catalog;
    RuntimeCompileReport report;
    if (!Compile(ruleset, &programs, catalog, report)) return false;
    world::AuthoritativeWorld world;
    world::InitialWorldBuildReport initial;
    if (!world::InitialWorldBuilder{}.Build(catalog, world, initial)) return false;
    runtime::KernelRuntime runtime(world, catalog);
    runtime::SemanticEffectArguments arguments;
    arguments.subject = runtime::SemanticScopeSubject{AlgorithmSemanticScopeSubjectKind::Entity, type.value, StableEntityId(definition).value, {}};
    AlgorithmExecutionPolicy policy;
    policy.instructionBudget = 128;
    if (!runtime.ApplyContextProgram(first.id, std::nullopt, arguments, 0, policy)) return false;
    const auto calls = runtime.PendingContextCalls();
    if (calls.size() != 1 || calls.front().program != second.id
        || !runtime.ApplyContextCall(calls.front().sequence, std::nullopt, policy)) return false;
    const auto next = runtime.PendingContextCalls();
    if (next.size() != 1 || next.front().program != first.id || next.front().sequence <= calls.front().sequence) return false;
    ruleset.requiredContextPrograms = {first.id};
    FrozenRuntimeCatalog rejected;
    RuntimeCompileReport missing;
    if (Compile(ruleset, &programs, rejected, missing) || missing.issues.empty() || rejected.IsFrozen()) return false;

    auto independent = first;
    independent.canonicalName = "editor::independent";
    independent.id = StableContextProgramId(independent.canonicalName);
    independent.entries.front().effects.effects.front().operand->nodes.front().constant = MechanismValue("independent");
    first.reportUnavailable = true;
    second.reportUnavailable = true;
    second.entries.front().effects.effects.front().operand->nodes.front().constant = MechanismValue("missing");
    ContextProgramRegistry partial;
    if (partial.Register(first) != ContextProgramRegisterResult::Added
        || partial.Register(second) != ContextProgramRegisterResult::Added
        || partial.Register(independent) != ContextProgramRegisterResult::Added) return false;
    partial.Freeze();
    ruleset.requiredContextNamespaces = {"editor"};
    if (Compile(ruleset, &partial, rejected, missing) || missing.issues.empty() || rejected.IsFrozen()) return false;
    ruleset.requiredContextPrograms.clear();
    FrozenRuntimeCatalog available;
    if (!Compile(ruleset, &partial, available, report) || !report.Success()
        || !report.unavailableContexts.count(first.id) || !report.unavailableContexts.count(second.id)
        || available.FindContextProgram(first.id) || available.FindContextProgram(second.id)) return false;
    const auto* retained = available.FindContextProgram(independent.id);
    return retained && retained->entries.size() == 1
        && retained->entries.front().transaction.catalogFingerprint == available.Fingerprint();
}

bool CheckNamespaceSelection()
{
    const auto type = StableEntityTypeId("editor.item");
    const auto makeProgram = [type](std::string name)
    {
        ContextProgramDefinition program;
        program.canonicalName = std::move(name);
        program.id = StableContextProgramId(program.canonicalName);
        program.subject.referenceType = type.value;
        program.precondition.kind = AlgorithmSemanticPredicateKind::Literal;
        program.precondition.literal = true;
        program.entries.emplace_back();
        program.entries.front().effects.scope.root = AlgorithmSemanticScopeRootKind::Subject;
        AlgorithmSemanticEffect create;
        create.kind = AlgorithmSemanticEffectKind::CreateEntity;
        create.entityDefinition = StableEntityDefinitionId(type, "editor.first");
        program.entries.front().effects.effects.push_back(create);
        return program;
    };
    const auto first = makeProgram("tools::first");
    const auto second = makeProgram("tools::second");
    auto excluded = makeProgram("tools.extra::unresolved");
    excluded.entries.front().effects.effects.front().entityDefinition = StableEntityDefinitionId(type, "editor.absent");
    ContextProgramRegistry registry;
    if (registry.Register(first) != ContextProgramRegisterResult::Added
        || registry.Register(second) != ContextProgramRegisterResult::Added
        || registry.Register(excluded) != ContextProgramRegisterResult::Added
        || registry.Register(first) != ContextProgramRegisterResult::Duplicate) return false;
    registry.Freeze();
    RulesetDefinition ruleset;
    ruleset.canonicalName = "editor.namespaces";
    ruleset.id = StableRulesetId(ruleset.canonicalName);
    ruleset.version = 1;
    ruleset.requiredContextNamespaces = {"tools"};
    FrozenRuntimeCatalog catalog;
    RuntimeCompileReport report;
    if (!Compile(ruleset, &registry, catalog, report)
        || catalog.ContextProgramCount() != 2 || catalog.EntityDefinitionCount() != 1
        || !catalog.FindContextProgram(first.id) || !catalog.FindContextProgram(second.id)
        || catalog.FindContextProgram(excluded.id) || !ruleset.requiredContextPrograms.empty()) return false;
    auto overlap = ruleset;
    overlap.requiredContextPrograms = {first.id};
    FrozenRuntimeCatalog overlapping;
    if (!Compile(overlap, &registry, overlapping, report)
        || overlapping.ContextProgramCount() != 2
        || overlapping.Fingerprint() != catalog.Fingerprint()) return false;
    ContextProgramRegistry reordered;
    if (reordered.Register(excluded) != ContextProgramRegisterResult::Added
        || reordered.Register(second) != ContextProgramRegisterResult::Added
        || reordered.Register(first) != ContextProgramRegisterResult::Added) return false;
    reordered.Freeze();
    FrozenRuntimeCatalog reorderedCatalog;
    if (!Compile(ruleset, &reordered, reorderedCatalog, report)
        || reorderedCatalog.Fingerprint() != catalog.Fingerprint()) return false;
    const auto third = makeProgram("tools::third");
    ContextProgramRegistry expanded;
    if (expanded.Register(first) != ContextProgramRegisterResult::Added
        || expanded.Register(second) != ContextProgramRegisterResult::Added
        || expanded.Register(third) != ContextProgramRegisterResult::Added) return false;
    expanded.Freeze();
    FrozenRuntimeCatalog expandedCatalog;
    if (!Compile(ruleset, &expanded, expandedCatalog, report)
        || expandedCatalog.ContextProgramCount() != 3
        || expandedCatalog.Fingerprint() == catalog.Fingerprint()) return false;
    const auto expectFailure = [&](RulesetDefinition invalid, const ContextProgramRegistry* programs,
                                   RuntimeCompileIssueCode code)
    {
        FrozenRuntimeCatalog rejected = catalog;
        RuntimeCompileReport failure;
        return !Compile(invalid, programs, rejected, failure) && !rejected.IsFrozen()
            && !failure.issues.empty() && failure.issues.front().code == code;
    };
    auto invalid = ruleset;
    invalid.requiredContextNamespaces = {""};
    if (IsValidRulesetDefinition(invalid)
        || !expectFailure(invalid, &registry, RuntimeCompileIssueCode::ContextProgramNamespaceInvalid)) return false;
    invalid.requiredContextNamespaces = {"tools::first"};
    if (!expectFailure(invalid, &registry, RuntimeCompileIssueCode::ContextProgramNamespaceInvalid)) return false;
    invalid.requiredContextNamespaces = {"tool"};
    if (!expectFailure(invalid, &registry, RuntimeCompileIssueCode::ContextProgramNamespaceMissing)) return false;
    invalid.requiredContextNamespaces = {"tools", "tools"};
    if (IsValidRulesetDefinition(invalid)
        || !expectFailure(invalid, &registry, RuntimeCompileIssueCode::ContextProgramSelectionDuplicate)) return false;
    invalid = ruleset;
    invalid.requiredContextPrograms = {first.id, first.id};
    if (!expectFailure(invalid, &registry, RuntimeCompileIssueCode::ContextProgramSelectionDuplicate)
        || !expectFailure(ruleset, nullptr, RuntimeCompileIssueCode::IntegrityValidationFailed)) return false;
    ContextProgramRegistry unfrozen;
    if (!expectFailure(ruleset, &unfrozen, RuntimeCompileIssueCode::IntegrityValidationFailed)) return false;
    invalid = ruleset;
    invalid.requiredContextNamespaces = {"tools.extra"};
    FrozenRuntimeCatalog rejected;
    if (Compile(invalid, &registry, rejected, report) || rejected.IsFrozen() || report.issues.empty()) return false;
    ContextProgramRegistry malformed;
    if (malformed.Register(makeProgram("tools::")) != ContextProgramRegisterResult::Added) return false;
    malformed.Freeze();
    if (!expectFailure(ruleset, &malformed, RuntimeCompileIssueCode::ContextProgramNamespaceInvalid)) return false;
    RootRulesetDefinition root;
    root.ruleset = ruleset;
    RulesetDefinition composed;
    RulesetCompositionReport composition;
    if (!RulesetComposer{}.Compose(root, {}, composed, composition)
        || composed.requiredContextNamespaces != ruleset.requiredContextNamespaces) return false;
    SourceLockEntry source;
    source.package = StablePackageId("editor.content");
    source.packageVersion = {1, 0, 0};
    source.sourceLayer = "editor";
    source.virtualPath = "programs.txt";
    source.fingerprint = 100;
    source.size = 40;
    FrozenRuntimeCatalog locked;
    if (!Compile(ruleset, &registry, locked, report, {source})) return false;
    ++source.fingerprint;
    FrozenRuntimeCatalog changed;
    if (!Compile(ruleset, &registry, changed, report, {source})
        || changed.Fingerprint() == locked.Fingerprint()) return false;
    return true;
}

bool CheckSharedContextTransactions()
{
    const auto span = [](std::uint32_t source, std::size_t offset = 0) -> AlgorithmSourceSpan {
        return {{source, offset, 1, 1}, {source, offset + 8, 1, 9}};
    };
    const auto constant = [](MechanismValue value, AlgorithmSourceSpan source) {
        AlgorithmSemanticExpression expression;
        expression.root = 0;
        expression.nodes.emplace_back();
        expression.nodes.front().constant = std::move(value);
        expression.nodes.front().sourceSpan = source;
        return expression;
    };
    ComponentSchema state;
    state.type = StableComponentTypeId("editor.shared_state");
    state.canonicalName = "editor.shared_state";
    state.version = 1;
    MechanismFieldSchema enabled;
    enabled.name = "enabled";
    enabled.kind = MechanismValueKind::Boolean;
    enabled.defaultValue = MechanismValue(true);
    state.fields.push_back(enabled);
    MechanismFieldSchema count;
    count.name = "count";
    count.kind = MechanismValueKind::Integer;
    count.defaultValue = MechanismValue(std::int64_t{0});
    state.fields.push_back(count);
    const auto field = [&](const std::string& name, AlgorithmSourceSpan source) {
        auto expression = constant(MechanismValue{}, source);
        expression.nodes.front().kind = AlgorithmSemanticExpressionKind::ScopeValue;
        AlgorithmSemanticExpressionNode read;
        read.kind = AlgorithmSemanticExpressionKind::Field;
        read.fieldKind = AlgorithmSemanticFieldKind::Component;
        read.component = state.type;
        read.fieldName = name;
        read.target = 0;
        read.sourceSpan = source;
        expression.nodes.push_back(std::move(read));
        expression.root = 1;
        return expression;
    };
    const auto update = [&](AlgorithmBinaryOperator operation, std::int64_t amount, AlgorithmSourceSpan source) {
        AlgorithmSemanticEffect effect;
        effect.kind = AlgorithmSemanticEffectKind::SetComponentField;
        effect.component = state.type;
        effect.fieldName = "count";
        effect.sourceSpan = source;
        effect.operand = field("count", source);
        effect.operand->nodes.push_back(constant(MechanismValue(amount), source).nodes.front());
        AlgorithmSemanticExpressionNode binary;
        binary.kind = AlgorithmSemanticExpressionKind::Binary;
        binary.binaryOperator = operation;
        binary.left = 1;
        binary.right = 2;
        binary.sourceSpan = source;
        effect.operand->nodes.push_back(std::move(binary));
        effect.operand->root = 3;
        return effect;
    };
    const auto call = [](std::shared_ptr<const AlgorithmSemanticEffectTemplate> definition, AlgorithmSourceSpan source) {
        AlgorithmSemanticEffectBlock block;
        block.scope.root = AlgorithmSemanticScopeRootKind::Current;
        block.sourceSpan = source;
        block.templateCall = std::make_shared<AlgorithmSemanticTemplateCall>();
        block.templateCall->definition = std::move(definition);
        return block;
    };
    auto chain = std::make_shared<AlgorithmSemanticEffectTemplate>();
    chain->identity = "editor.macro0";
    chain->body.scope.root = AlgorithmSemanticScopeRootKind::Current;
    chain->body.sourceSpan = span(920);
    chain->body.effects.push_back(update(AlgorithmBinaryOperator::Add, 1, span(920)));
    for (std::size_t index = 1; index < 10; ++index)
    {
        auto parent = std::make_shared<AlgorithmSemanticEffectTemplate>();
        parent->identity = "editor.macro" + std::to_string(index);
        parent->body.scope.root = AlgorithmSemanticScopeRootKind::Current;
        parent->body.sourceSpan = span(920, index * 16);
        parent->body.blocks = {call(chain, span(920, index * 16)), call(chain, span(920, index * 16 + 8))};
        chain = std::move(parent);
    }
    auto common = std::make_shared<AlgorithmSemanticEffectTemplate>();
    common->identity = "editor::shared::common_effect";
    common->contextProgramBody = true;
    common->body = call(chain, span(921));
    ContextProgramDefinition definition;
    definition.canonicalName = "editor::shared";
    definition.id = StableContextProgramId(definition.canonicalName);
    definition.subject.referenceType = StableEntityTypeId("editor.item").value;
    definition.sourceSpan = span(921);
    definition.precondition.kind = AlgorithmSemanticPredicateKind::And;
    definition.precondition.sourceSpan = span(911);
    AlgorithmSemanticPredicate eligible;
    eligible.kind = AlgorithmSemanticPredicateKind::Compare;
    eligible.left = field("enabled", span(911));
    eligible.right = constant(MechanismValue(true), span(911));
    eligible.compare = AlgorithmCompareOperator::Equal;
    eligible.sourceSpan = span(911);
    definition.precondition.children.push_back(eligible);
    AlgorithmSemanticPredicate library;
    library.kind = AlgorithmSemanticPredicateKind::Exists;
    library.scope.emplace();
    library.scope->root = AlgorithmSemanticScopeRootKind::StaticDefinitionType;
    library.scope->staticDefinitionType = StableStaticDefinitionTypeId("editor.filter");
    library.sourceSpan = span(911, 8);
    definition.precondition.children.push_back(library);
    for (std::size_t index = 0; index < 16; ++index)
    {
        ContextEntryDefinition entry;
        entry.name = "choice" + std::to_string(index);
        entry.id = StableContextEntryId(definition.id, entry.name);
        entry.effects.scope.root = AlgorithmSemanticScopeRootKind::Subject;
        entry.effects.sourceSpan = definition.sourceSpan;
        entry.effects.blocks.push_back(call(common, span(912, index * 16)));
        AlgorithmSemanticEffectBlock choice;
        choice.scope.root = AlgorithmSemanticScopeRootKind::Current;
        choice.sourceSpan = span(913, index * 16);
        choice.effects.push_back(update(index == 1 ? AlgorithmBinaryOperator::Divide : AlgorithmBinaryOperator::Multiply,
            index == 1 ? 0 : static_cast<std::int64_t>(index + 2), choice.sourceSpan));
        entry.effects.blocks.push_back(std::move(choice));
        entry.effects.sequence = {{AlgorithmSemanticEffectBlock::StepKind::Block, 0},
            {AlgorithmSemanticEffectBlock::StepKind::Block, 1}};
        definition.entries.push_back(std::move(entry));
    }
    ContextProgramDefinition nested;
    nested.canonicalName = "editor::nested_shared";
    nested.id = StableContextProgramId(nested.canonicalName);
    nested.subject = definition.subject;
    nested.precondition.kind = AlgorithmSemanticPredicateKind::Literal;
    nested.precondition.literal = true;
    nested.entries.emplace_back();
    auto& nestedEffects = nested.entries.front().effects;
    nestedEffects.scope.root = AlgorithmSemanticScopeRootKind::Subject;
    AlgorithmSemanticEffect disable;
    disable.kind = AlgorithmSemanticEffectKind::SetComponentField;
    disable.component = state.type;
    disable.fieldName = "enabled";
    disable.operand = constant(MechanismValue(false), span(914));
    nestedEffects.effects.push_back(disable);
    AlgorithmSemanticEffect invoke;
    invoke.kind = AlgorithmSemanticEffectKind::InvokeContext;
    invoke.contextNamespace = "editor";
    invoke.invocationEntry = "choice0";
    invoke.operand = constant(MechanismValue("shared"), span(914, 8));
    nestedEffects.effects.push_back(invoke);
    ContextProgramRegistry registry;
    if (registry.Register(definition) != ContextProgramRegisterResult::Added
        || registry.Register(nested) != ContextProgramRegisterResult::Added) return false;
    registry.Freeze();
    RulesetDefinition ruleset;
    ruleset.canonicalName = "editor.shared";
    ruleset.id = StableRulesetId(ruleset.canonicalName);
    ruleset.version = 1;
    const auto entityDefinition = StableEntityDefinitionId(StableEntityTypeId("editor.item"), "editor.first");
    ruleset.requiredEntityDefinitions = {entityDefinition};
    ruleset.requiredContextPrograms = {definition.id, nested.id};
    FrozenRuntimeCatalog catalog;
    RuntimeCompileReport report;
    if (!Compile(ruleset, &registry, catalog, report, {}, &state)
        || catalog.EntityDefinitionCount() != 1 || catalog.StaticDefinitionCount() != 1) return false;
    const auto* compiled = catalog.FindContextProgram(definition.id);
    if (!compiled || !compiled->sharedPrecondition || !compiled->Precondition().resolved
        || compiled->precondition.resolved || compiled->Precondition().predicate.sourceSpan.begin.source != 911) return false;
    std::shared_ptr<const AlgorithmSemanticResolvedTemplate> sharedProgram;
    for (const auto& entry : compiled->entries)
    {
        const auto& transaction = entry.transaction;
        const auto& invocation = transaction.effects.block.blocks.front().templateCall;
        if (!invocation || !invocation->program || transaction.precondition.resolved
            || transaction.sharedPrecondition != compiled->sharedPrecondition
            || &transaction.Precondition() != &compiled->Precondition()) return false;
        if (!sharedProgram) sharedProgram = invocation->program;
        // A resolved call keeps a runtime header of the shared body, not the
        // authored body: one header per definition, carrying its identity.
        if (invocation->program != sharedProgram || !invocation->definition
            || !invocation->definition->runtimeHeader || invocation->definition == common
            || invocation->definition->identity != common->identity
            || !invocation->definition->body.blocks.empty() || !invocation->definition->body.effects.empty()
            || invocation->definition->body.sourceSpan.begin.offset != common->body.sourceSpan.begin.offset
            || invocation->definition != compiled->entries.front().transaction.effects.block.blocks.front()
                .templateCall->definition) return false;
    }
    std::set<const AlgorithmSemanticResolvedTemplate*> programs;
    std::size_t templateCalls = 0;
    const auto visit = [&](const auto& self, const AlgorithmSemanticEffectBlock& block) -> bool {
        if (block.templateCall)
        {
            ++templateCalls;
            const auto& program = block.templateCall->program;
            if (!program || (programs.insert(program.get()).second && !self(self, program->body))) return false;
        }
        for (const auto& child : block.blocks)
            if (!self(self, child)) return false;
        return true;
    };
    for (const auto& entry : compiled->entries)
        if (!visit(visit, entry.transaction.effects.block)) return false;
    if (programs.size() != 11 || templateCalls != 35) return false;
    AlgorithmSemanticContextTransaction legacy;
    legacy.precondition = compiled->Precondition();
    if (&legacy.Precondition() != &legacy.precondition) return false;
    auto copiedCatalog = catalog;
    if (&copiedCatalog.FindContextProgram(definition.id)->Precondition() != &compiled->Precondition()) return false;
    world::AuthoritativeWorld world;
    world::InitialWorldBuildReport initial;
    if (!world::InitialWorldBuilder{}.Build(catalog, world, initial)) return false;
    runtime::KernelRuntime runtime(world, catalog);
    runtime::SemanticEffectArguments arguments;
    const auto entity = StableEntityId(entityDefinition);
    arguments.subject = runtime::SemanticScopeSubject{AlgorithmSemanticScopeSubjectKind::Entity,
        *definition.subject.referenceType, entity.value, {}};
    const auto countSlot = catalog.ResolveComponentFieldSlot(state.type, 1, "count");
    const auto enabledSlot = catalog.ResolveComponentFieldSlot(state.type, 1, "enabled");
    if (!countSlot || !enabledSlot) return false;
    const auto read = [&] { return world.Components().Find(entity, state.type)->values[countSlot->value]; };
    const auto setEnabled = [&](bool value) {
        WorldTransaction transaction;
        transaction.commands.push_back(WorldCommand::SetComponentField(entity, state.type, *enabledSlot, MechanismValue(value)));
        return runtime.ApplyImmediate(transaction, 0);
    };
    AlgorithmExecutionPolicy policy;
    policy.instructionBudget = 1000000;
    const auto choice = definition.entries[0].id;
    const auto rejectedChoice = definition.entries[1].id;
    const auto revision = world.Revision();
    if (runtime.CheckContextProgram(definition.id, arguments, policy).outcome != AlgorithmSemanticPredicateOutcome::Match) return false;
    const auto failed = runtime.ApplyContextProgram(definition.id, rejectedChoice, arguments, 0, policy);
    if (failed.status != runtime::SemanticTransactionStatus::EffectsRejected || failed.commit
        || read() != MechanismValue(std::int64_t{0}) || world.Revision() != revision
        || failed.effects.sourceSpan.begin.source != 913 || failed.effects.sourceSpan.begin.offset != 16) return false;
    const auto nestedFailure = runtime.ApplyContextProgram(nested.id, std::nullopt, arguments, 0, policy);
    if (nestedFailure.status != runtime::SemanticTransactionStatus::EffectsRejected || nestedFailure.commit
        || world.Revision() != revision || read() != MechanismValue(std::int64_t{0})
        || runtime.CheckContextProgram(definition.id, arguments, policy).outcome != AlgorithmSemanticPredicateOutcome::Match) return false;
    if (!setEnabled(false)) return false;
    const auto changedRevision = world.Revision();
    const auto rechecked = runtime.ApplyContextProgram(definition.id, choice, arguments, 0, policy);
    if (rechecked.status != runtime::SemanticTransactionStatus::PreconditionRejected || rechecked.commit
        || world.Revision() != changedRevision || read() != MechanismValue(std::int64_t{0})) return false;
    if (!setEnabled(true)) return false;
    WorldCommand request;
    if (!runtime.PrepareContextCall(definition.id, arguments, 0, request)
        || !runtime.ApplyImmediate(WorldTransaction{{request}}, 0)) return false;
    const auto pending = runtime.PendingContextCalls();
    if (pending.size() != 1 || !setEnabled(false)) return false;
    if (runtime.ApplyContextCall(pending.front().sequence, choice, policy).status
            != runtime::SemanticTransactionStatus::PreconditionRejected
        || runtime.PendingContextCalls().size() != 1 || !setEnabled(true)) return false;
    const auto pendingRevision = world.Revision();
    if (runtime.ApplyContextCall(pending.front().sequence, rejectedChoice, policy).status
            != runtime::SemanticTransactionStatus::EffectsRejected
        || runtime.PendingContextCalls().size() != 1 || world.Revision() != pendingRevision
        || read() != MechanismValue(std::int64_t{0})) return false;
    if (!runtime.ApplyContextCall(pending.front().sequence, choice, policy)
        || !runtime.PendingContextCalls().empty() || world.Revision() != pendingRevision + 1
        || read() != MechanismValue(std::int64_t{1024})) return false;
    const auto successRevision = world.Revision();
    return runtime.ApplyContextProgram(definition.id, definition.entries[2].id, arguments, 0, policy)
        && world.Revision() == successRevision + 1 && read() == MechanismValue(std::int64_t{6144});
}

}

int main()
{
    const auto itemType = StableEntityTypeId("editor.item");
    const auto itemDefinition = StableEntityDefinitionId(itemType, "editor.first");
    ContextProgramDefinition reset;
    reset.canonicalName = "editor::reset";
    reset.id = StableContextProgramId(reset.canonicalName);
    reset.subject.referenceType = itemType.value;
    reset.precondition.kind = AlgorithmSemanticPredicateKind::Literal;
    reset.sourceSpan.begin = {911, 4, 2, 1};
    reset.sourceSpan.end = {911, 9, 2, 6};
    ContextEntryDefinition entry;
    entry.effects.scope.root = AlgorithmSemanticScopeRootKind::Subject;
    AlgorithmSemanticEffect destroy;
    destroy.kind = AlgorithmSemanticEffectKind::DestroyEntity;
    entry.effects.effects.push_back(destroy);
    AlgorithmSemanticEffect create;
    create.kind = AlgorithmSemanticEffectKind::CreateEntity;
    create.entityDefinition = itemDefinition;
    entry.effects.effects.push_back(create);
    reset.entries.push_back(entry);
    ContextProgramDefinition::Predicate display;
    display.name = "available";
    display.id = StableContextPredicateId(reset.id, display.name);
    display.predicate.kind = AlgorithmSemanticPredicateKind::Literal;
    display.predicate.literal = false;
    display.predicate.sourceSpan = reset.sourceSpan;
    reset.predicates.push_back(display);
    AlgorithmSemanticContextRole sourceRole;
    sourceRole.schema.name = "source";
    sourceRole.schema.referenceKind = MechanismReferenceKind::Entity;
    sourceRole.schema.referenceType = itemType.value;
    sourceRole.schema.minimumCount = 0;
    sourceRole.schema.maximumCount = 1;
    sourceRole.missing = AlgorithmSemanticRoleMissingPolicy::Missing;
    sourceRole.sourceSpan = reset.sourceSpan;
    reset.subject.roles.push_back(sourceRole);
    ContextProgramDefinition::Predicate hasSource;
    hasSource.name = "has_source";
    hasSource.id = StableContextPredicateId(reset.id, hasSource.name);
    hasSource.predicate.kind = AlgorithmSemanticPredicateKind::Exists;
    hasSource.predicate.sourceSpan = reset.sourceSpan;
    hasSource.predicate.scope.emplace();
    hasSource.predicate.scope->root = AlgorithmSemanticScopeRootKind::Role;
    hasSource.predicate.scope->role = "source";
    hasSource.predicate.scope->sourceSpan = reset.sourceSpan;
    reset.predicates.push_back(hasSource);
    ContextProgramDefinition::Predicate library;
    library.name = "has_filters";
    library.id = StableContextPredicateId(reset.id, library.name);
    library.predicate.kind = AlgorithmSemanticPredicateKind::Exists;
    library.predicate.scope.emplace();
    library.predicate.scope->root = AlgorithmSemanticScopeRootKind::StaticDefinitionType;
    library.predicate.scope->staticDefinitionType = StableStaticDefinitionTypeId("editor.filter");
    reset.predicates.push_back(library);
    ContextProgramDefinition random = reset;
    random.canonicalName = "editor::seed";
    random.id = StableContextProgramId(random.canonicalName);
    for (auto& predicate : random.predicates)
        predicate.id = StableContextPredicateId(random.id, predicate.name);
    random.entries.front().name = "explicit";
    random.entries.front().id = StableContextEntryId(random.id, "explicit");
    random.entries.front().effects.effects.clear();
    AlgorithmSemanticEffect seed;
    seed.kind = AlgorithmSemanticEffectKind::CreateRngStream;
    seed.rngStream = StableRngStreamId("editor.preview");
    seed.rngSeed = 42;
    random.entries.front().effects.effects.push_back(seed);
    ContextProgramRegistry registry;
    ContextProgramRegistry predicateRegistry;
    auto duplicatePredicate = reset;
    duplicatePredicate.predicates.push_back(display);
    if (predicateRegistry.Register(duplicatePredicate) != ContextProgramRegisterResult::Duplicate) return 18;
    auto foreignPredicate = reset;
    foreignPredicate.predicates.front().id = random.predicates.front().id;
    if (predicateRegistry.Register(foreignPredicate) != ContextProgramRegisterResult::Invalid) return 19;
    if (registry.Register(reset) != ContextProgramRegisterResult::Added
        || registry.Register(random) != ContextProgramRegisterResult::Added
        || registry.Register(reset) != ContextProgramRegisterResult::Duplicate) return 1;
    auto invalid = random;
    invalid.canonicalName = "editor::bad";
    invalid.id = StableContextProgramId(invalid.canonicalName);
    if (registry.Register(invalid) != ContextProgramRegisterResult::Invalid) return 2;
    registry.Freeze();
    if (registry.Register(reset) != ContextProgramRegisterResult::Frozen) return 3;
    RulesetDefinition base;
    base.canonicalName = "editor.root";
    base.id = StableRulesetId(base.canonicalName);
    base.version = 1;
    FrozenRuntimeCatalog baseline;
    RuntimeCompileReport report;
    if (!Compile(base, &registry, baseline, report) || baseline.ContextProgramCount() != 0
        || baseline.EntityDefinitionCount() != 0 || baseline.StaticDefinitionCount() != 0) return 4;
    auto selected = base;
    selected.requiredContextPrograms = {reset.id, random.id};
    FrozenRuntimeCatalog catalog;
    if (!Compile(selected, &registry, catalog, report))
    {
        for (const auto& issue : report.issues) std::cerr << issue.message << '\n';
        return 5;
    }
    if (catalog.ContextProgramCount() != 2 || catalog.EntityDefinitionCount() != 1
        || catalog.StaticDefinitionCount() != 1
        || catalog.Fingerprint() == baseline.Fingerprint()
        || !catalog.FindContextProgram(reset.id)
        || catalog.FindContextProgram(reset.id)->sourceSpan.begin.source != 911) return 6;
    auto reordered = selected;
    std::reverse(reordered.requiredContextPrograms.begin(), reordered.requiredContextPrograms.end());
    FrozenRuntimeCatalog reorderedCatalog;
    if (!Compile(reordered, &registry, reorderedCatalog, report)
        || reorderedCatalog.Fingerprint() != catalog.Fingerprint()) return 7;
    FrozenRuntimeCatalog rejected = catalog;
    if (Compile(selected, nullptr, rejected, report) || rejected.IsFrozen()) return 8;
    auto missing = selected;
    missing.requiredContextPrograms.push_back(StableContextProgramId("editor::missing"));
    if (Compile(missing, &registry, rejected, report) || rejected.IsFrozen()) return 9;
    auto duplicate = selected;
    duplicate.requiredContextPrograms.push_back(reset.id);
    if (Compile(duplicate, &registry, rejected, report) || rejected.IsFrozen()) return 10;
    ContextProgramRegistry broken;
    auto badType = reset;
    badType.subject.referenceKind = MechanismReferenceKind::Relation;
    if (broken.Register(badType) != ContextProgramRegisterResult::Added) return 11;
    broken.Freeze();
    auto onlyReset = base;
    onlyReset.requiredContextPrograms = {reset.id};
    if (Compile(onlyReset, &broken, rejected, report) || rejected.IsFrozen()
        || report.issues.empty()) return 12;
    ContextProgramRegistry badQuery;
    auto unresolvedQuery = reset;
    unresolvedQuery.predicates.front().predicate.kind = AlgorithmSemanticPredicateKind::Compare;
    if (badQuery.Register(unresolvedQuery) != ContextProgramRegisterResult::Added) return 20;
    badQuery.Freeze();
    if (Compile(onlyReset, &badQuery, rejected, report) || rejected.IsFrozen()
        || report.issues.empty() || report.issues.front().sourceSpan.begin.source != 911) return 21;
    RootRulesetDefinition root;
    root.ruleset = base;
    root.extensionPolicy.allowedAdditions = {RulesetContractKind::ContextProgram};
    ExtensionRulesetDefinition extension;
    extension.id = StableRulesetId("editor.extension");
    extension.canonicalName = "editor.extension";
    extension.version = 1;
    extension.targetRoot = base.id;
    extension.targetRootCanonicalName = base.canonicalName;
    extension.requiredContextPrograms = {reset.id};
    RulesetDefinition composed;
    RulesetCompositionReport composition;
    if (!RulesetComposer{}.Compose(root, {extension}, composed, composition)
        || composed.requiredContextPrograms != onlyReset.requiredContextPrograms) return 13;
    root.extensionPolicy.allowedAdditions.clear();
    if (RulesetComposer{}.Compose(root, {extension}, composed, composition)) return 14;
    world::AuthoritativeWorld world;
    world::InitialWorldBuildReport initial;
    if (!world::InitialWorldBuilder{}.Build(catalog, world, initial)) return 15;
    runtime::KernelRuntime runtime(world, catalog);
    runtime::SemanticEffectArguments arguments;
    arguments.subject = runtime::SemanticScopeSubject{
        AlgorithmSemanticScopeSubjectKind::Entity, itemType.value, StableEntityId(itemDefinition).value, {}};
    AlgorithmExecutionPolicy policy;
    policy.instructionBudget = 128;
    const auto beforeQuery = world.Revision();
    const auto displayResult = runtime.QueryContextPredicate(reset.id, display.id, arguments, policy);
    if (runtime.CheckContextProgram(reset.id, arguments, policy).outcome != AlgorithmSemanticPredicateOutcome::Match
        || displayResult.outcome != AlgorithmSemanticPredicateOutcome::NoMatch
        || runtime.QueryContextPredicate(random.id, display.id, arguments, policy).outcome
            != AlgorithmSemanticPredicateOutcome::Fault
        || runtime.QueryContextPredicate(reset.id, {}, arguments, policy).outcome
            != AlgorithmSemanticPredicateOutcome::Fault
        || runtime.CheckContextProgram({}, arguments, policy).outcome != AlgorithmSemanticPredicateOutcome::Fault
        || runtime.QueryContextPredicate(reset.id, library.id, arguments, policy).outcome
            != AlgorithmSemanticPredicateOutcome::Match
        || world.Revision() != beforeQuery
        || catalog.Describe(display.id) != "context_predicate.v1:editor::reset::available") return 22;
    auto withSource = arguments;
    if (runtime.QueryContextPredicate(reset.id, hasSource.id, withSource, policy).outcome
        != AlgorithmSemanticPredicateOutcome::Missing) return 23;
    withSource.roles = {std::vector<MechanismReference>{}};
    if (runtime.QueryContextPredicate(reset.id, hasSource.id, withSource, policy).outcome
        != AlgorithmSemanticPredicateOutcome::NoMatch) return 24;
    withSource.roles.front()->push_back({MechanismReferenceKind::Entity, itemType.value,
        StableEntityId(itemDefinition).value});
    if (runtime.QueryContextPredicate(reset.id, hasSource.id, withSource, policy).outcome
        != AlgorithmSemanticPredicateOutcome::Match) return 25;
    withSource.roles.front()->push_back(withSource.roles.front()->front());
    if (runtime.QueryContextPredicate(reset.id, hasSource.id, withSource, policy).outcome
        != AlgorithmSemanticPredicateOutcome::Fault) return 26;
    if (!runtime.ApplyContextProgram(reset.id, std::nullopt, arguments, 0, policy)
        || runtime.ApplyContextProgram(random.id, std::nullopt, arguments, 0, policy).status
            != runtime::SemanticTransactionStatus::EntryMissing
        || runtime.ApplyContextProgram(random.id, StableContextEntryId(reset.id, "explicit"), arguments, 0, policy).status
            != runtime::SemanticTransactionStatus::EntryMissing
        || !runtime.ApplyContextProgram(random.id, random.entries.front().id, arguments, 0, policy)) return 16;
    const auto revision = world.Revision();
    if (runtime.ApplyContextProgram(random.id, random.entries.front().id, arguments, 0, policy)
        || world.Revision() != revision) return 17;
    if (!CheckCallClosure()) return 27;
    if (!CheckTypedInputs()) { std::cerr << "Typed Context inputs failed\n"; return 33; }
    if (!CheckRequiredPostcondition()) { std::cerr << "Pure postcondition did not preserve atomic Context writes\n"; return 36; }
    if (!CheckParallelInputs()) { std::cerr << "Parallel Context inputs differ from serial execution\n"; return 34; }
    if (!CheckInputListBudget()) { std::cerr << "Context List inputs bypassed the precondition budget\n"; return 35; }
    if (!CheckNamespaceSelection()) return 28;
    if (!CheckSharedContextTransactions())
    {
        std::cerr << "Shared context storage, binary template size, atomicity or revalidation failed\n";
        return 32;
    }
    if (catalog.HasAlgorithmEntryPoint(AlgorithmEntryPoint::Event)
        || runtime.PendingAlgorithmEventCount() != 0 || runtime.Events().Empty()) return 29;
    world::AuthoritativeWorld dispatchWorld;
    if (!world::InitialWorldBuilder{}.Build(catalog, dispatchWorld, initial)) return 30;
    runtime::KernelRuntime dispatchRuntime(dispatchWorld, catalog, runtime::WorldEventRetention::DispatchOnly);
    for (int iteration = 0; iteration < 128; ++iteration)
    {
        if (!dispatchRuntime.ApplyContextProgram(reset.id, std::nullopt, arguments, 0, policy)
            || !dispatchRuntime.Events().Empty() || dispatchRuntime.PendingAlgorithmEventCount() != 0) return 31;
    }
    std::cout << "Context program probe: passed\n";
    return 0;
}
