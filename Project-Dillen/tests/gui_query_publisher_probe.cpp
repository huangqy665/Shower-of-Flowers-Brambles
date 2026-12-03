#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "algorithm_execution_budget.hpp"
#include "component_schema.hpp"
#include "entity_definition_registry.hpp"
#include "gui_query_publisher.hpp"
#include "gui_command_router.hpp"
#include "gui_session_operations.hpp"
#include "gui_text_publisher.hpp"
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
#include "runtime_persistence.hpp"
#include "source_lock.hpp"
#include "static_definition_registry.hpp"
#include "world_transaction.hpp"

namespace {

using namespace dillen;
using namespace dillen::kernel;
namespace gui = presentation::gui;
using Asset = presentation_contract::PresentationAsset;
using Subjects = std::map<std::string, runtime::QuerySubject>;
using Status = runtime::QueryEvaluationStatus;

int failures = 0;

void Check(bool condition, const std::string& message)
{
    if (!condition)
    {
        std::cerr << "gui query publisher: " << message << '\n';
        ++failures;
    }
}

void Require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
}

source::SourceSpan Span(std::uint32_t line)
{
    return {{7101, line * 10u, line, 1}, {7101, line * 10u + 8, line, 9}};
}

bool SameSpan(const source::SourceSpan& left, const source::SourceSpan& right)
{
    return left.begin.source == right.begin.source && left.end.source == right.end.source
        && left.begin.offset == right.begin.offset && left.end.offset == right.end.offset
        && left.begin.line == right.begin.line && left.end.line == right.end.line
        && left.begin.column == right.begin.column && left.end.column == right.end.column;
}

MechanismFieldSchema Field(const std::string& name, MechanismValueKind kind)
{
    MechanismFieldSchema field;
    field.name = name;
    field.kind = kind;
    return field;
}

struct Fixture
{
    EntityTypeId nodeType = StableEntityTypeId("dillen.test.gui_query.node");
    ComponentTypeId profileType = StableComponentTypeId("dillen.test.gui_query.profile");
    RelationTypeId linkType = StableRelationTypeId("dillen.test.gui_query.link");
    std::array<EntityId, 4> nodes;
    FrozenRuntimeCatalog catalog;
    world::AuthoritativeWorld world;
    std::unique_ptr<runtime::KernelRuntime> runtime;
    AlgorithmExecutionPolicy policy;

    Fixture()
    {
        ComponentSchema profile;
        profile.type = profileType;
        profile.canonicalName = "dillen.test.gui_query.profile";
        profile.version = 1;
        profile.fields = {Field("rank", MechanismValueKind::Integer), Field("label", MechanismValueKind::String),
            Field("ready", MechanismValueKind::Boolean), Field("score", MechanismValueKind::Decimal),
            Field("details", MechanismValueKind::Object), Field("optional", MechanismValueKind::Integer)};
        ComponentSchemaRegistry components;
        Require(components.Register(std::move(profile)) == ComponentSchemaRegisterResult::Added, "component fixture refused");
        components.Freeze();

        EntityDefinitionRegistry entities;
        std::array<EntityDefinitionId, 4> definitions;
        const std::array<std::string, 4> names = {"alpha", "beta", "gamma", "delta"};
        const std::array<std::int64_t, 4> ranks = {1, 2, 2, 4};
        for (std::size_t index = 0; index < names.size(); ++index)
        {
            EntityDefinition entity;
            entity.type = nodeType;
            entity.canonicalName = "dillen.test.gui_query." + names[index];
            entity.id = StableEntityDefinitionId(nodeType, entity.canonicalName);
            entity.source.sourceName = "gui_query_publisher_probe";
            entity.components.push_back({profileType, 1, {
                {"rank", MechanismValue(ranks[index])}, {"label", MechanismValue("same label")},
                {"ready", MechanismValue(true)}, {"score", MechanismValue(2.5)},
                {"details", MechanismValue(MechanismValue::Object{
                    {"name", MechanismValue(names[index])}, {"rank", MechanismValue(ranks[index])},
                    {"ready", MechanismValue(true)}, {"score", MechanismValue(2.5)}})}
            }});
            definitions[index] = entity.id;
            nodes[index] = StableEntityId(entity.id);
            Require(entities.Declare(entity, components) == EntityDefinitionDeclareResult::Added, "entity fixture refused");
        }
        entities.Freeze();

        RelationSchema link;
        link.type = linkType;
        link.canonicalName = "dillen.test.gui_query.link";
        link.version = 1;
        link.sourceType = link.targetType = nodeType;
        RelationSchemaRegistry relationSchemas;
        Require(relationSchemas.Register(std::move(link)) == RelationSchemaRegisterResult::Added, "relation schema refused");
        relationSchemas.Freeze();
        RelationDefinitionRegistry relations;
        std::vector<RelationDefinitionId> relationIds;
        for (const auto& endpoints : {std::make_pair(0, 1), std::make_pair(0, 2), std::make_pair(1, 3), std::make_pair(2, 3)})
        {
            RelationDefinition relation;
            relation.type = linkType;
            relation.schemaVersion = 1;
            relation.canonicalName = "dillen.test.gui_query.edge_" + std::to_string(relationIds.size());
            relation.id = StableRelationDefinitionId(linkType, relation.canonicalName);
            relation.source = definitions[endpoints.first];
            relation.target = definitions[endpoints.second];
            relation.origin.sourceName = "gui_query_publisher_probe";
            relationIds.push_back(relation.id);
            Require(relations.Declare(relation, relationSchemas, entities) == RelationDefinitionDeclareResult::Added,
                "relation fixture refused");
        }
        relations.Freeze();

        MechanismSchemaRegistry mechanisms;
        mechanisms.Freeze();
        AlgorithmRegistry algorithms;
        algorithms.Freeze();
        MechanismDefinitionRegistry mechanismDefinitions;
        mechanismDefinitions.Freeze();
        MechanismSpawnDefinitionRegistry spawns;
        spawns.Freeze();
        StaticDefinitionSchemaRegistry staticSchemas;
        staticSchemas.Freeze();
        StaticDefinitionRegistry staticDefinitions;
        StaticDefinitionFreezeReport staticReport;
        Require(staticDefinitions.Freeze(staticReport), "static fixture freeze refused");
        RuntimeCapabilityContractRegistry capabilities;
        capabilities.Freeze();
        RulesetDefinition ruleset;
        ruleset.canonicalName = "dillen.test.gui_query.ruleset";
        ruleset.id = StableRulesetId(ruleset.canonicalName);
        ruleset.version = 1;
        ruleset.requiredComponents = {{profileType, 1}};
        ruleset.requiredRelations = {{linkType, 1}};
        ruleset.requiredEntityDefinitions.assign(definitions.begin(), definitions.end());
        ruleset.requiredRelationDefinitions = relationIds;
        ContextProgramDefinition command;
        command.canonicalName = "tools::set_rank";
        command.id = StableContextProgramId(command.canonicalName);
        command.subject.referenceType = nodeType.value;
        auto amount = Field("amount", MechanismValueKind::Integer);
        amount.required = true;
        amount.minimumNumber = 0;
        amount.maximumNumber = 100;
        command.subject.inputs.push_back(amount);
        command.precondition.kind = AlgorithmSemanticPredicateKind::Literal;
        command.precondition.literal = true;
        command.entries.emplace_back();
        command.entries.front().effects.scope.root = AlgorithmSemanticScopeRootKind::Subject;
        AlgorithmSemanticEffect write;
        write.kind = AlgorithmSemanticEffectKind::SetComponentField;
        write.component = profileType;
        write.fieldName = "rank";
        write.operand.emplace();
        write.operand->root = 0;
        write.operand->nodes.emplace_back();
        write.operand->nodes.front().kind = AlgorithmSemanticExpressionKind::InputParameter;
        write.operand->nodes.front().fieldName = "amount";
        command.entries.front().effects.effects.push_back(write);
        ContextProgramRegistry programs;
        Require(programs.Register(command) == ContextProgramRegisterResult::Added, "input command refused");
        programs.Freeze();
        ruleset.requiredContextPrograms = {command.id};
        PackageManifestRegistry manifests;
        manifests.Freeze();
        PackageLock packageLock;
        PackageLockReport packageReport;
        Require(PackageLockBuilder{}.Resolve(manifests, ruleset, packageLock, packageReport), "package lock refused");
        SourceLock sourceLock;
        std::string message;
        Require(SourceLockBuilder{}.Build({}, sourceLock, message), "source lock refused: " + message);
        RuntimeCompileReport report;
        const bool compiled = RuntimeCompiler{}.Compile(ruleset, packageLock, sourceLock, mechanisms, components,
            relationSchemas, staticSchemas, algorithms, mechanismDefinitions, entities, relations, staticDefinitions,
            spawns, capabilities, catalog, report, nullptr, &programs);
        Require(compiled, "fixture compile refused: " + (report.issues.empty() ? std::string{} : report.issues.front().message));
        world::InitialWorldBuildReport initial;
        Require(world::InitialWorldBuilder{}.Build(catalog, world, initial), "initial world fixture refused");
        runtime = std::make_unique<runtime::KernelRuntime>(world, catalog);
        policy.instructionBudget = 10000;
    }

