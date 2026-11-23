#include <algorithm>
#include <cstdint>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "algorithm_semantic_ir.hpp"
#include "component_schema.hpp"
#include "context_program.hpp"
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
#include "source_provenance.hpp"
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

AlgorithmSemanticExpression Parameter(std::uint32_t index)
{
    auto expression = Constant(MechanismValue{});
    expression.nodes.front().kind = AlgorithmSemanticExpressionKind::TemplateParameter;
    expression.nodes.front().templateParameter = index;
    return expression;
}

AlgorithmSemanticEffectBlock TemplateCall(
    std::shared_ptr<const AlgorithmSemanticEffectTemplate> definition,
    std::string target,
    std::vector<AlgorithmSemanticExpression> arguments = {})
{
    AlgorithmSemanticEffectBlock block;
    block.scope.root = AlgorithmSemanticScopeRootKind::Current;
    block.templateCall = std::make_shared<AlgorithmSemanticTemplateCall>();
    block.templateCall->definition = std::move(definition);
    block.templateCall->targetContext = std::move(target);
    block.templateCall->arguments = std::move(arguments);
    return block;
}

AlgorithmSourceSpan TemplateSpan(std::uint32_t source)
{
    return {{source, 0, 1, 1}, {source, 8, 1, 9}};
}

