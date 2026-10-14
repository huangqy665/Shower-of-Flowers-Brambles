#include <algorithm>
#include <iostream>

#include "context_program.hpp"
#include "initial_world_builder.hpp"
#include "kernel_runtime.hpp"
#include "runtime_compiler.hpp"
#include "ruleset_composition.hpp"

namespace {

using namespace dillen;
using namespace dillen::kernel;

bool Compile(const RulesetDefinition& ruleset, const ContextProgramRegistry* programs,
    FrozenRuntimeCatalog& output, RuntimeCompileReport& report)
{
    ComponentSchemaRegistry components;
    components.Freeze();
    EntityDefinitionRegistry entities;
    EntityDefinition item;
    item.type = StableEntityTypeId("editor.item");
    item.canonicalName = "editor.first";
    item.source.sourceName = "context_program_probe";
    item.id = StableEntityDefinitionId(item.type, item.canonicalName);
    if (entities.Declare(item, components) != EntityDefinitionDeclareResult::Added) return false;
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
    if (!PackageLockBuilder{}.Resolve(manifests, ruleset, packages, packageReport)
        || !SourceLockBuilder{}.Build({}, sources, message)) return false;
    return RuntimeCompiler{}.Compile(ruleset, packages, sources, schemas, components,
        relationSchemas, staticSchemas, algorithms, definitions, entities, relations,
        staticDefinitions, spawns, capabilities, output, report, nullptr, programs);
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
    std::cout << "Context program probe: passed\n";
    return 0;
}