    runtime::QuerySubject Subject(std::size_t index) const
    {
        return {QuerySubjectKind::Entity, nodes[index].value};
    }

    QueryBindingDefinition Read(std::string field = "rank", std::uint32_t line = 10) const
    {
        QueryBindingDefinition query;
        query.subject = QuerySubjectKind::Entity;
        query.cardinality = QueryCardinality::ExactlyOne;
        query.componentVersion = 1;
        query.entityPath.root = AlgorithmReadRoot::SubjectEntity;
        query.entityPath.terminal = AlgorithmReadTerminal::ComponentField;
        query.entityPath.component = profileType;
        query.entityPath.componentField = std::move(field);
        query.declaration = Span(line);
        return query;
    }

    QueryBindingDefinition Neighbours(std::string field = "rank") const
    {
        auto query = Read(std::move(field), 20);
        query.cardinality = QueryCardinality::Many;
        AlgorithmSemanticScope scope;
        scope.root = AlgorithmSemanticScopeRootKind::Subject;
        scope.name = "neighbour";
        AlgorithmSemanticScopeStep step;
        step.kind = AlgorithmSemanticScopeStepKind::Relation;
        step.relationType = linkType;
        step.direction = AlgorithmRelationDirection::Outgoing;
        scope.steps.push_back(step);
        query.scopes.push_back(std::move(scope));
        return query;
    }

    runtime::QueryEvaluationResult Evaluate(const QueryBindingDefinition& definition, runtime::QuerySubject subject) const
    {
        CompiledQueryBinding compiled;
        std::string message;
        Require(CompileQueryBinding(definition, catalog, compiled, message), "reference Query compile refused: " + message);
        runtime::AlgorithmExecutionBudget budget(policy);
        return runtime::EvaluateQueryBinding(compiled, runtime->Query(), catalog, subject, budget);
    }
};

Asset Binding(std::string name, std::string role, QueryBindingDefinition query)
{
    Asset asset;
    asset.canonicalName = "dillen.test.gui_query.asset." + name;
    asset.kind = "gui_query_binding";
    asset.properties["subject_role"] = std::move(role);
    asset.queries.push_back({std::move(name), {}, std::move(query)});
    return asset;
}

void Bind(adapter::GuiQueryPublisher& publisher, const Fixture& fixture, const std::vector<Asset>& assets)
{
    std::string message;
    Require(publisher.Bind(assets, fixture.catalog, message), "publisher Bind refused: " + message);
    Check(message.empty(), "successful Bind retained an old diagnostic");
}

void Publish(adapter::GuiQueryPublisher& publisher, const Fixture& fixture, const Subjects& subjects, gui::GuiDataRegistry& data)
{
    const auto revision = fixture.world.Revision();
    publisher.Publish(fixture.runtime->Query(), fixture.catalog, subjects, data, fixture.policy);
    Check(fixture.world.Revision() == revision, "publishing GUI queries modified the authoritative world");
}

void SameResult(const runtime::QueryEvaluationResult& actual, const runtime::QueryEvaluationResult& expected,
    const std::string& name)
{
    Check(actual.status == expected.status && actual.message == expected.message && SameSpan(actual.span, expected.span)
        && actual.valueKind == expected.valueKind && actual.scaled == expected.scaled && actual.visited == expected.visited,
        name + " disagrees with the shared Query evaluator");
    Check(actual.items.size() == expected.items.size(), name + " changed Query result cardinality");
    for (std::size_t index = 0; index < std::min(actual.items.size(), expected.items.size()); ++index)
    {
        const auto& actualItem = actual.items[index];
        const auto& expectedItem = expected.items[index];
        Check(actualItem.value == expectedItem.value && actualItem.subject.kind == expectedItem.subject.kind
            && actualItem.subject.type == expectedItem.subject.type && actualItem.subject.id == expectedItem.subject.id,
            name + " changed Query ordering, identity or typed value");
    }
}

