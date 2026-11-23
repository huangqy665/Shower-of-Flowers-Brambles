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
            spawns, capabilities, catalog, report);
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
    limited.instructionBudget = static_cast<std::uint32_t>(cost);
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