bool ProbeTemplates(
    const FrozenRuntimeCatalog& catalog,
    dillen::world::AuthoritativeWorld& world,
    dillen::runtime::KernelRuntime& runtime,
    const CompiledMechanismLayout& invocationLayout,
    ComponentTypeId profile,
    EntityTypeId entityType,
    EntityId callerEntity,
    EntityId otherEntity)
{
    using namespace dillen;
    const auto stream = StableRngStreamId("sample.template.locals");
    auto inner = std::make_shared<AlgorithmSemanticEffectTemplate>();
    inner->identity = "template.inner";
    inner->parameterTypes = {MechanismValueKind::String};
    inner->body.scope.root = AlgorithmSemanticScopeRootKind::Current;
    inner->body.effects.push_back(SetComponent(profile, "label", Parameter(0)));
    inner->body.sourceSpan = TemplateSpan(30);
    auto shared = std::make_shared<AlgorithmSemanticEffectTemplate>();
    shared->identity = "template.shared";
    shared->parameterTypes = {MechanismValueKind::String, MechanismValueKind::Integer,
        MechanismValueKind::Decimal, MechanismValueKind::Boolean};
    shared->body.scope.root = AlgorithmSemanticScopeRootKind::Current;
    shared->body.sourceSpan = TemplateSpan(20);
    shared->body.blocks.push_back(TemplateCall(inner, {}, {Constant(MechanismValue("inner"))}));
    shared->body.blocks.front().sourceSpan = TemplateSpan(21);
    shared->body.effects.push_back(SetComponent(profile, "label", Parameter(0)));
    shared->body.effects.push_back(SetComponent(profile, "enabled", Parameter(3)));
    shared->body.effects.push_back(SetComponent(profile, "metadata",
        Structured(AlgorithmSemanticExpressionKind::Object, {{"integer", Parameter(1)}, {"decimal", Parameter(2)}})));
    shared->body.effects.push_back(SetComponent(profile, "owner", ScopeValue("caller")));
    AlgorithmSemanticEffect sample;
    sample.kind = AlgorithmSemanticEffectKind::SampleInteger;
    sample.rngStream = stream;
    sample.resultContext = "caller";
    sample.operand = Constant(MechanismValue(std::int64_t{1}));
    shared->body.effects.push_back(sample);
    shared->body.sequence.push_back({AlgorithmSemanticEffectBlock::StepKind::Block, 0});
    for (std::size_t index = 0; index < shared->body.effects.size(); ++index)
        shared->body.sequence.push_back({AlgorithmSemanticEffectBlock::StepKind::Effect, index});

    AlgorithmSemanticEffectBlock source;
    source.scope.root = AlgorithmSemanticScopeRootKind::Subject;
    source.scope.name = "caller";
    AlgorithmSemanticEffect seed;
    seed.kind = AlgorithmSemanticEffectKind::CreateRngStream;
    seed.rngStream = stream;
    seed.rngSeed = 17;
    source.effects.push_back(seed);
    AlgorithmSemanticEffectBlock destination;
    destination.scope.root = AlgorithmSemanticScopeRootKind::Role;
    destination.scope.role = "destination";
    destination.scope.name = "destination";
    destination.blocks.push_back(TemplateCall(shared, "caller", {
        Field({}, AlgorithmSemanticFieldKind::Component, "label", profile),
        Constant(MechanismValue(std::int64_t{7})), Constant(MechanismValue(1.25)), Constant(MechanismValue(false))}));
    destination.blocks.push_back(TemplateCall(shared, {}, {
        Constant(MechanismValue("second")), Constant(MechanismValue(std::int64_t{8})),
        Constant(MechanismValue(2.5)), Constant(MechanismValue(true))}));
    destination.blocks.push_back(TemplateCall(shared, "current", {
        Field({}, AlgorithmSemanticFieldKind::Component, "label", profile),
        Constant(MechanismValue(std::int64_t{9})), Constant(MechanismValue(3.5)), Constant(MechanismValue(false))}));
    for (std::size_t index = 0; index < destination.blocks.size(); ++index)
        destination.blocks[index].sourceSpan = TemplateSpan(static_cast<std::uint32_t>(11 + index));
    destination.effects.push_back(SetComponent(profile, "owner", ScopeValue("caller")));
    destination.sequence = {{AlgorithmSemanticEffectBlock::StepKind::Block, 0},
        {AlgorithmSemanticEffectBlock::StepKind::Block, 1}, {AlgorithmSemanticEffectBlock::StepKind::Block, 2},
        {AlgorithmSemanticEffectBlock::StepKind::Effect, 0}};
    source.blocks.push_back(destination);
    AlgorithmSemanticQuerySubject subject;
    subject.referenceType = entityType.value;
    AlgorithmSemanticContextRole role;
    role.schema.name = "destination";
    role.schema.referenceKind = MechanismReferenceKind::Entity;
    role.schema.referenceType = entityType.value;
    role.schema.minimumCount = 1;
    role.schema.maximumCount = 1;
    subject.roles.push_back(role);
    AlgorithmSemanticContextTransaction resolved;
    AlgorithmSemanticBuildReport report;
    const auto resolutionCache = CreateAlgorithmSemanticResolutionCache();
    if (!ResolveContextSemanticTransaction(Literal(true), source, subject, catalog, resolved, report, resolutionCache.get())) return false;
    const auto& calls = resolved.effects.block.blocks.front().blocks;
    const auto program = calls[0].templateCall->program;
    if (!program || program != calls[1].templateCall->program || program != calls[2].templateCall->program
        || calls[0].scope.contextSlot == calls[1].scope.contextSlot
        || calls[0].templateCall == source.blocks.front().blocks.front().templateCall
        || source.blocks.front().blocks.front().templateCall->program
        || program->body.sourceSpan.begin.source != 20 || calls[0].sourceSpan.begin.source != 11
        || program->body.scope.sourceContextSlot.value != 0
        || calls[0].templateCall->captures.size() != 1
        || calls[0].templateCall->legacyLocalCount != 2 || program->contextSlotCount != 5
        || !program->body.blocks.front().templateCall->captures.empty()
        || program->body.blocks.front().templateCall->legacyLocalCount != 0
        || program->body.effects.back().resultContextSlot.value < 3) return false;
    auto shiftedSource = source;
    shiftedSource.blocks.push_back(destination);
    AlgorithmSemanticContextEffects shifted;
    if (!ResolveContextSemanticEffects(shiftedSource, subject, catalog, shifted, report, resolutionCache.get())) return false;
    const auto& firstFrame = *shifted.block.blocks[0].blocks.front().templateCall;
    const auto& secondFrame = *shifted.block.blocks[1].blocks.front().templateCall;
    if (firstFrame.program != program || firstFrame.program != secondFrame.program
        || firstFrame.captures != secondFrame.captures
        || firstFrame.legacyLocalCount != 2 || secondFrame.legacyLocalCount != 2) return false;
    AlgorithmSemanticContextTransaction another;
    auto otherCatalog = catalog;
    if (!ResolveContextSemanticTransaction(Literal(true), source, subject, otherCatalog, another, report, resolutionCache.get())
        || another.effects.block.blocks.front().blocks.front().templateCall->program == program) return false;
    auto differentRoles = subject;
    differentRoles.roles.front().missing = AlgorithmSemanticRoleMissingPolicy::Empty;
    if (!ResolveContextSemanticTransaction(Literal(true), source, differentRoles, catalog, another, report, resolutionCache.get())
        || another.effects.block.blocks.front().blocks.front().templateCall->program == program) return false;

    runtime::SemanticEffectArguments arguments;
    arguments.subject = runtime::SemanticScopeSubject{AlgorithmSemanticScopeSubjectKind::Entity,
        entityType.value, callerEntity.value};
    arguments.roles.push_back(std::vector<MechanismReference>{{MechanismReferenceKind::Entity,
        entityType.value, otherEntity.value}});
    const auto labelSlot = catalog.ResolveComponentFieldSlot(profile, 1, "label");
    const auto metadataSlot = catalog.ResolveComponentFieldSlot(profile, 1, "metadata");
    const auto ownerSlot = catalog.ResolveComponentFieldSlot(profile, 1, "owner");
    if (!labelSlot || !metadataSlot || !ownerSlot) return false;
    const auto originalLabel = *runtime.Query().Components().FindField(otherEntity, profile, *labelSlot);
    if (!runtime.ApplySemanticTransaction(resolved, arguments, 0, {4096, 1000000})) return false;
    const auto* caller = runtime.Query().Components().Find(callerEntity, profile);
    const auto* other = runtime.Query().Components().Find(otherEntity, profile);
    if (!caller || !other || caller->values[labelSlot->value] != originalLabel
        || other->values[labelSlot->value] != MechanismValue("second")
        || other->values[ownerSlot->value] != MechanismValue(MechanismReference{
            MechanismReferenceKind::Entity, entityType.value, callerEntity.value})
        || caller->values[metadataSlot->value] != MechanismValue(MechanismValue::Object{
            {"integer", MechanismValue(std::int64_t{7})}, {"decimal", MechanismValue(1.25)}})
        || other->values[metadataSlot->value] != MechanismValue(MechanismValue::Object{
            {"integer", MechanismValue(std::int64_t{9})}, {"decimal", MechanismValue(3.5)}})
        || !runtime.RngSnapshot().Find(stream) || runtime.RngSnapshot().Find(stream)->drawCount != 3) return false;

    auto failingInner = std::make_shared<AlgorithmSemanticEffectTemplate>(*inner);
    failingInner->identity = "template.failing";
    AlgorithmSemanticEffectBlock failure;
    failure.scope.root = AlgorithmSemanticScopeRootKind::Current;
    failure.trigger = Literal(false);
    failure.requireTrigger = true;
    failure.sourceSpan = TemplateSpan(31);
    failingInner->body.blocks.push_back(failure);
    auto failingOuter = std::make_shared<AlgorithmSemanticEffectTemplate>(*shared);
    failingOuter->identity = "template.outer_failure";
    failingOuter->body.blocks.front() = TemplateCall(failingInner, {}, {Parameter(0)});
    failingOuter->body.blocks.front().sourceSpan = TemplateSpan(21);
    auto rollbackSource = source;
    rollbackSource.effects.front().kind = AlgorithmSemanticEffectKind::AdvanceRngStream;
    rollbackSource.effects.front().rngCount = 1;
    rollbackSource.blocks.front().blocks.front() = TemplateCall(failingOuter, "caller", {
        Constant(MechanismValue("rollback")), Constant(MechanismValue(std::int64_t{1})),
        Constant(MechanismValue(1.0)), Constant(MechanismValue(true))});
    rollbackSource.blocks.front().blocks.front().sourceSpan = TemplateSpan(11);
    AlgorithmSemanticContextTransaction rollback;
    if (!ResolveContextSemanticTransaction(Literal(true), rollbackSource, subject, catalog, rollback, report)) return false;
    const auto revision = world.Revision();
    const auto rejected = runtime.ApplySemanticTransaction(rollback, arguments, 0, {4096, 1000000});
    if (rejected || !rejected.effects.commands.empty() || rejected.effects.sourceSpan.begin.source != 31
        || rejected.effects.message.find("11:1:1@0") == std::string::npos
        || rejected.effects.message.find("21:1:1@0") == std::string::npos
        || rejected.effects.message.find("30:1:1@0") == std::string::npos
        || world.Revision() != revision || runtime.RngSnapshot().Find(stream)->drawCount != 3
        || *runtime.Query().Components().FindField(callerEntity, profile, *labelSlot) != originalLabel) return false;
    source::SourceMap provenance;
    for (const auto sourceId : {11u, 20u, 21u, 30u, 31u})
    {
        source::SourceDocumentIdentity document;
        document.id = sourceId;
        document.kind = source::SourceDocumentKind::Authored;
        document.canonicalPath = "template/" + std::to_string(sourceId) + ".dsource";
        document.revision = "1";
        document.contentDigest = source::ComputeSourceContentDigest("template");
        document.byteSize = 8;
        if (provenance.RegisterDocument(document) != source::SourceDocumentRegisterResult::Added) return false;
    }
    if (provenance.TraceToRoots(rejected.effects.sourceSpan).empty()
        || provenance.TraceToRoots(calls[0].sourceSpan).empty()
        || provenance.TraceToRoots(program->body.sourceSpan).empty()) return false;

    auto invalidSource = source;
    invalidSource.blocks.front().blocks.front().templateCall =
        std::make_shared<AlgorithmSemanticTemplateCall>(*invalidSource.blocks.front().blocks.front().templateCall);
    invalidSource.blocks.front().blocks.front().templateCall->arguments[1] = Constant(MechanismValue(7.0));
    AlgorithmSemanticContextEffects invalid;
    if (ResolveContextSemanticEffects(invalidSource, subject, catalog, invalid, report)) return false;
    auto invalidDefinition = std::make_shared<AlgorithmSemanticEffectTemplate>(*shared);
    invalidDefinition->body.effects.front().operand = Parameter(4);
    invalidDefinition->body.effects.front().operand->nodes.front().sourceSpan = TemplateSpan(22);
    invalidSource = source;
    invalidSource.blocks.front().blocks.front().templateCall =
        std::make_shared<AlgorithmSemanticTemplateCall>(*source.blocks.front().blocks.front().templateCall);
    invalidSource.blocks.front().blocks.front().templateCall->definition = invalidDefinition;
    if (ResolveContextSemanticEffects(invalidSource, subject, catalog, invalid, report)
        || report.issues.size() < 2 || report.issues.front().sourceSpan.begin.source != 22
        || report.issues.back().sourceSpan.begin.source != 11) return false;
    auto noRoles = subject;
    noRoles.roles.clear();
    if (ResolveContextSemanticEffects(source, noRoles, catalog, invalid, report)) return false;
    auto missing = resolved.effects;
    missing.block.effects.clear();
    missing.block.blocks.front().blocks.front().templateCall =
        std::make_shared<AlgorithmSemanticTemplateCall>(*missing.block.blocks.front().blocks.front().templateCall);
    missing.block.blocks.front().blocks.front().templateCall->arguments.clear();
    runtime::AlgorithmExecutionBudget missingBudget({4096, 1000000});
    const runtime::SemanticEffectContext missingContext{world, catalog, missingBudget, 0, arguments.subject, arguments.roles};
    const auto missingResult = runtime::LowerSemanticContextEffects(missing, missingContext);
    if (missingResult || !missingResult.commands.empty() || missingResult.sourceSpan.begin.source != 11) return false;
    missing.block.blocks.front().blocks.front().templateCall->arguments = calls[0].templateCall->arguments;
    missing.block.blocks.front().blocks.front().templateCall->arguments[1].nodes.front().constant = MechanismValue(7.0);
    const auto wrongTypeResult = runtime::LowerSemanticContextEffects(missing, missingContext);
    if (wrongTypeResult || !wrongTypeResult.commands.empty() || wrongTypeResult.sourceSpan.begin.source != 11) return false;
    AlgorithmSemanticQueryExpression unresolvedParameter;
    if (ResolveQuerySemanticExpression(Parameter(0), subject, catalog, unresolvedParameter, report)) return false;
    if (!ResolveQuerySemanticExpression(Constant(MechanismValue("unused")), subject, catalog, unresolvedParameter, report)) return false;
    unresolvedParameter.expression.nodes.front().kind = AlgorithmSemanticExpressionKind::TemplateParameter;
    runtime::AlgorithmExecutionBudget parameterBudget({4096, 1000000});
    runtime::SemanticQueryContext parameterContext{runtime.Query(), runtime.Snapshot(), catalog, parameterBudget};
    parameterContext.subject = arguments.subject;
    if (runtime::EvaluateSemanticExpression(unresolvedParameter, parameterContext).status != runtime::SemanticExpressionStatus::Fault) return false;

    auto layoutTemplate = std::make_shared<AlgorithmSemanticEffectTemplate>();
    layoutTemplate->identity = "template.layout";
    layoutTemplate->body.scope.root = AlgorithmSemanticScopeRootKind::Current;
    layoutTemplate->body.effects.push_back(SetMechanism({}, "status", Constant(MechanismValue("layout"))));
    AlgorithmSemanticEffectBlock roleBlock;
    roleBlock.scope.root = AlgorithmSemanticScopeRootKind::Role;
    roleBlock.scope.role = "origin";
    roleBlock.effects.push_back(SetComponent(profile, "label", Constant(MechanismValue("role"))));
    layoutTemplate->body.blocks.push_back(roleBlock);
    AlgorithmSemanticStatement statement;
    statement.effectBlock.scope.root = AlgorithmSemanticScopeRootKind::Invocation;
    statement.effectBlock.blocks.push_back(TemplateCall(layoutTemplate, {}));
    AlgorithmSemanticProgram layoutSource;
    layoutSource.entryPoints = AlgorithmEntryPoint::Tick;
    layoutSource.stages[AlgorithmEntryPoint::Tick].push_back(statement);
    AlgorithmSemanticProgram layoutResolved;
    if (!ResolveAlgorithmSemanticProgram(layoutSource, invocationLayout, catalog, layoutResolved, report, resolutionCache.get())) return false;
    const auto layoutProgram = layoutResolved.stages.at(AlgorithmEntryPoint::Tick).front().effectBlock.blocks.front().templateCall->program;
    auto secondAlgorithm = layoutSource;
    secondAlgorithm.canonicalName = "sample.template.second_algorithm";
    secondAlgorithm.algorithm = StableAlgorithmId(secondAlgorithm.canonicalName);
    auto sameLayout = invocationLayout;
    if (!ResolveAlgorithmSemanticProgram(secondAlgorithm, sameLayout, catalog, layoutResolved, report, resolutionCache.get())
        || layoutResolved.stages.at(AlgorithmEntryPoint::Tick).front().effectBlock.blocks.front().templateCall->program != layoutProgram) return false;
    secondAlgorithm.readOwnWrites = true;
    if (!ResolveAlgorithmSemanticProgram(secondAlgorithm, sameLayout, catalog, layoutResolved, report, resolutionCache.get())
        || layoutResolved.stages.at(AlgorithmEntryPoint::Tick).front().effectBlock.blocks.front().templateCall->program == layoutProgram) return false;
    ++sameLayout.schemaVersion;
    if (!ResolveAlgorithmSemanticProgram(layoutSource, sameLayout, catalog, layoutResolved, report, resolutionCache.get())
        || layoutResolved.stages.at(AlgorithmEntryPoint::Tick).front().effectBlock.blocks.front().templateCall->program == layoutProgram) return false;
    auto wrongLayout = invocationLayout;
    wrongLayout.fieldSlotsByName.erase("status");
    if (ResolveAlgorithmSemanticProgram(layoutSource, wrongLayout, catalog, layoutResolved, report, resolutionCache.get())) return false;
    wrongLayout = invocationLayout;
    wrongLayout.roleSlotsByName.erase("origin");
    if (ResolveAlgorithmSemanticProgram(layoutSource, wrongLayout, catalog, layoutResolved, report, resolutionCache.get())) return false;

    auto leaf = std::make_shared<AlgorithmSemanticEffectTemplate>();
    leaf->identity = "template.leaf";
    leaf->body.scope.root = AlgorithmSemanticScopeRootKind::Current;
    leaf->body.effects.push_back(SetComponent(profile, "label", Constant(MechanismValue("leaf"))));
    AlgorithmSemanticEffectBlock depthSource;
    depthSource.scope.root = AlgorithmSemanticScopeRootKind::Subject;
    auto chain = leaf;
    for (std::size_t depth = 1; depth < 32; ++depth)
    {
        auto parent = std::make_shared<AlgorithmSemanticEffectTemplate>();
        parent->identity = "template.depth" + std::to_string(depth);
        parent->body = TemplateCall(chain, {});
        chain = parent;
    }
    depthSource.blocks = {TemplateCall(chain, {})};
    if (!ResolveContextSemanticEffects(depthSource, subject, catalog, invalid, report)) return false;
    runtime::AlgorithmExecutionBudget depthBudget({4096, 1000000});
    const runtime::SemanticEffectContext depthContext{world, catalog, depthBudget, 0, arguments.subject, arguments.roles};
    const auto depthResult = runtime::LowerSemanticContextEffects(invalid, depthContext);
    if (!depthResult || depthResult.commands.size() != 1 || world.Revision() != revision) return false;
    auto contextBody = std::make_shared<AlgorithmSemanticEffectTemplate>();
    contextBody->identity = "template.context_body";
    contextBody->contextProgramBody = true;
    contextBody->body = TemplateCall(chain, {});
    depthSource.blocks = {TemplateCall(contextBody, {}), TemplateCall(contextBody, {})};
    if (!ResolveContextSemanticEffects(depthSource, subject, catalog, invalid, report)
        || invalid.block.blocks[0].templateCall->program != invalid.block.blocks[1].templateCall->program) return false;
    runtime::AlgorithmExecutionBudget wrappedBudget({4096, 1000000});
    const runtime::SemanticEffectContext wrappedContext{world, catalog, wrappedBudget, 0, arguments.subject, arguments.roles};
    const auto wrappedResult = runtime::LowerSemanticContextEffects(invalid, wrappedContext);
    if (!wrappedResult || wrappedResult.commands.size() != 2 || world.Revision() != revision) return false;
    runtime::AlgorithmExecutionBudget sharedBudget({10, 1000000});
    const runtime::SemanticEffectContext budgetContext{world, catalog, sharedBudget, 0, arguments.subject, arguments.roles};
    const auto budgetResult = runtime::LowerSemanticContextEffects(invalid, budgetContext);
    if (budgetResult || budgetResult.status != runtime::BytecodeTransactionStatus::InstructionBudgetExceeded
        || !budgetResult.commands.empty() || world.Revision() != revision) return false;
    auto tooDeep = std::make_shared<AlgorithmSemanticEffectTemplate>();
    tooDeep->identity = "template.too_deep";
    tooDeep->body = TemplateCall(chain, {});
    auto overLimitBody = std::make_shared<AlgorithmSemanticEffectTemplate>(*contextBody);
    overLimitBody->body = TemplateCall(tooDeep, {});
    depthSource.blocks.push_back(TemplateCall(overLimitBody, {}));
    if (ResolveContextSemanticEffects(depthSource, subject, catalog, invalid, report)) return false;
    auto cycle = std::make_shared<AlgorithmSemanticEffectTemplate>();
    cycle->identity = "template.cycle";
    cycle->body = TemplateCall(cycle, {});
    depthSource.blocks = {TemplateCall(cycle, {})};
    const bool acceptedCycle = ResolveContextSemanticEffects(depthSource, subject, catalog, invalid, report);

    AlgorithmDescriptor descriptor;
    descriptor.canonicalName = "sample.template.budget";
    descriptor.id = StableAlgorithmId(descriptor.canonicalName);
    descriptor.version = 1;
    descriptor.backend = AlgorithmBackend::Declarative;
    descriptor.entryPoints = AlgorithmEntryPoint::Tick;
    descriptor.executionPolicy.instructionBudget = 1;
    descriptor.source.sourceName = "semantic_scope_effect_probe";
    descriptor.semanticProgram = std::make_shared<AlgorithmSemanticProgram>();
    descriptor.semanticProgram->entryPoints = AlgorithmEntryPoint::Tick;
    statement.effectBlock = depthSource;
    descriptor.semanticProgram->stages[AlgorithmEntryPoint::Tick] = {statement};
    AlgorithmRegistry registry;
    const bool registeredCycle = registry.Register(descriptor) == AlgorithmRegisterResult::Added;
    cycle->body.templateCall.reset();
    if (acceptedCycle || registeredCycle) return false;
    statement.effectBlock.blocks = {TemplateCall(tooDeep, {})};
    descriptor.semanticProgram->stages[AlgorithmEntryPoint::Tick] = {statement};
    if (registry.Register(descriptor) == AlgorithmRegisterResult::Added) return false;
    statement.effectBlock.blocks = {TemplateCall(leaf, {}), TemplateCall(leaf, {})};
    descriptor.semanticProgram->stages[AlgorithmEntryPoint::Tick] = {statement};
    if (registry.Register(descriptor) == AlgorithmRegisterResult::Added) return false;
    descriptor.executionPolicy.instructionBudget = 2;
    if (registry.Register(descriptor) != AlgorithmRegisterResult::Added) return false;
    return true;
}