void CheckStatus(const adapter::GuiQueryPublisher& publisher, const gui::GuiDataRegistry& data,
    const std::string& name, Status expected, const std::string& status, const source::SourceSpan& span)
{
    const auto found = publisher.Results().find(name);
    Check(found != publisher.Results().end(), name + " has no retained diagnostic result");
    if (found == publisher.Results().end()) return;
    Check(found->second.status == expected, name + " has incorrect result status");
    Check(data.ResolveText(name + ".status") == status, name + " has incorrect published status");
    const auto* available = data.Find(name + ".available");
    Check(available && std::holds_alternative<bool>(*available)
        && std::get<bool>(*available) == (expected == Status::Ok), name + " has incorrect typed availability");
    Check(data.ResolveText(name + ".message") == found->second.message, name + " lost its Query diagnostic");
    if (expected != Status::Ok)
        Check(SameSpan(found->second.span, span), name + " lost its declaration Source Map");
}

void CheckReuseAndRoles(Fixture& fixture)
{
    adapter::GuiQueryPublisher publisher;
    gui::GuiDataRegistry data;
    auto assets = std::vector<Asset>{Binding("player.rank", "player", fixture.Read()),
        Binding("selection.rank", "selection", fixture.Read()),
        Binding("player.neighbours", "player", fixture.Neighbours()),
        Binding("selection.neighbours", "selection", fixture.Neighbours())};
    Bind(publisher, fixture, assets);
    assets.front().queries.front().binding.entityPath.componentField = "not_a_field";
    Subjects subjects{{"player", fixture.Subject(0)}, {"selection", fixture.Subject(1)}};
    Publish(publisher, fixture, subjects, data);
    SameResult(publisher.Results().at("player.rank"), fixture.Evaluate(fixture.Read(), fixture.Subject(0)), "player.rank");
    SameResult(publisher.Results().at("selection.neighbours"), fixture.Evaluate(fixture.Neighbours(), fixture.Subject(1)),
        "selection.neighbours");
    Check(data.ResolveNumber("player.rank") == 1 && data.ResolveNumber("selection.rank") == 2,
        "two explicit subject roles were conflated");
    subjects["player"] = fixture.Subject(1);
    subjects["selection"] = fixture.Subject(0);
    Publish(publisher, fixture, subjects, data);
    Check(data.ResolveNumber("player.rank") == 2 && data.ResolveNumber("selection.rank") == 1,
        "compiled binding cached the initial role subject");
    SameResult(publisher.Results().at("player.neighbours"), fixture.Evaluate(fixture.Neighbours(), fixture.Subject(1)),
        "role-swapped neighbours");
    const auto slot = fixture.catalog.ResolveComponentFieldSlot(fixture.profileType, 1, "rank");
    Require(slot.has_value(), "rank field slot is absent");
    WorldTransaction transaction;
    transaction.commands.push_back(WorldCommand::SetComponentField(fixture.nodes[1], fixture.profileType, *slot,
        MechanismValue(std::int64_t{17})));
    Require(static_cast<bool>(fixture.runtime->ApplyImmediate(transaction, 0)), "fixture mutation refused");
    Publish(publisher, fixture, subjects, data);
    Check(data.ResolveNumber("player.rank") == 17, "publisher reused a stale world value instead of the compiled Query");
    transaction.commands = {WorldCommand::SetComponentField(fixture.nodes[1], fixture.profileType, *slot,
        MechanismValue(std::int64_t{2}))};
    Require(static_cast<bool>(fixture.runtime->ApplyImmediate(transaction, 0)), "fixture restore refused");
}

void CheckTypedCollections(const Fixture& fixture)
{
    adapter::GuiQueryPublisher publisher;
    gui::GuiDataRegistry data;
    auto references = fixture.Neighbours();
    references.terminal = QueryTerminalKind::ScopeValue;
    auto nested = fixture.Neighbours();
    auto secondHop = nested.scopes.front();
    secondHop.root = AlgorithmSemanticScopeRootKind::Current;
    secondHop.name = "second_hop";
    nested.scopes.push_back(secondHop);
    Bind(publisher, fixture, {Binding("ranks", "player", fixture.Neighbours()),
        Binding("labels", "player", fixture.Neighbours("label")), Binding("details", "player", fixture.Neighbours("details")),
        Binding("references", "player", references), Binding("nested", "player", nested),
        Binding("ready", "player", fixture.Read("ready")), Binding("score", "player", fixture.Read("score"))});
    Publish(publisher, fixture, {{"player", fixture.Subject(0)}}, data);
    std::vector<std::uint64_t> expected{fixture.nodes[1].value, fixture.nodes[2].value};
    std::sort(expected.begin(), expected.end());
    for (const std::string name : {"ranks", "labels", "details", "references"})
    {
        const auto* rows = data.FindList(name);
        Check(rows && rows->items.size() == 2, name + " merged equal display values or dropped a subject");
        if (!rows || rows->items.size() != 2) continue;
        Check(rows->items[0].id == expected[0] && rows->items[1].id == expected[1],
            name + " invented row indices instead of stable Query subject IDs");
        if (name == "ranks")
            Check(rows->items[0].text == "2" && rows->items[1].text == "2", "equal rank labels were altered");
        if (name == "details")
            for (const auto& row : rows->items)
                Check(row.Find("name") && row.Find("rank") && row.Find("ready") && row.Find("score")
                    && std::holds_alternative<std::string>(*row.Find("name"))
                    && std::holds_alternative<std::int64_t>(*row.Find("rank"))
                    && std::holds_alternative<bool>(*row.Find("ready"))
                    && std::holds_alternative<double>(*row.Find("score")), "Object row fields lost scalar types");
        if (name == "references")
            for (const auto& row : rows->items)
                Check(row.Find("value") && std::holds_alternative<std::string>(*row.Find("value"))
                    && std::get<std::string>(*row.Find("value")) == std::to_string(row.id),
                    "Reference identity lost precision during GUI conversion");
    }
    Check(data.Find("ready") && std::holds_alternative<bool>(*data.Find("ready"))
        && data.Find("score") && std::holds_alternative<double>(*data.Find("score")), "scalar GUI values were stringified");
    const auto* rows = data.FindList("nested");
    Check(rows && rows->size() == 1 && rows->items.front().id == fixture.nodes[3].value,
        "diamond traversal did not reuse Query's identity deduplication");
    SameResult(publisher.Results().at("nested"), fixture.Evaluate(nested, fixture.Subject(0)), "nested collection");
    if (const auto* initialRows = data.FindList("ranks"))
    {
        const auto saved = *initialRows;
        Publish(publisher, fixture, {{"player", fixture.Subject(0)}}, data);
        Check(data.FindList("ranks") && *data.FindList("ranks") == saved, "unchanged publication changed row identities/order");
    }
}

