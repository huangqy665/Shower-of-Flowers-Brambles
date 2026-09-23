// A Query Binding that carries a Scope.
//
// Before this, a binding could say exactly one thing: "this subject, at most
// one relation hop, one field". An Algorithm has had N hops, N filters and
// nested scopes since the Semantic IR existed, and Presentation could reach
// none of it. §4.9.5 made the Scope machinery callable without an Algorithm;
// this is the binding actually using it.
//
// Four claims, and the second is the one that makes the rest mean anything:
//
//   * a scoped binding returns MANY values, not one;
//   * the Scope starts from the subject handed in AT EVALUATION TIME -- two
//     different subjects give two different answers through one compiled
//     binding. Without this check, a Scope that ignored its subject entirely
//     and enumerated the world would satisfy every other assertion here;
//   * filters apply, so "the neighbours" and "the neighbours above rank 2"
//     are different queries;
//   * QueryCardinality is enforced. It had been copied into the compiled
//     binding and never read since the type was written -- a declaration with
//     no consequence is the same as no declaration.
//
// Plus the compile-time half: `root = invocation` in a Query Binding is
// rejected when the binding compiles, not when the panel first draws.
#include <algorithm>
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
#include "query_binding.hpp"
#include "query_evaluator.hpp"
#include "relation_definition_registry.hpp"
#include "relation_schema.hpp"
#include "ruleset.hpp"
#include "runtime_capability_contract.hpp"
#include "runtime_compiler.hpp"
#include "source_lock.hpp"
#include "static_definition_registry.hpp"