// Template calls whose callers bind names the templates never read. A call
// is charged one instruction per visible caller context, captured or not, at
// every nesting level, and a name a template binds again counts once.
bool ProbeTemplateCaptures(
    const FrozenRuntimeCatalog& catalog,
    dillen::world::AuthoritativeWorld& world,
    ComponentTypeId profile,
    EntityTypeId entityType,
    RelationTypeId relation,
    EntityId callerEntity,
    EntityId otherEntity)
{
    using namespace dillen;
    auto reader = std::make_shared<AlgorithmSemanticEffectTemplate>();
    reader->identity = "template.capture.reader";
    reader->body.scope.root = AlgorithmSemanticScopeRootKind::Current;
    reader->body.effects.push_back(SetComponent(profile, "owner", ScopeValue("caller")));
    const auto wrap = [](std::string identity, std::string binds,
        std::shared_ptr<const AlgorithmSemanticEffectTemplate> called) {
        auto output = std::make_shared<AlgorithmSemanticEffectTemplate>();
        output->identity = std::move(identity);
        output->body.scope.root = AlgorithmSemanticScopeRootKind::Current;
        output->body.scope.name = std::move(binds);
        output->body.blocks.push_back(TemplateCall(std::move(called), {}));
        return output;
    };
    const auto binder = wrap("template.capture.binder", "spare", reader);
    const auto outer = wrap("template.capture.outer", "middle", binder);
    const auto shadow = wrap("template.capture.shadow", "caller", reader);

    AlgorithmSemanticQuerySubject subject;
    subject.referenceType = entityType.value;
    AlgorithmSemanticContextRole role;
    role.schema.name = "destination";
    role.schema.referenceKind = MechanismReferenceKind::Entity;
    role.schema.referenceType = entityType.value;
    role.schema.minimumCount = 1;
    role.schema.maximumCount = 1;
    subject.roles.push_back(role);
    runtime::SemanticEffectArguments arguments;
    arguments.subject = runtime::SemanticScopeSubject{AlgorithmSemanticScopeSubjectKind::Entity,
        entityType.value, callerEntity.value};
    arguments.roles.push_back(std::vector<MechanismReference>{{MechanismReferenceKind::Entity,
        entityType.value, otherEntity.value}});
    const auto cache = CreateAlgorithmSemanticResolutionCache();
    const auto revision = world.Revision();
    // The caller binds `caller` (its subject) and `roleName` (its role
    // Scope); `extra` named Current Scopes nest around the call.
    const auto resolve = [&](std::shared_ptr<const AlgorithmSemanticEffectTemplate> called,
        const std::string& roleName, std::size_t extra, AlgorithmSemanticContextEffects& resolved) {
        AlgorithmSemanticEffectBlock call = TemplateCall(std::move(called), {});
        for (std::size_t index = extra; index-- > 0;)
        {
            AlgorithmSemanticEffectBlock wrapper;
            wrapper.scope.root = AlgorithmSemanticScopeRootKind::Current;
            wrapper.scope.name = "extra" + std::to_string(index);
            wrapper.blocks.push_back(std::move(call));
            call = std::move(wrapper);
        }
        AlgorithmSemanticEffectBlock destination;
        destination.scope.root = AlgorithmSemanticScopeRootKind::Role;
        destination.scope.role = "destination";
        destination.scope.name = roleName;
        destination.blocks.push_back(std::move(call));
        AlgorithmSemanticEffectBlock source;
        source.scope.root = AlgorithmSemanticScopeRootKind::Subject;
        source.scope.name = "caller";
        source.blocks.push_back(std::move(destination));
        AlgorithmSemanticBuildReport report;
        return ResolveContextSemanticEffects(source, subject, catalog, resolved, report, cache.get());
    };
    const auto measure = [&](std::shared_ptr<const AlgorithmSemanticEffectTemplate> called,
        const std::string& roleName, std::size_t extra, AlgorithmSemanticContextEffects& resolved)
        -> std::optional<std::uint64_t> {
        if (!resolve(std::move(called), roleName, extra, resolved)) return std::nullopt;
        runtime::AlgorithmExecutionBudget budget({4096, 1000000});
        const runtime::SemanticEffectContext context{world, catalog, budget, 0, arguments.subject, arguments.roles};
        const auto lowered = runtime::LowerSemanticContextEffects(resolved, context);
        if (!lowered || lowered.commands.size() != 1 || world.Revision() != revision) return std::nullopt;
        return budget.Report().instructionsConsumed;
    };
    // The call inside `extra` wrappers of the caller's role block.
    const auto callIn = [](const AlgorithmSemanticContextEffects& resolved, std::size_t extra)
        -> const AlgorithmSemanticTemplateCall& {
        const auto* block = &resolved.block.blocks.front().blocks.front();
        for (std::size_t index = 0; index < extra; ++index) block = &block->blocks.front();
        return *block->templateCall;
    };
    AlgorithmSemanticContextEffects readerPlain, readerOne, readerTwo, binderPlain, binderRebinds,
        outerPlain, outerRebindsInner, outerRebindsOuter, outerExtra, shadowed;
    // What each call cost when it captured every visible caller context.
    const std::vector<std::pair<std::optional<std::uint64_t>, std::uint64_t>> counts{
        {measure(reader, "destination", 0, readerPlain), 14},
        {measure(reader, "destination", 1, readerOne), 16},
        {measure(reader, "destination", 2, readerTwo), 18},
        {measure(binder, "destination", 0, binderPlain), 23},
        {measure(binder, "spare", 0, binderRebinds), 22},
        {measure(outer, "destination", 0, outerPlain), 33},
        {measure(outer, "spare", 0, outerRebindsInner), 32},
        {measure(outer, "middle", 0, outerRebindsOuter), 31},
        {measure(outer, "destination", 2, outerExtra), 41},
        {measure(shadow, "destination", 0, shadowed), 22}};
    for (const auto& [count, expected] : counts)
        if (count != expected) return false;
    // Unread caller names neither enter the frame nor split the variant.
    const auto& readerCall = callIn(readerPlain, 0);
    if (readerCall.captures.size() != 1 || readerCall.legacyLocalCount != 2
        || callIn(readerOne, 1).program != readerCall.program || callIn(readerOne, 1).legacyLocalCount != 3
        || callIn(readerTwo, 2).program != readerCall.program || callIn(readerTwo, 2).legacyLocalCount != 4)
        return false;
    // A context a template binds counts once more for the calls it makes,
    // unless its caller already had that name; the variant records which.
    const auto& binderCall = callIn(binderPlain, 0);
    const auto& binderNested = *binderCall.program->body.blocks.front().templateCall;
    const auto& rebindCall = callIn(binderRebinds, 0);
    const auto& rebindNested = *rebindCall.program->body.blocks.front().templateCall;
    if (binderCall.captures.size() != 1 || binderCall.legacyLocalCount != 2
        || binderNested.captures.size() != 1 || binderNested.legacyLocalCount != 1
        || binderNested.program != readerCall.program
        || rebindCall.program == binderCall.program || rebindNested.legacyLocalCount != 0) return false;
    const auto& shadowCall = callIn(shadowed, 0);
    const auto& shadowNested = *shadowCall.program->body.blocks.front().templateCall;
    if (shadowCall.captures.size() != 1 || shadowNested.captures.size() != 1
        || shadowNested.captures.front().value <= shadowCall.captures.size()
        || shadowNested.legacyLocalCount != 0) return false;
    // Two levels down, the outermost caller's contexts still count.
    const auto& outerCall = callIn(outerExtra, 2);
    const auto& outerMiddle = *outerCall.program->body.blocks.front().templateCall;
    const auto& outerInner = *outerMiddle.program->body.blocks.front().templateCall;
    if (outerCall.legacyLocalCount != 4 || outerMiddle.legacyLocalCount != 1 || outerInner.legacyLocalCount != 1
        || outerCall.program != callIn(outerPlain, 0).program
        || callIn(outerRebindsOuter, 0).program == outerCall.program) return false;
    // Callers that keep the context it reads in different slots share one
    // program and differ only in what they capture.
    auto roleReader = std::make_shared<AlgorithmSemanticEffectTemplate>();
    roleReader->identity = "template.capture.role_reader";
    roleReader->body.scope.root = AlgorithmSemanticScopeRootKind::Current;
    roleReader->body.effects.push_back(SetComponent(profile, "owner", ScopeValue("destination")));
    AlgorithmSemanticEffectBlock siblings;
    siblings.scope.root = AlgorithmSemanticScopeRootKind::Subject;
    siblings.scope.name = "caller";
    for (std::size_t index = 0; index < 2; ++index)
    {
        auto& destination = siblings.blocks.emplace_back();
        destination.scope.root = AlgorithmSemanticScopeRootKind::Role;
        destination.scope.role = "destination";
        destination.scope.name = "destination";
        destination.blocks.push_back(TemplateCall(roleReader, {}));
    }
    AlgorithmSemanticContextEffects siblingEffects;
    AlgorithmSemanticBuildReport siblingReport;
    if (!ResolveContextSemanticEffects(siblings, subject, catalog, siblingEffects, siblingReport, cache.get()))
        return false;
    const auto& firstSibling = *siblingEffects.block.blocks[0].blocks.front().templateCall;
    const auto& secondSibling = *siblingEffects.block.blocks[1].blocks.front().templateCall;
    if (firstSibling.program != secondSibling.program || firstSibling.captures.size() != 1
        || firstSibling.captures == secondSibling.captures) return false;
    // Each way a body can name a caller context makes the call capture it.
    auto labeled = std::make_shared<AlgorithmSemanticEffectTemplate>();
    labeled->identity = "template.capture.labeled";
    labeled->parameterTypes = {MechanismValueKind::String};
    labeled->body.scope.root = AlgorithmSemanticScopeRootKind::Current;
    labeled->body.effects.push_back(SetComponent(profile, "label", Parameter(0)));
    const auto label = [&](std::string target) {
        auto effect = SetComponent(profile, "label", Constant(MechanismValue("named")));
        effect.targetContext = std::move(target);
        return effect;
    };
    AlgorithmSemanticExpression count;
    count.nodes.emplace_back().kind = AlgorithmSemanticExpressionKind::Aggregate;
    count.nodes.front().aggregate = std::make_shared<AlgorithmSemanticAggregate>();
    count.nodes.front().aggregate->scope.root = AlgorithmSemanticScopeRootKind::Named;
    count.nodes.front().aggregate->scope.contextName = "caller";
    count.nodes.front().aggregate->reducer = AlgorithmReduce::Count;
    count.root = 0;
    std::vector<std::pair<const char*, AlgorithmSemanticEffectBlock>> bodies(8);
    for (auto& body : bodies) body.second.scope.root = AlgorithmSemanticScopeRootKind::Current;
    bodies[0].first = "named_root";
    bodies[0].second.blocks.emplace_back().scope.root = AlgorithmSemanticScopeRootKind::Named;
    bodies[0].second.blocks.back().scope.contextName = "caller";
    bodies[0].second.blocks.back().effects.push_back(label({}));
    bodies[1].first = "effect_target";
    bodies[1].second.effects.push_back(label("caller"));
    bodies[2].first = "relation_source";
    bodies[2].second.effects.push_back(AddRelation(relation, "caller", {}));
    bodies[3].first = "call_target";
    bodies[3].second.blocks.push_back(TemplateCall(labeled, "caller", {Constant(MechanismValue("x"))}));
    bodies[4].first = "call_argument";
    bodies[4].second.blocks.push_back(TemplateCall(labeled, {},
        {Field("caller", AlgorithmSemanticFieldKind::Component, "label", profile)}));
    bodies[5].first = "aggregate";
    bodies[5].second.trigger = Compare(count, AlgorithmCompareOperator::Equal, Constant(MechanismValue(std::int64_t{1})));
    bodies[5].second.effects.push_back(label({}));
    bodies[6].first = "filter";
    bodies[6].second.blocks.emplace_back().scope.root = AlgorithmSemanticScopeRootKind::Current;
    bodies[6].second.blocks.back().scope.filters.push_back(
        {ScopeValue("caller"), ScopeValue(), AlgorithmCompareOperator::NotEqual, {}});
    bodies[6].second.blocks.back().effects.push_back(label({}));
    bodies[7].first = "quantified";
    bodies[7].second.trigger = Quantified(AlgorithmSemanticPredicateKind::Exists, NamedTraversal("caller", {}, relation, 1));
    bodies[7].second.effects.push_back(label({}));
    for (auto& [name, body] : bodies)
    {
        auto called = std::make_shared<AlgorithmSemanticEffectTemplate>();
        called->identity = std::string("template.capture.") + name;
        called->body = std::move(body);
        AlgorithmSemanticContextEffects resolved;
        if (!resolve(called, "destination", 0, resolved) || callIn(resolved, 0).captures.size() != 1)
        {
            std::cerr << "template capture lookup failed: " << name << "\n";
            return false;
        }
    }
    return true;
}