void CheckFailures(const Fixture& fixture)
{
    adapter::GuiQueryPublisher publisher;
    gui::GuiDataRegistry data;
    const auto missing = fixture.Read("optional", 31);
    auto fault = missing;
    fault.missing = QueryMissingPolicy::Fault;
    auto empty = missing;
    empty.missing = QueryMissingPolicy::Empty;
    auto wrongCardinality = fixture.Neighbours();
    wrongCardinality.cardinality = QueryCardinality::ExactlyOne;
    const auto read = fixture.Read();
    Bind(publisher, fixture, {Binding("missing", "player", missing), Binding("fault", "player", fault),
        Binding("empty", "player", empty), Binding("role", "absent", read),
        Binding("wrong_kind", "wrong", read), Binding("cardinality", "player", wrongCardinality)});
    Publish(publisher, fixture, {{"player", fixture.Subject(0)},
        {"wrong", {QuerySubjectKind::MechanismInstance, fixture.nodes[0].value}}}, data);
    CheckStatus(publisher, data, "missing", Status::Missing, "missing", missing.declaration);
    CheckStatus(publisher, data, "fault", Status::Fault, "fault", fault.declaration);
    CheckStatus(publisher, data, "empty", Status::Empty, "empty", empty.declaration);
    CheckStatus(publisher, data, "role", Status::Missing, "missing", read.declaration);
    CheckStatus(publisher, data, "wrong_kind", Status::Fault, "fault", read.declaration);
    CheckStatus(publisher, data, "cardinality", Status::Fault, "fault", wrongCardinality.declaration);
    SameResult(publisher.Results().at("fault"), fixture.Evaluate(fault, fixture.Subject(0)), "missing-policy fault");
    Check(data.ResolveText("missing") == "[missing]" && data.ResolveText("fault") == "[fault]"
        && data.ResolveText("empty") == "[empty]", "unavailable values were fabricated as zero/true");
    Check(!data.FindList("cardinality"), "a failed Query leaked a partial collection");
    Publish(publisher, fixture, {{"player", fixture.Subject(0)}, {"absent", {QuerySubjectKind::Entity, 0}}}, data);
    CheckStatus(publisher, data, "role", Status::Missing, "missing", read.declaration);
}

void CheckCleanup(const Fixture& fixture)
{
    adapter::GuiQueryPublisher publisher;
    gui::GuiDataRegistry data;
    data.Set("host.owned", "preserve");
    gui::GuiListModel external;
    gui::GuiListItem row;
    row.id = 99;
    external.items.push_back(row);
    data.SetList("host.rows", external);
    Bind(publisher, fixture, {Binding("value", "player", fixture.Read())});
    Publish(publisher, fixture, {{"player", fixture.Subject(0)}}, data);
    Check(data.Find("value") && !data.FindList("value"), "scalar publication has an unexpected list");
    Bind(publisher, fixture, {Binding("value", "player", fixture.Neighbours())});
    Publish(publisher, fixture, {{"player", fixture.Subject(0)}}, data);
    Check(!data.Find("value") && data.FindList("value"), "scalar-to-list rebind kept the old scalar");
    Publish(publisher, fixture, {{"player", fixture.Subject(3)}}, data);
    Check(!data.FindList("value") && data.ResolveText("value") == "[empty]", "empty collection retained old rows");
    Publish(publisher, fixture, {}, data);
    Check(!data.FindList("value") && data.ResolveText("value") == "[missing]", "missing role retained old rows/value");
    Publish(publisher, fixture, {{"player", fixture.Subject(0)}}, data);
    Check(!data.Find("value") && data.FindList("value"), "recovered collection retained its old error placeholder");
    Bind(publisher, fixture, {Binding("value", "player", fixture.Read())});
    Publish(publisher, fixture, {{"player", fixture.Subject(1)}}, data);
    Check(data.ResolveNumber("value") == 2 && !data.FindList("value"), "list-to-scalar rebind retained old rows");
    Bind(publisher, fixture, {Binding("fresh", "player", fixture.Read())});
    Publish(publisher, fixture, {{"player", fixture.Subject(0)}}, data);
    for (const std::string suffix : {"", ".status", ".message", ".available"})
        Check(!data.Find("value" + suffix) && !data.FindList("value" + suffix), "removed binding left an old GUI key");
    Check(publisher.Results().size() == 1 && publisher.Results().count("fresh") == 1, "removed binding left an old result");
    Bind(publisher, fixture, {});
    Publish(publisher, fixture, {}, data);
    for (const std::string suffix : {"", ".status", ".message", ".available"})
        Check(!data.Find("fresh" + suffix), "empty rebind did not remove previously published keys");
    Check(publisher.Results().empty() && data.ResolveText("host.owned") == "preserve"
        && data.FindList("host.rows") && *data.FindList("host.rows") == external, "cleanup removed host-owned data");
}

