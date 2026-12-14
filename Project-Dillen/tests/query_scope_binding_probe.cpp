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
    std::string field,
    std::string context = {}
)
{
    AlgorithmSemanticExpression expression;
    AlgorithmSemanticExpressionNode subject;
    subject.kind = AlgorithmSemanticExpressionKind::ScopeValue;
    subject.contextName = std::move(context);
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

AlgorithmSemanticExpression ProjectedRank(ComponentTypeId profile)
{
    auto expression = CurrentComponentField(profile, "rank", "ancestor");
    auto current = CurrentComponentField(profile, "rank");
    current.nodes[1].target = 2;
    expression.nodes.insert(expression.nodes.end(), current.nodes.begin(), current.nodes.end());
    AlgorithmSemanticExpressionNode sum;
    sum.kind = AlgorithmSemanticExpressionKind::Binary;
    sum.left = 1;
    sum.right = 3;
    expression.nodes.push_back(std::move(sum));
    expression.root = 4;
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
    const EntityTypeId otherType = StableEntityTypeId("dillen.test.scope_binding_other");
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
    EntityDefinition other = MakeEntity(otherType, profileType, "dillen.test.other", 9);
    const EntityDefinitionId aDefinition = a.id;
    const EntityDefinitionId bDefinition = b.id;
    const EntityDefinitionId cDefinition = c.id;
    const EntityDefinitionId dDefinition = d.id;
    EntityDefinitionRegistry entities;
    for (EntityDefinition* entity : {&a, &b, &c, &d, &other})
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
        aDefinition, bDefinition, cDefinition, dDefinition, other.id};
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

    {
        QueryBindingDefinition definition;
        definition.subject = QuerySubjectKind::Entity;
        definition.subjectEntityType = nodeType;
        definition.terminal = QueryTerminalKind::Expression;
        definition.expression = CurrentComponentField(profileType, "rank");
        definition.declaration = {{1, 0, 1, 1}, {1, 1, 1, 2}};
        CompiledQueryBinding typed;
        std::string message;
        const bool compiled = CompileQueryBinding(definition, catalog, typed, message);
        Check(compiled, "typed Entity subject did not compile: " + message);
        if (compiled)
        {
            Check(typed.subjectEntityType == nodeType && typed.expression
                && !typed.expression->expression.nodes.empty()
                && typed.expression->expression.nodes.front().type.referenceType == nodeType.value,
                "subject Entity type was not retained or passed to the expression resolver");
            const auto result = evaluate(typed, aEntity);
            Check(result && Ranks(result) == std::vector<std::int64_t>{1}, "typed root expression did not read its Entity field");
            const auto wrongType = evaluate(typed, StableEntityId(other.id));
            Check(wrongType.status == runtime::QueryEvaluationStatus::Fault && wrongType.items.empty()
                && wrongType.span.begin.line == 1, "an existing Entity with the wrong type passed the subject contract");
            runtime::AlgorithmExecutionBudget budget(policy);
            const auto wrongKind = runtime::EvaluateQueryBinding(typed, kernelRuntime.Query(), catalog,
                {QuerySubjectKind::Relation, aEntity.value}, budget);
            Check(wrongKind.status == runtime::QueryEvaluationStatus::Fault && wrongKind.items.empty(),
                "typed subject accepted the wrong runtime subject kind");
        }
        for (const auto kind : {QuerySubjectKind::World, QuerySubjectKind::Relation,
            QuerySubjectKind::MechanismInstance, QuerySubjectKind::StaticDefinition})
        {
            auto invalid = definition;
            invalid.subject = kind;
            Check(!CompileQueryBinding(invalid, catalog, typed, message), "subject_type compiled on a non-Entity subject");
        }
        for (const auto type : {EntityTypeId{}, StableEntityTypeId("dillen.test.unknown_subject_type")})
        {
            auto invalid = definition;
            invalid.subjectEntityType = type;
            Check(!CompileQueryBinding(invalid, catalog, typed, message), "zero or unknown Entity subject type compiled without a prototype");
        }
        for (const auto missing : {QueryMissingPolicy::Skip, QueryMissingPolicy::Empty, QueryMissingPolicy::Fault})
        {
            definition.missing = missing;
            if (!CompileQueryBinding(definition, catalog, typed, message))
            { Check(false, "typed missing-policy Query did not compile: " + message); continue; }
            const auto expected = missing == QueryMissingPolicy::Skip ? runtime::QueryEvaluationStatus::Missing
                : missing == QueryMissingPolicy::Empty ? runtime::QueryEvaluationStatus::Empty : runtime::QueryEvaluationStatus::Fault;
            for (const auto identity : {EntityId{}, StableEntityId(StableEntityDefinitionId(nodeType, "dillen.test.absent_subject"))})
            {
                const auto absent = evaluate(typed, identity);
                Check(absent.status == expected && absent.items.empty() && absent.span.begin.line == 1,
                    "typed absent Entity ignored the declared missing policy or lost its diagnostic span");
            }
            Check(evaluate(typed, StableEntityId(other.id)).status == runtime::QueryEvaluationStatus::Fault,
                "wrong Entity type was treated as Missing/Empty instead of Fault");
        }
    }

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

    {
        QueryBindingDefinition definition;
        definition.cardinality = QueryCardinality::Many;
        definition.terminal = QueryTerminalKind::Expression;
        AlgorithmSemanticScope ancestor;
        ancestor.root = AlgorithmSemanticScopeRootKind::Subject;
        ancestor.name = "ancestor";
        auto leaf = Neighbours(linkType);
        leaf.root = AlgorithmSemanticScopeRootKind::Current;
        definition.scopes = {ancestor, leaf};
        definition.expression = ProjectedRank(profileType);
        CompiledQueryBinding projected;
        std::string why;
        Check(CompileQueryBinding(definition, catalog, projected, why),
            "Scope expression did not compile: " + why);
        const auto fromA = evaluate(projected, aEntity);
        const auto fromB = evaluate(projected, bEntity);
        const auto fromD = evaluate(projected, dEntity);
        Check(fromA && Ranks(fromA) == std::vector<std::int64_t>{3, 4}
                && fromB && Ranks(fromB) == std::vector<std::int64_t>{6}
                && fromD.status == runtime::QueryEvaluationStatus::Empty,
            "projection did not read the current member and its bound ancestor");
        const auto selected = evaluate(neighbours, aEntity);
        Check(fromA.items.size() == selected.items.size() && fromA.visited == 2,
            "projection lost selected members or visited count");
        for (std::size_t index = 0; index < std::min(fromA.items.size(), selected.items.size()); ++index)
            Check(fromA.items[index].subject.id == selected.items[index].subject.id,
                "projection changed Scope identity or order");
        Check(Ranks(evaluate(projected, aEntity)) == Ranks(fromA),
            "reusing a compiled projection leaked another subject's frames");

        auto invalid = definition;
        invalid.expression->nodes[0].contextName = "unbound";
        CompiledQueryBinding rejected;
        Check(!CompileQueryBinding(invalid, catalog, rejected, why),
            "projection accepted an unbound ancestor");

        AlgorithmExecutionPolicy measuredPolicy;
        measuredPolicy.instructionBudget = 1u << 20;
        runtime::AlgorithmExecutionBudget measured(measuredPolicy);
        const auto measuredResult = runtime::EvaluateQueryBinding(projected,
            kernelRuntime.Query(), catalog, {QuerySubjectKind::Entity, aEntity.value}, measured);
        Check(measuredResult && measured.Report().instructionsConsumed > 1,
            "projection did not charge its shared budget");
        measuredPolicy.instructionBudget = static_cast<std::uint32_t>(measured.Report().instructionsConsumed - 1);
        runtime::AlgorithmExecutionBudget shortBudget(measuredPolicy);
        const auto exhausted = runtime::EvaluateQueryBinding(projected,
            kernelRuntime.Query(), catalog, {QuerySubjectKind::Entity, aEntity.value}, shortBudget);
        Check(exhausted.status == runtime::QueryEvaluationStatus::BudgetExceeded
                && exhausted.items.empty(),
            "Scope selection and projection did not share one budget");

        definition.expression = Constant(MechanismValue(std::int64_t{7}));
        Check(CompileQueryBinding(definition, catalog, projected, why),
            "constant projection did not compile: " + why);
        Check(Ranks(evaluate(projected, aEntity)) == std::vector<std::int64_t>{7, 7},
            "equal projected values collapsed distinct subjects");
        projected.cardinality = QueryCardinality::ExactlyOne;
        Check(evaluate(projected, aEntity).status == runtime::QueryEvaluationStatus::Fault,
            "projection ignored the Query cardinality contract");

        definition.scopes[0] = Neighbours(linkType);
        definition.scopes[0].name = "ancestor";
        definition.scopes[1].root = AlgorithmSemanticScopeRootKind::Subject;
        definition.expression = ProjectedRank(profileType);
        Check(CompileQueryBinding(definition, catalog, projected, why),
            "overlapping projection did not compile: " + why);
        const auto deduplicated = evaluate(projected, aEntity);
        Check(deduplicated && deduplicated.items.size() == selected.items.size(),
            "projection failed to deduplicate overlapping reference Scopes");
        if (!selected.items.empty())
        {
            const auto firstRank = std::get<std::int64_t>(selected.items.front().value.data);
            for (std::size_t index = 0; index < std::min(deduplicated.items.size(), selected.items.size()); ++index)
                Check(deduplicated.items[index].subject.id == selected.items[index].subject.id
                        && deduplicated.items[index].value == MechanismValue(firstRank
                            + std::get<std::int64_t>(selected.items[index].value.data)),
                    "deduplication detached a projection from its first ancestor frame");
        }
    }

    {
        QueryBindingDefinition definition;
        definition.terminal = QueryTerminalKind::Expression;
        definition.expression = ProjectedRank(profileType);
        for (std::size_t index = 0; index < 1024; ++index)
        {
            AlgorithmSemanticScope scope;
            scope.root = index == 0 ? AlgorithmSemanticScopeRootKind::Subject
                : AlgorithmSemanticScopeRootKind::Current;
            if (index == 0) scope.name = "ancestor";
            definition.scopes.push_back(std::move(scope));
        }
        CompiledQueryBinding projected;
        std::string why;
        Check(CompileQueryBinding(definition, catalog, projected, why),
            "1024-Scope projection did not compile: " + why);
        AlgorithmExecutionPolicy deepPolicy;
        deepPolicy.instructionBudget = 1u << 20;
        runtime::AlgorithmExecutionBudget budget(deepPolicy);
        const auto result = runtime::EvaluateQueryBinding(projected,
            kernelRuntime.Query(), catalog, {QuerySubjectKind::Entity, aEntity.value}, budget);
        Check(result && Ranks(result) == std::vector<std::int64_t>{2}
                && result.items.front().subject.id == aEntity.value,
            "1024-Scope projection lost its ancestor or failed iterative execution");
    }

    {
        QueryBindingDefinition definition;
        definition.subject = QuerySubjectKind::World;
        definition.cardinality = QueryCardinality::Many;
        definition.terminal = QueryTerminalKind::Expression;
        definition.expression = Constant(MechanismValue(std::int64_t{7}));
        AlgorithmSemanticScope collection;
        collection.root = AlgorithmSemanticScopeRootKind::Collection;
        collection.collection = Constant(MechanismValue(MechanismValue::List{
            MechanismValue(std::int64_t{1}), MechanismValue(std::int64_t{1})}));
        definition.scopes = {collection, collection};
        CompiledQueryBinding projected;
        std::string why;
        Check(CompileQueryBinding(definition, catalog, projected, why),
            "collection projection did not compile: " + why);
        runtime::AlgorithmExecutionBudget budget(policy);
        const auto result = runtime::EvaluateQueryBinding(projected,
            kernelRuntime.Query(), catalog, {QuerySubjectKind::World, 0}, budget);
        Check(result && Ranks(result) == std::vector<std::int64_t>{7, 7, 7, 7},
            "World projection required a subject or deduplicated collection members");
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
