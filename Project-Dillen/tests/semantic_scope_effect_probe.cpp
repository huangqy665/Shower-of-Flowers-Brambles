#include <algorithm>
#include <cstdint>
#include <iostream>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "algorithm_semantic_ir.hpp"
#include "component_schema.hpp"
#include "declarative_algorithm_vm.hpp"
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
#include "semantic_query_context.hpp"
#include "source_lock.hpp"
#include "static_definition_registry.hpp"

namespace {

using namespace dillen::kernel;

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

AlgorithmSemanticExpression EventPayload()
{
    AlgorithmSemanticExpression expression;
    AlgorithmSemanticExpressionNode node;
    node.kind = AlgorithmSemanticExpressionKind::EventPayload;
    expression.nodes.push_back(std::move(node));
    expression.root = 0;
    return expression;
}

AlgorithmSemanticExpression ScopeValue(std::string context = {})
{
    AlgorithmSemanticExpression expression;
    AlgorithmSemanticExpressionNode node;
    node.kind = AlgorithmSemanticExpressionKind::ScopeValue;
    node.contextName = std::move(context);
    expression.nodes.push_back(std::move(node));
    expression.root = 0;
    return expression;
}

AlgorithmSemanticExpression Field(
    std::string context,
    AlgorithmSemanticFieldKind kind,
    std::string field,
    ComponentTypeId component = {}
)
{
    AlgorithmSemanticExpression expression = ScopeValue(std::move(context));
    AlgorithmSemanticExpressionNode node;
    node.kind = AlgorithmSemanticExpressionKind::Field;
    node.target = 0;
    node.fieldKind = kind;
    node.component = component;
    node.fieldName = std::move(field);
    expression.nodes.push_back(std::move(node));
    expression.root = 1;
    return expression;
}

void Rebase(
    AlgorithmSemanticExpressionNode& node,
    AlgorithmSemanticExpressionNodeId offset
)
{
    const auto move = [offset](AlgorithmSemanticExpressionNodeId& id)
    {
        if (id != kInvalidAlgorithmSemanticExpressionNode) id += offset;
    };
    move(node.left);
    move(node.right);
    move(node.target);
    for (AlgorithmSemanticExpressionNodeId& element : node.elements)
    {
        move(element);
    }
}

AlgorithmSemanticExpression Structured(
    AlgorithmSemanticExpressionKind kind,
    std::vector<std::pair<std::string, AlgorithmSemanticExpression>> children
)
{
    AlgorithmSemanticExpression output;
    AlgorithmSemanticExpressionNode root;
    root.kind = kind;
    for (auto& child : children)
    {
        const AlgorithmSemanticExpressionNodeId offset =
            static_cast<AlgorithmSemanticExpressionNodeId>(
                output.nodes.size());
        for (AlgorithmSemanticExpressionNode& node : child.second.nodes)
        {
            Rebase(node, offset);
            output.nodes.push_back(std::move(node));
        }
        root.elements.push_back(child.second.root + offset);
        if (kind == AlgorithmSemanticExpressionKind::Object)
        {
            root.objectKeys.push_back(std::move(child.first));
        }
    }
    output.nodes.push_back(std::move(root));
    output.root = static_cast<AlgorithmSemanticExpressionNodeId>(
        output.nodes.size() - 1);
    return output;
}

AlgorithmSemanticPredicate Literal(bool value)
{
    AlgorithmSemanticPredicate predicate;
    predicate.kind = AlgorithmSemanticPredicateKind::Literal;
    predicate.literal = value;
    return predicate;
}

AlgorithmSemanticPredicate Compare(
    AlgorithmSemanticExpression left,
    AlgorithmCompareOperator operation,
    AlgorithmSemanticExpression right
)
{
    AlgorithmSemanticPredicate predicate;
    predicate.kind = AlgorithmSemanticPredicateKind::Compare;
    predicate.left = std::move(left);
    predicate.right = std::move(right);
    predicate.compare = operation;
    return predicate;
}

AlgorithmSemanticPredicate Logical(
    AlgorithmSemanticPredicateKind kind,
    std::vector<AlgorithmSemanticPredicate> children
)
{
    AlgorithmSemanticPredicate predicate;
    predicate.kind = kind;
    predicate.children = std::move(children);
    return predicate;
}

AlgorithmSemanticScope NamedTraversal(
    std::string source,
    std::string name,
    RelationTypeId relation,
    std::size_t hops
)
{
    AlgorithmSemanticScope scope;
    scope.root = AlgorithmSemanticScopeRootKind::Named;
    scope.contextName = std::move(source);
    scope.name = std::move(name);
    for (std::size_t index = 0; index < hops; ++index)
    {
        AlgorithmSemanticScopeStep step;
        step.relationType = relation;
        step.direction = AlgorithmRelationDirection::Outgoing;
        scope.steps.push_back(step);
    }
    return scope;
}

AlgorithmSemanticPredicate Quantified(
    AlgorithmSemanticPredicateKind kind,
    AlgorithmSemanticScope scope,
    std::vector<AlgorithmSemanticPredicate> children = {},
    std::uint64_t minimum = 0,
    std::optional<std::uint64_t> maximum = std::nullopt
)
{
    AlgorithmSemanticPredicate predicate;
    predicate.kind = kind;
    predicate.scope = std::move(scope);
    predicate.children = std::move(children);
    predicate.minimumCount = minimum;
    predicate.maximumCount = maximum;
    return predicate;
}

AlgorithmSemanticEffect SetMechanism(
    std::string target,
    std::string field,
    AlgorithmSemanticExpression operand
)
{
    AlgorithmSemanticEffect effect;
    effect.kind = AlgorithmSemanticEffectKind::SetMechanismField;
    effect.targetContext = std::move(target);
    effect.fieldName = std::move(field);
    effect.operand = std::move(operand);
    return effect;
}

AlgorithmSemanticEffect SetComponent(
    ComponentTypeId component,
    std::string field,
    AlgorithmSemanticExpression operand
)
{
    AlgorithmSemanticEffect effect;
    effect.kind = AlgorithmSemanticEffectKind::SetComponentField;
    effect.component = component;
    effect.fieldName = std::move(field);
    effect.operand = std::move(operand);
    return effect;
}

AlgorithmSemanticEffect AddRelation(
    RelationTypeId relation,
    std::string source,
    std::string target
)
{
    AlgorithmSemanticEffect effect;
    effect.kind = AlgorithmSemanticEffectKind::AddRelation;
    effect.relationType = relation;
    effect.sourceContext = std::move(source);
    effect.targetContext = std::move(target);
    return effect;
}

AlgorithmSemanticProgram MakeProgram(
    ComponentTypeId profile,
    RelationTypeId relation,
    EntityTypeId entityType,
    EntityTypeId emptyType,
    StaticDefinitionId configuration
)
{
    AlgorithmSemanticEffectBlock top;
    top.scope.root = AlgorithmSemanticScopeRootKind::Invocation;
    top.scope.name = "self";

    AlgorithmSemanticEffectBlock origin;
    origin.scope.root = AlgorithmSemanticScopeRootKind::Role;
    origin.scope.role = "origin";
    origin.scope.name = "origin";

    AlgorithmSemanticScope oneHop = NamedTraversal(
        "origin", "exists_neighbor", relation, 1);
    AlgorithmSemanticScope allHop = NamedTraversal(
        "origin", "all_neighbor", relation, 1);
    AlgorithmSemanticScope countHop = NamedTraversal(
        "origin", "count_neighbor", relation, 1);
    AlgorithmSemanticScope emptyExists;
    emptyExists.root = AlgorithmSemanticScopeRootKind::EntityType;
    emptyExists.queryType = emptyType.value;
    emptyExists.name = "empty_exists";
    AlgorithmSemanticScope emptyAll = emptyExists;
    emptyAll.name = "empty_all";
    AlgorithmSemanticScope emptyCount = emptyExists;
    emptyCount.name = "empty_count";
    AlgorithmSemanticScope staticScope;
    staticScope.root = AlgorithmSemanticScopeRootKind::StaticDefinition;
    staticScope.staticDefinition = configuration;
    staticScope.name = "configuration";
    AlgorithmSemanticScope relationTargets;
    relationTargets.root = AlgorithmSemanticScopeRootKind::RelationType;
    relationTargets.queryType = relation.value;
    relationTargets.name = "relation_target";
    AlgorithmSemanticScopeStep endpoint;
    endpoint.kind = AlgorithmSemanticScopeStepKind::RelationEndpoint;
    endpoint.endpoint = AlgorithmSemanticRelationEndpoint::Target;
    relationTargets.steps.push_back(endpoint);

    origin.trigger = Logical(AlgorithmSemanticPredicateKind::And, {
        Compare(
            Field("origin", AlgorithmSemanticFieldKind::Component,
                "enabled", profile),
            AlgorithmCompareOperator::Equal,
            Constant(MechanismValue(true))),
        Logical(AlgorithmSemanticPredicateKind::Or, {
            Compare(
                Field("origin", AlgorithmSemanticFieldKind::Component,
                    "label", profile),
                AlgorithmCompareOperator::Equal,
                Constant(MechanismValue("alpha"))),
            Literal(false)
        }),
        Logical(AlgorithmSemanticPredicateKind::Not, {Literal(false)}),
        Quantified(
            AlgorithmSemanticPredicateKind::Exists,
            std::move(oneHop),
            {Compare(
                Field({}, AlgorithmSemanticFieldKind::Component,
                    "enabled", profile),
                AlgorithmCompareOperator::Equal,
                Constant(MechanismValue(true)))}),
        Quantified(
            AlgorithmSemanticPredicateKind::All,
            std::move(allHop),
            {Compare(
                Field({}, AlgorithmSemanticFieldKind::Component,
                    "enabled", profile),
                AlgorithmCompareOperator::Equal,
                Constant(MechanismValue(true)))}),
        Quantified(
            AlgorithmSemanticPredicateKind::Count,
            std::move(countHop),
            {}, 2, 2),
        Logical(AlgorithmSemanticPredicateKind::Not, {
            Quantified(
                AlgorithmSemanticPredicateKind::Exists,
                std::move(emptyExists))
        }),
        Quantified(
            AlgorithmSemanticPredicateKind::All,
            std::move(emptyAll),
            {Literal(false)}),
        Quantified(
            AlgorithmSemanticPredicateKind::Count,
            std::move(emptyCount),
            {}, 0, 0),
        Logical(AlgorithmSemanticPredicateKind::Or, {
            Compare(
                EventPayload(),
                AlgorithmCompareOperator::Equal,
                Constant(MechanismValue("absent"))),
            Literal(true)
        }),
        Quantified(
            AlgorithmSemanticPredicateKind::Exists,
            std::move(staticScope),
            {Compare(
                Field({}, AlgorithmSemanticFieldKind::StaticDefinition,
                    "mode"),
                AlgorithmCompareOperator::Equal,
                Constant(MechanismValue("strict")))}),
        Quantified(
            AlgorithmSemanticPredicateKind::All,
            std::move(relationTargets),
            {Compare(
                Field({}, AlgorithmSemanticFieldKind::Component,
                    "enabled", profile),
                AlgorithmCompareOperator::Equal,
                Constant(MechanismValue(true)))})
    });

    origin.effects.push_back(SetMechanism(
        "self", "accepted", Constant(MechanismValue(true))));
    origin.effects.push_back(SetMechanism(
        "self", "status",
        Field("origin", AlgorithmSemanticFieldKind::Component,
            "label", profile)));
    origin.effects.push_back(SetMechanism(
        "self", "selected", ScopeValue("origin")));
    origin.effects.push_back(SetMechanism(
        "self", "items",
        Structured(AlgorithmSemanticExpressionKind::List, {
            {{}, ScopeValue("origin")},
            {{}, Constant(MechanismValue("stable"))}
        })));
    origin.effects.push_back(SetMechanism(
        "self", "details",
        Structured(AlgorithmSemanticExpressionKind::Object, {
            {"active", Constant(MechanismValue(true))},
            {"label", Field("origin",
                AlgorithmSemanticFieldKind::Component, "label", profile)},
            {"origin", ScopeValue("origin")}
        })));

    AlgorithmSemanticEffectBlock reachable;
    reachable.scope = NamedTraversal(
        "origin", "reachable", relation, 2);
    reachable.scope.filters.push_back({
        Field({}, AlgorithmSemanticFieldKind::Component, "label", profile),
        Constant(MechanismValue("delta")),
        AlgorithmCompareOperator::Equal,
        {}
    });
    reachable.effects.push_back(SetComponent(
        profile,
        "owner",
        ScopeValue("origin")
    ));
    reachable.effects.push_back(SetComponent(
        profile,
        "tags",
        Structured(AlgorithmSemanticExpressionKind::List, {
            {{}, Constant(MechanismValue("first"))},
            {{}, Constant(MechanismValue("second"))}
        })
    ));
    reachable.effects.push_back(SetComponent(
        profile,
        "metadata",
        Structured(AlgorithmSemanticExpressionKind::Object, {
            {"matched", Constant(MechanismValue(true))},
            {"target", ScopeValue("reachable")}
        })
    ));
    reachable.effects.push_back(AddRelation(
        relation,
        "origin",
        "reachable"
    ));
    origin.blocks.push_back(std::move(reachable));
    top.blocks.push_back(std::move(origin));

    AlgorithmSemanticEffectBlock missing;
    missing.scope.root = AlgorithmSemanticScopeRootKind::Current;
    AlgorithmSemanticScope missingCountScope;
    missingCountScope.root = AlgorithmSemanticScopeRootKind::Current;
    missingCountScope.name = "missing_count";
    missing.trigger = Logical(AlgorithmSemanticPredicateKind::Not, {
        Quantified(
            AlgorithmSemanticPredicateKind::Count,
            std::move(missingCountScope),
            {Compare(
                EventPayload(),
                AlgorithmCompareOperator::Equal,
                Constant(MechanismValue("never")))},
            1,
            1)
    });
    missing.effects.push_back(SetMechanism(
        "self", "accepted", Constant(MechanismValue(false))));
    top.blocks.push_back(std::move(missing));

    AlgorithmSemanticEffectBlock remove;
    remove.scope.root = AlgorithmSemanticScopeRootKind::RelationType;
    remove.scope.queryType = relation.value;
    remove.scope.name = "edge";
    AlgorithmSemanticEffect removeEffect;
    removeEffect.kind = AlgorithmSemanticEffectKind::RemoveRelation;
    remove.effects.push_back(std::move(removeEffect));
    top.blocks.push_back(std::move(remove));

    AlgorithmSemanticEffectBlock destroy;
    destroy.scope.root = AlgorithmSemanticScopeRootKind::EntityType;
    destroy.scope.queryType = entityType.value;
    destroy.scope.name = "candidate";
    destroy.scope.filters.push_back({
        Field({}, AlgorithmSemanticFieldKind::Component, "label", profile),
        Constant(MechanismValue("garbage")),
        AlgorithmCompareOperator::Equal,
        {}
    });
    AlgorithmSemanticEffect destroyEffect;
    destroyEffect.kind = AlgorithmSemanticEffectKind::DestroyEntity;
    destroy.effects.push_back(std::move(destroyEffect));
    top.blocks.push_back(std::move(destroy));

    AlgorithmSemanticStatement statement;
    statement.effectBlock = std::move(top);
    AlgorithmSemanticProgram program;
    program.backend = AlgorithmSemanticBackend::Declarative;
    program.entryPoints = AlgorithmEntryPoint::Tick;
    program.stages[AlgorithmEntryPoint::Tick].push_back(
        std::move(statement));
    return program;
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

EntityDefinition MakeEntity(
    EntityTypeId type,
    ComponentTypeId profile,
    std::string name,
    std::string label,
    bool enabled
)
{
    EntityDefinition entity;
    entity.type = type;
    entity.canonicalName = std::move(name);
    entity.id = StableEntityDefinitionId(type, entity.canonicalName);
    entity.source.sourceName = "semantic_scope_effect_probe";
    entity.components.push_back({profile, 1, {
        {"enabled", MechanismValue(enabled)},
        {"label", MechanismValue(std::move(label))}
    }});
    return entity;
}

RelationDefinition MakeRelation(
    RelationTypeId type,
    std::string name,
    EntityDefinitionId source,
    EntityDefinitionId target
)
{
    RelationDefinition relation;
    relation.type = type;
    relation.schemaVersion = 1;
    relation.canonicalName = std::move(name);
    relation.id = StableRelationDefinitionId(type, relation.canonicalName);
    relation.source = source;
    relation.target = target;
    relation.origin.sourceName = "semantic_scope_effect_probe";
    return relation;
}

}

int main()
{
    using namespace dillen;
    using namespace dillen::kernel;

    const EntityTypeId nodeType = StableEntityTypeId(
        "dillen.test.semantic_node");
    const EntityTypeId emptyType = StableEntityTypeId(
        "dillen.test.semantic_empty");
    const ComponentTypeId profileType = StableComponentTypeId(
        "dillen.test.semantic_profile");
    const RelationTypeId linkType = StableRelationTypeId(
        "dillen.test.semantic_link");
    const MechanismTypeId mechanismType = StableMechanismTypeId(
        "dillen.test.semantic_controller");
    const StaticDefinitionTypeId configurationType =
        StableStaticDefinitionTypeId(
            "dillen.test.semantic_configuration");

    ComponentSchema profile;
    profile.type = profileType;
    profile.canonicalName = "dillen.test.semantic_profile";
    profile.version = 1;
    profile.fields.push_back(FieldSchema(
        "enabled", MechanismValueKind::Boolean, MechanismValue(false)));
    MechanismFieldSchema label = FieldSchema(
        "label", MechanismValueKind::String, MechanismValue(""));
    profile.fields.push_back(std::move(label));
    MechanismFieldSchema owner;
    owner.name = "owner";
    owner.kind = MechanismValueKind::Reference;
    owner.referenceKind = MechanismReferenceKind::Entity;
    owner.referenceType = nodeType.value;
    profile.fields.push_back(std::move(owner));
    profile.fields.push_back(FieldSchema(
        "tags",
        MechanismValueKind::List,
        MechanismValue(MechanismValue::List{})));
    profile.fields.back().listElementKind = MechanismValueKind::String;
    profile.fields.push_back(FieldSchema(
        "metadata",
        MechanismValueKind::Object,
        MechanismValue(MechanismValue::Object{})));
    ComponentSchemaRegistry componentSchemas;
    if (componentSchemas.Register(std::move(profile))
        != ComponentSchemaRegisterResult::Added)
    {
        std::cerr << "Component Schema registration failed\n";
        return 1;
    }
    componentSchemas.Freeze();

    EntityDefinition alpha = MakeEntity(
        nodeType, profileType, "dillen.test.alpha", "alpha", true);
    EntityDefinition beta = MakeEntity(
        nodeType, profileType, "dillen.test.beta", "beta", true);
    EntityDefinition gamma = MakeEntity(
        nodeType, profileType, "dillen.test.gamma", "gamma", true);
    EntityDefinition delta = MakeEntity(
        nodeType, profileType, "dillen.test.delta", "delta", true);
    EntityDefinition garbage = MakeEntity(
        nodeType, profileType, "dillen.test.garbage", "garbage", false);
    const EntityDefinitionId alphaDefinition = alpha.id;
    const EntityDefinitionId betaDefinition = beta.id;
    const EntityDefinitionId gammaDefinition = gamma.id;
    const EntityDefinitionId deltaDefinition = delta.id;
    const EntityDefinitionId garbageDefinition = garbage.id;
    const EntityId alphaEntity = StableEntityId(alphaDefinition);
    const EntityId betaEntity = StableEntityId(betaDefinition);
    const EntityId gammaEntity = StableEntityId(gammaDefinition);
    const EntityId deltaEntity = StableEntityId(deltaDefinition);
    const EntityId garbageEntity = StableEntityId(garbageDefinition);
    EntityDefinitionRegistry entities;
    for (EntityDefinition* entity
        : {&alpha, &beta, &gamma, &delta, &garbage})
    {
        if (entities.Declare(*entity, componentSchemas)
            != EntityDefinitionDeclareResult::Added)
        {
            std::cerr << "Entity Definition registration failed\n";
            return 2;
        }
    }
    entities.Freeze();

    RelationSchema link;
    link.type = linkType;
    link.canonicalName = "dillen.test.semantic_link";
    link.version = 1;
    link.sourceType = nodeType;
    link.targetType = nodeType;
    RelationSchemaRegistry relationSchemas;
    if (relationSchemas.Register(std::move(link))
        != RelationSchemaRegisterResult::Added)
    {
        std::cerr << "Relation Schema registration failed\n";
        return 3;
    }
    relationSchemas.Freeze();

    std::vector<RelationDefinition> authoredRelations;
    authoredRelations.push_back(MakeRelation(
        linkType, "dillen.test.alpha_beta", alphaDefinition, betaDefinition));
    authoredRelations.push_back(MakeRelation(
        linkType, "dillen.test.alpha_gamma", alphaDefinition, gammaDefinition));
    authoredRelations.push_back(MakeRelation(
        linkType, "dillen.test.beta_delta", betaDefinition, deltaDefinition));
    authoredRelations.push_back(MakeRelation(
        linkType, "dillen.test.gamma_delta", gammaDefinition, deltaDefinition));
    std::vector<RelationDefinitionId> relationDefinitions;
    RelationDefinitionRegistry relations;
    for (const RelationDefinition& relation : authoredRelations)
    {
        relationDefinitions.push_back(relation.id);
        if (relations.Declare(relation, relationSchemas, entities)
            != RelationDefinitionDeclareResult::Added)
        {
            std::cerr << "Relation Definition registration failed\n";
            return 4;
        }
    }
    relations.Freeze();

    StaticDefinitionSchema configurationSchema;
    configurationSchema.type = configurationType;
    configurationSchema.canonicalName =
        "dillen.test.semantic_configuration";
    configurationSchema.version = 1;
    StaticDefinitionFieldSchema mode;
    mode.name = "mode";
    mode.value.kind = MechanismValueKind::String;
    mode.value.allowedValues = {"relaxed", "strict"};
    mode.required = true;
    configurationSchema.fields.push_back(std::move(mode));
    StaticDefinitionSchemaRegistry staticSchemas;
    if (staticSchemas.Register(std::move(configurationSchema))
        != StaticDefinitionSchemaRegisterResult::Added)
    {
        std::cerr << "Static Definition Schema registration failed\n";
        return 5;
    }
    staticSchemas.Freeze();
    StaticDefinition configuration;
    configuration.type = configurationType;
    configuration.canonicalName = "dillen.test.semantic_configuration.main";
    configuration.id = StableStaticDefinitionId(
        configurationType, configuration.canonicalName);
    configuration.schemaVersion = 1;
    configuration.fields["mode"] = MechanismValue("strict");
    configuration.source.sourceName = "semantic_scope_effect_probe";
    const StaticDefinitionId configurationId = configuration.id;
    StaticDefinitionRegistry staticDefinitions;
    StaticDefinitionFreezeReport staticReport;
    if (staticDefinitions.Declare(configuration, staticSchemas)
            != StaticDefinitionDeclareResult::Added
        || !staticDefinitions.Freeze(staticReport))
    {
        std::cerr << "Static Definition registration failed\n";
        return 6;
    }

    MechanismSchema mechanism;
    mechanism.type = mechanismType;
    mechanism.canonicalName = "dillen.test.semantic_controller";
    mechanism.version = 1;
    mechanism.fields.push_back(FieldSchema(
        "accepted", MechanismValueKind::Boolean, MechanismValue(false)));
    mechanism.fields.push_back(FieldSchema(
        "status", MechanismValueKind::String, MechanismValue("pending")));
    MechanismFieldSchema selected;
    selected.name = "selected";
    selected.kind = MechanismValueKind::Reference;
    selected.referenceKind = MechanismReferenceKind::Entity;
    selected.referenceType = nodeType.value;
    selected.defaultValue = MechanismValue(MechanismReference{
        MechanismReferenceKind::Entity, nodeType.value, alphaEntity.value});
    mechanism.fields.push_back(std::move(selected));
    mechanism.fields.push_back(FieldSchema(
        "items",
        MechanismValueKind::List,
        MechanismValue(MechanismValue::List{})));
    mechanism.fields.push_back(FieldSchema(
        "details",
        MechanismValueKind::Object,
        MechanismValue(MechanismValue::Object{})));
    MechanismRoleSchema originRole;
    originRole.name = "origin";
    originRole.referenceKind = MechanismReferenceKind::Entity;
    originRole.referenceType = nodeType.value;
    originRole.minimumCount = 1;
    originRole.maximumCount = 1;
    mechanism.roles.push_back(std::move(originRole));
    MechanismSchemaRegistry mechanismSchemas;
    if (mechanismSchemas.Register(std::move(mechanism))
        != MechanismSchemaRegisterResult::Added)
    {
        std::cerr << "Mechanism Schema registration failed\n";
        return 7;
    }
    mechanismSchemas.Freeze();

    const std::string algorithmName = "dillen.test.semantic_algorithm";
    const AlgorithmId algorithmId = StableAlgorithmId(algorithmName);
    AlgorithmDescriptor algorithm;
    algorithm.id = algorithmId;
    algorithm.canonicalName = algorithmName;
    algorithm.version = 1;
    algorithm.backend = AlgorithmBackend::Declarative;
    algorithm.entryPoints = AlgorithmEntryPoint::Tick;
    algorithm.executionPolicy.instructionBudget = 1024;
    algorithm.semanticProgram = std::make_shared<AlgorithmSemanticProgram>(
        MakeProgram(
            profileType,
            linkType,
            nodeType,
            emptyType,
            configurationId));
    algorithm.source.sourceName = "semantic_scope_effect_probe";
    AlgorithmRegistry algorithms;
    if (algorithms.Register(std::move(algorithm))
        != AlgorithmRegisterResult::Added)
    {
        std::cerr << "Semantic Algorithm registration failed\n";
        return 8;
    }
    algorithms.Freeze();

    MechanismDefinition controller;
    controller.type = mechanismType;
    controller.canonicalName = "dillen.test.semantic_controller.main";
    controller.id = StableMechanismDefinitionId(
        mechanismType, controller.canonicalName);
    controller.schemaVersion = 1;
    controller.algorithm = algorithmId;
    controller.algorithmVersion = 1;
    controller.roles["origin"] = {{
        MechanismReferenceKind::Entity,
        nodeType.value,
        alphaEntity.value
    }};
    controller.source.sourceName = "semantic_scope_effect_probe";
    const MechanismDefinitionId controllerId = controller.id;
    MechanismDefinitionRegistry mechanisms;
    if (mechanisms.Declare(controller, mechanismSchemas, algorithms)
        != MechanismDefinitionDeclareResult::Added)
    {
        std::cerr << "Mechanism Definition registration failed\n";
        return 9;
    }
    mechanisms.Freeze();

    MechanismSpawnDefinition spawn;
    spawn.canonicalName = "dillen.test.semantic_controller.initial";
    spawn.definition = controllerId;
    spawn.id = StableMechanismSpawnDefinitionId(
        controllerId, spawn.canonicalName);
    spawn.source.sourceName = "semantic_scope_effect_probe";
    const MechanismSpawnDefinitionId spawnId = spawn.id;
    MechanismSpawnDefinitionRegistry spawns;
    if (spawns.Declare(spawn, mechanisms, mechanismSchemas)
        != MechanismSpawnDeclareResult::Added)
    {
        std::cerr << "Mechanism Spawn registration failed\n";
        return 10;
    }
    spawns.Freeze();

    RulesetDefinition ruleset;
    ruleset.id = StableRulesetId("dillen.test.semantic_runtime");
    ruleset.canonicalName = "dillen.test.semantic_runtime";
    ruleset.version = 1;
    ruleset.requiredSchemas.push_back({mechanismType, 1});
    ruleset.requiredComponents.push_back({profileType, 1});
    ruleset.requiredRelations.push_back({linkType, 1});
    ruleset.requiredAlgorithms.push_back({algorithmId, 1});
    ruleset.requiredDefinitions.push_back(controllerId);
    ruleset.requiredEntityDefinitions = {
        alphaDefinition,
        betaDefinition,
        gammaDefinition,
        deltaDefinition,
        garbageDefinition
    };
    ruleset.requiredRelationDefinitions = relationDefinitions;
    ruleset.requiredMechanismSpawns.push_back(spawnId);

    PackageManifestRegistry manifests;
    manifests.Freeze();
    PackageLock packageLock;
    PackageLockReport packageReport;
    if (!PackageLockBuilder{}.Resolve(
            manifests, ruleset, packageLock, packageReport))
    {
        std::cerr << "Package Lock construction failed\n";
        return 11;
    }
    SourceLock sourceLock;
    std::string sourceLockMessage;
    if (!SourceLockBuilder{}.Build({}, sourceLock, sourceLockMessage))
    {
        std::cerr << "Source Lock construction failed\n";
        return 12;
    }
    RuntimeCapabilityContractRegistry capabilities;
    capabilities.Freeze();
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
            mechanisms,
            entities,
            relations,
            staticDefinitions,
            spawns,
            capabilities,
            catalog,
            compileReport))
    {
        std::cerr << "Semantic Runtime Catalog compilation failed";
        if (!compileReport.issues.empty())
        {
            std::cerr << ": " << compileReport.issues.front().message;
        }
        std::cerr << '\n';
        return 13;
    }

    const CompiledAlgorithmProgram* compiled =
        catalog.FindAlgorithmProgram(controllerId);
    if (compiled == nullptr
        || !compiled->semanticProgram
        || !compiled->semanticProgram->resolved
        || compiled->semanticProgram->contextSlotCount < 10)
    {
        std::cerr << "Resolved Semantic IR was not frozen into the Catalog\n";
        return 14;
    }
    const AlgorithmSemanticEffectBlock& resolvedTop =
        compiled->semanticProgram->stages.at(
            AlgorithmEntryPoint::Tick).front().effectBlock;
    const AlgorithmSemanticEffectBlock& resolvedOrigin =
        resolvedTop.blocks.at(0);
    const AlgorithmSemanticEffectBlock& resolvedReachable =
        resolvedOrigin.blocks.at(0);
    const AlgorithmSemanticPredicate& enumExists =
        resolvedOrigin.trigger->children.at(10);
    const AlgorithmSemanticExpression& enumExpression =
        enumExists.children.front().left;
    if (resolvedTop.scope.type.cardinality
            != AlgorithmSemanticCardinality::ExactlyOne
        || resolvedOrigin.scope.type.cardinality
            != AlgorithmSemanticCardinality::ExactlyOne
        || resolvedReachable.scope.type.cardinality
            != AlgorithmSemanticCardinality::Many
        || enumExpression.nodes[enumExpression.root].type.typeClass
            != AlgorithmSemanticTypeClass::Enumeration)
    {
        std::cerr << "Semantic static type or cardinality resolution failed\n";
        return 15;
    }

    AlgorithmSemanticProgram invalidObject = MakeProgram(
        profileType,
        linkType,
        nodeType,
        emptyType,
        configurationId
    );
    AlgorithmSemanticExpression& duplicateObject =
        *invalidObject.stages.at(AlgorithmEntryPoint::Tick)
            .front().effectBlock.blocks.at(0).effects.at(4).operand;
    duplicateObject.nodes[duplicateObject.root].objectKeys[1] =
        duplicateObject.nodes[duplicateObject.root].objectKeys[0];
    AlgorithmSemanticProgram rejectedObject;
    AlgorithmSemanticBuildReport rejectedObjectReport;
    const CompiledMechanismLayout* invocationLayout =
        catalog.FindLayout(mechanismType, 1);
    if (invocationLayout == nullptr
        || ResolveAlgorithmSemanticProgram(
            invalidObject,
            *invocationLayout,
            catalog,
            rejectedObject,
            rejectedObjectReport)
        || rejectedObjectReport.issues.empty()
        || rejectedObjectReport.issues.front().code
            != AlgorithmSemanticBuildIssueCode::InvalidExpression)
    {
        std::cerr << "Programmatic Semantic Object accepted duplicate keys\n";
        return 23;
    }

    AlgorithmSemanticProgram invalidSequence = MakeProgram(
        profileType,
        linkType,
        nodeType,
        emptyType,
        configurationId
    );
    invalidSequence.stages.at(AlgorithmEntryPoint::Tick)
        .front().effectBlock.sequence.push_back({
            AlgorithmSemanticEffectBlock::StepKind::Block, 0
        });
    AlgorithmSemanticProgram rejectedSequence;
    AlgorithmSemanticBuildReport rejectedSequenceReport;
    if (ResolveAlgorithmSemanticProgram(
            invalidSequence,
            *invocationLayout,
            catalog,
            rejectedSequence,
            rejectedSequenceReport)
        || rejectedSequenceReport.issues.empty()
        || rejectedSequenceReport.issues.front().code
            != AlgorithmSemanticBuildIssueCode::InvalidEffect)
    {
        std::cerr << "Incomplete Semantic Effect sequence was accepted\n";
        return 26;
    }

    world::AuthoritativeWorld world;
    world::InitialWorldBuildReport worldReport;
    if (!world::InitialWorldBuilder{}.Build(catalog, world, worldReport))
    {
        std::cerr << "Initial World construction failed\n";
        return 16;
    }
    runtime::KernelRuntime kernelRuntime(world, catalog);
    const MechanismInstanceId controllerInstance =
        StableMechanismInstanceId(controllerId, 0);
    const MechanismInstance* instance =
        kernelRuntime.Snapshot().Find(controllerInstance);
    if (instance == nullptr)
    {
        std::cerr << "Semantic controller instance is missing\n";
        return 17;
    }
    runtime::AlgorithmExecutionBudget queryBudget({1024, 1000000});
    const runtime::SemanticQueryContext queryContext{
        kernelRuntime.Query(),
        kernelRuntime.Snapshot(),
        catalog,
        queryBudget
    };
    const AlgorithmSemanticScope& resolvedRelationTargets =
        *resolvedOrigin.trigger->children.at(11).scope;
    const runtime::SemanticScopeResult relationTargetResult =
        runtime::EvaluateSemanticScope(
            resolvedRelationTargets,
            compiled->semanticProgram->contextSlotCount,
            queryContext);
    std::vector<std::uint64_t> expectedTargets = {
        betaEntity.value,
        gammaEntity.value,
        deltaEntity.value
    };
    std::sort(expectedTargets.begin(), expectedTargets.end());
    if (relationTargetResult.status != runtime::SemanticScopeStatus::Ok
        || relationTargetResult.values.size() != expectedTargets.size())
    {
        std::cerr << "Relation endpoint Scope evaluation failed";
        if (!relationTargetResult.message.empty())
        {
            std::cerr << ": " << relationTargetResult.message;
        }
        std::cerr << '\n';
        return 24;
    }
    for (std::size_t index = 0; index < expectedTargets.size(); ++index)
    {
        if (relationTargetResult.values[index].kind
                != AlgorithmSemanticScopeSubjectKind::Entity
            || relationTargetResult.values[index].type
                != nodeType.value
            || relationTargetResult.values[index].id
                != expectedTargets[index])
        {
            std::cerr << "Relation endpoint Scope returned unstable or "
                         "incorrect targets\n";
            return 25;
        }
    }
    const auto& bindings = catalog.AlgorithmCapabilities(algorithmId, 1);
    runtime::AlgorithmExecutionBudget tightBudget({2, 1000000});
    const runtime::AlgorithmInvocationContext tightContext{
        runtime::AlgorithmRuntimeStage::Tick,
        0,
        *instance,
        kernelRuntime.Query(),
        kernelRuntime.Snapshot(),
        kernelRuntime.RngSnapshot(),
        catalog,
        bindings,
        nullptr,
        nullptr,
        nullptr,
        tightBudget
    };
    const runtime::DeclarativeAlgorithmResult exhausted =
        runtime::DeclarativeAlgorithmVm{}.Execute(
            *compiled, AlgorithmEntryPoint::Tick, tightContext);
    if (exhausted
        || exhausted.status
            != runtime::DeclarativeAlgorithmStatus::InstructionBudgetExceeded)
    {
        std::cerr << "Semantic traversal ignored its execution budget\n";
        return 18;
    }

    runtime::AlgorithmExecutionBudget budget({1024, 1000000});
    const runtime::AlgorithmInvocationContext context{
        runtime::AlgorithmRuntimeStage::Tick,
        0,
        *instance,
        kernelRuntime.Query(),
        kernelRuntime.Snapshot(),
        kernelRuntime.RngSnapshot(),
        catalog,
        bindings,
        nullptr,
        nullptr,
        nullptr,
        budget
    };
    const runtime::DeclarativeAlgorithmResult executed =
        runtime::DeclarativeAlgorithmVm{}.Execute(
            *compiled, AlgorithmEntryPoint::Tick, context);
    if (!executed || executed.transaction.commands.size() != 14)
    {
        std::cerr << "Semantic Scope/Trigger/Effect execution failed";
        if (!executed.message.empty()) std::cerr << ": " << executed.message;
        std::cerr << '\n';
        return 19;
    }
    std::vector<RelationId> removed;
    for (const WorldCommand& command : executed.transaction.commands)
    {
        if (const auto* remove = std::get_if<RelationRemoveCommand>(
                &command.payload))
        {
            removed.push_back(remove->relation);
        }
    }
    if (removed.size() != 4
        || !std::is_sorted(removed.begin(), removed.end()))
    {
        std::cerr << "Semantic collection iteration is not stable\n";
        return 20;
    }

    const WorldTransactionResult committed = kernelRuntime.ApplyImmediate(
        executed.transaction, 0);
    if (!committed)
    {
        std::cerr << "Semantic Effect transaction did not commit\n";
        return 21;
    }
    const MechanismInstance* updated =
        kernelRuntime.Snapshot().Find(controllerInstance);
    const auto acceptedSlot = catalog.ResolveDefinitionFieldSlot(
        controllerId, "accepted");
    const auto statusSlot = catalog.ResolveDefinitionFieldSlot(
        controllerId, "status");
    const auto selectedSlot = catalog.ResolveDefinitionFieldSlot(
        controllerId, "selected");
    const auto itemsSlot = catalog.ResolveDefinitionFieldSlot(
        controllerId, "items");
    const auto detailsSlot = catalog.ResolveDefinitionFieldSlot(
        controllerId, "details");
    const auto ownerSlot = catalog.ResolveComponentFieldSlot(
        profileType, 1, "owner");
    const auto tagsSlot = catalog.ResolveComponentFieldSlot(
        profileType, 1, "tags");
    const auto metadataSlot = catalog.ResolveComponentFieldSlot(
        profileType, 1, "metadata");
    const world::ComponentRecord* deltaProfile =
        kernelRuntime.Query().Components().Find(deltaEntity, profileType);
    if (updated == nullptr
        || !acceptedSlot || !statusSlot || !selectedSlot
        || !itemsSlot || !detailsSlot || !ownerSlot || !tagsSlot
        || !metadataSlot || deltaProfile == nullptr
        || updated->values[acceptedSlot->value] != MechanismValue(true)
        || updated->values[statusSlot->value] != MechanismValue("alpha")
        || updated->values[selectedSlot->value]
            != MechanismValue(MechanismReference{
                MechanismReferenceKind::Entity,
                nodeType.value,
                alphaEntity.value})
        || std::get<MechanismValue::List>(
            updated->values[itemsSlot->value].data).size() != 2
        || std::get<MechanismValue::Object>(
            updated->values[detailsSlot->value].data).size() != 3
        || deltaProfile->values[ownerSlot->value]
            != MechanismValue(MechanismReference{
                MechanismReferenceKind::Entity,
                nodeType.value,
                alphaEntity.value})
        || std::get<MechanismValue::List>(
            deltaProfile->values[tagsSlot->value].data).size() != 2
        || std::get<MechanismValue::Object>(
            deltaProfile->values[metadataSlot->value].data).size() != 2
        || kernelRuntime.Query().Relations().Size() != 1
        || kernelRuntime.Query().Relations().Find(
            StableRelationId(linkType, alphaEntity, deltaEntity)) == nullptr
        || kernelRuntime.Query().Entities().Find(garbageEntity) != nullptr
        || kernelRuntime.Query().Components().Find(
            garbageEntity, profileType) != nullptr)
    {
        std::cerr << "Typed Semantic Effect state mismatch\n";
        return 22;
    }

    const auto selectionStream = StableRngStreamId("sample.algorithm.selection");
    AlgorithmSemanticEffectBlock randomStage;
    randomStage.scope.root = AlgorithmSemanticScopeRootKind::Invocation;
    AlgorithmSemanticEffect seed;
    seed.kind = AlgorithmSemanticEffectKind::CreateRngStream;
    seed.rngStream = selectionStream;
    seed.rngSeed = 19;
    randomStage.effects.push_back(seed);
    AlgorithmSemanticEffectBlock choice;
    choice.scope.root = AlgorithmSemanticScopeRootKind::Current;
    choice.selectionStream = selectionStream;
    choice.weights = {1, 1};
    for (std::size_t branch = 0; branch < 2; ++branch)
    {
        AlgorithmSemanticEffectBlock body;
        body.scope.root = AlgorithmSemanticScopeRootKind::Current;
        AlgorithmSemanticEffect marker;
        marker.kind = AlgorithmSemanticEffectKind::SetMechanismField;
        marker.fieldName = "status";
        marker.operand = Constant(MechanismValue("alpha"));
        body.effects.push_back(marker);
        choice.blocks.push_back(body);
    }
    randomStage.blocks = {choice, choice};
    AlgorithmSemanticStatement randomStatement;
    randomStatement.effectBlock = randomStage;
    AlgorithmSemanticProgram randomProgram;
    randomProgram.entryPoints = AlgorithmEntryPoint::Tick;
    randomProgram.stages[AlgorithmEntryPoint::Tick].push_back(randomStatement);
    AlgorithmSemanticProgram resolvedRandom;
    AlgorithmSemanticBuildReport randomReport;
    if (!ResolveAlgorithmSemanticProgram(randomProgram, *invocationLayout, catalog, resolvedRandom, randomReport)) return 25;
    runtime::AlgorithmExecutionBudget randomBudget({1024, 1000000});
    const runtime::AlgorithmInvocationContext randomContext{
        runtime::AlgorithmRuntimeStage::Tick, 0, *updated, kernelRuntime.Query(), kernelRuntime.Snapshot(),
        kernelRuntime.RngSnapshot(), catalog, bindings, nullptr, nullptr, nullptr, randomBudget};
    auto randomValues = updated->values;
    auto randomLifecycle = updated->lifecycle;
    const auto randomResult = runtime::ExecuteSemanticAlgorithmStage(resolvedRandom, AlgorithmEntryPoint::Tick,
        randomContext, randomValues, randomLifecycle);
    if (!randomResult || randomResult.commands.size() != 5
        || !kernelRuntime.ApplyImmediate(WorldTransaction{randomResult.commands}, 0)
        || !kernelRuntime.RngSnapshot().Find(selectionStream)
        || kernelRuntime.RngSnapshot().Find(selectionStream)->drawCount != 2) return 25;
    std::cout << "Semantic Scope/Trigger/Effect probe: passed\n";
    return 0;
}