void CheckBindingRejection(const Fixture& fixture)
{
    const auto original = Binding("original", "player", fixture.Read());
    const auto first = Binding("duplicate", "player", fixture.Read());
    auto within = first;
    within.queries.push_back(within.queries.front());
    auto missingRole = first;
    missingRole.properties.clear();
    auto invalid = Binding("invalid", "player", fixture.Read("unknown_field"));
    std::vector<std::vector<Asset>> rejectedSets{{within}, {first, Binding("duplicate", "selection", fixture.Read())},
        {first, missingRole}, {first, invalid}, {first, Binding("DUPLICATE", "selection", fixture.Read())},
        {first, Binding(" duplicate ", "selection", fixture.Read())}};
    for (const std::string suffix : {".status", ".message", ".available"})
    {
        const auto metadata = Binding("duplicate" + suffix, "selection", fixture.Read());
        rejectedSets.push_back({first, metadata});
        rejectedSets.push_back({metadata, first});
    }
    for (const auto& assets : rejectedSets)
    {
        adapter::GuiQueryPublisher publisher;
        gui::GuiDataRegistry data;
        Bind(publisher, fixture, {original});
        Publish(publisher, fixture, {{"player", fixture.Subject(0)}}, data);
        std::string message;
        const bool accepted = publisher.Bind(assets, fixture.catalog, message);
        Check(!accepted && !message.empty(), "invalid/colliding GUI binding names were accepted: " + assets.back().canonicalName);
        if (accepted) continue;
        Check(publisher.Results().count("original") == 1, "failed Bind erased previously usable query results");
        Publish(publisher, fixture, {{"player", fixture.Subject(1)}}, data);
        Check(data.ResolveNumber("original") == 2 && publisher.Results().size() == 1,
            "failed Bind partially replaced the previous compiled bindings");
    }
    adapter::GuiQueryPublisher publisher;
    gui::GuiDataRegistry data;
    invalid.kind = "unrelated_asset_kind";
    invalid.properties.clear();
    Bind(publisher, fixture, {original, invalid});
    Publish(publisher, fixture, {{"player", fixture.Subject(0)}}, data);
    Check(publisher.Results().size() == 1 && data.ResolveNumber("original") == 1, "publisher compiled an unrelated asset kind");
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

void CheckCollectionIdentityRejection(const Fixture& fixture)
{
    auto query = fixture.Read();
    query.terminal = QueryTerminalKind::ScopeValue;
    query.cardinality = QueryCardinality::Many;
    AlgorithmSemanticScope scope;
    scope.root = AlgorithmSemanticScopeRootKind::Collection;
    scope.name = "entry";
    scope.collection = Constant(MechanismValue(MechanismValue::List{
        MechanismValue(std::int64_t{11}), MechanismValue(std::int64_t{22})}));
    query.scopes = {scope};
    for (const bool filterZero : {false, true})
    {
        if (filterZero)
        {
            AlgorithmSemanticExpression member;
            AlgorithmSemanticExpressionNode current;
            current.kind = AlgorithmSemanticExpressionKind::ScopeValue;
            member.nodes = {current, Constant(MechanismValue("key")).nodes.front()};
            AlgorithmSemanticExpressionNode read;
            read.kind = AlgorithmSemanticExpressionKind::ObjectGet;
            read.target = 0;
            read.left = 1;
            read.memberKind = MechanismValueKind::Integer;
            member.nodes.push_back(read);
            member.root = 2;
            query.scopes.front().filters.push_back({member, Constant(MechanismValue(std::int64_t{0})),
                AlgorithmCompareOperator::Greater, {}});
        }
        const auto reference = fixture.Evaluate(query, fixture.Subject(0));
        Require(reference.status == Status::Ok && !reference.items.empty(), "value-collection fixture must evaluate successfully");
        Check(reference.items.front().subject.kind == AlgorithmSemanticScopeSubjectKind::Value
            && reference.items.front().subject.id == (filterZero ? 1u : 0u), "collection fixture did not expose positional identity");
        adapter::GuiQueryPublisher publisher;
        gui::GuiDataRegistry data;
        Bind(publisher, fixture, {Binding("rows", "player", query)});
        Publish(publisher, fixture, {{"player", fixture.Subject(0)}}, data);
        CheckStatus(publisher, data, "rows", Status::Fault, "fault", query.declaration);
        Check(!data.FindList("rows"), "positional collection values became stable GUI rows");
    }
}

void CheckWorldSubjectAndBudget(const Fixture& fixture)
{
    auto worldQuery = fixture.Read();
    worldQuery.subject = QuerySubjectKind::World;
    worldQuery.terminal = QueryTerminalKind::EntityField;
    worldQuery.cardinality = QueryCardinality::Many;
    AlgorithmSemanticScope all;
    all.root = AlgorithmSemanticScopeRootKind::EntityType;
    all.queryKind = AlgorithmQueryKind::EntityType;
    all.queryType = fixture.nodeType.value;
    worldQuery.scopes = {all};
    const runtime::QuerySubject worldSubject{QuerySubjectKind::World, 0};
    const auto reference = fixture.Evaluate(worldQuery, worldSubject);
    Require(reference.status == Status::Ok && reference.items.size() == 4, "world Query fixture was not accepted by the shared evaluator");
    adapter::GuiQueryPublisher publisher;
    gui::GuiDataRegistry data;
    Bind(publisher, fixture, {Binding("world.rows", "world", worldQuery)});
    Publish(publisher, fixture, {{"world", worldSubject}}, data);
    SameResult(publisher.Results().at("world.rows"), reference, "world role with canonical zero identity");
    Check(data.FindList("world.rows") && data.FindList("world.rows")->size() == 4,
        "publisher demanded a fabricated nonzero world identity");

    const auto neighbours = fixture.Neighbours();
    CompiledQueryBinding compiled;
    std::string message;
    Require(CompileQueryBinding(neighbours, fixture.catalog, compiled, message), "budget fixture failed to compile");
    runtime::AlgorithmExecutionBudget measured(fixture.policy);
    Require(static_cast<bool>(runtime::EvaluateQueryBinding(compiled, fixture.runtime->Query(), fixture.catalog,
        fixture.Subject(0), measured)), "budget measurement query failed");
    const auto cost = measured.Report().instructionsConsumed;
    Require(cost > 0 && cost < fixture.policy.instructionBudget, "scope fixture did not consume a usable budget");
    Bind(publisher, fixture, {Binding("first", "player", neighbours), Binding("second", "player", neighbours)});
    Publish(publisher, fixture, {{"player", fixture.Subject(0)}}, data);
    auto limited = fixture.policy;
    limited.instructionBudget = static_cast<std::uint32_t>(cost + 2);
    publisher.Publish(fixture.runtime->Query(), fixture.catalog, {{"player", fixture.Subject(0)}}, data, limited);
    CheckStatus(publisher, data, "first", Status::Ok, "ok", neighbours.declaration);
    CheckStatus(publisher, data, "second", Status::BudgetExceeded, "budget_exceeded", neighbours.declaration);
    Check(data.FindList("first") && !data.FindList("second") && data.ResolveText("second") == "[budget_exceeded]",
        "shared-budget failure kept stale rows or reset the budget per binding");
    limited.instructionBudget = 0;
    publisher.Publish(fixture.runtime->Query(), fixture.catalog, {{"player", fixture.Subject(0)}}, data, limited);
    CheckStatus(publisher, data, "first", Status::BudgetExceeded, "budget_exceeded", neighbours.declaration);
    Check(!data.FindList("first"), "zero-budget publication retained an old success collection");
}

using Node = presentation_contract::PresentationAssetNode;

Node Property(std::string key, std::string value)
{
    Node result;
    result.key = std::move(key);
    result.value = std::move(value);
    return result;
}

Node Block(std::string key, std::vector<Node> children)
{
    Node result;
    result.key = std::move(key);
    result.block = true;
    result.children = std::move(children);
    return result;
}

void CheckTextPublication()
{
    Asset asset;
    asset.kind = "gui_text_binding";
    asset.content = {
        Block("format", {Property("name", "display.amount"), Property("source", "amount"), Property("precision", "2")}),
        Block("format", {Property("name", "display.identity"), Property("source", "identity")}),
        Block("text", {Property("name", "display.tooltip"), Property("key", "EXISTING_DETAILS"),
            Block("token", {Property("name", "NUM"), Property("source", "display.amount")})})};
    adapter::GuiTextPublisher publisher;
    std::string message;
    Require(publisher.Bind({asset}, message), "text bindings refused: " + message);
    gui::GuiDataRegistry data;
    data.Set("amount", 12.345);
    data.Set("amount.available", true);
    data.Set("identity", std::int64_t{9223372036854775807LL});
    const adapter::GuiTextPublisher::Localizer localize = [](std::string_view key) -> std::optional<std::string> {
        return key == "EXISTING_DETAILS" ? std::optional<std::string>("$NUM$ / $UNBOUND$") : std::nullopt;
    };
    publisher.Publish(data, localize);
    Check(data.ResolveText("display.amount") == "12.35" && data.ResolveText("display.identity") == "9223372036854775807",
        "numeric formatting lost precision or integer identity");
    Check(data.ResolveText("display.tooltip") == "12.35 / $UNBOUND$" && !data.ResolveBool("display.tooltip.available"),
        "localisation fabricated an unresolved token");
    data.Set("amount.available", false);
    publisher.Publish(data, localize);
    Check(data.ResolveText("display.amount").empty() && data.ResolveText("display.tooltip") == "$NUM$ / $UNBOUND$",
        "missing authoritative value became zero or retained the previous display");
    publisher.Publish(data, {});
    Check(data.ResolveText("display.tooltip").empty() && data.ResolveText("display.tooltip.status") == "missing",
        "missing localisation key was treated as translated text");
    asset.content.front().children.push_back(Property("scale", "0.5"));
    Check(!publisher.Bind({asset}, message), "text formatter accepted a business conversion instead of an upstream Query");
}

void CheckStructuredProjectionAndActions(Fixture& fixture)
{
    QueryBindingDefinition query;
    query.subject = QuerySubjectKind::Entity;
    query.terminal = QueryTerminalKind::Expression;
    query.cardinality = QueryCardinality::ExactlyOne;
    auto parameter = Field("draft", MechanismValueKind::List);
    parameter.required = true;
    query.inputs.push_back(parameter);
    query.expression.emplace();
    query.expression->root = 0;
    query.expression->nodes.emplace_back();
    query.expression->nodes.front().kind = AlgorithmSemanticExpressionKind::InputParameter;
    query.expression->nodes.front().fieldName = "draft";
    Asset asset = Binding("draft.rows", "player", query);
    asset.content.push_back(Block("projection", {Property("query", "draft.rows"), Property("rows", "list"), Property("row_key", "id"),
        Block("field", {Property("name", "amount"), Property("path", "details/amount")})}));
    QueryBindingDefinition selection;
    selection.subject = QuerySubjectKind::World;
    selection.terminal = QueryTerminalKind::Expression;
    selection.cardinality = QueryCardinality::ExactlyOne;
    selection.expression.emplace();
    selection.expression->root = 0;
    selection.expression->nodes.emplace_back();
    selection.expression->nodes.front().kind = AlgorithmSemanticExpressionKind::Constant;
    selection.expression->nodes.front().constant = MechanismValue(MechanismReference{
        MechanismReferenceKind::Entity, fixture.nodeType.value, fixture.nodes[1].value});
    auto selectionAsset = Binding("selection.target", "", selection);
    adapter::GuiQueryPublisher publisher;
    Bind(publisher, fixture, {asset, selectionAsset});
    gui::GuiDeclarativeDataStore local;
    auto& data = *local.Registry();
    const auto row = [](std::int64_t identity, std::int64_t number) {
        return MechanismValue(MechanismValue::Object{{"id", MechanismValue(identity)},
            {"details", MechanismValue(MechanismValue::Object{{"amount", MechanismValue(number)}})}});
    };
    MechanismValue::Object inputs{{"draft", MechanismValue(MechanismValue::List{row(41, 12), row(83, 24)})}};
    const auto publish = [&] { publisher.Publish(fixture.runtime->Query(), fixture.catalog,
        {{"player", fixture.Subject(0)}}, data, fixture.policy, inputs); };
    publish();
    Require(data.FindList("draft.rows") && data.FindList("draft.rows")->items.size() == 2, "typed list not published");
    Check(data.FindList("draft.rows")->items.front().id == 41
        && publisher.FindValue("draft.rows", 83, "details/amount")
        && *publisher.FindValue("draft.rows", 83, "details/amount") == MechanismValue(std::int64_t{24}), "nested projection lost stable identity or type");
    inputs["draft"] = MechanismValue(MechanismValue::List{row(83, 24), row(41, 12)});
    publish();
    Check(data.FindList("draft.rows")->items.front().id == 83, "reordering changed identities into indices");
    Asset actions;
    actions.kind = "gui_action_binding";
    actions.content = {
        Block("action", {Property("name", "confirm"), Property("phase", "click"), Property("subject_query", "selection.target"),
            Property("program", "tools::set_rank"), Property("list", "rows"), Block("input", {
                Property("name", "amount"), Property("query", "draft.rows"), Property("row", "item"), Property("field", "details/amount")})}),
        Block("action", {Property("name", "draft"), Property("phase", "drag_end"), Property("local", "set"),
            Block("parameter", {Property("name", "target"), Property("value", "draft.amount")}),
            Block("parameter", {Property("name", "value"), Property("value", "17")}),
            Block("parameter", {Property("name", "type"), Property("value", "integer")})}),
        Block("action", {Property("name", "pause"), Property("phase", "click"), Property("host", "pause")})};
    adapter::GuiCommandRouter router;
    std::string message;
    Require(router.Bind({actions}, fixture.catalog, message), "router bind: " + message);
    adapter::GuiCommandRouter::Subjects subjects{{"player", {AlgorithmSemanticScopeSubjectKind::Entity,
        fixture.nodeType.value, fixture.nodes[0].value, {}}}};
    gui::GuiActionContext event;
    event.action = "confirm";
    event.phase = "click";
    event.listName = "rows";
    event.hasListItemId = true;
    event.listItemId = 83;
    auto result = router.Dispatch(event, subjects, local, publisher, fixture.runtime.get(), fixture.policy);
    Check(result.handled && result.succeeded, "declared row command did not commit: " + result.message);
    const auto rank = fixture.catalog.ResolveComponentFieldSlot(fixture.profileType, 1, "rank");
    Check(rank && *fixture.runtime->Query().Components().FindField(fixture.nodes[1], fixture.profileType, *rank)
        == MechanismValue(std::int64_t{24}), "declarative reference subject was replaced with the player alias");
    const auto revision = fixture.world.Revision();
    Check(!router.Dispatch(event, subjects, local, publisher, fixture.runtime.get(), fixture.policy).succeeded
        && fixture.world.Revision() == revision, "stale Query permitted a second write");
    inputs["draft"] = MechanismValue(MechanismValue::List{row(41, 12)});
    publish();
    Check(!router.Dispatch(event, subjects, local, publisher, fixture.runtime.get(), fixture.policy).succeeded,
        "removed stable row was accepted");
    std::vector<std::uint8_t> snapshot;
    Require(static_cast<bool>(persistence::RuntimePersistenceService{}.Save(*fixture.runtime, snapshot)), "query save failed");
    Require(static_cast<bool>(persistence::RuntimePersistenceService{}.Load(*fixture.runtime, snapshot)), "query reload failed");
    Check(fixture.world.Revision() == revision && !publisher.IsCurrent(fixture.runtime->Query(), fixture.catalog),
        "same-revision reload retained a stale Query publication");
    event.action = "draft";
    event.phase = "drag";
    Check(!router.Dispatch(event, subjects, local, publisher, fixture.runtime.get(), fixture.policy).handled, "drag preview committed");
    event.phase = "drag_end";
    Check(router.Dispatch(event, subjects, local, publisher, fixture.runtime.get(), fixture.policy).succeeded
        && data.ResolveText("draft.amount") == "17" && fixture.world.Revision() == revision, "local draft changed authoritative state");
    event.action = "pause";
    event.phase = "click";
    bool paused = false;
    Check(router.Dispatch(event, subjects, local, publisher, fixture.runtime.get(), fixture.policy,
        [&](const auto& operation, const auto&, auto&) { paused = operation == "pause"; return paused; }).succeeded && paused,
        "declared host route failed");
    inputs["draft"] = MechanismValue(MechanismValue::List{row(41, 12), row(41, 13)});
    publish();
    Check(!data.FindList("draft.rows") && !publisher.FindValue("draft.rows", 41), "duplicate rows partially published");

    asset.content.front().children.back() = Block("field", {Property("name", "amount"), Property("path", "amount")});
    asset.content.push_back(Block("input", {Property("query", "draft.rows"), Property("name", "draft"), Property("list", "design")}));
    Bind(publisher, fixture, {asset});
    gui::GuiListModel design;
    gui::GuiListItem part;
    part.id = 7;
    part.fields = {{"id", std::int64_t{41}}, {"amount", std::int64_t{6}}};
    design.items.push_back(part);
    data.SetList("design", design);
    publisher.Publish(fixture.runtime->Query(), fixture.catalog, {{"player", fixture.Subject(0)}}, data, fixture.policy);
    Check(data.FindList("draft.rows") && data.FindList("draft.rows")->items.front().id == 41
        && publisher.FindValue("draft.rows", 41, "amount"), "declarative draft input was not projected");
    auto limited = fixture.policy;
    limited.instructionBudget = 2;
    publisher.Publish(fixture.runtime->Query(), fixture.catalog, {{"player", fixture.Subject(0)}}, data, limited);
    Check(publisher.Results().at("draft.rows").status == Status::BudgetExceeded && !data.FindList("draft.rows"),
        "draft conversion allocated past its budget");

    host::DeclaredSession session;
    host::StandaloneSessionReport report;
    Require(session.Prepare("Project-Dillen/tests/fixtures/declared_session.dsession", report), "session route fixture: " + report.message);
    adapter::GuiSessionOperations operations(session, local);
    event.parameters = {{"success_target", "screen"}, {"success_value", "selected"}};
    Require(operations.Dispatch("select", event, message), "select route: " + message);
    Check(data.ResolveText("screen") == "selected", "successful selection did not publish declared screen state");
    event.parameters = {{"success_target", "screen"}, {"success_value", "playing"}};
    Require(operations.Dispatch("begin", event, message), "begin route: " + message);
    std::vector<std::uint8_t> saved;
    event.parameters = {{"slot", "one"}};
    Check(operations.Dispatch("save", event, message, [&](const auto& slot, const auto& bytes, auto&) {
        saved = bytes; return slot == "one";
    }), "session save route failed");
    Check(operations.Dispatch("load", event, message, {}, [&](const auto& slot, auto& bytes, auto&) {
        bytes = saved; return slot == "one";
    }) && session.IsPaused(), "session load route failed");
    event.parameters = {{"paused", "toggle"}};
    Check(operations.Dispatch("pause", event, message) && !session.IsPaused(), "session pause route failed");
    event.parameters = {{"paused_source", "session.paused"}};
    data.Set("session.paused.available", true);
    for (const bool selectedPause : {false, true})
    {
        data.Set("session.paused", selectedPause);
        Check(operations.Dispatch("pause", event, message) && session.IsPaused() == selectedPause,
            "typed Boolean pause source was rejected: " + message);
    }
    const auto rejectSource = [&](const std::string& operation, const std::string& name, const std::string& source) {
        gui::GuiActionContext request;
        request.parameters = {{name + "_source", source},
            {name, name == "date" ? "1.1.1" : name == "paused" ? "toggle" : "1"},
            {"success_target", "screen"}, {"success_value", "wrong"}};
        const auto* previous = session.Session();
        const auto publication = previous->Runtime().Query().Publication();
        const auto previousPaused = session.IsPaused();
        bool storageCalled = false;
        const auto success = operations.Dispatch(operation, request, message,
            [&](const auto&, const auto&, auto&) { storageCalled = true; return true; },
            [&](const auto&, auto& bytes, auto&) { storageCalled = true; bytes = saved; return true; });
        Check(!success && !message.empty() && !storageCalled && session.Session() == previous
            && session.Session()->Runtime().Query().Publication() == publication
            && session.IsPaused() == previousPaused && data.ResolveText("screen") == "playing",
            "invalid explicit " + name + " source changed the session, storage or success state: " + operation);
    };
    struct SessionSource
    {
        std::string operation, name;
        gui::GuiDataValue value, wrongType;
    };
    for (const auto& source : std::vector<SessionSource>{
        {"select", "date", std::string("1.1.1"), std::int64_t{1}},
        {"pause", "paused", false, std::int64_t{1}},
        {"advance", "ticks", std::int64_t{1}, 1.0},
        {"save", "slot", std::string("one"), std::int64_t{1}},
        {"load", "slot", std::string("one"), std::int64_t{1}}})
    {
        const auto key = "session.source." + source.name;
        data.Remove(key);
        data.Remove(key + ".available");
        rejectSource(source.operation, source.name, key);
        rejectSource(source.operation, source.name, "");
        rejectSource(source.operation, source.name, " \t ");
        data.Set(key, gui::GuiDataValue{});
        rejectSource(source.operation, source.name, key);
        data.Set(key, source.wrongType);
        rejectSource(source.operation, source.name, key);
        data.Set(key, source.value);
        data.Set(key + ".available", false);
        rejectSource(source.operation, source.name, key);
        rejectSource(source.operation, source.name, " " + key + " ");
        data.Set(key + ".available", "true");
        rejectSource(source.operation, source.name, key);
        data.Remove(key + ".available");
    }
    data.Set("session.source.date", "");
    rejectSource("select", "date", "session.source.date");
    event.parameters = {{"ticks_source", "session.source.ticks"}};
    data.Set("session.source.ticks.available", true);
    Check(operations.Dispatch("advance", event, message) && session.IsPaused(),
        "typed Integer tick source was rejected: " + message);
    event.parameters = {{"slot_source", "session.source.slot"}};
    data.Set("session.source.slot.available", true);
    Check(operations.Dispatch("save", event, message, [&](const auto& slot, const auto& bytes, auto&) {
        saved = bytes; return slot == "one";
    }), "typed String slot source was rejected: " + message);
    event.parameters = {{"date", "bad"}, {"success_target", "screen"}, {"success_value", "wrong"}};
    Check(!operations.Dispatch("select", event, message) && data.ResolveText("screen") == "playing",
        "failed host operation advanced the screen state");
    Check(operations.Dispatch("return", {}, message) && !session.Session(), "session return route failed");
}

void CheckProjectedDataFreshness(Fixture& fixture)
{
    auto asset = Binding("preview", "player", fixture.Read("details"));
    asset.content.push_back(Block("projection", {Property("query", "preview"),
        Block("field", {Property("name", "amount"), Property("path", "rank")})}));
    adapter::GuiQueryPublisher publisher;
    Bind(publisher, fixture, {asset});
    gui::GuiDeclarativeDataStore local;
    auto& data = *local.Registry();
    const auto publish = [&] { Publish(publisher, fixture, {{"player", fixture.Subject(0)}}, data); };
    publish();
    const auto* projected = data.Find("preview.amount");
    Require(projected && std::get_if<std::int64_t>(projected), "Query projection did not publish an Integer input");
    const auto amount = std::get<std::int64_t>(*projected);
    Asset actions;
    actions.kind = "gui_action_binding";
    actions.content = {Block("action", {Property("name", "confirm"), Property("phase", "click"),
        Property("program", "tools::set_rank"), Property("subject", "player"),
        Block("input", {Property("name", "amount"), Property("data", "preview.amount")})})};
    adapter::GuiCommandRouter router;
    std::string message;
    Require(router.Bind({actions}, fixture.catalog, message), "projected data router bind: " + message);
    adapter::GuiCommandRouter::Subjects subjects{{"player", {AlgorithmSemanticScopeSubjectKind::Entity,
        fixture.nodeType.value, fixture.nodes[0].value, {}}}};
    gui::GuiActionContext event;
    event.action = "confirm";
    event.phase = "click";
    std::vector<std::uint8_t> snapshot;
    Require(static_cast<bool>(persistence::RuntimePersistenceService{}.Save(*fixture.runtime, snapshot)),
        "projected data save failed");
    Require(static_cast<bool>(persistence::RuntimePersistenceService{}.Load(*fixture.runtime, snapshot)),
        "projected data reload failed");
    const auto revision = fixture.world.Revision();
    const auto rank = fixture.catalog.ResolveComponentFieldSlot(fixture.profileType, 1, "rank");
    Require(rank.has_value(), "projected data target field is missing");
    const auto previous = *fixture.runtime->Query().Components().FindField(fixture.nodes[0], fixture.profileType, *rank);
    Check(!publisher.IsCurrent(fixture.runtime->Query(), fixture.catalog) && data.Find("preview.amount"),
        "projected data reload did not retain an expired publication");
    const auto rejected = router.Dispatch(event, subjects, local, publisher, fixture.runtime.get(), fixture.policy);
    Check(rejected.handled && !rejected.succeeded && !rejected.transaction && !rejected.message.empty()
        && fixture.world.Revision() == revision
        && *fixture.runtime->Query().Components().FindField(fixture.nodes[0], fixture.profileType, *rank) == previous,
        "data input bypassed Query projection freshness after reload");
    publish();
    data.Set("preview.amount.available", false);
    const auto unavailable = router.Dispatch(event, subjects, local, publisher, fixture.runtime.get(), fixture.policy);
    Check(unavailable.handled && !unavailable.succeeded && !unavailable.transaction
        && fixture.world.Revision() == revision, "unavailable GUI input reached the authoritative command");
    data.Remove("preview.amount.available");
    const auto accepted = router.Dispatch(event, subjects, local, publisher, fixture.runtime.get(), fixture.policy);
    Check(accepted.handled && accepted.succeeded
        && *fixture.runtime->Query().Components().FindField(fixture.nodes[0], fixture.profileType, *rank) == MechanismValue(amount),
        "refreshed Query projection could not be submitted through the subject alias: " + accepted.message);
}

}

int main()
{
    try
    {
        Fixture fixture;
        CheckReuseAndRoles(fixture);
        CheckTypedCollections(fixture);
        CheckFailures(fixture);
        CheckCleanup(fixture);
        CheckBindingRejection(fixture);
        CheckCollectionIdentityRejection(fixture);
        CheckWorldSubjectAndBudget(fixture);
        CheckStructuredProjectionAndActions(fixture);
        CheckProjectedDataFreshness(fixture);
        CheckTextPublication();
    }
    catch (const std::exception& exception)
    {
        std::cerr << "gui query publisher: fixture failure: " << exception.what() << '\n';
        return 2;
    }
    if (failures != 0)
    {
        std::cerr << "gui query publisher: " << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "gui query publisher: passed Query reuse, explicit roles, typed stable collections, diagnostics, cleanup and budget\n";
    return 0;
}