namespace {

using namespace dillen;
using namespace dillen::kernel;

int failures = 0;

void Check(bool condition, const std::string& what)
{
    if (!condition)
    {
        std::cerr << "query scope binding: " << what << '\n';
        ++failures;
    }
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
    entity.source.sourceName = "query_scope_binding_probe";
    entity.components.push_back({profile, 1, {
        {"rank", MechanismValue(rank)}
    }});
    return entity;
}

RelationDefinition MakeRelation(
    RelationTypeId type,
    const std::string& name,
    EntityDefinitionId source,
    EntityDefinitionId target
)
{
    RelationDefinition relation;
    relation.type = type;
    relation.schemaVersion = 1;
    relation.canonicalName = name;
    relation.id = StableRelationDefinitionId(type, relation.canonicalName);
    relation.source = source;
    relation.target = target;
    relation.origin.sourceName = "query_scope_binding_probe";
    return relation;
}

std::vector<std::int64_t> Ranks(const runtime::QueryEvaluationResult& result)
{
    std::vector<std::int64_t> out;
    for (const runtime::QueryEvaluationItem& item : result.items)
    {
        const MechanismValue& value = item.value;
        if (const auto* integer = std::get_if<std::int64_t>(&value.data))
        {
            out.push_back(*integer);
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::string Join(const std::vector<std::int64_t>& values)
{
    std::string text = "{";
    for (std::size_t at = 0; at < values.size(); ++at)
    {
        if (at != 0) text += ", ";
        text += std::to_string(values[at]);
    }
    return text + "}";
}

// The Scope under test: from the subject, one outgoing `link` hop.
AlgorithmSemanticScope Neighbours(RelationTypeId link)
{
    AlgorithmSemanticScope scope;
    scope.root = AlgorithmSemanticScopeRootKind::Subject;
    scope.name = "neighbour";
    AlgorithmSemanticScopeStep step;
    step.kind = AlgorithmSemanticScopeStepKind::Relation;
    step.relationType = link;
    step.direction = AlgorithmRelationDirection::Outgoing;
    scope.steps.push_back(step);
    return scope;
}

AlgorithmReadPathDefinition RankTerminal(ComponentTypeId profile)
{
    AlgorithmReadPathDefinition path;
    path.root = AlgorithmReadRoot::SubjectEntity;
    path.terminal = AlgorithmReadTerminal::ComponentField;
    path.component = profile;
    path.componentField = "rank";
    return path;
}

}

int main()
{
    const EntityTypeId nodeType =
        StableEntityTypeId("dillen.test.scope_binding_node");
    const ComponentTypeId profileType =
        StableComponentTypeId("dillen.test.scope_binding_profile");
    const RelationTypeId linkType =
        StableRelationTypeId("dillen.test.scope_binding_link");

    ComponentSchema profile;
    profile.type = profileType;
    profile.canonicalName = "dillen.test.scope_binding_profile";
    profile.version = 1;
    MechanismFieldSchema rank;
    rank.name = "rank";
    rank.kind = MechanismValueKind::Integer;
    rank.defaultValue = MechanismValue(std::int64_t{0});
    profile.fields.push_back(std::move(rank));
    ComponentSchemaRegistry componentSchemas;
    if (componentSchemas.Register(std::move(profile))
        != ComponentSchemaRegisterResult::Added)
    {
        return 1;
    }
    componentSchemas.Freeze();

    // a(1) -> b(2), a(1) -> c(3), b(2) -> d(4)
    EntityDefinition a = MakeEntity(nodeType, profileType, "dillen.test.a", 1);
    EntityDefinition b = MakeEntity(nodeType, profileType, "dillen.test.b", 2);
    EntityDefinition c = MakeEntity(nodeType, profileType, "dillen.test.c", 3);
    EntityDefinition d = MakeEntity(nodeType, profileType, "dillen.test.d", 4);
    const EntityDefinitionId aDefinition = a.id;
    const EntityDefinitionId bDefinition = b.id;
    const EntityDefinitionId cDefinition = c.id;
    const EntityDefinitionId dDefinition = d.id;
    EntityDefinitionRegistry entities;
    for (EntityDefinition* entity : {&a, &b, &c, &d})
    {
        if (entities.Declare(*entity, componentSchemas)
            != EntityDefinitionDeclareResult::Added)
        {
            return 2;
        }
    }
    entities.Freeze();
    const EntityId aEntity = StableEntityId(aDefinition);
    const EntityId bEntity = StableEntityId(bDefinition);
    const EntityId cEntity = StableEntityId(cDefinition);
    const EntityId dEntity = StableEntityId(dDefinition);

    RelationSchema link;
    link.type = linkType;
    link.canonicalName = "dillen.test.scope_binding_link";
    link.version = 1;
    link.sourceType = nodeType;
    link.targetType = nodeType;
    RelationSchemaRegistry relationSchemas;
    if (relationSchemas.Register(std::move(link))
        != RelationSchemaRegisterResult::Added)
    {
        return 3;
    }
    relationSchemas.Freeze();

    RelationDefinitionRegistry relations;
    std::vector<RelationDefinitionId> relationIds;
    for (const auto& edge : {
            std::make_pair(aDefinition, bDefinition),
            std::make_pair(aDefinition, cDefinition),
            std::make_pair(bDefinition, dDefinition)})
    {
        RelationDefinition relation = MakeRelation(
            linkType,
            "dillen.test.link_" + std::to_string(relationIds.size()),
            edge.first,
            edge.second
        );
        relationIds.push_back(relation.id);
        if (relations.Declare(relation, relationSchemas, entities)
            != RelationDefinitionDeclareResult::Added)
        {
            return 4;
        }
    }
    relations.Freeze();

    MechanismSchemaRegistry mechanismSchemas;
    mechanismSchemas.Freeze();
    AlgorithmRegistry algorithms;
    algorithms.Freeze();
    MechanismDefinitionRegistry definitions;
    definitions.Freeze();
    MechanismSpawnDefinitionRegistry spawns;
    spawns.Freeze();
    StaticDefinitionSchemaRegistry staticSchemas;
    staticSchemas.Freeze();
    StaticDefinitionRegistry staticDefinitions;
    StaticDefinitionFreezeReport staticReport;
    if (!staticDefinitions.Freeze(staticReport)) return 5;
    RuntimeCapabilityContractRegistry capabilities;
    capabilities.Freeze();

    RulesetDefinition ruleset;
    ruleset.id = StableRulesetId("dillen.test.scope_binding_ruleset");
    ruleset.canonicalName = "dillen.test.scope_binding_ruleset";
    ruleset.version = 1;
    ruleset.requiredComponents.push_back({profileType, 1});
    ruleset.requiredRelations.push_back({linkType, 1});
    ruleset.requiredEntityDefinitions = {
        aDefinition, bDefinition, cDefinition, dDefinition};
    ruleset.requiredRelationDefinitions = relationIds;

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
        return 7;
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
        std::cerr << "query scope binding: compilation failed";
        if (!compileReport.issues.empty())
        {
            std::cerr << ": " << compileReport.issues.front().message;
        }
        std::cerr << '\n';
        return 8;
    }

    world::AuthoritativeWorld world;
    world::InitialWorldBuildReport initialReport;
    if (!world::InitialWorldBuilder{}.Build(catalog, world, initialReport))
    {
        return 9;
    }
    runtime::KernelRuntime kernelRuntime(world, catalog);

    AlgorithmExecutionPolicy policy;
    policy.instructionBudget = 256;
    const auto evaluate = [&](
        const CompiledQueryBinding& binding,
        EntityId subject)
    {
        runtime::AlgorithmExecutionBudget budget(policy);
        runtime::QuerySubject value;
        value.kind = QuerySubjectKind::Entity;
        value.id = subject.value;
        return runtime::EvaluateQueryBinding(
            binding, kernelRuntime.Query(), catalog, value, budget);
    };

    // --- many values through one hop ---------------------------------------
    CompiledQueryBinding neighbours;
    {
        QueryBindingDefinition definition;
        definition.subject = QuerySubjectKind::Entity;
        definition.cardinality = QueryCardinality::Many;
        definition.componentVersion = 1;
        definition.entityPath = RankTerminal(profileType);
        definition.scopes.push_back(Neighbours(linkType));
        std::string why;
        if (!CompileQueryBinding(definition, catalog, neighbours, why))
        {
            std::cerr << "query scope binding: the scoped binding did not "
                         "compile: " << why << '\n';
            return 10;
        }
    }
    {
        const runtime::QueryEvaluationResult fromA =
            evaluate(neighbours, aEntity);
        Check(fromA.status == runtime::QueryEvaluationStatus::Ok,
            "the scoped binding faulted from a: " + fromA.message);
        Check(Ranks(fromA) == std::vector<std::int64_t>({2, 3}),
            "a's neighbours read " + Join(Ranks(fromA)) + ", expected {2, 3}");

        // The claim that matters. One compiled binding, two subjects, two
        // answers -- a Scope that ignored its subject and enumerated the
        // world would pass every other assertion in this probe.
        const runtime::QueryEvaluationResult fromB =
            evaluate(neighbours, bEntity);
        Check(Ranks(fromB) == std::vector<std::int64_t>({4}),
            "b's neighbours read " + Join(Ranks(fromB)) + ", expected {4}");

        const runtime::QueryEvaluationResult fromD =
            evaluate(neighbours, dEntity);
        Check(fromD.status == runtime::QueryEvaluationStatus::Empty,
            "d has no outgoing link and did not report Empty");
        Check(fromD.items.empty(), "an Empty result still carried values");
    }

    // --- a filter narrows it ------------------------------------------------
    {
        QueryBindingDefinition definition;
        definition.subject = QuerySubjectKind::Entity;
        definition.cardinality = QueryCardinality::Many;
        definition.componentVersion = 1;
        definition.entityPath = RankTerminal(profileType);
        AlgorithmSemanticScope scope = Neighbours(linkType);
        scope.filters.push_back({
            CurrentComponentField(profileType, "rank"),
            Constant(MechanismValue(std::int64_t{2})),
            AlgorithmCompareOperator::Greater,
            {}
        });
        definition.scopes.push_back(std::move(scope));
        CompiledQueryBinding filtered;
        std::string why;
        if (!CompileQueryBinding(definition, catalog, filtered, why))
        {
            std::cerr << "query scope binding: the filtered binding did not "
                         "compile: " << why << '\n';
            return 11;
        }
        const runtime::QueryEvaluationResult result =
            evaluate(filtered, aEntity);
        Check(Ranks(result) == std::vector<std::int64_t>({3}),
            "a's neighbours above rank 2 read " + Join(Ranks(result))
                + ", expected {3}");
    }

    // --- cardinality is a contract, not a comment ---------------------------
    {
        QueryBindingDefinition definition;
        definition.subject = QuerySubjectKind::Entity;
        definition.cardinality = QueryCardinality::ExactlyOne;
        definition.componentVersion = 1;
        definition.entityPath = RankTerminal(profileType);
        definition.scopes.push_back(Neighbours(linkType));
        CompiledQueryBinding exactlyOne;
        std::string why;
        if (!CompileQueryBinding(definition, catalog, exactlyOne, why))
        {
            return 12;
        }
        const runtime::QueryEvaluationResult two =
            evaluate(exactlyOne, aEntity);
        Check(two.status == runtime::QueryEvaluationStatus::Fault,
            "a binding declaring exactly one value accepted two");
        const runtime::QueryEvaluationResult one =
            evaluate(exactlyOne, bEntity);
        Check(one.status == runtime::QueryEvaluationStatus::Ok,
            "a binding declaring exactly one value rejected one: "
                + one.message);
        const runtime::QueryEvaluationResult none =
            evaluate(exactlyOne, dEntity);
        Check(none.status == runtime::QueryEvaluationStatus::Empty,
            "a binding declaring exactly one value did not report Empty for "
            "none");
    }

    // --- nested lexical Scopes ----------------------------------------------
    {
        QueryBindingDefinition definition;
        definition.subject = QuerySubjectKind::Entity;
        definition.cardinality = QueryCardinality::Many;
        definition.componentVersion = 1;
        definition.entityPath = RankTerminal(profileType);
        definition.scopes.push_back(Neighbours(linkType));
        AlgorithmSemanticScope second = Neighbours(linkType);
        second.root = AlgorithmSemanticScopeRootKind::Current;
        second.name = "second_hop";
        definition.scopes.push_back(std::move(second));
        CompiledQueryBinding nested;
        std::string why;
        if (!CompileQueryBinding(definition, catalog, nested, why))
        {
            std::cerr << "query scope binding: nested Scopes did not compile: "
                      << why << '\n';
            return 14;
        }
        const runtime::QueryEvaluationResult result = evaluate(nested, aEntity);
        Check(Ranks(result) == std::vector<std::int64_t>({4}),
            "two nested Scope hops read " + Join(Ranks(result))
                + ", expected {4}");
    }

    // --- a world-rooted Query needs no synthetic subject id -----------------
    {
        QueryBindingDefinition definition;
        definition.subject = QuerySubjectKind::World;
        definition.terminal = QueryTerminalKind::EntityField;
        definition.cardinality = QueryCardinality::Many;
        definition.componentVersion = 1;
        definition.entityPath = RankTerminal(profileType);
        AlgorithmSemanticScope all;
        all.root = AlgorithmSemanticScopeRootKind::EntityType;
        all.queryKind = AlgorithmQueryKind::EntityType;
        all.queryType = nodeType.value;
        definition.scopes.push_back(std::move(all));
        CompiledQueryBinding global;
        std::string why;
        if (!CompileQueryBinding(definition, catalog, global, why))
        {
            std::cerr << "query scope binding: world Query did not compile: "
                      << why << '\n';
            return 15;
        }
        runtime::AlgorithmExecutionBudget budget(policy);
        const runtime::QueryEvaluationResult result =
            runtime::EvaluateQueryBinding(
                global,
                kernelRuntime.Query(),
                catalog,
                {QuerySubjectKind::World, 0},
                budget);
        Check(Ranks(result) == std::vector<std::int64_t>({1, 2, 3, 4}),
            "world Query read " + Join(Ranks(result))
                + ", expected {1, 2, 3, 4}");
    }

    // --- a Scope may return identities without inventing a field -----------
    {
        QueryBindingDefinition definition;
        definition.subject = QuerySubjectKind::World;
        definition.terminal = QueryTerminalKind::ScopeValue;
        definition.cardinality = QueryCardinality::Many;
        AlgorithmSemanticScope allRelations;
        allRelations.root = AlgorithmSemanticScopeRootKind::RelationType;
        allRelations.queryType = linkType.value;
        definition.scopes.push_back(std::move(allRelations));
        CompiledQueryBinding directRelations;
        std::string why;
        if (!CompileQueryBinding(
                definition, catalog, directRelations, why))
        {
            std::cerr << "query scope binding: direct Relation Scope did not "
                         "compile: " << why << '\n';
            return 16;
        }
        runtime::AlgorithmExecutionBudget budget(policy);
        const runtime::QueryEvaluationResult result =
            runtime::EvaluateQueryBinding(
                directRelations,
                kernelRuntime.Query(),
                catalog,
                {QuerySubjectKind::World, 0},
                budget);
        std::vector<std::uint64_t> actual;
        bool typed = result.valueKind == MechanismValueKind::Reference;
        for (const runtime::QueryEvaluationItem& item : result.items)
        {
            const auto* reference = std::get_if<MechanismReference>(
                &item.value.data);
            typed = typed && reference != nullptr
                && reference->kind == MechanismReferenceKind::Relation
                && reference->type == linkType.value;
            if (reference != nullptr) actual.push_back(reference->value);
        }
        std::vector<std::uint64_t> expected;
        for (const RelationId relation
            : kernelRuntime.Query().Relations().FindByType(linkType))
        {
            expected.push_back(relation.value);
        }
        Check(result.status == runtime::QueryEvaluationStatus::Ok,
            "direct Relation Scope faulted: " + result.message);
        Check(typed, "direct Relation Scope did not return typed references");
        Check(actual == expected,
            "direct Relation Scope changed stable iteration order");
    }

    // --- Relation endpoints remain direct typed Scope values ---------------
    {
        QueryBindingDefinition definition;
        definition.subject = QuerySubjectKind::World;
        definition.terminal = QueryTerminalKind::ScopeValue;
        definition.cardinality = QueryCardinality::Many;
        AlgorithmSemanticScope targets;
        targets.root = AlgorithmSemanticScopeRootKind::RelationType;
        targets.queryType = linkType.value;
        AlgorithmSemanticScopeStep endpoint;
        endpoint.kind = AlgorithmSemanticScopeStepKind::RelationEndpoint;
        endpoint.endpoint = AlgorithmSemanticRelationEndpoint::Target;
        targets.steps.push_back(endpoint);
        definition.scopes.push_back(std::move(targets));
        CompiledQueryBinding directTargets;
        std::string why;
        if (!CompileQueryBinding(definition, catalog, directTargets, why))
        {
            std::cerr << "query scope binding: direct endpoint Scope did not "
                         "compile: " << why << '\n';
            return 17;
        }
        runtime::AlgorithmExecutionBudget budget(policy);
        const runtime::QueryEvaluationResult result =
            runtime::EvaluateQueryBinding(
                directTargets,
                kernelRuntime.Query(),
                catalog,
                {QuerySubjectKind::World, 0},
                budget);
        std::vector<std::uint64_t> actual;
        bool typed = true;
        for (const runtime::QueryEvaluationItem& item : result.items)
        {
            const auto* reference = std::get_if<MechanismReference>(
                &item.value.data);
            typed = typed && reference != nullptr
                && reference->kind == MechanismReferenceKind::Entity
                && reference->type == nodeType.value;
            if (reference != nullptr) actual.push_back(reference->value);
        }
        std::vector<std::uint64_t> expected = {
            bEntity.value,
            cEntity.value,
            dEntity.value
        };
        std::sort(expected.begin(), expected.end());
        Check(result.status == runtime::QueryEvaluationStatus::Ok,
            "direct endpoint Scope faulted: " + result.message);
        Check(typed, "direct endpoint Scope did not return Entity references");
        Check(actual == expected,
            "direct endpoint Scope returned the wrong unique targets");
    }

    // --- a Relation can itself be the Query subject ------------------------
    {
        const std::vector<RelationId>& runtimeRelations =
            kernelRuntime.Query().Relations().FindByType(linkType);
        if (runtimeRelations.empty()) return 18;
        const RelationId relationId = runtimeRelations.front();
        const world::RelationRecord* relation =
            kernelRuntime.Query().Relations().Find(relationId);
        if (relation == nullptr) return 19;

        QueryBindingDefinition definition;
        definition.subject = QuerySubjectKind::Relation;
        definition.relationType = linkType;
        CompiledQueryBinding directRelation;
        std::string why;
        if (!CompileQueryBinding(
                definition, catalog, directRelation, why))
        {
            std::cerr << "query scope binding: Relation subject did not "
                         "compile: " << why << '\n';
            return 20;
        }
        runtime::AlgorithmExecutionBudget directBudget(policy);
        const runtime::QueryEvaluationResult direct =
            runtime::EvaluateQueryBinding(
                directRelation,
                kernelRuntime.Query(),
                catalog,
                {QuerySubjectKind::Relation, relationId.value},
                directBudget);
        const auto* directReference = direct.items.size() == 1
            ? std::get_if<MechanismReference>(
                &direct.items.front().value.data)
            : nullptr;
        Check(direct.status == runtime::QueryEvaluationStatus::Ok,
            "direct Relation subject faulted: " + direct.message);
        Check(directReference != nullptr
                && directReference->kind == MechanismReferenceKind::Relation
                && directReference->type == linkType.value
                && directReference->value == relationId.value,
            "direct Relation subject lost its typed identity");

        definition.terminal = QueryTerminalKind::ScopeValue;
        AlgorithmSemanticScope target;
        target.root = AlgorithmSemanticScopeRootKind::Subject;
        AlgorithmSemanticScopeStep endpoint;
        endpoint.kind = AlgorithmSemanticScopeStepKind::RelationEndpoint;
        endpoint.endpoint = AlgorithmSemanticRelationEndpoint::Target;
        target.steps.push_back(endpoint);
        definition.scopes.push_back(std::move(target));
        CompiledQueryBinding relationTarget;
        if (!CompileQueryBinding(
                definition, catalog, relationTarget, why))
        {
            std::cerr << "query scope binding: Relation endpoint subject did "
                         "not compile: " << why << '\n';
            return 21;
        }
        runtime::AlgorithmExecutionBudget targetBudget(policy);
        const runtime::QueryEvaluationResult projected =
            runtime::EvaluateQueryBinding(
                relationTarget,
                kernelRuntime.Query(),
                catalog,
                {QuerySubjectKind::Relation, relationId.value},
                targetBudget);
        const auto* targetReference = projected.items.size() == 1
            ? std::get_if<MechanismReference>(
                &projected.items.front().value.data)
            : nullptr;
        Check(projected.status == runtime::QueryEvaluationStatus::Ok,
            "Relation endpoint subject faulted: " + projected.message);
        Check(targetReference != nullptr
                && targetReference->kind == MechanismReferenceKind::Entity
                && targetReference->type == nodeType.value
                && targetReference->value == relation->target.value,
            "Relation endpoint subject returned the wrong target");
    }

    // --- what a Query Binding may not declare -------------------------------
    {
        QueryBindingDefinition definition;
        definition.subject = QuerySubjectKind::Entity;
        definition.componentVersion = 1;
        definition.entityPath = RankTerminal(profileType);
        AlgorithmSemanticScope scope;
        scope.root = AlgorithmSemanticScopeRootKind::Invocation;
        scope.name = "self";
        definition.scopes.push_back(std::move(scope));
        CompiledQueryBinding rejected;
        std::string why;
        Check(!CompileQueryBinding(definition, catalog, rejected, why),
            "a Query Binding rooted on an invoking Mechanism compiled -- it "
            "has no invocation, so this has to fail when the Package loads "
            "rather than when the panel first draws");
        Check(why.find("invocation") != std::string::npos,
            "the rejection does not say what was wrong: " + why);
    }

    // --- the scope-less path is untouched -----------------------------------
    {
        QueryBindingDefinition definition;
        definition.subject = QuerySubjectKind::Entity;
        definition.componentVersion = 1;
        definition.entityPath = RankTerminal(profileType);
        CompiledQueryBinding direct;
        std::string why;
        if (!CompileQueryBinding(definition, catalog, direct, why))
        {
            std::cerr << "query scope binding: the scope-less binding stopped "
                         "compiling: " << why << '\n';
            return 13;
        }
        const runtime::QueryEvaluationResult result = evaluate(direct, aEntity);
        Check(result.status == runtime::QueryEvaluationStatus::Ok
                && Ranks(result) == std::vector<std::int64_t>({1}),
            "the scope-less binding no longer reads the subject's own field");
    }

    if (failures != 0)
    {
        std::cerr << "query scope binding: " << failures << " failure(s)\n";
        return 14;
    }
    std::cout << "query scope binding: passed (one compiled Scope, three "
                 "subjects, three different answers)\n";
    return 0;
}