bool ProbeStaticTemplateCalls(
    const FrozenRuntimeCatalog& catalog,
    dillen::runtime::KernelRuntime& runtime,
    ComponentTypeId profile,
    EntityTypeId entityType,
    EntityId entity)
{
    using namespace dillen;
    auto leaf = std::make_shared<AlgorithmSemanticEffectTemplate>();
    leaf->identity = "template.static_call";
    leaf->parameterTypes = {MechanismValueKind::String, MechanismValueKind::Integer};
    leaf->body.scope.root = AlgorithmSemanticScopeRootKind::Current;
    AlgorithmSemanticEffect call;
    call.kind = AlgorithmSemanticEffectKind::CallContext;
    call.contextNamespace = "template.calls";
    call.operand = Parameter(0);
    leaf->body.effects.push_back(call);
    leaf->body.effects.push_back(SetComponent(profile, "metadata",
        Structured(AlgorithmSemanticExpressionKind::Object, {{"value", Parameter(1)}})));
    auto forwarded = std::make_shared<AlgorithmSemanticEffectTemplate>();
    forwarded->identity = "template.static_forward";
    forwarded->parameterTypes = {MechanismValueKind::Integer, MechanismValueKind::String};
    forwarded->body = TemplateCall(leaf, {}, {Parameter(1), Parameter(0)});
    auto outer = std::make_shared<AlgorithmSemanticEffectTemplate>();
    outer->identity = "template.static_outer";
    outer->parameterTypes = leaf->parameterTypes;
    outer->body = TemplateCall(forwarded, {}, {Parameter(1), Parameter(0)});
    AlgorithmSemanticEffectBlock source;
    source.scope.root = AlgorithmSemanticScopeRootKind::Subject;
    source.blocks.push_back(TemplateCall(outer, {}, {
        Constant(MechanismValue("first")), Constant(MechanismValue(std::int64_t{1}))}));
    source.blocks.push_back(TemplateCall(outer, {}, {
        Constant(MechanismValue("first")), Constant(MechanismValue(std::int64_t{2}))}));
    source.blocks.push_back(TemplateCall(outer, {}, {
        Constant(MechanismValue("second")), Constant(MechanismValue(std::int64_t{3}))}));
    AlgorithmSemanticQuerySubject subject;
    subject.referenceType = entityType.value;
    const auto cache = CreateAlgorithmSemanticResolutionCache();
    AlgorithmSemanticBuildReport report;
    AlgorithmSemanticContextTransaction transaction;
    if (!ResolveContextSemanticTransaction(Literal(true), source, subject, catalog, transaction, report, cache.get())) return false;
    const auto& calls = transaction.effects.block.blocks;
    const auto first = calls[0].templateCall->program;
    const auto second = calls[2].templateCall->program;
    if (!first || !second || first != calls[1].templateCall->program || first == second) return false;
    const auto firstLeaf = first->body.templateCall->program->body.templateCall->program;
    const auto secondLeaf = second->body.templateCall->program->body.templateCall->program;
    const auto firstId = StableContextProgramId("template.calls::first");
    const auto secondId = StableContextProgramId("template.calls::second");
    if (firstLeaf == secondLeaf || firstLeaf->body.effects.front().contextProgram != firstId
        || secondLeaf->body.effects.front().contextProgram != secondId
        || firstLeaf->body.effects.front().operand->nodes.front().kind != AlgorithmSemanticExpressionKind::Constant
        || firstLeaf->body.effects.front().operand->nodes.front().constant != MechanismValue("first")
        || firstLeaf->body.effects.back().operand->nodes.front().kind != AlgorithmSemanticExpressionKind::TemplateParameter
        || leaf->body.effects.front().operand->nodes.front().kind != AlgorithmSemanticExpressionKind::TemplateParameter) return false;
    auto directSource = source;
    directSource.blocks = {TemplateCall(leaf, {}, {
        Constant(MechanismValue("first")), Constant(MechanismValue(std::int64_t{4}))})};
    AlgorithmSemanticContextEffects direct;
    if (!ResolveContextSemanticEffects(directSource, subject, catalog, direct, report, cache.get())
        || direct.block.blocks.front().templateCall->program != firstLeaf) return false;
    auto repeated = source;
    repeated.blocks = {TemplateCall(outer, {}, {
        Constant(MechanismValue("first")), Constant(MechanismValue(std::int64_t{5}))})};
    if (!ResolveContextSemanticEffects(repeated, subject, catalog, direct, report, cache.get())
        || direct.block.blocks.front().templateCall->program != first) return false;
    auto invalid = source;
    invalid.blocks = {TemplateCall(outer, {}, {
        Constant(MechanismValue("unknown")), Constant(MechanismValue(std::int64_t{6}))})};
    if (ResolveContextSemanticEffects(invalid, subject, catalog, direct, report, cache.get())
        || std::none_of(report.issues.begin(), report.issues.end(), [](const auto& issue) {
            return issue.message.find("not in the frozen ruleset: template.calls::unknown") != std::string::npos;
        })) return false;
    invalid.blocks = {TemplateCall(outer, {}, {
        Field({}, AlgorithmSemanticFieldKind::Component, "label", profile), Constant(MechanismValue(std::int64_t{6}))})};
    if (ResolveContextSemanticEffects(invalid, subject, catalog, direct, report, cache.get())) return false;
    invalid.blocks = {TemplateCall(outer, {}, {
        Constant(MechanismValue("")), Constant(MechanismValue(std::int64_t{6}))})};
    if (ResolveContextSemanticEffects(invalid, subject, catalog, direct, report, cache.get())) return false;
    runtime::SemanticEffectArguments arguments;
    arguments.subject = runtime::SemanticScopeSubject{AlgorithmSemanticScopeSubjectKind::Entity, entityType.value, entity.value};
    const auto pendingBefore = runtime.PendingContextCalls().size();
    const auto result = runtime.ApplySemanticTransaction(transaction, arguments, 0, {4096, 1000000});
    if (!result) return false;
    const auto pending = runtime.PendingContextCalls();
    if (pending.size() != pendingBefore + 3 || pending[pendingBefore].program != firstId
        || pending[pendingBefore + 1].program != firstId || pending[pendingBefore + 2].program != secondId) return false;
    const auto metadata = catalog.ResolveComponentFieldSlot(profile, 1, "metadata");
    if (!metadata) return false;
    const auto* value = runtime.Query().Components().FindField(entity, profile, *metadata);
    return value && *value == MechanismValue(MechanismValue::Object{{"value", MechanismValue(std::int64_t{3})}});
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
    ContextProgramRegistry contextPrograms;
    for (const std::string name : {"first", "second"})
    {
        ContextProgramDefinition target;
        target.canonicalName = "template.calls::" + name;
        target.id = StableContextProgramId(target.canonicalName);
        target.subject.referenceType = nodeType.value;
        target.precondition = Literal(true);
        target.entries.emplace_back();
        target.entries.front().effects.scope.root = AlgorithmSemanticScopeRootKind::Subject;
        if (contextPrograms.Register(std::move(target)) != ContextProgramRegisterResult::Added) return 27;
    }
    contextPrograms.Freeze();
    ruleset.requiredContextNamespaces.push_back("template.calls");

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
            compileReport,
            nullptr,
            &contextPrograms))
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
    if (!ProbeTemplateCaptures(catalog, world, profileType, nodeType, linkType, alphaEntity, deltaEntity))
    {
        std::cerr << "EffectTemplate capture probe failed\n";
        return 28;
    }
    if (!ProbeTemplates(catalog, world, kernelRuntime, *invocationLayout,
            profileType, nodeType, alphaEntity, deltaEntity))
    {
        std::cerr << "Shared EffectTemplate probe failed\n";
        return 26;
    }
    if (!ProbeStaticTemplateCalls(catalog, kernelRuntime, profileType, nodeType, alphaEntity))
    {
        std::cerr << "Static EffectTemplate identity specialization probe failed\n";
        return 27;
    }
    std::cout << "Semantic Scope/Trigger/Effect probe: passed\n";
    return 0;
}
