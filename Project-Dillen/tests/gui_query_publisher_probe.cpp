#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

#include "algorithm_execution_budget.hpp"
#include "component_schema.hpp"
#include "entity_definition_registry.hpp"
#include "gui_query_publisher.hpp"
#include "gui_command_router.hpp"
#include "gui_condition_binding.hpp"
#include "gui_binary_table_checks.hpp"
#include "gui_console_binding.hpp"
#include "gui_declarative_data.hpp"
#include "gui_list_publisher.hpp"
#include "gui_resource_publisher.hpp"
#include "gui_resource_metadata_checks.hpp"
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
    StaticDefinitionTypeId staticType = StableStaticDefinitionTypeId("dillen.test.gui_query.definition");
    StaticDefinitionId staticId = StableStaticDefinitionId(staticType, "dillen.test.gui_query.metadata");
    StaticDefinitionRegistry staticDefinitions;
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
        StaticDefinitionSchema staticSchema;
        staticSchema.type = staticType;
        staticSchema.canonicalName = "dillen.test.gui_query.definition";
        staticSchema.version = 1;
        StaticDefinitionFieldSchema staticLabel;
        staticLabel.name = "label";
        staticLabel.value.kind = MechanismValueKind::String;
        staticLabel.required = true;
        staticSchema.fields.push_back(staticLabel);
        Require(staticSchemas.Register(std::move(staticSchema)) == StaticDefinitionSchemaRegisterResult::Added,
            "static schema fixture refused");
        staticSchemas.Freeze();
        StaticDefinition staticDefinition;
        staticDefinition.id = staticId;
        staticDefinition.type = staticType;
        staticDefinition.canonicalName = "dillen.test.gui_query.metadata";
        staticDefinition.schemaVersion = 1;
        staticDefinition.fields.emplace("label", MechanismValue("metadata"));
        staticDefinition.source = {"gui_query_fixture", "tests/gui_query_metadata.dstatic", 37, 9};
        Require(staticDefinitions.Declare(std::move(staticDefinition), staticSchemas) == StaticDefinitionDeclareResult::Added,
            "static Definition fixture refused");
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
        ruleset.requiredStaticDefinitions = {staticId};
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
    const bool bound = publisher.Bind(assets, fixture.catalog, message);
    Require(bound, "publisher Bind refused: " + message);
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

void CheckCacheUse(const adapter::GuiQueryPublisher& publisher, const std::string& name, bool hit)
{
    const auto& profile = publisher.Profiles().at(name);
    Check(profile.cacheHit == hit && profile.evaluated != hit,
        name + (hit ? " did not reuse its evaluation" : " reused an invalid evaluation"));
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
    CheckCacheUse(publisher, "empty", true);
    CheckCacheUse(publisher, "missing", false);
    CheckCacheUse(publisher, "fault", false);
    CheckCacheUse(publisher, "cardinality", false);
    Check(!publisher.Profiles().at("role").evaluated && !publisher.Profiles().at("role").cacheHit,
        "missing subject used an evaluation cache");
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
    Check(data.FindList("value") && data.FindList("value")->empty() && !data.Find("value")
        && data.ResolveText("value.status") == "empty" && !data.ResolveBool("value.available"),
        "empty collection retained old rows or lost its distinct Query status");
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

    const auto fullCost = static_cast<std::uint32_t>(cost + 2);
    limited.instructionBudget = 2 * fullCost;
    adapter::GuiQueryPublisher::BatchBudget batch(limited, fullCost, true);
    publisher.Publish(fixture.runtime->Query(), fixture.catalog, {{"player", fixture.Subject(0)}}, data, batch);
    Check(batch.FirstFailure().empty() && data.FindList("first") && data.FindList("second"),
        "independent Queries did not each receive their binding allowance");
    publisher.Publish(fixture.runtime->Query(), fixture.catalog, {{"player", fixture.Subject(0)}}, data, batch);
    CheckStatus(publisher, data, "first", Status::BudgetExceeded, "budget_exceeded", neighbours.declaration);
    const auto instructions = std::to_string(fullCost), total = std::to_string(limited.instructionBudget);
    Check(!data.FindList("first") && batch.FirstFailure().find("first:") == 0
            && batch.FirstFailure().find("shared query_budget=" + total) != std::string::npos
            && batch.FirstFailure().find("prior=" + total + ", binding consumed=0, batch consumed=" + total + "/" + total) != std::string::npos
            && batch.FirstFailure().find("first=" + instructions + " (peak=" + instructions + ", calls=2)") != std::string::npos
            && batch.FirstFailure().find("second=" + instructions + " (peak=" + instructions + ", calls=1)") != std::string::npos,
        "reselecting assets replenished the publication batch or hid the first failing declaration");

    Bind(publisher, fixture, {Binding("expensive", "player", neighbours), Binding("cheap", "player", fixture.Read())});
    adapter::GuiQueryPublisher::BatchBudget capped(fixture.policy, static_cast<std::uint32_t>(cost));
    publisher.Publish(fixture.runtime->Query(), fixture.catalog, {{"player", fixture.Subject(0)}}, data, capped);
    CheckStatus(publisher, data, "expensive", Status::BudgetExceeded, "budget_exceeded", neighbours.declaration);
    Check(!data.FindList("expensive") && publisher.Results().at("cheap").status == Status::Ok
            && capped.FirstFailure().find("query_binding_budget=") != std::string::npos
            && capped.FirstFailure().find("top costs") == std::string::npos,
        "projection escaped its binding cap or its local exhaustion poisoned an independent Query");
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

gui::GuiListItem ListRow(std::uint64_t id, std::unordered_map<std::string, gui::GuiDataValue> fields = {},
    std::string text = {})
{
    return {id, std::move(text), std::move(fields)};
}

std::vector<std::uint64_t> ListIds(const gui::GuiListModel* list)
{
    std::vector<std::uint64_t> ids;
    if (list) for (const auto& row : list->items) ids.push_back(row.id);
    return ids;
}

void CheckQueryCacheInputs(const Fixture& fixture)
{
    const auto inputQuery = [](MechanismValueKind kind) {
        QueryBindingDefinition query;
        query.subject = QuerySubjectKind::World;
        query.terminal = QueryTerminalKind::Expression;
        auto input = Field("incoming", kind);
        input.required = true;
        query.inputs.push_back(input);
        query.expression = Constant(MechanismValue{});
        query.expression->nodes.front().kind = AlgorithmSemanticExpressionKind::InputParameter;
        query.expression->nodes.front().fieldName = "incoming";
        return query;
    };
    auto local = Binding("local", "", inputQuery(MechanismValueKind::Integer));
    local.content = {Block("input", {Property("name", "incoming"), Property("data", "draft.value")})};
    adapter::GuiQueryPublisher publisher;
    gui::GuiDataRegistry data;
    Bind(publisher, fixture, {local});
    data.Set("draft.value", std::int64_t{7});
    Publish(publisher, fixture, {}, data);
    CheckCacheUse(publisher, "local", false);
    const auto cost = publisher.Profiles().at("local").instructionsConsumed;
    data.Set("local", std::int64_t{999});
    Publish(publisher, fixture, {}, data);
    CheckCacheUse(publisher, "local", true);
    Check(data.ResolveNumber("local") == 7 && publisher.Profiles().at("local").instructionsConsumed == cost,
        "cache hit skipped publication or changed input/evaluation instruction charges");
    data.Set("draft.value", std::int64_t{8});
    Publish(publisher, fixture, {}, data);
    CheckCacheUse(publisher, "local", false);
    Check(data.ResolveNumber("local") == 8, "local input change reused an old value");
    data.Set("draft.value", "8");
    Publish(publisher, fixture, {}, data);
    Check(publisher.Results().at("local").status == Status::Fault && !publisher.Profiles().at("local").cacheHit,
        "cache coerced a local String into an Integer");
    data.Set("draft.value", std::int64_t{8});
    data.Set("draft.value.available", false);
    Publish(publisher, fixture, {}, data);
    Check(!publisher.Results().at("local") && !publisher.Profiles().at("local").cacheHit,
        "cache bypassed current input availability");
    data.Remove("draft.value.available");
    Publish(publisher, fixture, {}, data);
    CheckCacheUse(publisher, "local", false);

    Bind(publisher, fixture, {Binding("typed", "", inputQuery(MechanismValueKind::Object))});
    for (const auto& value : std::vector<MechanismValue>{MechanismValue(std::int64_t{1}), MechanismValue(1.0),
        MechanismValue("1"), MechanismValue(0.0), MechanismValue(-0.0),
        MechanismValue(MechanismReference{MechanismReferenceKind::Entity, fixture.nodeType.value, fixture.nodes[0].value}),
        MechanismValue(MechanismReference{MechanismReferenceKind::Entity, fixture.nodeType.value, fixture.nodes[1].value}),
        MechanismValue(MechanismReference{MechanismReferenceKind::Relation, fixture.linkType.value, fixture.nodes[1].value})})
    {
        const MechanismValue record(MechanismValue::Object{{"nested", MechanismValue(MechanismValue::List{value})}});
        MechanismValue::Object inputs{{"incoming", record}};
        publisher.Publish(fixture.runtime->Query(), fixture.catalog, {}, data, fixture.policy, inputs);
        CheckCacheUse(publisher, "typed", false);
        inputs["unused"] = MechanismValue(std::int64_t{99});
        publisher.Publish(fixture.runtime->Query(), fixture.catalog, {}, data, fixture.policy, inputs);
        CheckCacheUse(publisher, "typed", true);
        const auto* actual = publisher.FindValue("typed");
        Require(actual && *actual == record, "cache changed a nested typed input");
        if (const auto* decimal = std::get_if<double>(&value.data))
        {
            const auto& nested = std::get<MechanismValue::Object>(actual->data).at("nested");
            Check(std::signbit(std::get<double>(std::get<MechanismValue::List>(nested.data).front().data))
                    == std::signbit(*decimal), "cache merged different Decimal representations");
        }
    }

    auto rows = Binding("rows", "", inputQuery(MechanismValueKind::List));
    rows.content = {Block("input", {Property("name", "incoming"), Property("list", "draft.rows")})};
    Bind(publisher, fixture, {rows});
    gui::GuiListModel draft;
    draft.items = {ListRow(41, {{"amount", std::int64_t{7}}})};
    draft.revision = 3;
    data.SetList("draft.rows", draft);
    Publish(publisher, fixture, {}, data);
    CheckCacheUse(publisher, "rows", false);
    Publish(publisher, fixture, {}, data);
    CheckCacheUse(publisher, "rows", true);
    draft.items.front().fields["amount"] = 7.0;
    data.SetList("draft.rows", draft);
    Publish(publisher, fixture, {}, data);
    CheckCacheUse(publisher, "rows", false);
    const auto& converted = std::get<MechanismValue::List>(publisher.FindValue("rows")->data);
    Check(std::get<MechanismValue::Object>(converted.front().data).at("amount").Kind() == MechanismValueKind::Decimal,
        "cache used a local list revision instead of its actual typed fields");

    auto neighbours = fixture.Neighbours();
    neighbours.terminal = QueryTerminalKind::ScopeValue;
    auto rendered = Binding("rendered", "", inputQuery(MechanismValueKind::List));
    rendered.content = {Block("input", {Property("name", "incoming"), Property("projected_list", "references")})};
    Bind(publisher, fixture, {rendered, Binding("references", "player", neighbours)});
    Publish(publisher, fixture, {{"player", fixture.Subject(0)}}, data);
    const auto* projected = publisher.FindValue("rendered");
    Require(projected && projected->Kind() == MechanismValueKind::List, "first publication lost projected input");
    const auto& visible = std::get<MechanismValue::List>(projected->data);
    Require(visible.size() == 2, "projected list did not see both neighbours");
    Check(std::get<MechanismValue::Object>(visible.front().data).at("value").Kind() == MechanismValueKind::String,
        "projected reference does not match the GUI snapshot");
    Publish(publisher, fixture, {{"player", fixture.Subject(3)}}, data);
    const auto* empty = publisher.FindValue("rendered");
    Require(empty && std::get<MechanismValue::List>(empty->data).empty(), "stale projected list survived a valid empty result");

    rendered.content = {Block("input", {Property("name", "incoming"), Property("list", "references"),
        Property("selected_by", "draft.selection")})};
    Bind(publisher, fixture, {rendered, Binding("references", "player", neighbours)});
    gui::GuiListModel selection;
    data.SetList("draft.selection", selection);
    Publish(publisher, fixture, {{"player", fixture.Subject(0)}}, data);
    const auto& original = data.FindList("references")->items;
    Require(original.size() == 2, "selection source did not publish");
    selection.items = {ListRow(original.back().id, {}), ListRow(original.front().id, {})};
    data.SetList("draft.selection", selection);
    Publish(publisher, fixture, {{"player", fixture.Subject(0)}}, data);
    const auto* ordered = publisher.FindValue("rendered");
    Require(ordered && ordered->Kind() == MechanismValueKind::List, "selection was not visible in same pass");
    const auto& chosen = std::get<MechanismValue::List>(ordered->data);
    Require(chosen.size() == 2, "selected rows lost");
    for (std::size_t index = 0; index < chosen.size(); ++index)
    {
        const auto& reference = std::get<MechanismValue::Object>(chosen[index].data).at("value");
        Require(std::get<MechanismReference>(reference.data).value == selection.items[index].id,
            "selection order or typed reference changed");
    }
    Publish(publisher, fixture, {{"player", fixture.Subject(3)}}, data);
    Require(!publisher.FindValue("rendered"), "stale selection reused a prior world");
    selection.items.back().id = selection.items.front().id;
    data.SetList("draft.selection", selection);
    Publish(publisher, fixture, {{"player", fixture.Subject(0)}}, data);
    Require(data.ResolveText("rendered.status") == "fault", "duplicate selected row was accepted");
}

void CheckQueryCachePreloadAndWorld()
{
    Fixture fixture;
    const auto first = Binding("first", "player", fixture.Read());
    const auto second = Binding("second", "player", fixture.Read("score"));
    const std::vector<Asset> assets{first, second};
    const std::set<std::string> firstAssets{first.canonicalName}, secondAssets{second.canonicalName}, none;
    adapter::GuiQueryPublisher publisher;
    gui::GuiDataRegistry scratch, data;
    Subjects subjects{{"player", fixture.Subject(0)}};
    Bind(publisher, fixture, assets);
    const auto publish = [&](gui::GuiDataRegistry& target, const std::set<std::string>& selected) {
        publisher.Publish(fixture.runtime->Query(), fixture.catalog, subjects, target, fixture.policy, {}, nullptr, &selected);
    };
    publish(scratch, firstAssets);
    CheckCacheUse(publisher, "first", false);
    publish(scratch, secondAssets);
    CheckCacheUse(publisher, "second", false);
    publish(data, none);
    Check(publisher.Results().empty() && publisher.Profiles().empty(), "inactive cache entries were published");
    publish(data, firstAssets);
    CheckCacheUse(publisher, "first", true);
    Check(data.ResolveNumber("first") == 1 && !data.Find("second"), "preload leaked scratch or inactive output");
    publish(data, secondAssets);
    CheckCacheUse(publisher, "second", true);
    subjects["player"] = fixture.Subject(1);
    publish(data, firstAssets);
    CheckCacheUse(publisher, "first", false);
    Check(data.ResolveNumber("first") == 2, "subject change reused a preloaded value");
    subjects["player"] = fixture.Subject(0);
    publish(data, firstAssets);
    CheckCacheUse(publisher, "first", false);

    std::vector<std::uint8_t> saved;
    Require(static_cast<bool>(persistence::RuntimePersistenceService{}.Save(*fixture.runtime, saved)), "cache save failed");
    const auto slot = fixture.catalog.ResolveComponentFieldSlot(fixture.profileType, 1, "rank");
    Require(slot.has_value(), "cache world fixture has no rank field");
    WorldTransaction transaction;
    transaction.commands.push_back(WorldCommand::SetComponentField(fixture.nodes[0], fixture.profileType, *slot,
        MechanismValue(std::int64_t{17})));
    Require(static_cast<bool>(fixture.runtime->ApplyImmediate(transaction, fixture.world.Tick())), "cache world mutation failed");
    publish(data, firstAssets);
    CheckCacheUse(publisher, "first", false);
    Check(data.ResolveNumber("first") == 17, "cache retained an old world value");
    publish(data, secondAssets);
    CheckCacheUse(publisher, "second", true);
    Check(data.ResolveNumber("second") == 2.5, "unrelated rank write changed the cached score");
    Require(static_cast<bool>(fixture.runtime->RunTick(fixture.world.Tick() + 1)), "cache tick failed");
    publish(data, secondAssets);
    CheckCacheUse(publisher, "second", true);
    Check(publisher.IsCurrent(fixture.runtime->Query(), fixture.catalog) && data.ResolveNumber("second") == 2.5,
        "empty tick reused the evaluation without refreshing its publication");
    Require(static_cast<bool>(persistence::RuntimePersistenceService{}.Load(*fixture.runtime, saved)), "cache rollback load failed");
    publish(data, firstAssets);
    CheckCacheUse(publisher, "first", false);
    Check(data.ResolveNumber("first") == 1, "cache survived loading a different world");
    const auto revision = fixture.runtime->Query().Revision(), tick = fixture.runtime->Query().Tick();
    const auto publication = fixture.runtime->Query().Publication();
    Require(static_cast<bool>(persistence::RuntimePersistenceService{}.Load(*fixture.runtime, saved)), "cache same-stamp load failed");
    Require(fixture.runtime->Query().Revision() == revision && fixture.runtime->Query().Tick() == tick
        && fixture.runtime->Query().Publication() != publication, "cache reload did not isolate publication identity");
    publish(data, firstAssets);
    CheckCacheUse(publisher, "first", false);
    publish(data, secondAssets);
    CheckCacheUse(publisher, "second", false);
    publish(data, firstAssets);
    CheckCacheUse(publisher, "first", true);
    const runtime::WorldQuerySnapshot replacement = fixture.runtime->Query();
    publisher.Publish(replacement, fixture.catalog, subjects, data, fixture.policy);
    CheckCacheUse(publisher, "first", false);
    publisher.Publish(replacement, fixture.catalog, subjects, data, fixture.policy);
    CheckCacheUse(publisher, "first", true);
    Bind(publisher, fixture, assets);
    publish(data, firstAssets);
    CheckCacheUse(publisher, "first", false);
    std::string message;
    Check(!publisher.Bind({first, first}, fixture.catalog, message), "cache invalid Bind fixture was accepted");
    publish(data, firstAssets);
    CheckCacheUse(publisher, "first", false);
    publisher.ClearPublication(data);
    Check(publisher.Profiles().empty() && !publisher.IsCurrent(fixture.runtime->Query(), fixture.catalog),
        "ClearPublication retained cache publication state");
    publish(data, firstAssets);
    CheckCacheUse(publisher, "first", false);
    const FrozenRuntimeCatalog otherCatalog;
    publisher.Publish(fixture.runtime->Query(), otherCatalog, subjects, data, fixture.policy);
    Check(publisher.Results().at("first").status == Status::Fault && !publisher.Profiles().at("first").cacheHit,
        "cache ignored a different frozen catalog");
    publish(data, firstAssets);
    CheckCacheUse(publisher, "first", false);
}

void CheckQueryCacheDependencies()
{
    Fixture fixture;
    auto optional = fixture.Read("optional");
    optional.missing = QueryMissingPolicy::Empty;
    const auto neighbours = fixture.Neighbours();
    QueryBindingDefinition clock;
    clock.subject = QuerySubjectKind::World;
    clock.terminal = QueryTerminalKind::Expression;
    auto& expression = clock.expression.emplace();
    for (const auto& value : {MechanismValue(std::int64_t{1}), MechanismValue(std::int64_t{1}),
        MechanismValue(MechanismValue::List{MechanismValue(std::int64_t{30})}), MechanismValue(true),
        MechanismValue(std::int64_t{0}), MechanismValue(std::int64_t{0})})
        expression.nodes.emplace_back().constant = value;
    auto& calendar = expression.nodes.emplace_back();
    calendar.kind = AlgorithmSemanticExpressionKind::Calendar;
    calendar.calendarPart = "units";
    calendar.elements = {0, 1, 2, 3, 4, 5};
    expression.root = 6;

    adapter::GuiQueryPublisher publisher;
    gui::GuiDataRegistry data;
    Bind(publisher, fixture, {Binding("rank", "player", fixture.Read()), Binding("rows", "player", neighbours),
        Binding("optional", "player", optional), Binding("clock", "", clock)});
    Subjects subjects{{"player", fixture.Subject(1)}};
    const auto publish = [&] { Publish(publisher, fixture, subjects, data); };
    const auto apply = [&](WorldCommand command) {
        WorldTransaction transaction;
        transaction.commands.push_back(std::move(command));
        Require(static_cast<bool>(fixture.runtime->ApplyImmediate(transaction, fixture.world.Tick())),
            "cache dependency mutation failed");
        publish();
    };
    const auto checkRows = [&](const std::string& phase) {
        CheckCacheUse(publisher, "rows", false);
        SameResult(publisher.Results().at("rows"), fixture.Evaluate(neighbours, subjects.at("player")), phase);
    };

    publish();
    CheckStatus(publisher, data, "optional", Status::Empty, "empty", optional.declaration);
    Require(data.ResolveBool("clock.available") && data.ResolveNumber("clock") == 0, "invalid calendar origin");
    publish();
    for (const auto* name : {"rank", "rows", "optional", "clock"}) CheckCacheUse(publisher, name, true);
    Require(static_cast<bool>(fixture.runtime->RunTick(1)), "cache dependency tick failed");
    publish();
    CheckCacheUse(publisher, "rank", true);
    CheckCacheUse(publisher, "rows", true);
    CheckCacheUse(publisher, "clock", false);
    Check(data.ResolveNumber("clock") == 1, "calendar reused the previous tick");

    const auto missingSlot = fixture.catalog.ResolveComponentFieldSlot(fixture.profileType, 1, "optional");
    const auto rankSlot = fixture.catalog.ResolveComponentFieldSlot(fixture.profileType, 1, "rank");
    Require(missingSlot && rankSlot, "cache dependency fixture lacks component fields");
    apply(WorldCommand::SetComponentField(fixture.nodes[1], fixture.profileType, *missingSlot, MechanismValue(std::int64_t{9})));
    CheckCacheUse(publisher, "optional", false);
    Check(data.ResolveBool("optional.available") && data.ResolveNumber("optional") == 9,
        "cached absence hid a newly populated field");
    CheckCacheUse(publisher, "rank", true);
    apply(WorldCommand::SetComponentField(fixture.nodes[3], fixture.profileType, *rankSlot, MechanismValue(std::int64_t{13})));
    checkRows("related target field changed");
    apply(WorldCommand::RemoveRelation(StableRelationId(fixture.linkType, fixture.nodes[1], fixture.nodes[3])));
    checkRows("last outgoing relation removed");
    CheckStatus(publisher, data, "rows", Status::Empty, "empty", neighbours.declaration);
    publish();
    CheckCacheUse(publisher, "rows", true);
    apply(WorldCommand::AddRelation(fixture.linkType, fixture.nodes[1], fixture.nodes[2]));
    checkRows("first outgoing relation added after cached absence");

    subjects["player"] = fixture.Subject(2);
    publish();
    CheckCacheUse(publisher, "rank", false);
    SameResult(publisher.Results().at("rank"), fixture.Evaluate(fixture.Read(), fixture.Subject(2)), "equal-rank subject switch");
    checkRows("relation owner switched");
    CheckCacheUse(publisher, "optional", false);
    CheckStatus(publisher, data, "optional", Status::Empty, "empty", optional.declaration);
}

void CheckQueryCacheSnapshotReuse()
{
    Fixture fixture;
    auto replacementWorld = fixture.world;
    runtime::KernelRuntime replacementRuntime(replacementWorld, fixture.catalog);
    const auto slot = fixture.catalog.ResolveComponentFieldSlot(fixture.profileType, 1, "rank");
    Require(slot.has_value(), "snapshot reuse fixture has no rank field");
    const auto write = [&](runtime::KernelRuntime& target, std::int64_t value) {
        WorldTransaction transaction;
        transaction.commands.push_back(WorldCommand::SetComponentField(fixture.nodes[0], fixture.profileType, *slot, MechanismValue(value)));
        Require(static_cast<bool>(target.ApplyImmediate(transaction, 0)), "snapshot reuse mutation failed");
    };
    write(*fixture.runtime, 17);
    write(replacementRuntime, 23);
    std::optional<runtime::WorldQuerySnapshot> reused(fixture.runtime->Query());
    const auto* address = &*reused;
    const auto publication = reused->Publication(), revision = reused->Revision(), tick = reused->Tick();
    Require(&reused->Entities().All() == &replacementRuntime.Query().Entities().All()
        && &reused->Components().All() != &replacementRuntime.Query().Components().All(),
        "snapshot reuse fixture did not isolate changed component storage");
    adapter::GuiQueryPublisher publisher;
    gui::GuiDataRegistry data;
    Bind(publisher, fixture, {Binding("rank", "player", fixture.Read()), Binding("score", "player", fixture.Read("score"))});
    const auto publish = [&] { publisher.Publish(*reused, fixture.catalog, {{"player", fixture.Subject(0)}}, data, fixture.policy); };
    publish();
    publish();
    CheckCacheUse(publisher, "rank", true);
    CheckCacheUse(publisher, "score", true);
    reused.reset();
    reused.emplace(replacementRuntime.Query());
    Require(&*reused == address && reused->Publication() == publication && reused->Revision() == revision && reused->Tick() == tick,
        "snapshot reuse fixture changed address or publication/revision/tick");
    Check(!publisher.IsCurrent(*reused, fixture.catalog), "snapshot address reuse passed publication freshness");
    publish();
    CheckCacheUse(publisher, "rank", false);
    CheckCacheUse(publisher, "score", false);
    Check(data.ResolveNumber("rank") == 23, "snapshot address reuse returned the old world");
    publish();
    CheckCacheUse(publisher, "rank", true);
}

void CheckQueryCacheBudget(const Fixture& fixture)
{
    auto query = fixture.Neighbours();
    auto input = Field("incoming", MechanismValueKind::List);
    input.required = true;
    input.listElementKind = MechanismValueKind::Integer;
    query.inputs.push_back(input);
    const MechanismValue::Object inputs{{"incoming", MechanismValue(MechanismValue::List{
        MechanismValue(std::int64_t{1}), MechanismValue(std::int64_t{2}), MechanismValue(std::int64_t{3})})}};
    const std::vector<Asset> assets{Binding("rows", "player", query), Binding("cheap", "player", fixture.Read())};
    adapter::GuiQueryPublisher warm, cold;
    gui::GuiDataRegistry warmData, coldData;
    Bind(warm, fixture, assets);
    Bind(cold, fixture, assets);
    const auto publish = [&](adapter::GuiQueryPublisher& publisher, gui::GuiDataRegistry& data,
                             adapter::GuiQueryPublisher::BatchBudget& budget) {
        publisher.Publish(fixture.runtime->Query(), fixture.catalog, {{"player", fixture.Subject(0)}}, data, budget, inputs);
    };
    adapter::GuiQueryPublisher::BatchBudget initial(fixture.policy);
    publish(warm, warmData, initial);
    const auto fullCost = static_cast<std::uint32_t>(warm.Profiles().at("rows").instructionsConsumed
        + warm.Profiles().at("cheap").instructionsConsumed);
    Require(fullCost > 3 && fullCost < fixture.policy.instructionBudget, "cache budget fixture has no usable cost");
    adapter::GuiQueryPublisher::BatchBudget repeated(fixture.policy);
    publish(warm, warmData, repeated);
    CheckCacheUse(warm, "rows", true);
    CheckCacheUse(warm, "cheap", true);
    for (const auto cap : std::vector<std::optional<std::uint32_t>>{{}, 0, fullCost / 2, fullCost})
        for (std::uint32_t limit = 0; limit <= fullCost; ++limit)
        {
            auto policy = fixture.policy;
            policy.instructionBudget = limit;
            adapter::GuiQueryPublisher::BatchBudget warmBudget(policy, cap, true), coldBudget(policy, cap, true);
            cold.ClearPublication(coldData);
            publish(warm, warmData, warmBudget);
            publish(cold, coldData, coldBudget);
            for (const std::string name : {"rows", "cheap"})
            {
                SameResult(warm.Results().at(name), cold.Results().at(name), "cached budget " + name);
                Check(warm.Profiles().at(name).instructionsConsumed == cold.Profiles().at(name).instructionsConsumed,
                    "cache changed partial instruction consumption at limit " + std::to_string(limit));
            }
            Check(warmBudget.FirstFailure() == coldBudget.FirstFailure()
                && ListIds(warmData.FindList("rows")) == ListIds(coldData.FindList("rows")),
                "cache changed shared/binding budget diagnostics or projection at limit " + std::to_string(limit));
            publish(warm, warmData, warmBudget);
            publish(cold, coldData, coldBudget);
            SameResult(warm.Results().at("rows"), cold.Results().at("rows"), "cache exhausted batch");
            Check(warmBudget.FirstFailure() == coldBudget.FirstFailure(), "cache replenished a reused batch");
        }
}

void CheckTemporaryQueryPublication(const Fixture& fixture)
{
    QueryBindingDefinition referenceQuery;
    referenceQuery.subject = QuerySubjectKind::World;
    referenceQuery.terminal = QueryTerminalKind::Expression;
    auto input = Field("target", MechanismValueKind::Reference);
    input.required = true;
    input.referenceKind = MechanismReferenceKind::Entity;
    input.referenceType = fixture.nodeType.value;
    referenceQuery.inputs.push_back(input);
    referenceQuery.expression = Constant(MechanismValue{});
    referenceQuery.expression->nodes.front().kind = AlgorithmSemanticExpressionKind::InputParameter;
    referenceQuery.expression->nodes.front().fieldName = "target";
    const auto origin = Binding("origin", "", referenceQuery);
    const auto rows = Binding("main.rows", "selected", fixture.Neighbours());
    auto warmQuery = referenceQuery;
    warmQuery.inputs.clear();
    warmQuery.expression = Constant(MechanismValue(std::int64_t{29}));
    const auto warm = Binding("warm", "", warmQuery);
    Asset aliases;
    aliases.kind = "gui_subject_binding";
    aliases.content = {Block("subject", {Property("name", "selected"), Property("query", "origin")})};
    Asset invalidation;
    invalidation.kind = "gui_invalidation_binding";
    invalidation.properties = {{"event", "context_changed"}, {"subject", "selected"}};
    invalidation.content = {Block("reset", {Property("target", "draft.ready"), Property("type", "bool"), Property("value", "no")})};
    const std::set<std::string> mainAssets{origin.canonicalName, rows.canonicalName};
    const std::set<std::string> preloadAssets{origin.canonicalName, warm.canonicalName};
    const auto inputs = [&](std::size_t index) {
        return MechanismValue::Object{{"target", MechanismValue(MechanismReference{
            MechanismReferenceKind::Entity, fixture.nodeType.value, fixture.nodes[index].value})}};
    };
    for (int outcome = 0; outcome != 3; ++outcome)
    {
        adapter::GuiQueryPublisher publisher;
        gui::GuiDataRegistry data;
        Bind(publisher, fixture, {origin, rows, warm, aliases, invalidation});
        const auto publish = [&](gui::GuiDataRegistry& target, const std::set<std::string>& selected, std::size_t subject) {
            publisher.Publish(fixture.runtime->Query(), fixture.catalog, {}, target, fixture.policy, inputs(subject), nullptr, &selected);
        };
        publish(data, mainAssets, 0);
        data.Set("draft.ready", true);
        const auto original = publisher.Results().at("main.rows");
        const auto originalRows = *data.FindList("main.rows");
        const auto* originalValue = publisher.FindValue("main.rows", fixture.nodes[1].value);
        Require(originalValue != nullptr, "temporary publication has no original typed row");
        const auto originalProfile = publisher.Profiles().at("main.rows");
        bool returned = false, threw = false;
        try
        {
            returned = publisher.WithTemporaryPublication([&]() -> bool {
                auto scratch = data;
                publish(scratch, preloadAssets, 0);
                Check(scratch.ResolveBool("draft.ready"), "temporary publication lost the main subject baseline");
                CheckCacheUse(publisher, "warm", false);
                publish(scratch, preloadAssets, 1);
                Check(publisher.Subjects().at("selected").id == fixture.nodes[1].value
                    && !scratch.ResolveBool("draft.ready") && !publisher.Results().count("main.rows"),
                    "temporary publication did not isolate its selected subjects and outputs");
                CheckCacheUse(publisher, "warm", true);
                if (outcome == 2) throw std::runtime_error("temporary publication failure");
                return outcome == 0;
            });
        }
        catch (const std::runtime_error& error)
        {
            threw = true;
            Check(std::string(error.what()) == "temporary publication failure", "temporary publication replaced the callback exception");
        }
        Check(threw == (outcome == 2) && returned == (outcome == 0), "temporary publication changed the callback outcome");
        Check(publisher.IsCurrent(fixture.runtime->Query(), fixture.catalog)
            && publisher.Subjects().at("selected").id == fixture.nodes[0].value
            && publisher.SubjectResults().at("selected").items.front().subject.id == fixture.nodes[0].value
            && publisher.PublishesKey("main.rows") && !publisher.PublishesKey("warm")
            && !publisher.Results().count("warm") && !publisher.Profiles().count("warm")
            && publisher.Profiles().at("main.rows").elapsedMicroseconds == originalProfile.elapsedMicroseconds
            && publisher.FindValue("main.rows", fixture.nodes[1].value) == originalValue
            && data.ResolveBool("draft.ready") && *data.FindList("main.rows") == originalRows,
            "temporary publication leaked subjects/results/keys/rows/profile/freshness into the main publication");
        SameResult(publisher.Results().at("main.rows"), original, "restored temporary publication");
        publish(data, mainAssets, 0);
        CheckCacheUse(publisher, "main.rows", true);
        Check(data.FindList("main.rows")->revision == originalRows.revision && data.ResolveBool("draft.ready"),
            "temporary publication changed main list history or consumed its context invalidation");
        publish(data, preloadAssets, 0);
        CheckCacheUse(publisher, "warm", true);
        Check(!data.FindList("main.rows") && data.ResolveNumber("warm") == 29,
            "restored publication keys did not clean up inactive main outputs");
        if (outcome == 0)
        {
            const runtime::WorldQuerySnapshot replacement = fixture.runtime->Query();
            Require(publisher.WithTemporaryPublication([&] {
                auto scratch = data;
                publisher.Publish(replacement, fixture.catalog, {}, scratch, fixture.policy, inputs(0), nullptr, &preloadAssets);
                return true;
            }), "replacement snapshot temporary publication failed");
            Check(publisher.IsCurrent(fixture.runtime->Query(), fixture.catalog), "temporary snapshot stamp was not restored");
            publish(data, preloadAssets, 0);
            CheckCacheUse(publisher, "warm", false);
        }
    }
}

void CheckListPublication()
{
    gui::GuiDataRegistry data;
    gui::GuiListModel source;
    source.items = {ListRow(40, {{"rank", std::int64_t{2}}}, "forty"),
        ListRow(30, {{"rank", std::int64_t{1}}}, "thirty"),
        ListRow(20, {{"rank", std::int64_t{1}}}, "twenty"), ListRow(10),
        ListRow(50, {{"rank", std::monostate{}}})};
    gui::GuiListModel extra;
    extra.items = {ListRow(20, {{"label", std::string("beta")}}), ListRow(99, {{"label", std::string("ignored")}}),
        ListRow(40, {{"label", std::string("delta")}}), ListRow(30, {{"label", std::string("alpha")}})};
    data.SetList("raw", source);
    data.SetList("extra", extra);
    {
        Asset keep;
        keep.kind = "gui_list_binding";
        keep.content = {Block("view", {Property("name", "selected"), Property("source", "raw"),
            Property("preserve_order", "yes"), Block("merge", {Property("source", "extra")})})};
        adapter::GuiListPublisher current;
        std::string issue;
        Require(current.Bind({keep}, issue) && current.Publish(data, issue), "preserve_order publication");
        Check(ListIds(data.FindList("selected")) == ListIds(data.FindList("raw")), "selection sorted by identity");
        keep.content[0].children.push_back(Block("sort", {Property("field", "rank"), Property("direction", "ascending")}));
        Check(!current.Bind({keep}, issue), "sort silently overrode preserve_order");
    }
    Asset asset;
    asset.kind = "gui_list_binding";
    asset.content = {
        Block("view", {Property("name", "descending"), Property("source", "ordered"),
            Block("sort", {Property("field", "rank"), Property("direction", "descending")})}),
        Block("view", {Property("name", "ordered"), Property("source", "raw"),
            Block("merge", {Property("source", "extra")}), Block("merge", {Property("source", "absent")}),
            Block("sort", {Property("field", "rank"), Property("direction", "ascending")}),
            Block("sort", {Property("field", "label"), Property("direction", "descending")})})};
    adapter::GuiListPublisher publisher;
    std::string message;
    Require(publisher.Bind({asset}, message), "list view Bind failed: " + message);
    Require(publisher.Publish(data, message), "list view publication failed: " + message);
    Check(ListIds(data.FindList("ordered")) == std::vector<std::uint64_t>({20, 30, 40, 10, 50}),
        "list multi-key ascending sort or missing-last order is wrong");
    Check(ListIds(data.FindList("descending")) == std::vector<std::uint64_t>({40, 20, 30, 10, 50}),
        "dependent list descending sort lost missing-last or ID tie order");
    const auto* ordered = data.FindList("ordered");
    Require(ordered && ordered->items.size() == source.items.size(), "list merge changed source membership");
    Check(ordered->items.front().text == "twenty"
            && ordered->items.front().Find("label")
            && *ordered->items.front().Find("label") == gui::GuiDataValue(std::string("beta"))
            && *data.FindList("raw") == source && *data.FindList("extra") == extra,
        "list merge used row index instead of stable identity or mutated its sources");
    const auto previous = *ordered;
    Require(publisher.Publish(data, message), "unchanged list re-publication failed");
    Check(data.FindList("ordered")->revision == previous.revision, "unchanged list publication bumped revision");
    std::reverse(source.items.begin(), source.items.end());
    std::reverse(extra.items.begin(), extra.items.end());
    data.SetList("raw", source);
    data.SetList("extra", extra);
    Require(publisher.Publish(data, message), "reordered list inputs failed");
    Check(*data.FindList("ordered") == previous && data.FindList("ordered")->revision == previous.revision,
        "source reordering changed sorted identities or output revision");
    const auto rejectPublication = [&](const std::string& reason) {
        Check(!publisher.Publish(data, message) && !message.empty()
                && !data.FindList("ordered") && !data.ResolveBool("ordered.available"),
            reason);
    };
    auto invalidExtra = extra;
    invalidExtra.items.front().fields["rank"] = std::int64_t{99};
    data.SetList("extra", invalidExtra);
    rejectPublication("conflicting identity merge retained stale output");
    rejectPublication("retry silently accepted an unchanged conflicting merge");
    invalidExtra = extra;
    invalidExtra.items.push_back(invalidExtra.items.front());
    data.SetList("extra", invalidExtra);
    rejectPublication("duplicate merge identity was accepted");
    data.SetList("extra", extra);
    for (const std::string status : {"missing", "empty"})
    {
        data.Set("extra.status", status);
        Require(publisher.Publish(data, message), "sparse merge was required: " + status);
        const auto* sparse = data.FindList("ordered");
        Check(sparse && sparse->items.size() == source.items.size()
                && std::none_of(sparse->items.begin(), sparse->items.end(), [](const auto& row) { return row.Find("label"); }),
            "sparse merge exposed stale fields: " + status);
    }
    for (const std::string status : {"fault", "budget_exceeded"})
    {
        data.Set("extra.status", status);
        data.Set("extra.message", "upstream detail");
        for (const bool staleRows : {true, false})
        {
            if (staleRows) data.SetList("extra", extra); else data.RemoveList("extra");
            data.Set("extra.available", staleRows);
            rejectPublication("explicit merge failure was treated as absent: " + status);
            Check(!data.FindList("descending") && message.find("extra: " + status + ": upstream detail") != std::string::npos,
                "dependent view or merge diagnostic survived incorrectly: " + status);
        }
    }
    data.Remove("extra.status");
    data.Remove("extra.available");
    data.Remove("extra.message");
    data.SetList("extra", extra);
    auto invalidSource = source;
    invalidSource.items.push_back(invalidSource.items.front());
    data.SetList("raw", invalidSource);
    rejectPublication("duplicate source identity was accepted");
    invalidSource = source;
    invalidSource.items.front().id = 0;
    data.SetList("raw", invalidSource);
    rejectPublication("zero source identity was accepted");
    invalidSource = source;
    invalidSource.items.front().fields["rank"] = std::numeric_limits<double>::quiet_NaN();
    data.SetList("raw", invalidSource);
    rejectPublication("nonfinite list sort key was accepted");
    data.SetList("raw", source);
    for (const auto& dependency : {std::string("source"), std::string("merge"), std::string("collapsed")})
    {
        Asset cyclic;
        cyclic.kind = "gui_list_binding";
        auto first = Block("view", {Property("name", "first"),
            Property("source", dependency == "source" ? "second" : "raw")});
        if (dependency == "merge") first.children.push_back(Block("merge", {Property("source", "second")}));
        if (dependency == "collapsed") first.children.push_back(Property("collapsed", "second"));
        cyclic.content = {first, Block("view", {Property("name", "second"), Property("source", "first")})};
        Check(!publisher.Bind({cyclic}, message) && !message.empty(), "list dependency cycle was accepted: " + dependency);
    }
    Require(publisher.Publish(data, message), "failed list Bind destroyed previous bindings");
    data.RemoveList("raw");
    data.Set("extra.status", "fault");
    Require(publisher.Publish(data, message), "missing source list publication failed");
    Check(!data.FindList("ordered") && !data.FindList("descending")
            && !data.ResolveBool("ordered.available") && !data.ResolveBool("descending.available"),
        "missing list source retained stale dependent views");
}

void CheckNaturalListSorting()
{
    const auto view = [](const std::string& name, const std::string& direction, const std::string& comparator) {
        auto sort = Block("sort", {Property("field", "label"), Property("direction", direction)});
        if (!comparator.empty()) sort.children.push_back(Property("comparator", comparator));
        return Block("view", {Property("name", name), Property("source", "raw"), std::move(sort)});
    };
    Asset asset;
    asset.kind = "gui_list_binding";
    asset.content = {view("natural", "ascending", "natural"), view("descending", "descending", "natural"),
        view("lexical", "ascending", "lexical"), view("default", "ascending", ""),
        view("empty_last", "descending", "natural"), view("secondary", "ascending", "natural"),
        Block("view", {Property("name", "dynamic"), Property("source", "raw"),
            Block("sort", {Property("field_source", "sort.field"), Property("direction_source", "sort.direction"),
                Property("comparator", "natural")})})};
    asset.content[4].children.back().children.push_back(Property("empty_as_missing", "yes"));
    asset.content[5].children.push_back(Block("sort", {Property("field", "rank"), Property("direction", "descending")}));
    adapter::GuiListPublisher publisher;
    std::string message;
    const bool bound = publisher.Bind({asset}, message);
    Require(bound, "natural list Bind failed: " + message);
    gui::GuiDataRegistry data;
    data.Set("sort.field", "label");
    data.Set("sort.direction", "descending");
    gui::GuiListModel raw;
    raw.items = {ListRow(40, {{"label", std::string("item 002")}}), ListRow(10, {{"label", std::string("item 10")}}),
        ListRow(25, {{"label", std::string("item 2")}, {"rank", std::int64_t{2}}}), ListRow(2),
        ListRow(30, {{"label", std::string("item 02")}}), ListRow(70, {{"label", std::string("item 2a")}}),
        ListRow(60, {{"label", std::string("item 02b")}}), ListRow(3, {{"label", std::monostate{}}}),
        ListRow(20, {{"label", std::string("item 2")}, {"rank", std::int64_t{1}}}),
        ListRow(50, {{"label", std::string("item 02a")}}), ListRow(80, {{"label", std::string("item 10a")}}),
        ListRow(5, {{"label", std::string{}}})};
    data.SetList("raw", raw);
    const auto publish = [&] {
        const bool published = publisher.Publish(data, message);
        Require(published, "natural list publication failed: " + message);
    };
    publish();
    Check(ListIds(data.FindList("natural")) == std::vector<std::uint64_t>{5, 20, 25, 70, 30, 50, 60, 10, 80, 40, 2, 3},
        "natural sort did not compare complete digit runs by length then lexical value, retaining leading zeros");
    const std::vector<std::uint64_t> descending{40, 80, 10, 60, 50, 30, 70, 20, 25, 5, 2, 3};
    Check(ListIds(data.FindList("descending")) == descending && ListIds(data.FindList("dynamic")) == descending,
        "natural descending/dynamic sorting changed missing-last or final ascending ID ties");
    const std::vector<std::uint64_t> lexical{5, 40, 30, 50, 60, 10, 80, 20, 25, 70, 2, 3};
    Check(ListIds(data.FindList("lexical")) == lexical && ListIds(data.FindList("default")) == lexical,
        "explicit/default lexical comparator changed its previous string ordering");
    Check(ListIds(data.FindList("empty_last")) == std::vector<std::uint64_t>{40, 80, 10, 60, 50, 30, 70, 20, 25, 2, 3, 5}
            && ListIds(data.FindList("secondary")) == std::vector<std::uint64_t>{5, 25, 20, 70, 30, 50, 60, 10, 80, 40, 2, 3},
        "natural comparison bypassed empty-as-missing or subsequent sort keys");
    Check(*data.FindList("raw") == raw, "natural sorting mutated source identities or fields");
    const auto previous = *data.FindList("natural");
    std::reverse(raw.items.begin(), raw.items.end());
    data.SetList("raw", raw);
    publish();
    Check(*data.FindList("natural") == previous && data.FindList("natural")->revision == previous.revision,
        "natural sorting changed stable output identities/revision after source reordering");
    for (const auto& pair : std::vector<std::pair<std::string, std::string>>{
        {"row2.part9", "row2.part10"}, {"row", "row0"}, {"A2", "a1"}, {"x1-9", "x1.2"},
        {"02", "10"}, {"9", "00"}, {std::string(80, '9'), std::string(81, '0')},
        {std::string(79, '9') + "8", std::string(80, '9')}})
    {
        raw.items = {ListRow(11, {{"label", pair.second}}), ListRow(99, {{"label", pair.first}})};
        data.SetList("raw", raw);
        publish();
        Check(ListIds(data.FindList("natural")) == std::vector<std::uint64_t>{99, 11}
                && ListIds(data.FindList("descending")) == std::vector<std::uint64_t>{11, 99},
            "natural comparator changed character/prefix ordering or parsed/stripped a digit run: " + pair.first);
    }
    raw.items = {ListRow(41, {{"label", std::int64_t{9007199254740993LL}}}), ListRow(1),
        ListRow(61, {{"label", 10.0}}), ListRow(12, {{"label", true}}),
        ListRow(42, {{"label", std::int64_t{9007199254740992LL}}}), ListRow(2, {{"label", std::monostate{}}}),
        ListRow(62, {{"label", 2.0}}), ListRow(11, {{"label", false}})};
    data.SetList("raw", raw);
    publish();
    const std::vector<std::uint64_t> typed{11, 12, 42, 41, 62, 61, 1, 2};
    Check(ListIds(data.FindList("natural")) == typed && ListIds(data.FindList("lexical")) == typed
            && ListIds(data.FindList("descending")) == std::vector<std::uint64_t>{61, 62, 41, 42, 12, 11, 1, 2},
        "natural comparator changed Boolean/Integer/Decimal type ordering or rounded exact Integer values");
    auto invalid = asset;
    invalid.content.front().children.back().children.back().value = "unknown";
    Check(!publisher.Bind({invalid}, message) && !message.empty(), "unknown list comparator was accepted");
    invalid = asset;
    invalid.content.front().children.back().children.push_back(Property("comparator", "lexical"));
    Check(!publisher.Bind({invalid}, message) && !message.empty(), "duplicate list comparator was accepted");
    publish();
    Check(ListIds(data.FindList("natural")) == typed, "invalid comparator Bind destroyed the prior list bindings");
}

void CheckListTreePublication()
{
    gui::GuiDataRegistry data;
    gui::GuiListModel source;
    source.items = {ListRow(6, {{"parent", std::int64_t{5}}, {"rank", std::int64_t{0}}}),
        ListRow(3, {{"rank", std::int64_t{20}}}), ListRow(4, {{"parent", std::int64_t{2}}, {"rank", std::int64_t{0}}}),
        ListRow(2, {{"parent", std::string("1")}, {"rank", std::int64_t{2}}}),
        ListRow(1, {{"rank", std::int64_t{10}}}), ListRow(5, {{"parent", std::int64_t{1}}, {"rank", std::int64_t{1}}}),
        ListRow(7, {{"parent", std::int64_t{999}}, {"rank", std::int64_t{30}}})};
    data.SetList("tree.source", source);
    Asset asset;
    asset.kind = "gui_list_binding";
    asset.content = {Block("view", {Property("name", "tree"), Property("source", "tree.source"),
        Property("parent", "parent"), Property("collapsed", "folded"),
        Block("sort", {Property("field", "rank"), Property("direction", "ascending")})})};
    adapter::GuiListPublisher publisher;
    std::string message;
    Require(publisher.Bind({asset}, message), "tree view Bind failed: " + message);
    Require(publisher.Publish(data, message), "tree view publication failed: " + message);
    const auto full = *data.FindList("tree");
    Check(ListIds(&full) == std::vector<std::uint64_t>({1, 5, 6, 2, 4, 3, 7}),
        "tree is not sorted DFS preorder or lost orphan roots");
    const std::vector<std::int64_t> depths{0, 1, 2, 1, 2, 0, 0};
    for (std::size_t index = 0; index < full.items.size() && index < depths.size(); ++index)
        Check(full.items[index].Find("depth")
                && *full.items[index].Find("depth") == gui::GuiDataValue(depths[index]),
            "tree row depth is wrong");
    gui::GuiListModel folded;
    folded.items = {ListRow(5)};
    data.SetList("folded", folded);
    Require(publisher.Publish(data, message), "folded branch publication failed");
    Check(ListIds(data.FindList("tree")) == std::vector<std::uint64_t>({1, 5, 2, 4, 3, 7}),
        "folding a branch hid its parent or an unrelated sibling");
    folded.items = {ListRow(1)};
    data.SetList("folded", folded);
    Require(publisher.Publish(data, message), "folded root publication failed");
    Check(ListIds(data.FindList("tree")) == std::vector<std::uint64_t>({1, 3, 7}), "folding a root changed root identities");
    data.RemoveList("folded");
    Require(publisher.Publish(data, message), "unfolded tree publication failed");
    Check(*data.FindList("tree") == full && *data.FindList("tree.source") == source,
        "unfolding failed to restore row identity or mutated the source");
    auto cyclic = source;
    cyclic.items.push_back(ListRow(8, {{"parent", std::int64_t{9}}}));
    cyclic.items.push_back(ListRow(9, {{"parent", std::int64_t{8}}}));
    data.SetList("tree.source", cyclic);
    for (const bool fold : {false, true})
    {
        if (fold) data.SetList("folded", folded);
        Check(!publisher.Publish(data, message) && !message.empty(),
            fold ? "folding bypassed detection of a cyclic tree component" : "disconnected tree cycle was accepted");
    }
    data.RemoveList("folded");
    cyclic = source;
    cyclic.items.push_back(ListRow(8, {{"parent", std::int64_t{8}}}));
    data.SetList("tree.source", cyclic);
    Check(!publisher.Publish(data, message), "self-parent tree cycle was accepted");
    gui::GuiListModel deep;
    for (std::uint64_t id = 1; id <= 1025; ++id)
        deep.items.push_back(ListRow(id, {{"parent", static_cast<std::int64_t>(id - 1)}}));
    std::reverse(deep.items.begin(), deep.items.end());
    data.SetList("tree.source", deep);
    Require(publisher.Publish(data, message), "depth 1024 tree was rejected: " + message);
    const auto* deepest = data.FindList("tree");
    Require(deepest && deepest->items.size() == 1025, "deep tree was truncated");
    Check(deepest->items.front().id == 1 && deepest->items.back().id == 1025
            && deepest->items.back().Find("depth")
            && *deepest->items.back().Find("depth") == gui::GuiDataValue(std::int64_t{1024}),
        "explicit tree stack changed the boundary depth or identities");
    deep.items.push_back(ListRow(1026, {{"parent", std::int64_t{1025}}}));
    data.SetList("tree.source", deep);
    Check(!publisher.Publish(data, message) && !data.FindList("tree") && !data.ResolveBool("tree.available")
            && data.FindList("tree.source") && *data.FindList("tree.source") == deep,
        "tree depth 1025 retained stale output, partially published or changed its source");
}

void CheckResourcePublication()
{
    Asset asset;
    asset.kind = "gui_resource_binding";
    asset.content = {
        Block("resource", {Property("name", "icon"),
            Block("candidate", {Property("kind", "texture"), Property("source", "theme"), Property("prefix", "tex/"), Property("suffix", ".dds")}),
            Block("candidate", {Property("kind", "sprite"), Property("value", "fallback")}),
            Block("candidate", {Property("kind", "texture"), Property("value", "never")})}),
        Block("resource", {Property("name", "icon"), Property("list", "rows"),
            Block("candidate", {Property("kind", "texture"), Property("source", "icon_name"), Property("prefix", "tex/"), Property("suffix", ".dds")}),
            Block("candidate", {Property("kind", "sprite"), Property("source", "fallback")})})};
    adapter::GuiResourcePublisher publisher;
    std::string message;
    Require(publisher.Bind({asset}, message), "resource Bind failed: " + message);
    gui::GuiDataRegistry data;
    data.Set("theme", "missing");
    data.Set("icon_name", "alpha");
    data.Set("icon_name.available", false);
    gui::GuiListModel rows;
    rows.items = {ListRow(31, {{"icon_name", std::string("alpha")}}),
        ListRow(17, {{"icon_name", std::string("absent")}, {"fallback", std::string("second")}}),
        ListRow(29, {{"icon_name", std::string("alpha")}}),
        ListRow(47, {{"icon_name", std::string("alpha")}, {"icon_name.available", false}, {"icon", std::string("stale")}}),
        ListRow(53, {}), ListRow(59, {{"icon_name.available", true}})};
    rows.revision = 8;
    data.SetList("rows", rows);
    using Resource = std::pair<std::string, std::string>;
    std::map<Resource, std::string> resources{{{"sprite", "fallback"}, "resolved/fallback"},
        {{"texture", "tex/alpha.dds"}, "resolved/alpha"}, {{"sprite", "second"}, "resolved/second"}};
    std::vector<Resource> calls;
    const adapter::GuiResourcePublisher::Resolver resolve = [&](const std::string& kind, const std::string& name) -> std::optional<std::string> {
        calls.emplace_back(kind, name);
        const auto found = resources.find({kind, name});
        return found == resources.end() ? std::nullopt : std::optional<std::string>(found->second);
    };
    publisher.Publish(data, resolve);
    Check(data.ResolveText("icon") == "resolved/fallback" && data.ResolveBool("icon.available"),
        "resource fallback did not publish the first existing candidate");
    Check(calls.size() >= 2 && calls[0] == Resource("texture", "tex/missing.dds")
            && calls[1] == Resource("sprite", "fallback")
            && std::find(calls.begin(), calls.end(), Resource("texture", "never")) == calls.end(),
        "resource candidates ignored declared order, kind, affixes or first-match short circuit");
    const auto* published = data.FindList("rows");
    Require(published && published->items.size() == rows.items.size(), "resource publisher lost list rows");
    Check(published->items[2].Find("icon.available") && gui::GuiDataValueToBool(*published->items[2].Find("icon.available"))
            && !published->items[4].Find("icon") && !published->items[5].Find("icon"),
        "row resource mixed a local source or availability flag with the global scope");
    Check(ListIds(published) == ListIds(&rows) && published->items[0].Find("icon")
            && *published->items[0].Find("icon") == gui::GuiDataValue(std::string("resolved/alpha"))
            && published->items[1].Find("icon")
            && *published->items[1].Find("icon") == gui::GuiDataValue(std::string("resolved/second"))
            && !published->items[3].Find("icon") && published->items[3].Find("icon.available")
            && !gui::GuiDataValueToBool(*published->items[3].Find("icon.available")),
        "row resource fallback changed stable identity or retained an unavailable icon");
    Check(std::count(calls.begin(), calls.end(), Resource("texture", "tex/alpha.dds")) == 1,
        "resource resolver did not reuse identical candidates within a publication");
    const auto revision = published->revision;
    publisher.Publish(data, resolve);
    Check(data.FindList("rows")->revision == revision, "unchanged resource publication bumped row revision");
    data.Set("icon_name.available", true);
    publisher.Publish(data, resolve);
    published = data.FindList("rows");
    Require(published && published->items.size() == rows.items.size(), "resource fallback lost list rows");
    Check(!published->items[3].Find("icon") && published->items[4].Find("icon")
            && *published->items[4].Find("icon") == gui::GuiDataValue(std::string("resolved/alpha"))
            && !published->items[5].Find("icon"),
        "global resource fallback did not respect row-local resource ownership");
    auto reordered = *data.FindList("rows");
    std::reverse(reordered.items.begin(), reordered.items.end());
    data.SetList("rows", reordered);
    publisher.Publish(data, resolve);
    Check(ListIds(data.FindList("rows")) == ListIds(&reordered), "resource publication restored stale row order");
    resources.clear();
    publisher.Publish(data, resolve);
    Check(!data.Find("icon") && !data.ResolveBool("icon.available"), "missing resources retained a stale global path");
    for (const auto& row : data.FindList("rows")->items)
        Check(!row.Find("icon") && row.Find("icon.available") && !gui::GuiDataValueToBool(*row.Find("icon.available")),
            "missing resource retained a stale row path");
    data.Set("icon", "stale");
    publisher.Publish(data, {});
    Check(!data.Find("icon") && !data.ResolveBool("icon.available"), "missing resolver retained a stale path");
    data.RemoveList("rows");
    publisher.Publish(data, resolve);
    Check(!data.FindList("rows"), "resource publication fabricated a missing list");
}

void CheckQueryDependencyOrder(Fixture& fixture)
{
    const auto constant = [](MechanismValue value) {
        QueryBindingDefinition query;
        query.subject = QuerySubjectKind::World;
        query.terminal = QueryTerminalKind::Expression;
        query.expression.emplace();
        query.expression->root = 0;
        query.expression->nodes.emplace_back();
        query.expression->nodes.front().constant = std::move(value);
        return query;
    };
    const auto input = [&](const std::string& name, const std::string& source,
                           MechanismValueKind kind, bool list = false) {
        auto query = constant(MechanismValue{});
        auto parameter = Field("value", kind);
        parameter.required = true;
        query.inputs.push_back(parameter);
        auto& node = query.expression->nodes.front();
        node.kind = AlgorithmSemanticExpressionKind::InputParameter;
        node.fieldName = "value";
        if (list)
        {
            AlgorithmSemanticExpression collection = *query.expression;
            node = {};
            node.kind = AlgorithmSemanticExpressionKind::Aggregate;
            node.aggregate = std::make_shared<AlgorithmSemanticAggregate>();
            node.aggregate->scope.root = AlgorithmSemanticScopeRootKind::Collection;
            node.aggregate->scope.collection = std::move(collection);
            node.aggregate->reducer = AlgorithmReduce::Count;
        }
        auto asset = Binding(name, "", std::move(query));
        asset.content.push_back(Block("input", {Property("query", name), Property("name", "value"),
            Property(list ? "list" : "data", source)}));
        return asset;
    };
    const auto producerQuery = constant(MechanismValue(std::int64_t{42}));
    const auto producer = Binding("producer.value", "", producerQuery);
    auto projected = Binding("producer.object", "", constant(MechanismValue(MechanismValue::Object{
        {"amount", MechanismValue(std::int64_t{17})}})));
    projected.content.push_back(Block("projection", {Property("query", "producer.object"),
        Block("field", {Property("name", "amount"), Property("path", "amount")})}));
    auto duplicate = input("consumer.duplicate", "producer.value", MechanismValueKind::Integer);
    auto second = Field("second", MechanismValueKind::Integer);
    second.required = true;
    duplicate.queries.front().binding.inputs.push_back(second);
    duplicate.content.push_back(Block("input", {Property("name", "second"), Property("data", "producer.value")}));
    const std::vector<Asset> assets{
        input("consumer.final", "consumer.copy", MechanismValueKind::Integer),
        input("consumer.copy", "PRODUCER.VALUE", MechanismValueKind::Integer),
        input("consumer.field", "producer.object.amount", MechanismValueKind::Integer),
        input("consumer.status", "producer.value.status", MechanismValueKind::String),
        input("consumer.available", "producer.value.available", MechanismValueKind::Boolean),
        input("consumer.message", "producer.value.message", MechanismValueKind::String),
        input("consumer.rows", "producer.rows", MechanismValueKind::List, true),
        input("consumer.external", "draft.amount", MechanismValueKind::Integer),
        input("consumer.external_rows", "draft.rows", MechanismValueKind::List, true),
        input("consumer.external_prefix", "producer.value.draft", MechanismValueKind::Integer),
        duplicate, projected, Binding("producer.rows", "player", fixture.Neighbours()), producer};
    adapter::GuiQueryPublisher publisher;
    gui::GuiDataRegistry data;
    data.Set("draft.amount", 73);
    data.Set("producer.value.draft", 19);
    gui::GuiListModel draft;
    draft.items.push_back({81, "external", {{"amount", std::int64_t{7}}}});
    data.SetList("draft.rows", draft);
    Bind(publisher, fixture, assets);
    for (int iteration = 0; iteration < 2; ++iteration)
    {
        data.Set("producer.value", -1);
        data.Set("producer.object.amount", -1);
        Publish(publisher, fixture, {{"player", fixture.Subject(0)}}, data);
        Check(data.ResolveNumber("consumer.final") == 42 && data.ResolveNumber("consumer.copy") == 42
                && data.ResolveNumber("consumer.field") == 17 && data.ResolveNumber("consumer.duplicate") == 42,
            "out-of-order Query consumers read stale or unpublished producer values");
        Check(data.ResolveText("consumer.status") == "ok" && data.ResolveBool("consumer.available")
                && data.ResolveText("consumer.message").empty() && data.ResolveBool("consumer.message.available"),
            "Query dependency order omitted producer metadata outputs");
        Check(data.ResolveNumber("consumer.rows") == 2 && data.ResolveNumber("consumer.external") == 73
                && data.ResolveNumber("consumer.external_rows") == 1 && data.ResolveNumber("consumer.external_prefix") == 19
                && data.FindList("draft.rows") && *data.FindList("draft.rows") == draft,
            "Query dependency order omitted list producers or captured external draft inputs");
    }
    std::string message;
    const auto previousSize = publisher.Results().size();
    Check(!publisher.Bind({input("cycle.first", "cycle.second", MechanismValueKind::Integer),
            input("cycle.second", "cycle.first", MechanismValueKind::Integer)}, fixture.catalog, message)
            && message.find("cycle") != std::string::npos && publisher.Results().size() == previousSize,
        "Query dependency cycle was accepted or discarded the previous program");
    Check(!publisher.Bind({input("self", "self.available", MechanismValueKind::Boolean)}, fixture.catalog, message),
        "Query metadata self-dependency was accepted");
    auto projectedCycle = input("projected", "projected.amount", MechanismValueKind::Object);
    projectedCycle.content.push_back(Block("projection", {Property("query", "projected"),
        Block("field", {Property("name", "amount"), Property("path", "amount")})}));
    Check(!publisher.Bind({projectedCycle}, fixture.catalog, message), "projected field dependency cycle was accepted");
    Check(!publisher.Bind({input("list_cycle", "list_cycle", MechanismValueKind::List, true)}, fixture.catalog, message),
        "Query list self-dependency was accepted");
    Publish(publisher, fixture, {{"player", fixture.Subject(0)}}, data);
    Check(data.ResolveNumber("consumer.final") == 42, "failed dependency Bind replaced the usable Query program");

    CompiledQueryBinding compiled;
    Require(CompileQueryBinding(producerQuery, fixture.catalog, compiled, message), "stable-order fixture did not compile");
    runtime::AlgorithmExecutionBudget measured(fixture.policy);
    Require(static_cast<bool>(runtime::EvaluateQueryBinding(compiled, fixture.runtime->Query(), fixture.catalog,
        {QuerySubjectKind::World, 0}, measured)), "stable-order fixture did not evaluate");
    auto limited = fixture.policy;
    limited.instructionBudget = static_cast<std::uint32_t>(measured.Report().instructionsConsumed);
    Bind(publisher, fixture, {input("blocked", "producer.value", MechanismValueKind::Integer),
        Binding("independent", "", producerQuery), producer});
    publisher.Publish(fixture.runtime->Query(), fixture.catalog, {}, data, limited);
    Check(publisher.Results().at("independent").status == Status::Ok
            && publisher.Results().at("producer.value").status == Status::BudgetExceeded,
        "stable topological order changed the order of ready Queries or reset their shared budget");
    const auto producerCost = limited.instructionBudget;
    limited.instructionBudget = 2 * producerCost;
    adapter::GuiQueryPublisher::BatchBudget batch(limited, producerCost, true);
    publisher.Publish(fixture.runtime->Query(), fixture.catalog, {}, data, batch);
    Check(publisher.Results().at("independent").status == Status::Ok
            && publisher.Results().at("producer.value").status == Status::Ok
            && publisher.Results().at("blocked").status == Status::BudgetExceeded
            && batch.FirstFailure().find("blocked:") == 0,
        "a typed dependency replenished its consumer's batch or lost the actual first failure");
}

void CheckTypedQueryDependencies(const Fixture& fixture)
{
    const auto constant = [](MechanismValue value) {
        QueryBindingDefinition query;
        query.subject = QuerySubjectKind::World;
        query.terminal = QueryTerminalKind::Expression;
        query.expression = Constant(std::move(value));
        return query;
    };
    const auto consumer = [&](const std::string& name, const std::string& source, MechanismValueKind kind, bool list) {
        auto query = constant(MechanismValue{});
        auto input = Field("incoming", kind);
        input.required = true;
        if (kind == MechanismValueKind::Reference)
        {
            input.referenceKind = MechanismReferenceKind::Entity;
            input.referenceType = fixture.nodeType.value;
        }
        query.inputs.push_back(input);
        query.expression->nodes.front().kind = AlgorithmSemanticExpressionKind::InputParameter;
        query.expression->nodes.front().fieldName = "incoming";
        auto asset = Binding(name, "", query);
        asset.content.push_back(Block("input", {Property("name", "incoming"), Property(list ? "list" : "data", source)}));
        return asset;
    };
    const MechanismValue target(MechanismReference{MechanismReferenceKind::Entity, fixture.nodeType.value, fixture.nodes[1].value});
    const MechanismValue record(MechanismValue::Object{{"target", target}, {"amount", MechanismValue(std::int64_t{13})},
        {"children", MechanismValue(MechanismValue::List{target, MechanismValue("kept")})}});
    const auto row = [&](std::int64_t id) {
        return MechanismValue(MechanismValue::Object{{"id", MechanismValue(id)}, {"target", target}, {"record", record}});
    };
    auto producer = Binding("producer.typed", "", constant(MechanismValue(MechanismValue::List{row(41), row(83)})));
    producer.content.push_back(Block("projection", {Property("query", "producer.typed"), Property("rows", "list"), Property("row_key", "id"),
        Block("field", {Property("name", "alias.target"), Property("path", "target")}),
        Block("field", {Property("name", "alias.object"), Property("path", "record")}),
        Block("field", {Property("name", "alias.amount"), Property("path", "record/amount")})}));
    auto middle = consumer("consumer.rows", " PRODUCER.TYPED ", MechanismValueKind::List, true);
    middle.content.push_back(Block("projection", {Property("query", "consumer.rows"), Property("rows", "list"), Property("row_key", "id")}));
    auto last = consumer("consumer.last", "consumer.rows", MechanismValueKind::List, true);
    last.content.push_back(Block("projection", {Property("query", "consumer.last"), Property("rows", "list"), Property("row_key", "id"),
        Block("field", {Property("name", "amount"), Property("path", "alias.amount")}),
        Block("field", {Property("name", "nested"), Property("path", "alias.object")})}));
    auto summary = Binding("producer.object", "", constant(record));
    summary.content.push_back(Block("projection", {Property("query", "producer.object"),
        Block("field", {Property("name", "selected"), Property("path", "target")}),
        Block("field", {Property("name", "nested"), Property("path", "children")})}));
    std::vector<Asset> assets{last, middle,
        consumer("consumer.reference", "producer.object.selected", MechanismValueKind::Reference, false),
        consumer("consumer.object", "producer.object", MechanismValueKind::Object, false),
        consumer("consumer.nested", "producer.object.nested", MechanismValueKind::List, false),
        consumer("consumer.external", "draft.rows", MechanismValueKind::List, true), producer, summary};
    adapter::GuiQueryPublisher publisher;
    gui::GuiDataRegistry data;
    gui::GuiListModel draft;
    draft.items = {ListRow(9, {{"target", std::string("unchanged local text")}, {"id", std::int64_t{9}}})};
    data.SetList("draft.rows", draft);
    Bind(publisher, fixture, assets);
    Publish(publisher, fixture, {}, data);
    const auto* projectedTarget = publisher.FindValue("consumer.rows", 41, "alias.target");
    const auto* projectedObject = publisher.FindValue("consumer.rows", 83, "alias.object");
    const auto* projectedKey = publisher.FindValue("consumer.last", 41, "id");
    Check(projectedTarget && *projectedTarget == target && projectedObject && *projectedObject == record
            && projectedKey && *projectedKey == MechanismValue(std::int64_t{41})
            && ListIds(data.FindList("consumer.rows")) == std::vector<std::uint64_t>({41, 83})
            && ListIds(data.FindList("consumer.last")) == std::vector<std::uint64_t>({41, 83}),
        "typed list dependency lost Reference/Object, projection aliases or source row_key identity");
    const auto* forwardedReference = publisher.FindValue("consumer.reference");
    const auto* forwardedObject = publisher.FindValue("consumer.object");
    const auto* forwardedList = publisher.FindValue("consumer.nested");
    Check(forwardedReference && *forwardedReference == target && forwardedObject && *forwardedObject == record
            && forwardedList && *forwardedList == std::get<MechanismValue::Object>(record.data).at("children"),
        "typed scalar dependency rebuilt a Reference, Object or nested List from GUI display values");
    Check(data.ResolveText("producer.object.selected") == std::to_string(fixture.nodes[1].value)
            && data.FindList("producer.typed") && data.FindList("producer.typed")->items.front().Find("alias.object")
            && std::holds_alternative<std::monostate>(*data.FindList("producer.typed")->items.front().Find("alias.object")),
        "typed forwarding leaked Kernel values into the GUI scalar model");
    const auto* external = publisher.FindValue("consumer.external");
    const auto* externalRows = external ? std::get_if<MechanismValue::List>(&external->data) : nullptr;
    Check(externalRows && externalRows->size() == 1
            && std::get<MechanismValue::Object>(externalRows->front().data).at("target") == MechanismValue("unchanged local text")
            && *data.FindList("draft.rows") == draft,
        "typed Query forwarding changed external local draft conversion");
    Publish(publisher, fixture, {}, data);
    Check(publisher.FindValue("consumer.rows", 41, "alias.target")
            && *publisher.FindValue("consumer.rows", 41, "alias.target") == target,
        "typed dependencies retained dangling values between publications");
    auto broken = producer;
    broken.content.front().children.back() = Block("field", {Property("name", "alias.amount"), Property("path", "absent")});
    assets[assets.size() - 2] = broken;
    Bind(publisher, fixture, assets);
    Publish(publisher, fixture, {}, data);
    Check(publisher.Results().at("producer.typed").status == Status::Fault
            && publisher.Results().at("consumer.rows").status == Status::Fault
            && !data.FindList("consumer.rows") && !publisher.FindValue("consumer.rows", 41)
            && publisher.FindValue("consumer.object"),
        "failed typed producer fell back to stale GUI rows or poisoned independent Queries");
    assets[assets.size() - 2] = producer;
    Bind(publisher, fixture, assets);
    auto limited = fixture.policy;
    limited.instructionBudget = 1;
    publisher.Publish(fixture.runtime->Query(), fixture.catalog, {}, data, limited);
    Check(publisher.Results().at("consumer.rows").status == Status::BudgetExceeded
            && !data.FindList("consumer.rows"), "typed Query dependencies reset the shared instruction budget");
}

void CheckDefinitionSourceProjection(const Fixture& fixture)
{
    const auto reference = MakeStaticDefinitionReference(fixture.staticType, fixture.staticId);
    const auto record = [&](std::int64_t identity, MechanismValue target) {
        return MechanismValue(MechanismValue::Object{{"id", MechanismValue(identity)}, {"reference", std::move(target)}});
    };
    const auto asset = [&](const std::string& name, MechanismValue value, bool list) {
        QueryBindingDefinition query;
        query.subject = QuerySubjectKind::World;
        query.terminal = QueryTerminalKind::Expression;
        query.expression = Constant(std::move(value));
        query.declaration = Span(85);
        auto output = Binding(name, "", query);
        auto projection = Block("projection", {
            Block("field", {Property("name", "where"), Property("path", "reference"), Property("definition_source", "virtual_path")}),
            Block("field", {Property("name", "line"), Property("path", "reference"), Property("definition_source", "line")}),
            Block("field", {Property("name", "column"), Property("path", "reference"), Property("definition_source", "column")}),
            Block("field", {Property("name", "origin"), Property("path", "reference"), Property("definition_source", "source_name")}),
            Block("field", {Property("name", "reference"), Property("path", "reference")})});
        projection.children.push_back(Property("query", name));
        if (list)
        {
            projection.children.push_back(Property("rows", "list"));
            projection.children.push_back(Property("row_key", "id"));
        }
        output.content.push_back(std::move(projection));
        return output;
    };
    const auto scalar = asset("record", record(41, MechanismValue(reference)), false);
    const auto rows = asset("records", MechanismValue(MechanismValue::List{
        record(41, MechanismValue(reference)), record(83, MechanismValue(reference))}), true);
    adapter::GuiQueryPublisher publisher;
    gui::GuiDataRegistry data;
    Bind(publisher, fixture, {rows, scalar});
    const auto publish = [&] {
        const auto revision = fixture.world.Revision();
        publisher.Publish(fixture.runtime->Query(), fixture.catalog, {}, data, fixture.policy, {}, &fixture.staticDefinitions);
        Check(fixture.world.Revision() == revision, "Definition source projection changed the world");
    };
    publish();
    CheckStatus(publisher, data, "record", Status::Ok, "ok", scalar.queries.front().binding.declaration);
    Check(data.ResolveText("record.where") == "tests/gui_query_metadata.dstatic"
        && data.ResolveText("record.origin") == "gui_query_fixture"
        && data.Find("record.line") && *data.Find("record.line") == gui::GuiDataValue(std::int64_t{37})
        && data.Find("record.column") && *data.Find("record.column") == gui::GuiDataValue(std::int64_t{9}),
        "scalar Definition projection lost its source path/name or typed line/column");
    const auto* projectedRows = data.FindList("records");
    Require(projectedRows && projectedRows->size() == 2, "Definition source projection lost rows");
    Check(ListIds(projectedRows) == std::vector<std::uint64_t>({41, 83}), "Definition source projection changed stable row identities");
    for (const auto& row : projectedRows->items)
        Check(row.Find("where") && *row.Find("where") == gui::GuiDataValue(std::string("tests/gui_query_metadata.dstatic"))
            && row.Find("line") && *row.Find("line") == gui::GuiDataValue(std::int64_t{37})
            && row.Find("column") && *row.Find("column") == gui::GuiDataValue(std::int64_t{9})
            && row.Find("origin") && *row.Find("origin") == gui::GuiDataValue(std::string("gui_query_fixture")),
            "row Definition source projection did not retain scalar metadata types");
    const auto* retained = publisher.FindValue("records", 41, "reference");
    Check(retained && *retained == MechanismValue(reference), "Definition metadata projection replaced its typed Reference");
    Publish(publisher, fixture, {}, data);
    CheckStatus(publisher, data, "record", Status::Fault, "fault", scalar.queries.front().binding.declaration);
    CheckStatus(publisher, data, "records", Status::Fault, "fault", rows.queries.front().binding.declaration);
    CheckCacheUse(publisher, "record", true);
    CheckCacheUse(publisher, "records", true);
    Check(!data.Find("record.where") && !data.Find("record.line") && !data.FindList("records"),
        "missing Definition registry retained metadata or published a partial collection");
    publish();
    CheckCacheUse(publisher, "record", true);
    CheckCacheUse(publisher, "records", true);
    Check(data.ResolveText("record.where") == "tests/gui_query_metadata.dstatic" && data.FindList("records"),
        "cache retained a projection failure instead of its read-only evaluation");
    for (const auto& invalid : std::vector<MechanismValue>{MechanismValue(std::int64_t{1}), MechanismValue{},
        MechanismValue(MechanismReference{MechanismReferenceKind::Entity, fixture.nodeType.value, fixture.nodes[0].value}),
        MechanismValue(MechanismReference{MechanismReferenceKind::StaticDefinition, fixture.nodeType.value, fixture.staticId.value}),
        MechanismValue(MakeStaticDefinitionReference(fixture.staticType,
            StableStaticDefinitionId(fixture.staticType, "dillen.test.gui_query.absent")))})
    {
        const auto invalidScalar = asset("record", record(41, invalid), false);
        const auto invalidRows = asset("records", MechanismValue(MechanismValue::List{
            record(41, MechanismValue(reference)), record(83, invalid)}), true);
        Bind(publisher, fixture, {invalidScalar, invalidRows});
        publish();
        CheckStatus(publisher, data, "record", Status::Fault, "fault", invalidScalar.queries.front().binding.declaration);
        CheckStatus(publisher, data, "records", Status::Fault, "fault", invalidRows.queries.front().binding.declaration);
        Check(!data.Find("record.where") && !data.FindList("records") && !publisher.FindValue("records", 41, "reference"),
            "invalid Definition target fabricated metadata or exposed a partially projected row");
    }
    auto invalidSource = scalar;
    invalidSource.content.front().children.front().children.back().value = "unknown";
    std::string message;
    Check(!publisher.Bind({invalidSource}, fixture.catalog, message), "unknown Definition source selector was accepted");
    auto missingQuery = scalar;
    auto& properties = missingQuery.content.front().children;
    properties.erase(std::remove_if(properties.begin(), properties.end(), [](const auto& property) {
        return property.key == "query";
    }), properties.end());
    const bool accepted = publisher.Bind({missingQuery}, fixture.catalog, message);
    Check(!accepted && message.find("projection names an undeclared Query") != std::string::npos,
        "projection silently inferred a Query instead of diagnosing its missing explicit query name");
}

void CheckStringRowIdentity(const Fixture& fixture)
{
    QueryBindingDefinition query;
    query.subject = QuerySubjectKind::World;
    query.terminal = QueryTerminalKind::Expression;
    query.declaration = Span(80);
    auto parameter = Field("entries", MechanismValueKind::List);
    parameter.required = true;
    query.inputs.push_back(parameter);
    query.expression = Constant(MechanismValue{});
    query.expression->nodes.front().kind = AlgorithmSemanticExpressionKind::InputParameter;
    query.expression->nodes.front().fieldName = "entries";
    const auto asset = [&](const std::string& name) {
        auto output = Binding(name, "", query);
        output.content.push_back(Block("projection", {Property("query", name), Property("rows", "list"), Property("row_key", "key")}));
        return output;
    };
    adapter::GuiQueryPublisher publisher;
    gui::GuiDataRegistry data;
    Bind(publisher, fixture, {asset("named.rows"), asset("other.rows")});
    const auto row = [](MechanismValue key) {
        return MechanismValue(MechanismValue::Object{{"key", std::move(key)}, {"amount", MechanismValue(std::int64_t{7})}});
    };
    const MechanismReference reference{MechanismReferenceKind::Entity, fixture.nodeType.value, 9007199254740997ULL};
    const MechanismValue::List values{row(MechanismValue("alpha")), row(MechanismValue("Alpha")),
        row(MechanismValue(" alpha ")), row(MechanismValue("17")), row(MechanismValue(std::int64_t{17})),
        row(MechanismValue(reference)), row(MechanismValue(std::string{}))};
    const auto publish = [&](const MechanismValue::List& entries) {
        publisher.Publish(fixture.runtime->Query(), fixture.catalog, {}, data, fixture.policy,
            {{"entries", MechanismValue(entries)}});
    };
    publish(values);
    CheckStatus(publisher, data, "named.rows", Status::Ok, "ok", query.declaration);
    const auto* list = data.FindList("named.rows");
    Require(list && list->items.size() == values.size(), "String row keys did not publish stable rows");
    const auto identities = ListIds(list);
    Check(identities.front() == 5213519257929313284ULL
            && data.FindList("other.rows") && data.FindList("other.rows")->items.front().id == 6314379024357221839ULL,
        "String row identity changed its central hash domain, query framing or raw key contract");
    Check(identities[0] != identities[1] && identities[0] != identities[2] && identities[3] != identities[4]
            && identities[4] == 17 && identities[5] == reference.value && identities[6] != 0,
        "String row identity normalized raw keys or changed Integer/Reference identities");
    for (std::size_t index = 0; index < values.size(); ++index)
    {
        const auto* selected = publisher.FindValue("named.rows", identities[index]);
        Check(selected && *selected == values[index], "String row identity detached row action lookup from its source value");
    }
    const auto revision = list->revision;
    publish(values);
    Check(data.FindList("named.rows")->revision == revision, "unchanged String row keys advanced the list revision");
    MechanismValue::List reversed;
    reversed.reserve(values.size());
    for (std::size_t index = values.size(); index > 0; --index) reversed.push_back(values[index - 1]);
    publish(reversed);
    auto reversedIds = identities;
    std::reverse(reversedIds.begin(), reversedIds.end());
    Check(ListIds(data.FindList("named.rows")) == reversedIds, "String row identities depended on ordinal or input order");
    adapter::GuiQueryPublisher fresh;
    gui::GuiDataRegistry freshData;
    Bind(fresh, fixture, {asset("named.rows")});
    fresh.Publish(fixture.runtime->Query(), fixture.catalog, {}, freshData, fixture.policy,
        {{"entries", MechanismValue(values)}});
    Check(ListIds(freshData.FindList("named.rows")) == identities, "String row identities depended on publisher lifetime");
    const auto reject = [&](MechanismValue::List invalid, const std::string& reason) {
        publish(invalid);
        CheckStatus(publisher, data, "named.rows", Status::Fault, "fault", query.declaration);
        Check(!data.FindList("named.rows") && !publisher.FindValue("named.rows", identities.front())
                && !publisher.Results().at("named.rows").message.empty(), reason);
    };
    reject({values.front(), values.front()}, "duplicate String row keys retained partial or stale rows");
    Check(publisher.Results().at("named.rows").message.find("stable identity") != std::string::npos,
        "duplicate String row key had no identity diagnostic");
    reject({values.front(), row(MechanismValue(static_cast<std::int64_t>(identities.front())))},
        "String/Integer identity collision was accepted");
    auto colliding = reference;
    colliding.value = identities.front();
    reject({values.front(), row(MechanismValue(colliding))}, "String/Reference identity collision was accepted");
    for (const auto& invalid : {MechanismValue{}, MechanismValue(std::int64_t{0}), MechanismValue(std::int64_t{-1}),
        MechanismValue(1.0), MechanismValue(true), MechanismValue(MechanismReference{})})
        reject({values.front(), row(invalid)}, "invalid row key silently acquired a positional identity");
    reject({values.front(), MechanismValue(MechanismValue::Object{})}, "missing row key silently acquired an identity");
    publish(values);
    Check(ListIds(data.FindList("named.rows")) == identities, "identity rejection poisoned subsequent valid rows");
    Bind(publisher, fixture, {asset("a")});
    publish({row(MechanismValue("bc"))});
    const auto* first = data.FindList("a");
    Require(first && first->items.size() == 1, "framed String identity fixture failed");
    const auto firstId = first->items.front().id;
    Bind(publisher, fixture, {asset("ab")});
    publish({row(MechanismValue("c"))});
    const auto* second = data.FindList("ab");
    Check(second && second->items.size() == 1 && second->items.front().id != firstId,
        "String identity failed to frame query and key boundaries");
    auto grouped = query;
    grouped.inputs.front().kind = MechanismValueKind::Object;
    grouped.terminal = QueryTerminalKind::ScopeValue;
    grouped.cardinality = QueryCardinality::Many;
    AlgorithmSemanticScope members;
    members.root = AlgorithmSemanticScopeRootKind::Collection;
    members.collection = *grouped.expression;
    grouped.expression.reset();
    grouped.scopes = {members};
    auto objectAsset = Binding("object.rows", "", grouped);
    objectAsset.content.push_back(Block("projection", {Property("query", "object.rows"), Property("row_key", "key")}));
    Bind(publisher, fixture, {objectAsset});
    publisher.Publish(fixture.runtime->Query(), fixture.catalog, {}, data, fixture.policy,
        {{"entries", MechanismValue(MechanismValue::Object{
            {"group.alpha", MechanismValue(std::int64_t{3})}, {"group.beta", MechanismValue(std::int64_t{5})}})}});
    const auto* groups = data.FindList("object.rows");
    Require(groups && groups->items.size() == 2, "Object member keys did not become stable String rows");
    const auto* groupKey = publisher.FindValue("object.rows", groups->items.front().id, "key");
    const auto* groupValue = publisher.FindValue("object.rows", groups->items.front().id, "value");
    Check(groupKey && *groupKey == MechanismValue("group.alpha") && groupValue && *groupValue == MechanismValue(std::int64_t{3}),
        "Object member String identity lost its raw key or value");
}

void CheckGuiNumericConditions()
{
    gui::GuiDataRegistry data;
    const auto minimum = std::numeric_limits<std::int64_t>::min();
    const auto maximum = std::numeric_limits<std::int64_t>::max();
    constexpr double limit = 9223372036854775808.0;
    struct Comparison
    {
        gui::GuiDataValue left, right;
        int order;
    };
    const std::vector<Comparison> comparisons{
        {std::int64_t{9007199254740993LL}, 9007199254740992.0, 1},
        {std::int64_t{-9007199254740993LL}, -9007199254740992.0, -1},
        {maximum, limit, -1}, {minimum, -limit, 0}, {minimum + 1, -limit, 1},
        {maximum, std::nextafter(limit, 0.0), 1},
        {minimum, std::nextafter(-limit, -std::numeric_limits<double>::infinity()), 1},
        {std::int64_t{1}, 1.5, -1}, {std::int64_t{-1}, -1.5, 1}, {std::int64_t{0}, -0.0, 0},
        {std::int64_t{0}, std::numeric_limits<double>::denorm_min(), -1},
        {1.25, 1.5, -1}, {maximum, maximum - 1, 1}};
    for (const auto& comparison : comparisons)
        for (const bool reverse : {false, true})
        {
            data.Set("left", reverse ? comparison.right : comparison.left);
            data.Set("right", reverse ? comparison.left : comparison.right);
            const auto order = reverse ? -comparison.order : comparison.order;
            Check(data.EvaluateCondition("left < right") == (order < 0)
                    && data.EvaluateCondition("left <= right") == (order <= 0)
                    && data.EvaluateCondition("left > right") == (order > 0)
                    && data.EvaluateCondition("left >= right") == (order >= 0),
                "relational condition rounded an Integer, overflowed a mixed comparison or lost a fraction");
        }
    data.Set("left", std::int64_t{9007199254740993LL});
    Check(data.EvaluateCondition("left > 9007199254740992.0")
            && !data.EvaluateCondition("left > +9007199254740993")
            && data.EvaluateCondition("left <= +9007199254740993"),
        "numeric literals lost decimal or explicitly signed Integer precision");
    data.Set("left", maximum);
    Check(data.EvaluateCondition("left < 9223372036854775808"), "out-of-int64 literal crossed its exact double boundary");
    data.Set("left", std::int64_t{2});
    for (const std::string expression : {"left > 2tail", "left < missing", "missing <= 0", "left >= +-2", "left < nan", "left > inf"})
        Check(!data.EvaluateCondition(expression), "invalid or missing numeric operand was accepted: " + expression);
    for (const gui::GuiDataValue& invalid : {gui::GuiDataValue{}, gui::GuiDataValue(true), gui::GuiDataValue(std::string("3")),
        gui::GuiDataValue(std::numeric_limits<double>::quiet_NaN()), gui::GuiDataValue(std::numeric_limits<double>::infinity())})
    {
        data.Set("right", invalid);
        Check(!data.EvaluateCondition("left < right") && !data.EvaluateCondition("left <= right")
                && !data.EvaluateCondition("left > right") && !data.EvaluateCondition("left >= right")
                && !data.EvaluateCondition("right < left") && !data.EvaluateCondition("right >= left"),
            "relational condition converted a nonnumeric or nonfinite operand to a number");
    }
    data.Set("label", "a>b");
    Check(data.EvaluateCondition("label == \"a>b\"") && !data.EvaluateCondition("label != \"a>b\"")
            && data.EvaluateCondition("label == a>b"), "relational operators intercepted string equality");
    data.Set("label", "different");
    Check(data.EvaluateCondition("label != 'a>b'"), "relational operators intercepted string inequality");
    data.Set("label", "x>=y&&a<=b||c!=d");
    Check(data.EvaluateCondition("label == \"x>=y&&a<=b||c!=d\""), "quoted logical operators split a string comparison");
    data.Set("item.label", "a||b");
    std::vector<std::string> delegated;
    const auto outer = [&](std::string_view leaf) -> std::optional<bool> {
        if (leaf.rfind("item.", 0) == 0) return std::nullopt;
        delegated.emplace_back(leaf);
        return leaf == "panel.open";
    };
    Check(data.EvaluateCondition("item.label == 'a||b' && (panel.open || not_visited) && !panel.closed", outer)
            && delegated == std::vector<std::string>{"panel.open", "panel.closed"},
        "row and parent predicates must share quote handling, precedence and short circuiting");
    data.Set("label", R"(a\" > b)");
    Check(data.EvaluateCondition(R"(label == "a\" > b")"), "escaped quote exposed a literal relational operator");
    data.Set("label", "LiMiT");
    data.Set("limit", std::int64_t{999});
    Check(data.EvaluateCondition("label == limit") && !data.EvaluateCondition("label != LIMIT"),
        "string equality changed case normalization or interpreted its right literal as a data key");
    data.Set("left", std::int64_t{1});
    data.Set("right", std::int64_t{0});
    data.Set("enabled", true);
    data.Set("visible", false);
    Check(data.EvaluateCondition("(left > right)") && data.EvaluateCondition("((left > right))")
            && !data.EvaluateCondition("!(left > right)")
            && data.EvaluateCondition("visible || (enabled && left > right)")
            && data.EvaluateCondition("enabled && (visible || left > right)")
            && data.EvaluateCondition("(enabled || visible) && !(left <= right)")
            && !data.EvaluateCondition("(enabled) && (visible)"),
        "parentheses, negation or existing logical precedence changed relational conditions");
    data.Set("label", "(a>b)");
    Check(data.EvaluateCondition("(label == '(a>b)')") && data.EvaluateCondition("yes") && !data.EvaluateCondition("no"),
        "parenthesis scanning changed quoted text or Boolean literals");
}

void CheckTextRelationalSources()
{
    Asset asset;
    asset.kind = "gui_text_binding";
    asset.content = {
        Block("format", {Property("name", "display.range"), Property("source", "amount"),
            Block("variant", {Property("condition", "amount <= limit"), Property("text", "within")}),
            Block("variant", {Property("condition", "yes"), Property("text", "over")})}),
        Block("format", {Property("name", "display.literal"), Property("source", "amount"),
            Block("variant", {Property("condition", "amount < 1e1"), Property("text", "small")})}),
        Block("join", {Property("name", "display.rows"), Property("source_list", "rows"), Property("field", "title"),
            Property("condition", "amount <= limit"), Property("separator", "\n")})};
    adapter::GuiTextPublisher publisher;
    std::string message;
    Require(publisher.Bind({asset}, message), "right-hand condition dependency Bind failed: " + message);
    gui::GuiDataRegistry data;
    data.Set("amount", std::int64_t{3});
    data.Set("limit", std::int64_t{4});
    gui::GuiListModel rows;
    rows.items = {ListRow(41, {{"title", std::string("First")}, {"amount", std::int64_t{3}}, {"limit", std::int64_t{4}}}),
        ListRow(83, {{"title", std::string("Second")}, {"amount", std::int64_t{6}}, {"limit", std::int64_t{4}}})};
    data.SetList("rows", rows);
    publisher.Publish(data, {});
    Check(data.ResolveText("display.range") == "within" && data.ResolveText("display.literal") == "small"
            && data.ResolveText("display.rows") == "First", "field-to-field conditions or numeric literal dependencies failed");
    data.Set("limit.available", false);
    publisher.Publish(data, {});
    Check(data.ResolveText("display.range.status") == "missing" && data.ResolveText("display.literal.status") == "ok",
        "unavailable right-hand field selected a variant or a numeric literal became a source");
    data.Remove("limit.available");
    data.Remove("limit");
    publisher.Publish(data, {});
    Check(data.ResolveText("display.range.status") == "missing", "missing right-hand field selected a fallback variant");
    data.Set("limit", std::int64_t{999});
    rows.items.front().fields["limit.available"] = false;
    data.SetList("rows", rows);
    publisher.Publish(data, {});
    Check(data.ResolveText("display.rows.status") == "missing", "row join ignored an unavailable right-hand field");
    rows.items.front().fields.erase("limit.available");
    rows.items.front().fields.erase("limit");
    data.SetList("rows", rows);
    publisher.Publish(data, {});
    Check(data.ResolveText("display.rows.status") == "missing", "row condition used a global right-hand field");
    Asset forward;
    forward.kind = "gui_text_binding";
    forward.content = {Block("format", {Property("name", "first"), Property("source", "amount"),
        Block("variant", {Property("condition", "amount <= later"), Property("text", "wrong")})}),
        Block("text", {Property("name", "later"), Property("key", "LATER")})};
    Check(!publisher.Bind({forward}, message), "variant accepted a forward right-hand dependency");
    forward.content = {Block("join", {Property("name", "first"), Property("source_list", "rows"), Property("field", "title"),
        Property("condition", "amount <= later")}), Block("text", {Property("name", "later"), Property("list", "rows"), Property("key", "LATER")})};
    Check(!publisher.Bind({forward}, message), "row join accepted a forward right-hand dependency");
    forward.content = {Block("format", {Property("name", "first"), Property("source", "amount"),
        Block("variant", {Property("condition", "label == later>x"), Property("text", "matched")})}),
        Block("text", {Property("name", "later"), Property("key", "LATER")})};
    Require(publisher.Bind({forward}, message), "string equality RHS was treated as a data dependency");
    data.Set("label", "later>x");
    publisher.Publish(data, {});
    Check(data.ResolveText("first") == "matched", "string equality RHS acquired a relational dependency");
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

void CheckTextVariantsAndJoins()
{
    Asset asset;
    asset.kind = "gui_text_binding";
    asset.content = {
        Block("format", {Property("name", "display.value"), Property("source", "amount"),
            Property("precision", "2"), Property("rounding", "truncate"),
            Property("prefix", "base:"), Property("suffix", "%"),
            Block("variant", {Property("condition", "threshold <= 10"), Property("precision", "1"), Property("prefix", "first:")}),
            Block("variant", {Property("condition", "threshold == 12"), Property("prefix", ""), Property("suffix", "")}),
            Block("variant", {Property("condition", "threshold > 10"), Property("text", "99+"), Property("suffix", "")}),
            Block("variant", {Property("condition", "yes"), Property("text", "unreachable")})}),
        Block("text", {Property("name", "display.line"), Property("key", "LINE"),
            Block("token", {Property("name", "VALUE"), Property("source", "display.value")})}),
        Block("join", {Property("name", "display.combined"), Property("separator", "\n"),
            Block("part", {Property("source", "display.line")}), Block("part", {Property("source", "display.value")})}),
        Block("text", {Property("name", "display.wrapped"), Property("key", "WRAP"),
            Block("token", {Property("name", "JOIN"), Property("source", "display.combined")})}),
        Block("join", {Property("name", "display.styled"),
            Block("part", {Property("source", "display.combined")}), Block("part", {Property("source", "display.wrapped")})}),
        Block("format", {Property("name", "display.after"), Property("source", "amount"), Property("precision", "2"),
            Property("suffix", "!"), Block("variant", {Property("condition", "display.styled.available"), Property("prefix", "ready:")})}),
        Block("format", {Property("name", "display.empty"), Property("source", "amount"),
            Property("prefix", "<"), Property("suffix", ">"),
            Block("variant", {Property("condition", "yes"), Property("text", ""), Property("prefix", ""), Property("suffix", "")})})};
    adapter::GuiTextPublisher publisher;
    std::string message;
    Require(publisher.Bind({asset}, message), "variant/join bindings refused: " + message);
    gui::GuiDataRegistry data;
    data.Set("amount", 12.345);
    data.Set("threshold", 10);
    const adapter::GuiTextPublisher::Localizer localize = [](std::string_view key) -> std::optional<std::string> {
        if (key == "LINE") return "value=$VALUE$";
        if (key == "WRAP") return "<$JOIN$>";
        return std::nullopt;
    };
    publisher.Publish(data, localize);
    Check(data.ResolveText("display.value") == "first:12.3%", "first matching variant lost inherited precision or affixes");
    const std::string combined = "value=first:12.3%\nfirst:12.3%";
    Check(data.ResolveText("display.combined") == combined
            && data.ResolveText("display.styled") == combined + "<" + combined + ">"
            && data.ResolveBool("display.styled.available")
            && data.ResolveText("display.after") == "ready:12.35!",
        "format/text/join publication did not follow interleaved dependency order");
    Check(data.ResolveText("display.empty").empty() && data.ResolveBool("display.empty.available"),
        "explicit empty variant text or affixes were treated as omitted");
    data.Set("threshold", 12);
    publisher.Publish(data, localize);
    Check(data.ResolveText("display.value") == "12.34", "equality variant lost inherited precision or cleared affixes");
    data.Set("threshold", 100);
    publisher.Publish(data, localize);
    Check(data.ResolveText("display.value") == "base:99+", "explicit constant variant did not override numeric text only");
    data.Set("amount.available", false);
    publisher.Publish(data, localize);
    Check(data.ResolveText("display.value").empty() && data.ResolveText("display.value.status") == "missing"
            && data.ResolveText("display.styled").empty() && data.ResolveText("display.styled.status") == "missing",
        "constant variant or join fabricated a missing source or reused a prior frame");
    data.Set("amount.available", true);
    data.Remove("threshold");
    publisher.Publish(data, localize);
    Check(data.ResolveText("display.value.status") == "missing", "an unavailable condition selected a fallback variant");
    data.Set("threshold", 12);
    publisher.Publish(data, {});
    Check(data.ResolveText("display.value.status") == "ok" && data.ResolveText("display.combined.status") == "missing",
        "join concealed a missing localization segment");

    const auto reject = [&](std::vector<Node> content, const std::string& reason) {
        Asset invalid;
        invalid.kind = "gui_text_binding";
        invalid.content = std::move(content);
        Check(!publisher.Bind({invalid}, message) && !message.empty(), reason);
    };
    reject({Block("join", {Property("name", "first"), Block("part", {Property("source", "later")})}),
        Block("text", {Property("name", "later"), Property("key", "LINE")})}, "join accepted a forward text dependency");
    reject({Block("join", {Property("name", "first"), Block("part", {Property("source", "later")})}),
        Block("join", {Property("name", "later"), Block("part", {Property("source", "first")})})}, "join accepted a dependency cycle");
    reject({Block("join", {Property("name", "self"), Block("part", {Property("source", "self")})})}, "join accepted self-reference");
    reject({Block("format", {Property("name", "first"), Property("source", "amount"),
        Block("variant", {Property("condition", "later.available"), Property("text", "ready")})}),
        Block("join", {Property("name", "later"), Block("part", {Property("source", "first")})})},
        "variant accepted a forward condition dependency");
    reject({Block("text", {Property("name", "first"), Property("key", "LINE"),
        Block("token", {Property("name", "VALUE"), Property("source", "later")})}),
        Block("format", {Property("name", "later"), Property("source", "amount")})},
        "localized text accepted an unpublished format");
    reject({Block("join", {Property("name", "empty")})}, "join accepted no parts");
    reject({Block("join", {Property("name", "invalid"), Block("part", {Property("source", "amount"), Property("scale", "2")})})},
        "join accepted a business conversion");
    for (const auto& precision : {"", "-1", "13", "1.5"})
        reject({Block("format", {Property("name", "invalid"), Property("source", "amount"),
            Block("variant", {Property("condition", "yes"), Property("precision", precision)})})},
            "variant accepted invalid precision");
    reject({Block("format", {Property("name", "invalid"), Property("source", "amount"),
        Block("variant", {Property("condition", "yes"), Property("text", "a"), Property("text", "b")})})},
        "variant accepted a duplicate override");
    reject({Block("format", {Property("name", "invalid"), Property("source", "amount"),
        Block("variant", {Property("text", "99+")})})}, "variant accepted no condition");
    publisher.Publish(data, localize);
    Check(data.ResolveText("display.value") == "12.34" && data.ResolveBool("display.styled.available"),
        "failed text Bind discarded the previous publication program");
    Require(publisher.Bind({}, message), "empty text rebind refused");
    publisher.Publish(data, localize);
    Check(!data.Find("display.styled") && !data.Find("display.styled.available") && !data.Find("display.value.status")
            && data.Find("amount"), "text rebind left stale outputs or erased upstream data");
}

void CheckRowTextPublication()
{
    Asset asset;
    asset.kind = "gui_text_binding";
    asset.content = {
        Block("format", {Property("name", "level_label"), Property("list", "rows"), Property("source", "level"),
            Property("notation", "roman"), Property("prefix_source", "opening"), Property("suffix_source", "closing")}),
        Block("text", {Property("name", "label"), Property("list", "rows"), Property("key_source", "csv_key"),
            Block("token", {Property("name", "LEVEL"), Property("source", "level_label")})}),
        Block("join", {Property("name", "line"), Property("list", "rows"), Property("separator", " / "),
            Block("part", {Property("source", "label")}), Block("part", {Property("source", "level_label")})}),
        Block("join", {Property("name", "text"), Property("list", "rows"), Block("part", {Property("source", "line")})}),
        Block("format", {Property("name", "variant_label"), Property("list", "rows"), Property("source", "level"),
            Property("prefix_source", "absent_prefix"), Property("suffix", "!"),
            Block("variant", {Property("condition", "level == 4"), Property("prefix", ""), Property("text", "four")})}),
        Block("format", {Property("name", "level_label"), Property("source", "global.level"), Property("notation", "roman")}),
        Block("text", {Property("name", "global.label"), Property("key_source", "global.key")}),
        Block("format", {Property("name", "level_label"), Property("list", "other_rows"), Property("source", "level")})};
    adapter::GuiTextPublisher publisher;
    std::string message;
    Require(publisher.Bind({asset}, message), "row text Bind refused: " + message);
    gui::GuiDataRegistry data;
    data.Set("global.level", 9);
    data.Set("global.key", "GLOBAL");
    data.Set("csv_key", "LEVEL");
    data.Set("closing", "]");
    data.Set("level", 4);
    constexpr std::uint64_t firstId = 9007199254740997ULL;
    gui::GuiListModel raw;
    raw.revision = 8;
    raw.items = {
        {firstId, "raw first", {{"level", std::int64_t{4}}, {"csv_key", std::string("LEVEL")},
            {"opening", std::string("[")}, {"closing", std::string("]")}, {"untouched", std::string("keep")}}},
        {8, "raw second", {{"level", std::int64_t{9}}, {"csv_key", std::string("TIER")},
            {"opening", std::string("{")}, {"closing", std::string("}")}}},
        {99, "missing affix", {{"level", std::int64_t{4000}}, {"csv_key", std::string("LEVEL")}, {"opening", std::string("[")}}},
        {101, "missing key", {{"level", std::int64_t{1}}, {"opening", std::string("[")}, {"closing", std::string("]")}}},
        {102, "missing CSV", {{"level", std::int64_t{0}}, {"csv_key", std::string("ABSENT")},
            {"opening", std::string("[")}, {"closing", std::string("]")}}}};
    data.SetList("rows", raw);
    gui::GuiListModel other;
    other.items = {{77, "other", {{"level", std::int64_t{25}}}}};
    data.SetList("other_rows", other);
    const adapter::GuiTextPublisher::Localizer localize = [](std::string_view key) -> std::optional<std::string> {
        if (key == "LEVEL") return "Level $LEVEL$";
        if (key == "TIER") return "Tier $LEVEL$";
        if (key == "GLOBAL") return "global text";
        return std::nullopt;
    };
    const auto value = [&](std::uint64_t identity, const std::string& field) {
        const auto* list = data.FindList("rows");
        if (list)
            for (const auto& row : list->items)
                if (row.id == identity)
                {
                    const auto* member = row.Find(field);
                    return member ? gui::GuiDataValueToText(*member) : std::string{};
                }
        return std::string{};
    };
    publisher.Publish(data, localize);
    Check(value(firstId, "text") == "Level [IV] / [IV]" && value(8, "text") == "Tier {IX} / {IX}"
            && value(firstId, "variant_label") == "four!" && value(8, "variant_label.status") == "missing",
        "row text did not read per-row keys, variants, affixes and prior join outputs");
    Check(value(99, "level_label.status") == "missing" && value(99, "text.status") == "missing"
            && value(101, "label.status") == "missing" && value(102, "label.status") == "missing"
            && value(101, "text").empty(), "missing row fields or CSV keys fell back to global values");
    const auto* rows = data.FindList("rows");
    Require(rows && rows->items.size() == raw.items.size(), "row formatting changed collection cardinality");
    for (std::size_t index = 0; index < raw.items.size(); ++index)
        Check(rows->items[index].id == raw.items[index].id, "row formatting changed stable identity or order");
    Check(rows->items.front().text == value(firstId, "text") && value(firstId, "untouched") == "keep"
            && data.ResolveText("level_label") == "IX" && data.ResolveText("global.label") == "global text"
            && data.FindList("other_rows") && data.FindList("other_rows")->items.front().id == 77
            && data.FindList("other_rows")->items.front().Find("level_label")
            && gui::GuiDataValueToText(*data.FindList("other_rows")->items.front().Find("level_label")) == "25",
        "row output names leaked across lists or did not update row text");
    const auto revision = rows->revision;
    publisher.Publish(data, localize);
    Check(data.FindList("rows")->revision == revision, "unchanged row text publication advanced list revision");

    raw.items = {raw.items[1], raw.items[0]};
    raw.revision = 20;
    data.SetList("rows", raw);
    publisher.Publish(data, localize);
    Check(data.FindList("rows")->items[0].id == 8 && data.FindList("rows")->items[1].id == firstId
            && value(firstId, "text") == "Level [IV] / [IV]" && value(99, "text").empty(),
        "row text reused stale positions or resurrected removed rows");
    raw.items[1].fields["csv_key"] = std::int64_t{17};
    raw.items[0].fields["opening.available"] = false;
    data.SetList("rows", raw);
    publisher.Publish(data, localize);
    Check(value(firstId, "label.status") == "fault" && value(firstId, "text.status") == "fault"
            && value(8, "level_label.status") == "missing", "dynamic keys accepted non-strings or ignored unavailable affixes");
    data.Set("rows.available", false);
    publisher.Publish(data, localize);
    Check(value(firstId, "level_label.status") == "missing" && value(firstId, "text").empty(),
        "unavailable list retained generated row text");
    data.RemoveList("rows");
    publisher.Publish(data, localize);
    Check(!data.FindList("rows"), "row formatting fabricated an absent list");
    Require(publisher.Bind({}, message), "row text cleanup Bind refused");
    publisher.Publish(data, localize);
    Check(!data.Find("level_label") && data.FindList("other_rows")
            && !data.FindList("other_rows")->items.front().Find("level_label")
            && data.FindList("other_rows")->items.front().id == 77,
        "row text cleanup retained generated fields or removed upstream rows");
}

void CheckListTextJoin()
{
    Asset asset;
    asset.kind = "gui_text_binding";
    asset.content = {
        Block("text", {Property("name", "title"), Property("list", "rows"), Property("key_source", "key")}),
        Block("join", {Property("name", "display.selected"), Property("source_list", "rows"), Property("field", "title"),
            Property("condition", "visible && enabled"), Property("separator", "\n")}),
        Block("join", {Property("name", "display.all"), Property("source_list", "rows"), Property("field", "title"), Property("separator", " | ")}),
        Block("join", {Property("name", "display.tooltip"), Block("part", {Property("source", "display.selected")})})};
    adapter::GuiTextPublisher publisher;
    std::string message;
    Require(publisher.Bind({asset}, message), "cross-row join Bind failed: " + message);
    gui::GuiDataRegistry data;
    data.Set("visible", true);
    data.Set("enabled", true);
    data.Set("title", "not a row title");
    gui::GuiListModel raw;
    raw.revision = 8;
    raw.items = {ListRow(9007199254740997ULL, {{"key", std::string("ONE")}, {"visible", true}, {"enabled", true}}),
        ListRow(7, {{"key", std::string("HIDDEN")}, {"visible", false}, {"enabled", true}}),
        ListRow(61, {{"key", std::string("TWO")}, {"visible", true}, {"enabled", true}}),
        ListRow(99, {{"key", std::string("DISABLED")}, {"visible", true}, {"enabled", false}})};
    data.SetList("rows", raw);
    const adapter::GuiTextPublisher::Localizer localize = [](std::string_view key) -> std::optional<std::string> {
        if (key == "ONE") return "One";
        if (key == "TWO") return "Two";
        if (key == "HIDDEN") return "Hidden";
        if (key == "DISABLED") return "Disabled";
        if (key == "EMPTY") return "";
        return std::nullopt;
    };
    publisher.Publish(data, localize);
    Check(data.ResolveText("display.selected") == "One\nTwo" && data.ResolveText("display.tooltip") == "One\nTwo"
            && data.ResolveText("display.all") == "One | Hidden | Two | Disabled"
            && data.ResolveBool("display.selected.available") && ListIds(data.FindList("rows")) == ListIds(&raw),
        "cross-row join ignored declaration order, row condition, stable order or explicit unfiltered mode");
    const auto published = *data.FindList("rows");
    publisher.Publish(data, localize);
    Check(*data.FindList("rows") == published && data.FindList("rows")->revision == published.revision,
        "cross-row join mutated source rows or advanced their revision");
    auto reordered = raw;
    std::reverse(reordered.items.begin(), reordered.items.end());
    data.SetList("rows", reordered);
    publisher.Publish(data, localize);
    Check(data.ResolveText("display.selected") == "Two\nOne" && ListIds(data.FindList("rows")) == ListIds(&reordered),
        "cross-row join sorted, deduplicated or reused old row positions");
    auto missing = raw;
    missing.items[1].fields.erase("key");
    data.SetList("rows", missing);
    publisher.Publish(data, localize);
    Check(data.ResolveText("display.selected") == "One\nTwo" && data.ResolveBool("display.selected.available")
            && data.ResolveText("display.all.status") == "missing",
        "excluded row with missing title poisoned a filtered join or unfiltered join fabricated text");
    missing.items[0].fields.erase("key");
    data.SetList("rows", missing);
    publisher.Publish(data, localize);
    Check(data.ResolveText("display.selected").empty() && data.ResolveText("display.selected.status") == "missing"
            && data.ResolveText("display.tooltip.status") == "missing",
        "selected missing title fell back to global text or retained a previous aggregate");
    missing = raw;
    missing.items[0].fields.erase("enabled");
    data.SetList("rows", missing);
    publisher.Publish(data, localize);
    Check(data.ResolveText("display.selected.status") == "missing", "cross-row join substituted a global condition field");
    auto empty = raw;
    for (auto& item : empty.items) item.fields["enabled"] = false;
    data.SetList("rows", empty);
    publisher.Publish(data, localize);
    Check(data.ResolveText("display.selected").empty() && data.ResolveBool("display.selected.available"),
        "all-excluded rows were reported as missing rather than a valid empty join");
    empty.items.clear();
    data.SetList("rows", empty);
    publisher.Publish(data, localize);
    Check(data.ResolveText("display.all").empty() && data.ResolveBool("display.all.available"),
        "present empty source list did not produce an available empty join");
    auto blank = raw;
    blank.items[0].fields["key"] = std::string("EMPTY");
    data.SetList("rows", blank);
    publisher.Publish(data, localize);
    Check(data.ResolveText("display.selected") == "\nTwo", "cross-row join discarded an explicit empty title or separator");
    data.Set("rows.available", false);
    publisher.Publish(data, localize);
    Check(data.ResolveText("display.selected.status") == "missing" && data.ResolveText("display.selected").empty(),
        "unavailable list retained its joined text");
    data.Remove("rows.available");
    data.RemoveList("rows");
    publisher.Publish(data, localize);
    Check(data.ResolveText("display.selected.status") == "missing" && !data.FindList("rows"),
        "cross-row join fabricated a missing source list");
    const auto reject = [&](std::vector<Node> content) {
        Asset invalid;
        invalid.kind = "gui_text_binding";
        invalid.content = std::move(content);
        Check(!publisher.Bind({invalid}, message), "invalid or forward cross-row join dependency was accepted");
    };
    reject({Block("join", {Property("name", "out"), Property("source_list", "rows"), Property("field", "title"), Property("list", "rows")})});
    reject({Block("join", {Property("name", "out"), Property("source_list", "rows"), Property("field", "title"), Block("part", {Property("source", "other")})})});
    reject({Block("join", {Property("name", "out"), Property("field", "title")})});
    reject({Block("join", {Property("name", "out"), Property("source_list", "rows")})});
    reject({Block("join", {Property("name", "out"), Property("source_list", "rows"), Property("field", "later")}),
        Block("text", {Property("name", "later"), Property("list", "rows"), Property("key", "ONE")})});
    reject({Block("join", {Property("name", "out"), Property("source_list", "rows"), Property("field", "title"), Property("condition", "later.available")}),
        Block("text", {Property("name", "later"), Property("list", "rows"), Property("key", "ONE")})});
    Require(publisher.Bind({}, message), "cross-row join cleanup Bind failed");
    publisher.Publish(data, localize);
    Check(!data.Find("display.selected") && !data.Find("display.selected.available") && !data.Find("display.selected.status"),
        "cross-row join cleanup retained generated output");
}

void CheckMatchedListTextJoin()
{
    Asset asset;
    asset.kind = "gui_text_binding";
    asset.content = {
        Block("text", {Property("name", "title"), Property("list", "children"), Property("key_source", "key")}),
        Block("join", {Property("name", "captions"), Property("list", "parents"), Property("source_list", "children"),
            Property("match_field", "parent"), Property("field", "title"), Property("condition", "enabled"), Property("separator", "\n")}),
        Block("join", {Property("name", "first"), Property("list", "parents"), Property("source_list", "children"),
            Property("match_field", "parent"), Property("field", "title"), Property("condition", "enabled"), Property("limit", "1")}),
        Block("join", {Property("name", "joined"), Property("list", "parents"), Property("separator", " / "),
            Block("part", {Property("source", "captions")}), Block("part", {Property("source", "first")})}),
        Block("join", {Property("name", "summary"), Property("source_list", "parents"), Property("field", "captions"), Property("separator", "|")})};
    adapter::GuiTextPublisher publisher;
    std::string message;
    Require(publisher.Bind({asset}, message), "matched row join Bind failed: " + message);
    constexpr std::uint64_t large = 9007199254740997ULL;
    const auto maximum = std::numeric_limits<std::uint64_t>::max();
    gui::GuiListModel parents, children;
    parents.items = {ListRow(large), ListRow(maximum), ListRow(42), ListRow(99)};
    children.items = {
        ListRow(11, {{"parent", std::int64_t{9007199254740997LL}}, {"key", std::string("ONE")}, {"enabled", true}}),
        ListRow(12, {{"parent", std::to_string(maximum)}, {"key", std::string("HIGH")}, {"enabled", true}}),
        ListRow(13, {{"parent", std::int64_t{42}}, {"key", std::string("OTHER")}, {"enabled", true}}),
        ListRow(14, {{"parent", std::to_string(large)}, {"enabled", false}}),
        ListRow(15, {{"parent", std::to_string(large)}, {"key", std::string("TWO")}, {"enabled", true}}),
        ListRow(16, {{"parent", std::int64_t{0}}})};
    gui::GuiDataRegistry data;
    data.SetList("parents", parents);
    data.SetList("children", children);
    const adapter::GuiTextPublisher::Localizer localize = [](std::string_view key) -> std::optional<std::string> {
        if (key == "ONE") return "One";
        if (key == "TWO") return "Two";
        if (key == "HIGH") return "High";
        if (key == "OTHER") return "Other";
        if (key == "EMPTY") return "";
        return std::nullopt;
    };
    const auto value = [&](std::uint64_t identity, const std::string& field) {
        const auto* list = data.FindList("parents");
        Require(list != nullptr, "matched join removed its target list");
        const auto row = std::find_if(list->items.begin(), list->items.end(), [&](const auto& item) { return item.id == identity; });
        Require(row != list->items.end() && row->Find(field), "matched join lost its stable target or output: " + field);
        return gui::GuiDataValueToText(*row->Find(field));
    };
    publisher.Publish(data, localize);
    Check(value(large, "captions") == "One\nTwo" && value(large, "first") == "One"
        && value(maximum, "captions") == "High" && value(42, "captions") == "Other"
        && value(99, "captions").empty() && value(99, "captions.available") == "true"
        && value(large, "joined") == "One\nTwo / One" && data.ResolveText("summary") == "One\nTwo|High|Other|",
        "matched join lost exact stable identity, row filters, declaration order or separators");
    const auto publishedParents = *data.FindList("parents"), publishedChildren = *data.FindList("children");
    publisher.Publish(data, localize);
    Check(*data.FindList("parents") == publishedParents && *data.FindList("children") == publishedChildren
        && data.FindList("parents")->revision == publishedParents.revision
        && data.FindList("children")->revision == publishedChildren.revision,
        "unchanged matched joins modified source rows or output revisions");
    auto reorderedParents = parents, reorderedChildren = children;
    std::reverse(reorderedParents.items.begin(), reorderedParents.items.end());
    std::reverse(reorderedChildren.items.begin(), reorderedChildren.items.end());
    data.SetList("parents", reorderedParents);
    data.SetList("children", reorderedChildren);
    publisher.Publish(data, localize);
    Check(value(large, "captions") == "Two\nOne" && value(large, "first") == "Two"
        && value(maximum, "captions") == "High" && ListIds(data.FindList("parents")) == ListIds(&reorderedParents)
        && ListIds(data.FindList("children")) == ListIds(&reorderedChildren),
        "matched join used ordinal identity or reordered its source/target lists");
    auto changed = children;
    changed.items[4].fields.erase("key");
    data.SetList("children", changed);
    publisher.Publish(data, localize);
    Check(value(large, "captions.status") == "missing" && value(large, "first") == "One"
        && value(maximum, "captions") == "High", "limit read a later title or unrelated missing fields poisoned a match");
    changed = children;
    changed.items.front().fields["key"] = std::string("EMPTY");
    data.SetList("children", changed);
    publisher.Publish(data, localize);
    Check(value(large, "captions") == "\nTwo" && value(large, "first").empty()
        && value(large, "first.available") == "true", "limit skipped an explicitly empty first matching field");
    changed = children;
    changed.items.front().fields.erase("parent");
    data.SetList("children", changed);
    publisher.Publish(data, localize);
    Check(value(large, "captions.status") == "missing", "missing match identity was treated as a nonmatching row");
    changed = children;
    changed.items.front().fields["parent.available"] = false;
    data.SetList("children", changed);
    publisher.Publish(data, localize);
    Check(value(large, "captions.status") == "missing", "unavailable match identity was consumed");
    for (const gui::GuiDataValue& invalid : {gui::GuiDataValue(true), gui::GuiDataValue(9007199254740996.0),
        gui::GuiDataValue(std::int64_t{-1}), gui::GuiDataValue(std::string("42tail")),
        gui::GuiDataValue(std::string("18446744073709551616"))})
    {
        changed = children;
        changed.items.front().fields["parent"] = invalid;
        data.SetList("children", changed);
        publisher.Publish(data, localize);
        Check(value(large, "captions.status") == "fault", "matched join coerced or truncated an invalid stable identity");
    }
    data.SetList("children", {});
    data.Set("children.status", "empty");
    data.Set("children.available", false);
    publisher.Publish(data, localize);
    Check(value(large, "captions").empty() && value(large, "captions.available") == "true",
        "explicit Query Empty list did not produce an available empty matched join");
    for (const std::string status : {"fault", "budget_exceeded"})
    {
        data.Set("children.status", status);
        data.Set("children.available", true);
        publisher.Publish(data, localize);
        Check(value(large, "captions.status") == "fault" && value(large, "captions.available") == "false",
            "failed source list masqueraded as an empty successful matched join");
    }
    data.Set("children.status", "empty");
    data.SetList("children", children);
    publisher.Publish(data, localize);
    Check(value(large, "captions.status") == "fault", "Empty source status exposed stale nonempty rows");
    data.Remove("children.status");
    data.Remove("children.available");
    data.RemoveList("children");
    publisher.Publish(data, localize);
    Check(value(large, "captions.status") == "missing", "missing source list became an empty successful matched join");
    const auto reject = [&](std::vector<Node> content) {
        Asset invalid;
        invalid.kind = "gui_text_binding";
        invalid.content = std::move(content);
        Check(!publisher.Bind({invalid}, message), "invalid matching declaration or forward match dependency was accepted");
    };
    reject({Block("join", {Property("name", "out"), Property("source_list", "children"), Property("field", "title"), Property("match_field", "parent")})});
    reject({Block("join", {Property("name", "out"), Property("list", "parents"), Property("match_field", "parent"), Block("part", {Property("source", "title")})})});
    for (const std::string limit : {"0", "-1", "1tail", "18446744073709551616"})
        reject({Block("join", {Property("name", "out"), Property("source_list", "children"), Property("field", "title"), Property("limit", limit)})});
    reject({Block("join", {Property("name", "out"), Property("list", "parents"), Property("source_list", "children"),
        Property("field", "title"), Property("match_field", "later")}),
        Block("text", {Property("name", "later"), Property("list", "children"), Property("key", "ONE")})});
    Require(publisher.Bind({}, message), "matched join cleanup Bind failed");
    publisher.Publish(data, localize);
    Check(ListIds(data.FindList("parents")) == ListIds(&reorderedParents)
        && !data.FindList("parents")->items.front().Find("captions") && !data.Find("summary"),
        "matched join cleanup retained generated fields or changed target identity");
}

void CheckEmptyQueryTextJoin(const Fixture& fixture)
{
    const auto sourceQuery = fixture.Neighbours("details");
    auto source = Binding("children", "player", sourceQuery);
    QueryBindingDefinition copyQuery;
    copyQuery.subject = QuerySubjectKind::World;
    copyQuery.terminal = QueryTerminalKind::Expression;
    auto parameter = Field("incoming", MechanismValueKind::List);
    parameter.required = true;
    copyQuery.inputs.push_back(parameter);
    copyQuery.expression = Constant(MechanismValue{});
    copyQuery.expression->nodes.front().kind = AlgorithmSemanticExpressionKind::InputParameter;
    copyQuery.expression->nodes.front().fieldName = "incoming";
    auto copy = Binding("copied", "", copyQuery);
    copy.content = {Block("input", {Property("name", "incoming"), Property("list", "children")}),
        Block("projection", {Property("query", "copied"), Property("rows", "list"), Property("row_key", "name")})};
    adapter::GuiQueryPublisher queries;
    Bind(queries, fixture, {copy, source});
    Asset text;
    text.kind = "gui_text_binding";
    text.content = {Block("join", {Property("name", "caption"), Property("list", "parents"),
        Property("source_list", "children"), Property("match_field", "rank"), Property("field", "name"), Property("limit", "1")}),
        Block("join", {Property("name", "all"), Property("source_list", "children"), Property("field", "name")})};
    adapter::GuiTextPublisher texts;
    std::string message;
    Require(texts.Bind({text}, message), "Query-backed matched join Bind failed: " + message);
    gui::GuiDataRegistry data;
    gui::GuiListModel parents;
    parents.items = {ListRow(2)};
    data.SetList("parents", parents);
    const auto caption = [&](const std::string& field) {
        const auto* rows = data.FindList("parents");
        Require(rows && rows->size() == 1 && rows->items.front().Find(field), "Query-backed join lost its target output");
        return gui::GuiDataValueToText(*rows->items.front().Find(field));
    };
    Publish(queries, fixture, {{"player", fixture.Subject(0)}}, data);
    texts.Publish(data, {});
    Check(!caption("caption").empty() && caption("caption.available") == "true", "Query-backed matched join did not publish its first match");
    Publish(queries, fixture, {{"player", fixture.Subject(3)}}, data);
    texts.Publish(data, {});
    CheckStatus(queries, data, "children", Status::Empty, "empty", sourceQuery.declaration);
    SameResult(queries.Results().at("children"), fixture.Evaluate(sourceQuery, fixture.Subject(3)), "empty collection projection");
    Check(data.FindList("children") && data.FindList("children")->empty() && !data.Find("children")
        && data.FindList("copied") && data.FindList("copied")->empty() && data.ResolveBool("copied.available")
        && caption("caption").empty() && caption("caption.available") == "true" && data.ResolveBool("all.available"),
        "Query Empty did not publish a typed empty list or propagate to text without changing its status");
    const auto revision = data.FindList("children")->revision;
    Publish(queries, fixture, {{"player", fixture.Subject(3)}}, data);
    texts.Publish(data, {});
    Check(data.FindList("children") && data.FindList("children")->revision == revision, "repeated Empty publication changed list revision");
    Publish(queries, fixture, {{"player", {QuerySubjectKind::MechanismInstance, fixture.nodes[0].value}}}, data);
    texts.Publish(data, {});
    CheckStatus(queries, data, "children", Status::Fault, "fault", sourceQuery.declaration);
    Check(!data.FindList("children") && !data.FindList("copied") && caption("caption.status") == "fault"
        && !data.ResolveBool("all.available"), "Query Fault retained an Empty projection or became successful text");
    Publish(queries, fixture, {}, data);
    texts.Publish(data, {});
    Check(caption("caption.status") == "missing" && !data.FindList("children"), "missing Query role became an empty source list");
}

void CheckGeneralTextNotation()
{
    Asset asset;
    asset.kind = "gui_text_binding";
    asset.content = {
        Block("format", {Property("name", "general"), Property("source", "value"), Property("notation", "general")}),
        Block("format", {Property("name", "short"), Property("source", "value"), Property("notation", "general"),
            Property("precision", "3"), Property("prefix", "["), Property("suffix", "]")}),
        Block("format", {Property("name", "variant"), Property("source", "value"), Property("notation", "general"),
            Property("precision", "6"), Block("variant", {Property("condition", "yes"), Property("precision", "4")})}),
        Block("format", {Property("name", "significant"), Property("source", "value"), Property("notation", "general"),
            Property("integer_mode", "precision"), Property("precision", "8")}),
        Block("format", {Property("name", "decimal"), Property("source", "value"), Property("precision", "2")}),
        Block("format", {Property("name", "roman"), Property("source", "value"), Property("notation", "roman"), Property("precision", "2")})};
    adapter::GuiTextPublisher publisher;
    std::string message;
    Require(publisher.Bind({asset}, message), "general notation Bind failed: " + message);
    gui::GuiDataRegistry data;
    for (const auto integer : {std::numeric_limits<std::int64_t>::max(), std::numeric_limits<std::int64_t>::min(),
        std::int64_t{9007199254740993LL}, std::int64_t{4}})
    {
        data.Set("value", integer);
        publisher.Publish(data, {});
        const auto exact = std::to_string(integer);
        Check(data.ResolveText("general") == exact && data.ResolveText("short") == "[" + exact + "]"
            && data.ResolveText("variant") == exact && data.ResolveText("decimal") == exact + ".00",
            "general notation rounded an Integer or changed fixed decimal notation");
    }
    data.Set("value", std::int64_t{123456789});
    publisher.Publish(data, {});
    Check(data.ResolveText("significant") == "1.2345679e+08" && data.ResolveText("general") == "123456789",
        "explicit Integer significant precision changed the default exact general contract");
    data.Set("value", 123.456789);
    publisher.Publish(data, {});
    Check(data.ResolveText("general") == "123.457" && data.ResolveText("short") == "[123]"
        && data.ResolveText("variant") == "123.5" && data.ResolveText("decimal") == "123.46"
        && data.ResolveText("roman") == "123.46", "general significant precision changed fixed/Roman fallback behavior");
    for (const auto& [number, expected] : std::vector<std::pair<double, std::string>>{
        {4.0, "4"}, {4.25, "4.25"}, {1234567.0, "1.23457e+06"}, {0.00001234567, "1.23457e-05"}})
    {
        data.Set("value", number);
        publisher.Publish(data, {});
        Check(data.ResolveText("general") == expected, "general notation did not use six significant digits: " + expected);
        if (number == 4.0) Check(data.ResolveText("roman") == "IV" && data.ResolveText("decimal") == "4.00", "general mode changed Roman/decimal output");
    }
    for (const gui::GuiDataValue& invalid : {gui::GuiDataValue(true), gui::GuiDataValue(std::numeric_limits<double>::quiet_NaN()),
        gui::GuiDataValue(std::numeric_limits<double>::infinity())})
    {
        data.Set("value", invalid);
        publisher.Publish(data, {});
        Check(data.ResolveText("general.status") == "fault", "general notation formatted a nonnumeric or nonfinite value");
    }
    data.Set("value.available", false);
    publisher.Publish(data, {});
    Check(data.ResolveText("general.status") == "missing" && data.ResolveText("general").empty(), "general notation hid unavailable input");
}

void CheckRomanTextNotation()
{
    Asset asset;
    asset.kind = "gui_text_binding";
    asset.content = {Block("format", {Property("name", "display.roman"), Property("source", "value"), Property("notation", "roman")})};
    adapter::GuiTextPublisher publisher;
    std::string message;
    Require(publisher.Bind({asset}, message), "Roman formatter Bind refused");
    gui::GuiDataRegistry data;
    for (const auto& [number, expected] : std::vector<std::pair<std::int64_t, std::string>>{
            {1, "I"}, {4, "IV"}, {9, "IX"}, {40, "XL"}, {90, "XC"}, {400, "CD"}, {944, "CMXLIV"},
            {3999, "MMMCMXCIX"}, {0, "0"}, {-1, "-1"}, {4000, "4000"}, {9223372036854775807LL, "9223372036854775807"}})
    {
        data.Set("value", number);
        publisher.Publish(data, {});
        Check(data.ResolveText("display.roman") == expected && data.ResolveBool("display.roman.available"),
            "Roman range or decimal fallback changed a number: " + std::to_string(number));
    }
    asset.content.front().children.push_back(Property("precision", "2"));
    Require(publisher.Bind({asset}, message), "Roman decimal formatter Bind refused");
    data.Set("value", 4.0);
    publisher.Publish(data, {});
    Check(data.ResolveText("display.roman") == "IV", "integral Decimal was not rendered as Roman");
    data.Set("value", 4.25);
    publisher.Publish(data, {});
    Check(data.ResolveText("display.roman") == "4.25", "fractional value was coerced to a Roman integer");
    data.Set("value.available", false);
    publisher.Publish(data, {});
    Check(data.ResolveText("display.roman.status") == "missing", "Roman notation hid a missing value");
    const auto reject = [&](std::vector<Node> content) {
        Asset invalid;
        invalid.kind = "gui_text_binding";
        invalid.content = std::move(content);
        Check(!publisher.Bind({invalid}, message), "invalid dynamic text declaration was accepted");
    };
    reject({Block("text", {Property("name", "invalid"), Property("key", "KEY"), Property("key_source", "key")})});
    reject({Block("text", {Property("name", "invalid"), Property("key_source", "")})});
    reject({Block("format", {Property("name", "invalid"), Property("source", "value"), Property("notation", "hex")})});
    reject({Block("format", {Property("name", "invalid"), Property("source", "value"),
        Property("prefix", ""), Property("prefix_source", "prefix")})});
    reject({Block("join", {Property("name", "first"), Property("list", "rows"), Block("part", {Property("source", "later")})}),
        Block("text", {Property("name", "later"), Property("list", "rows"), Property("key", "KEY")})});
    reject({Block("text", {Property("name", "first"), Property("list", "rows"), Property("key_source", "later")}),
        Block("text", {Property("name", "later"), Property("list", "rows"), Property("key", "KEY")})});
    reject({Block("format", {Property("name", "first"), Property("list", "rows"), Property("source", "value"), Property("suffix_source", "later")}),
        Block("text", {Property("name", "later"), Property("list", "rows"), Property("key", "KEY")})});
}

void CheckConsoleBindings()
{
    Asset asset;
    asset.kind = "gui_console_binding";
    asset.content = {
        Block("command", {Property("name", "apply"), Property("action", "apply_values"),
            Block("argument", {Property("name", "label"), Property("target", "draft.label"), Property("type", "string")}),
            Block("argument", {Property("name", "amount"), Property("target", "draft.amount"), Property("type", "integer")}),
            Block("argument", {Property("name", "ratio"), Property("target", "draft.ratio"), Property("type", "number")}),
            Block("argument", {Property("name", "enabled"), Property("target", "draft.enabled"), Property("type", "bool")})}),
        Block("command", {Property("name", "status"), Property("output_source", "console.result")})};
    adapter::GuiConsoleBinding binding;
    std::string message;
    Require(binding.Bind({asset}, message), "console binding refused: " + message);
    Check(binding.Names() == std::vector<std::string>({"apply", "status"})
        && binding.Usage().find("apply <label> <amount> <ratio> <enabled>") != std::string::npos,
        "console command inventory or usage omitted declared arguments");
    auto registry = std::make_shared<gui::GuiDataRegistry>();
    registry->Set("draft.label", "before");
    registry->Set("draft.amount", std::int64_t{7});
    registry->Set("draft.ratio", 1.5);
    registry->Set("draft.enabled", false);
    gui::GuiDeclarativeDataStore local;
    local.SetRegistry(registry);
    int calls = 0;
    const adapter::GuiConsoleBinding::Dispatch dispatch = [&](const gui::GuiActionContext& action, std::string& output) {
        ++calls;
        Check(action.action == "apply_values" && action.phase == "click" && action.windowName == "console"
            && registry->ResolveText("draft.label") == "two words"
            && registry->Find("draft.amount") && *registry->Find("draft.amount") == gui::GuiDataValue(std::int64_t{42})
            && registry->Find("draft.ratio") && *registry->Find("draft.ratio") == gui::GuiDataValue(2.5)
            && registry->ResolveBool("draft.enabled"), "console dispatch lost typed arguments or action context");
        output = "dispatched";
        return true;
    };
    const auto unchanged = [&] {
        return registry->ResolveText("draft.label") == "before" && registry->ResolveNumber("draft.amount") == 7
            && registry->ResolveNumber("draft.ratio") == 1.5 && !registry->ResolveBool("draft.enabled") && calls == 0;
    };
    for (const auto& arguments : std::vector<std::vector<std::string>>{
        {"after", "bad", "2.5", "yes"}, {"after", "42", "2tail", "yes"}, {"after", "42", "2.5", "maybe"},
        {"after", "42"}, {std::string(4097, 'x'), "42", "2.5", "yes"}})
        Check(!binding.Execute("apply", arguments, local, dispatch, message) && !message.empty() && unchanged(),
            "invalid console arguments dispatched or leaked partially staged parameters");
    Check(!binding.Execute("apply", {"after", "42", "2.5", "yes"}, local, {}, message) && unchanged(),
        "missing dispatcher committed console arguments");
    Check(!binding.Execute("undeclared", {}, local, dispatch, message) && unchanged(), "undeclared console command dispatched or changed parameters");
    Check(binding.Execute("apply", {"two words", "42", "2.5", "yes"}, local, dispatch, message)
        && calls == 1 && message == "dispatched", "valid console arguments did not reach their existing action callback");
    registry->Set("console.result", "published output");
    registry->Set("console.result.available", true);
    Check(binding.Execute("status", {}, local, dispatch, message) && message == "published output" && calls == 1,
        "console output_source dispatched an action or ignored the published text");
    registry->Set("console.result.available", false);
    Check(!binding.Execute("status", {}, local, dispatch, message) && calls == 1, "console exposed an unavailable output_source");
    registry->Remove("console.result");
    Check(!binding.Execute("status", {}, local, dispatch, message) && calls == 1, "console fabricated a missing output_source");
    const auto names = binding.Names();
    Check(!binding.Bind({asset, asset}, message) && binding.Names() == names,
        "duplicate console declarations were accepted or discarded the previous binding");
    auto duplicate = asset;
    duplicate.content.front().children.push_back(Block("argument", {
        Property("name", "extra"), Property("target", "draft.amount"), Property("type", "integer")}));
    Check(!binding.Bind({duplicate}, message) && binding.Names() == names, "duplicate console argument target was accepted");

    asset.content = {Block("command", {Property("name", "choose"), Property("action", "select"),
        Property("disabled_by", "draft.busy"),
        Block("argument", {Property("name", "date"), Property("target", "draft.date"), Property("type", "date")})})};
    Require(binding.Bind({asset}, message), "console date binding refused: " + message);
    const auto select = [&](const gui::GuiActionContext& action, std::string&) {
        ++calls;
        return action.action == "select";
    };
    registry->Set("draft.date", "before");
    Check(!binding.Execute("choose", {"1936.01.01"}, local, select, message), "missing console guard ignored");
    registry->Set("draft.busy", true);
    Check(!binding.Execute("choose", {"1936.01.01"}, local, select, message), "guarded console command ran");
    registry->Set("draft.busy", false);
    Check(!binding.Execute("choose", {"bad"}, local, select, message) && calls == 1
        && registry->ResolveText("draft.date") == "before", "rejected command wrote its date");
    Check(binding.Execute("choose", {"1936.01.01"}, local, select, message) && calls == 2
        && registry->ResolveText("draft.date") == "1936.1.1", "console did not normalize the date before dispatch");
}

void CheckConditionBindings()
{
    Asset asset;
    asset.kind = "gui_condition_groups";
    asset.properties = {{"source", "tests/condition_groups.txt"}, {"subject_source", "active.subject"}};
    adapter::GuiConditionBinding binding;
    int reads = 0;
    const adapter::GuiConditionBinding::SourceReader read = [&](const std::string& path, std::string& bytes, std::string& message) {
        ++reads;
        Check(path == "tests/condition_groups.txt", "condition adapter ignored the declared source path");
        bytes = "primary = { ALPHA BETA } secondary = { GAMMA }";
        message.clear();
        return true;
    };
    std::string message;
    Require(binding.Bind(asset, read, message), "condition adapter Bind failed: " + message);
    gui::GuiDataRegistry data;
    data.Set("active.subject", "ALPHA");
    data.Set("active.subject.available", true);
    data.Set("event.tag", "GAMMA");
    Check(binding.Evaluate("primary", data) == std::optional<bool>(true)
        && binding.Evaluate("secondary", data) == std::optional<bool>(false),
        "condition adapter did not match the explicitly published subject String");
    data.Set("active.subject", "OTHER");
    data.Set("event.tag", "ALPHA");
    data.Set("player", "ALPHA");
    Check(binding.Evaluate("primary", data) == std::optional<bool>(false),
        "condition adapter guessed an Event/player tag instead of reading subject_source");
    data.Set("active.subject", "ALPHA");
    data.Set("active.subject.available", false);
    Check(binding.Evaluate("primary", data) == std::optional<bool>(false), "condition adapter consumed an unavailable subject");
    data.Remove("active.subject.available");
    data.Set("active.subject", std::int64_t{1});
    Check(binding.Evaluate("primary", data) == std::optional<bool>(false), "condition adapter coerced a non-String subject");
    data.Remove("active.subject");
    Check(binding.Evaluate("primary", data) == std::optional<bool>(false), "known condition group with no subject fell through to another evaluator");
    data.Set("fallback", true);
    Check(!binding.Evaluate("fallback", data).has_value() && data.EvaluateCondition("fallback") && reads == 1,
        "unknown condition did not preserve the original evaluator or reread source text during evaluation");
    data.Set("active.subject", "ALPHA");
    auto invalid = asset;
    invalid.properties["subject_source"] = "wrong.subject";
    Check(!binding.Bind(invalid, [](const auto&, auto& bytes, auto&) {
        bytes = "primary = { ALPHA } primary = { BETA }";
        return true;
    }, message) && binding.Evaluate("primary", data) == std::optional<bool>(true),
        "invalid condition source replaced the previous compiled groups or subject binding");
    Check(!binding.Bind(asset, {}, message) && binding.Evaluate("primary", data) == std::optional<bool>(true),
        "condition source was loaded without an explicit reader or discarded a valid binding");
}

void CheckListItemActionValues()
{
    gui::GuiDeclarativeDataStore store;
    auto& data = *store.Registry();
    gui::GuiListModel rows;
    constexpr std::uint64_t selectedId = 9007199254740997ULL;
    gui::GuiListItem first;
    first.id = 41;
    first.fields = {{"label", std::string("first")}, {"amount", std::int64_t{3}}};
    gui::GuiListItem selected;
    selected.id = selectedId;
    selected.fields = {{"label", std::string("chosen")}, {"amount", std::int64_t{17}},
        {"enabled", true}, {"ratio", 1.25}};
    rows.items = {first, selected};
    data.SetList("rows", rows);
    gui::GuiActionContext action;
    action.fallbackOperation = "set";
    action.listName = "rows";
    action.hasListItemId = true;
    action.listItemId = selectedId;
    action.listIndex = 0;
    action.parameters = {{"target", "draft.label"}, {"value", "$item:LABEL"}, {"type", "string"}};
    Check(store.ApplyAction(action) && data.ResolveText("draft.label") == "chosen",
        "$item field lookup used the visual index instead of stable identity");
    action.parameters = {{"target", "draft.amount"}, {"value", "$item:amount"}, {"type", "integer"}};
    Check(store.ApplyAction(action) && data.Find("draft.amount")
            && std::get<std::int64_t>(*data.Find("draft.amount")) == 17,
        "$item integer field was not extracted");
    action.parameters = {{"target", "draft.enabled"}, {"value", "$item:enabled"}, {"type", "bool"}};
    Check(store.ApplyAction(action) && data.ResolveBool("draft.enabled"), "$item boolean field was not extracted");
    action.parameters = {{"target", "draft.ratio"}, {"value", "$item:ratio"}, {"type", "number"}};
    Check(store.ApplyAction(action) && data.ResolveNumber("draft.ratio") == 1.25, "$item decimal field was not extracted");

    action.fallbackOperation = "select_item";
    action.parameters = {{"target", "draft.selected_id"}, {"set.draft.label", "$item:label"}};
    const auto selectedIdentity = [&] {
        const auto* value = data.Find("draft.selected_id");
        const auto* identity = value ? std::get_if<std::int64_t>(value) : nullptr;
        return identity && *identity == static_cast<std::int64_t>(selectedId);
    };
    Check(store.ApplyAction(action) && selectedIdentity()
            && data.ResolveText("draft.label") == "chosen",
        "$item extraction changed the selected stable ID");
    Check(data.FindList("rows") && *data.FindList("rows") == rows, "$item extraction mutated source rows");
    std::reverse(rows.items.begin(), rows.items.end());
    data.SetList("rows", rows);
    action.listIndex = 1;
    Check(store.ApplyAction(action) && data.ResolveText("draft.label") == "chosen"
            && selectedIdentity(),
        "$item extraction lost stable identity after reordering");

    action.fallbackOperation = "set";
    action.parameters = {{"target", "draft.label"}, {"value", "$item:absent"}, {"type", "string"}};
    Check(store.ApplyAction(action) && data.ResolveText("draft.label").empty(), "$item missing field retained stale text");
    action.parameters = {{"target", "draft.amount"}, {"value", "$item:absent"}, {"type", "integer"}};
    Check(!store.ApplyAction(action) && data.ResolveNumber("draft.amount") == 17,
        "$item missing numeric field was coerced to zero");
    action.parameters = {{"target", "draft.label"}, {"value", "$item:label"}, {"type", "string"}};
    for (const int absent : {0, 1, 2})
    {
        action.listName = absent == 0 ? "absent_list" : "rows";
        action.listItemId = absent == 1 ? 999 : selectedId;
        action.hasListItemId = absent != 2;
        data.Set("draft.label", "stale");
        Check(!store.ApplyAction(action) && data.ResolveText("draft.label") == "stale",
            "$item missing list, row or identity mutated data or fell back to the row index");
    }
    Check(data.FindList("rows") && *data.FindList("rows") == rows
            && selectedIdentity(),
        "$item missing lookup changed source identities or selected stable ID");
}

void CheckLocalListTransactions()
{
    gui::GuiDeclarativeDataStore store;
    auto& data = *store.Registry();
    gui::GuiListModel source;
    source.items = {ListRow(101, {{"rank", std::int64_t{2}}, {"label", std::string("zed")}}, "first"),
        ListRow(205, {{"rank", std::int64_t{1}}, {"label", std::string("alpha")}}, "second"),
        ListRow(309, {{"rank", std::int64_t{1}}, {"label", std::string("alpha")}}, "third")};
    source.revision = 7;
    data.SetList("source", source);
    data.Set("draft.phase", "idle");
    gui::GuiActionContext action;
    action.fallbackOperation = "append_list_item";
    action.listName = "source";
    action.hasListItemId = true;
    action.listItemId = 101;
    action.listIndex = 2;
    action.parameters = {{"target", "draft.rows"}, {"max_items", "2"}, {"set.draft.phase", "editing"}};
    Require(store.ApplyAction(action), "first local append failed");
    Require(store.ApplyAction(action), "repeated local append failed");
    const auto* appended = data.FindList("draft.rows");
    Require(appended && appended->items.size() == 2, "local append did not retain repeated sources");
    Check(appended->items[0].id != appended->items[1].id && appended->items[0].id != 101
            && appended->items[1].id != 101 && appended->items[0].text == "first"
            && appended->items[1].text == "first" && data.ResolveText("draft.phase") == "editing"
            && *data.FindList("source") == source && data.FindList("source")->revision == source.revision,
        "local append reused source identity, used visual index or changed its source");
    const auto before = *appended;
    const auto nextId = std::max(before.items[0].id, before.items[1].id) + 1;
    action.parameters["set.draft.phase"] = "wrong";
    const auto reject = [&](const std::string& reason) {
        Check(!store.ApplyAction(action) && *data.FindList("draft.rows") == before
                && data.FindList("draft.rows")->revision == before.revision
                && data.ResolveText("draft.phase") == "editing", reason);
    };
    reject("max_items overflow committed a list or attached assignment");
    for (const auto& limit : {std::string{}, std::string("0"), std::string("-1"), std::string("2x")})
    {
        action.parameters["max_items"] = limit;
        reject("invalid max_items was accepted: " + limit);
    }
    action.parameters["max_items"] = "8";
    action.listItemId = 999;
    reject("removed stable row was replaced with its stale index");
    action.listItemId = 101;
    action.hasListItemId = false;
    reject("append without stable row identity was accepted");
    action.hasListItemId = true;
    action.parameters["source"] = "absent";
    reject("append from a missing source was accepted");
    action.parameters.erase("source");
    auto disabled = source;
    disabled.items.front().fields["enabled"] = false;
    data.SetList("source", disabled);
    reject("disabled source row was appended");
    data.SetList("source", source);
    action.parameters["sort_field"] = "absent";
    reject("missing sort key committed partially allocated local identities");
    action.parameters.erase("sort_field");
    action.fallbackOperation = "clear_list";
    action.parameters["set.draft.phase"] = "cleared";
    Require(store.ApplyAction(action), "clear_list with attached assignment failed");
    Check(data.FindList("draft.rows")->items.empty() && data.ResolveText("draft.phase") == "cleared"
            && data.FindList("draft.rows")->revision == before.revision + 1,
        "clear_list did not clear rows and assignments together");
    auto reordered = source;
    std::reverse(reordered.items.begin(), reordered.items.end());
    data.SetList("source", reordered);
    action.fallbackOperation = "append_list_item";
    action.listIndex = 0;
    Require(store.ApplyAction(action), "append after clearing failed");
    const auto* afterClear = data.FindList("draft.rows");
    Check(afterClear->items.front().id == nextId && afterClear->items.front().text == "first",
        "failed operations consumed IDs, clear reused IDs, or reordered append lost stable identity");
    data.SetList("source", source);
    action.fallbackOperation = "replace_list";
    action.parameters["sort_field"] = "rank";
    action.parameters["set.draft.phase"] = "replaced";
    Require(store.ApplyAction(action), "sorted replacement failed");
    const auto replaced = *data.FindList("draft.rows");
    Require(replaced.items.size() == 3, "replacement retained destination rows");
    Check(replaced.items[0].text == "second" && replaced.items[1].text == "third"
            && replaced.items[2].text == "first"
            && replaced.items[0].id != replaced.items[1].id
            && replaced.items[0].id > nextId && replaced.items[1].id > nextId && replaced.items[2].id > nextId,
        "replacement failed stable numeric sorting or fresh identity allocation");
    action.parameters["sort_field"] = "label";
    Require(store.ApplyAction(action), "string-sorted replacement failed");
    const auto sorted = *data.FindList("draft.rows");
    Check(sorted.items[0].text == "second" && sorted.items[1].text == "third" && sorted.items[2].text == "first",
        "string sort did not preserve source tie order");
    action.parameters["set.draft.phase"] = "wrong";
    action.parameters["max_items"] = "2";
    Check(!store.ApplyAction(action) && *data.FindList("draft.rows") == sorted
            && data.FindList("draft.rows")->revision == sorted.revision && data.ResolveText("draft.phase") == "replaced",
        "oversized replacement committed its list or attached assignment");
    action.parameters["max_items"] = "8";
    action.parameters["sort_field"] = "rank";
    for (const gui::GuiDataValue& invalid : {gui::GuiDataValue(std::monostate{}),
        gui::GuiDataValue(std::string("mixed")), gui::GuiDataValue(std::numeric_limits<double>::infinity())})
    {
        auto invalidSource = source;
        invalidSource.items.front().fields["rank"] = invalid;
        data.SetList("source", invalidSource);
        Check(!store.ApplyAction(action) && *data.FindList("draft.rows") == sorted
                && data.FindList("draft.rows")->revision == sorted.revision && data.ResolveText("draft.phase") == "replaced",
            "invalid replacement sort keys bypassed atomic rollback");
    }
    data.SetList("source", source);
    data.Set("draft.first", std::int64_t{11});
    data.Set("draft.second", std::int64_t{22});
    action.fallbackOperation = "set_values";
    action.parameters = {{"set.draft.first", "$data:draft.second"}, {"set.draft.second", "$data:draft.first"}};
    Check(store.ApplyAction(action) && data.ResolveNumber("draft.first") == 22 && data.ResolveNumber("draft.second") == 11,
        "set_values did not read and assign a consistent pre-action snapshot");
    action.parameters = {{"set.draft.first", "99"}, {"set.draft.second", "invalid_integer"}};
    Check(!store.ApplyAction(action) && data.ResolveNumber("draft.first") == 22 && data.ResolveNumber("draft.second") == 11,
        "failed multi-key local assignment leaked a partial value");
    action.parameters = {{"set.draft.first", "99"}, {"set.draft.second", "$item:absent"}};
    Check(!store.ApplyAction(action) && data.ResolveNumber("draft.first") == 22 && data.ResolveNumber("draft.second") == 11,
        "missing row field became zero or leaked an attached assignment");
    action.fallbackOperation = "clear_list";
    action.parameters = {{"target", "draft.rows"}, {"set.draft.first", "invalid_integer"}};
    Check(!store.ApplyAction(action) && *data.FindList("draft.rows") == sorted
            && data.FindList("draft.rows")->revision == sorted.revision,
        "failed attached assignment still cleared the list");
}

void CheckListSelectionByIdentity()
{
    gui::GuiDeclarativeDataStore store;
    auto& data = *store.Registry();
    constexpr std::uint64_t first = 16448193729308019337ULL;
    gui::GuiListModel source;
    source.items = {ListRow(first, {{"kind", std::string("alpha")}}, "first"),
        ListRow(29, {{"kind", std::string("beta")}}, "different"),
        ListRow(18, {{"kind", std::string("alpha")}}, "last")};
    data.SetList("source", source);
    gui::GuiActionContext action;
    action.fallbackOperation = "select_list_ids";
    action.parameters = {{"source", "source"}, {"target", "selection"}, {"match_field", "kind"},
        {"match_value", "alpha"}, {"primary", "focus"}, {"count", "total"}, {"many", "group"}};
    Require(store.ApplyAction(action), "selecting existing row identities failed");
    const auto selected = *data.FindList("selection");
    Require(selected.size() == 2 && selected.items.front().id == first && selected.items.back().id == 18
            && selected.items.front().fields.empty() && data.ResolveText("focus") == std::to_string(first)
            && data.ResolveNumber("total") == 2 && data.ResolveBool("group"), "selection lost order or identity");
    source.items.push_back(source.items.front());
    data.SetList("source", source);
    Check(!store.ApplyAction(action), "duplicate identity accepted");
    action.parameters["match_value"] = "absent";
    Check(!store.ApplyAction(action) && *data.FindList("selection") == selected
            && data.FindList("selection")->revision == selected.revision && data.ResolveBool("group"),
        "invalid request changed the previous group");
    action.parameters["match_value"] = "beta";
    Check(store.ApplyAction(action) && data.ResolveText("focus") == "29" && data.ResolveNumber("total") == 1
            && !data.ResolveBool("group") && data.FindList("selection")->empty(), "singleton retained multiple selection");
}

void CheckStableListToggleAndUpsert()
{
    gui::GuiDeclarativeDataStore store;
    auto& data = *store.Registry();
    constexpr std::uint64_t selectedId = 9007199254740997ULL;
    gui::GuiListModel source;
    source.items = {ListRow(selectedId, {{"tag", std::string("alpha")}, {"rank", std::int64_t{2}}}, "selected"),
        ListRow(83, {{"tag", std::string("beta")}, {"rank", std::int64_t{1}}}, "other")};
    std::sort(source.items.begin(), source.items.end(), [](const auto& first, const auto& second) {
        return std::get<std::int64_t>(*first.Find("rank")) < std::get<std::int64_t>(*second.Find("rank"));
    });
    data.SetList("source", source);
    data.Set("draft.phase", "unchanged");
    gui::GuiActionContext action;
    action.fallbackOperation = "upsert_list_item";
    action.listName = "source";
    action.listItemId = selectedId;
    action.hasListItemId = true;
    action.listIndex = 0;
    action.parameters = {{"target", "draft.rows"}, {"set.draft.phase", "changed"}};
    Require(store.ApplyAction(action), "stable upsert after sorting failed");
    Check(ListIds(data.FindList("draft.rows")) == std::vector<std::uint64_t>{selectedId}
            && data.FindList("draft.rows")->items.front().text == "selected",
        "upsert used the stale visual index, rounded a >2^53 ID or allocated another identity");
    source.items.back().text = "updated";
    data.SetList("source", source);
    Require(store.ApplyAction(action), "existing stable upsert failed");
    Check(ListIds(data.FindList("draft.rows")) == std::vector<std::uint64_t>{selectedId}
            && data.FindList("draft.rows")->items.front().text == "updated",
        "upsert appended instead of replacing its stable row");
    action.fallbackOperation = "toggle_list_item";
    Require(store.ApplyAction(action), "stable toggle removal failed");
    Check(data.FindList("draft.rows")->items.empty(), "toggle retained an existing stable row");
    Require(store.ApplyAction(action), "stable toggle reinsertion failed");
    Check(ListIds(data.FindList("draft.rows")) == std::vector<std::uint64_t>{selectedId}
            && data.FindList("draft.rows")->items.front().text == "updated",
        "toggle roundtrip changed the source identity or copied the wrong row");
    const auto reject = [&](const std::string& reason) {
        const auto before = *data.FindList("draft.rows");
        const auto sourceBefore = *data.FindList("source");
        data.Set("draft.phase", "unchanged");
        Check(!store.ApplyAction(action) && *data.FindList("draft.rows") == before
                && data.FindList("draft.rows")->revision == before.revision
                && *data.FindList("source") == sourceBefore
                && data.ResolveText("draft.phase") == "unchanged", reason);
    };
    for (const auto* operation : {"upsert_list_item", "toggle_list_item"})
    {
        action.fallbackOperation = operation;
        for (const std::uint64_t missing : {std::uint64_t{0}, std::uint64_t{999}})
        {
            action.listItemId = missing;
            reject("explicit invalid stable identity fell back to the legacy index or committed set.*");
        }
    }
    action.fallbackOperation = "upsert_list_item";
    action.hasListItemId = false;
    action.phase = "click";
    reject("a click without a stable identity used the legacy index");
    action.phase.clear();
    action.listDataSource = "source";
    action.listDataBinding = "{active.source}";
    data.Set("active.source", "source");
    reject("a bound row without a stable identity used the legacy index");
    action.listDataSource.clear();
    action.listDataBinding.clear();
    Require(store.ApplyAction(action), "legacy index upsert failed");
    Check(ListIds(data.FindList("draft.rows")) == std::vector<std::uint64_t>{selectedId, 83},
        "legacy index lookup failed or allocated a new row identity");
    action.fallbackOperation = "toggle_list_item";
    Require(store.ApplyAction(action), "legacy index toggle failed");
    Check(ListIds(data.FindList("draft.rows")) == std::vector<std::uint64_t>{selectedId},
        "legacy toggle removed the wrong row");
    action.hasListItemId = true;
    action.listItemId = selectedId;
    auto duplicateSource = source;
    duplicateSource.items.push_back(source.items.back());
    data.SetList("source", duplicateSource);
    reject("ambiguous stable source identity was accepted");
    data.SetList("source", source);
    gui::GuiListModel sameTag;
    sameTag.items = {ListRow(501, {{"tag", std::string("alpha")}}, "replacement")};
    data.SetList("replacement", sameTag);
    action.listName = "replacement";
    action.listItemId = 501;
    action.fallbackOperation = "upsert_list_item";
    Require(store.ApplyAction(action), "default identity upsert with a shared tag failed");
    Check(ListIds(data.FindList("draft.rows")) == std::vector<std::uint64_t>{selectedId, 501},
        "default identity matching unexpectedly merged different IDs by tag");
    gui::GuiListModel original;
    original.items = {source.items.back()};
    data.SetList("draft.rows", original);
    action.parameters["match_field"] = "tag";
    Require(store.ApplyAction(action), "tag-matched upsert failed");
    Check(ListIds(data.FindList("draft.rows")) == std::vector<std::uint64_t>{501}
            && data.FindList("draft.rows")->items.front().text == "replacement",
        "tag upsert did not replace across IDs while retaining the source identity");
    action.listName = "source";
    action.listItemId = selectedId;
    action.fallbackOperation = "toggle_list_item";
    Require(store.ApplyAction(action), "cross-ID tag toggle removal failed");
    Check(data.FindList("draft.rows")->items.empty(), "tag toggle ignored a matching row with another ID");
    Require(store.ApplyAction(action), "tag toggle reinsertion failed");
    Check(ListIds(data.FindList("draft.rows")) == std::vector<std::uint64_t>{selectedId},
        "tag toggle reinsertion allocated a different stable identity");
    auto duplicateTarget = original;
    duplicateTarget.items.push_back(sameTag.items.front());
    data.SetList("draft.rows", duplicateTarget);
    for (const auto* operation : {"upsert_list_item", "toggle_list_item"})
    {
        action.fallbackOperation = operation;
        reject("duplicate destination match keys modified the list or attached set.*");
    }
    data.SetList("draft.rows", original);
    for (const auto* operation : {"upsert_list_item", "toggle_list_item"})
    {
        action.fallbackOperation = operation;
        auto disabled = source;
        disabled.items.back().fields["enabled"] = false;
        data.SetList("source", disabled);
        reject("disabled row changed an existing target or attached set.*");
        disabled = source;
        disabled.items.back().fields["enabledwhen"] = std::string("gate.closed");
        data.Set("gate.closed", false);
        data.SetList("source", disabled);
        reject("failed row condition changed an existing target or attached set.*");
    }
}

void CheckActionGuardsAndSequences(const Fixture& fixture)
{
    Asset asset;
    asset.kind = "gui_action_binding";
    const auto set = [](const std::string& name, const std::string& key, const std::string& value) {
        return Block("action", {Property("name", name), Property("phase", "click"), Property("local", "set_values"),
            Block("parameter", {Property("name", "set." + key), Property("value", value)})});
    };
    const auto sequence = [](const std::string& name, const std::vector<std::string>& steps) {
        auto body = Block("sequence", {});
        for (const auto& step : steps) body.children.push_back(Property("step", step));
        return Block("action", {Property("name", name), Property("phase", "click"), std::move(body)});
    };
    auto guarded = set("guarded", "draft.result", "accepted");
    guarded.children.push_back(Property("condition", "gate.open && gate.phase == 'ready'"));
    guarded.children.push_back(Property("source_widget", "confirm"));
    guarded.children.push_back(Property("event_source", "widget"));
    auto row = set("pick", "draft.result", "$item:value");
    row.children.push_back(Property("list", "choices"));
    row.children.push_back(Property("condition", "gate.open"));
    row.children.push_back(Property("event_source", "list"));
    asset.content = {guarded, row};
    adapter::GuiCommandRouter router;
    adapter::GuiQueryPublisher queries;
    gui::GuiDeclarativeDataStore local;
    auto data = local.Registry();
    data->Set("draft.result", std::string("unchanged"));
    data->Set("gate.open", true);
    data->Set("gate.phase", std::string("ready"));
    gui::GuiListModel choices;
    choices.items = {{42, "", {{"value", std::string("selected")}}},
        {99, "", {{"value", std::string("other")}}}};
    data->SetList("choices", choices);
    std::string message;
    Require(router.Bind({asset}, fixture.catalog, message), "guarded actions Bind failed: " + message);
    gui::GuiActionContext action;
    action.action = "guarded";
    action.phase = "click";
    action.widgetName = "confirm";
    const auto dispatch = [&] { return router.Dispatch(action, {}, local, queries, nullptr, fixture.policy); };
    const auto reject = [&](const std::string& reason) {
        data->Set("draft.result", std::string("unchanged"));
        const auto result = dispatch();
        Check(result.handled && !result.succeeded && !result.message.empty()
                && data->ResolveText("draft.result") == "unchanged", reason);
    };
    Require(dispatch().succeeded, "matching widget guard rejected an action");
    action.widgetName = "other";
    reject("source widget mismatch mutated local data");
    action.widgetName = "confirm";
    action.listName = "choices";
    reject("widget-only action accepted a list event without an item flag");
    action.listName.clear();
    action.hasListItemId = true;
    action.listItemId = 42;
    reject("widget-only action accepted an item event without a list name");
    action.hasListItemId = false;
    data->Set("gate.open", false);
    reject("false condition mutated local data");
    data->Set("gate.open", true);
    data->Remove("gate.phase");
    reject("missing condition input mutated local data");
    data->Set("gate.phase", std::string("ready"));
    action.action = "pick";
    action.listName = "choices";
    action.hasListItemId = true;
    action.listIndex = 0;
    action.listItemId = 99;
    Require(dispatch().succeeded, "valid stable row selection failed");
    Check(data->ResolveText("draft.result") == "other", "local routing used row index instead of stable identity");
    action.listItemId = 777;
    reject("nonexistent stable row committed string assignments");
    action.listItemId = 0;
    reject("zero stable row identity was accepted");
    action.listItemId = 42;
    data->Set("choices.available", false);
    reject("unavailable list committed a local selection");
    data->Remove("choices.available");
    data->RemoveList("choices");
    reject("missing list committed a local selection");
    data->SetList("choices", choices);
    auto invalid = asset;
    invalid.content.front().children.push_back(Property("list", "choices"));
    Check(!router.Bind({invalid}, fixture.catalog, message), "widget event source accepted a list constraint");
    invalid = asset;
    invalid.content.front().children.back().value = "unknown";
    Check(!router.Bind({invalid}, fixture.catalog, message), "unknown event source was accepted");
    invalid = asset;
    for (auto& property : invalid.content.front().children)
        if (property.key == "condition") property.value = "  \t";
    Check(!router.Bind({invalid}, fixture.catalog, message), "blank condition was accepted");

    asset.content = {set("clear", "draft.result", "")};
    Require(router.Bind({asset}, fixture.catalog, message), "explicit empty local parameter was rejected: " + message);
    action = {};
    action.action = "clear";
    action.phase = "click";
    action.parameters["set.draft.result"] = "caller value";
    data->Set("draft.result", std::string("unchanged"));
    Check(dispatch().succeeded && data->Find("draft.result") && data->ResolveText("draft.result").empty(),
        "explicit empty parameter did not clear the local value or override the caller parameter");
    invalid = asset;
    invalid.content.front().children.back().children.pop_back();
    Check(!router.Bind({invalid}, fixture.catalog, message), "parameter without a value field was accepted");
    invalid = asset;
    invalid.content.front().children.back().children.front().value.clear();
    Check(!router.Bind({invalid}, fixture.catalog, message), "parameter with an empty name was accepted");
    invalid = asset;
    invalid.content.front().children.back().children.push_back(Property("value", ""));
    Check(!router.Bind({invalid}, fixture.catalog, message), "duplicate empty parameter value was accepted");
    asset.content = {Block("action", {Property("name", "forward_empty"), Property("phase", "click"),
        Property("host", "refresh"), Block("parameter", {Property("name", "pending_path"), Property("value", "")})})};
    Require(router.Bind({asset}, fixture.catalog, message), "explicit empty host parameter was rejected: " + message);
    action.action = "forward_empty";
    action.parameters = {{"pending_path", "caller path"}};
    bool emptyHostCalled = false;
    const adapter::GuiCommandRouter::HostOperation emptyHost = [&](const std::string& operation,
        const gui::GuiActionContext& child, std::string&) {
        emptyHostCalled = true;
        const auto parameter = child.parameters.find("pending_path");
        return operation == "refresh" && parameter != child.parameters.end() && parameter->second.empty();
    };
    Check(router.Dispatch(action, {}, local, queries, nullptr, fixture.policy, emptyHost).succeeded && emptyHostCalled,
        "host callback lost its explicitly empty parameter");

    auto prepare = set("prepare", "draft.phase", "ready");
    auto begin = Block("action", {Property("name", "begin"), Property("phase", "click"),
        Property("host", "begin"), Property("condition", "draft.phase == 'ready'")});
    auto finish = set("finish", "draft.phase", "finished");
    asset.content = {prepare, begin, finish, sequence("start", {"prepare", "begin", "finish"})};
    Require(router.Bind({asset}, fixture.catalog, message), "sequence Bind failed: " + message);
    action = {};
    action.action = "start";
    action.phase = "click";
    std::size_t hostCalls = 0;
    bool hostSucceeded = true;
    const adapter::GuiCommandRouter::HostOperation host = [&](const std::string& operation,
        const gui::GuiActionContext& child, std::string& failure) {
        ++hostCalls;
        Check(operation == "begin" && child.action == "begin" && data->ResolveText("draft.phase") == "ready",
            "sequence did not execute local assignment before its declared host child");
        if (!hostSucceeded) failure = "host rejected";
        return hostSucceeded;
    };
    auto result = router.Dispatch(action, {}, local, queries, nullptr, fixture.policy, host);
    Check(result.succeeded && hostCalls == 1 && data->ResolveText("draft.phase") == "finished",
        "sequence did not execute its declared order");
    hostSucceeded = false;
    data->Set("draft.phase", std::string("initial"));
    result = router.Dispatch(action, {}, local, queries, nullptr, fixture.policy, host);
    Check(result.handled && !result.succeeded && hostCalls == 2 && data->ResolveText("draft.phase") == "ready"
            && result.message.find("begin") != std::string::npos && result.message.find("host rejected") != std::string::npos,
        "sequence continued after host failure or pretended earlier side effects were rolled back");
    auto rejectFirst = prepare;
    rejectFirst.children.push_back(Property("condition", "no"));
    asset.content = {rejectFirst, begin, sequence("start", {"prepare", "begin"})};
    Require(router.Bind({asset}, fixture.catalog, message), "guarded child sequence Bind failed");
    result = router.Dispatch(action, {}, local, queries, nullptr, fixture.policy, host);
    Check(!result.succeeded && hostCalls == 2, "sequence ran host after a rejected local child");
    asset.content = {row, begin, sequence("select_then_begin", {"pick", "begin"})};
    asset.content.back().children.push_back(Property("list", "choices"));
    Require(router.Bind({asset}, fixture.catalog, message), "list-qualified sequence Bind failed: " + message);
    action.action = "select_then_begin";
    action.listName = "choices";
    action.hasListItemId = true;
    action.listItemId = 99;
    hostSucceeded = true;
    Require(router.Dispatch(action, {}, local, queries, nullptr, fixture.policy, host).succeeded,
        "sequence lost its original stable row event");
    Check(data->ResolveText("draft.result") == "other", "sequence child did not resolve its source row");
    asset.content = {prepare, sequence("missing", {"absent"})};
    Check(!router.Bind({asset}, fixture.catalog, message), "missing sequence child was accepted");
    auto wrongPhase = prepare;
    for (auto& property : wrongPhase.children) if (property.key == "phase") property.value = "release";
    asset.content = {wrongPhase, sequence("start", {"prepare"})};
    Check(!router.Bind({asset}, fixture.catalog, message), "sequence accepted a child with the wrong phase");
    asset.content = {sequence("self", {"self"})};
    Check(!router.Bind({asset}, fixture.catalog, message), "direct sequence cycle was accepted");
    asset.content = {sequence("first", {"second"}), sequence("second", {"first"})};
    Check(!router.Bind({asset}, fixture.catalog, message), "indirect sequence cycle was accepted");
    asset.content = {prepare, sequence("empty", {})};
    Check(!router.Bind({asset}, fixture.catalog, message), "empty sequence was accepted");
    asset.content = {prepare, sequence("limit", std::vector<std::string>(256, "prepare"))};
    Require(router.Bind({asset}, fixture.catalog, message), "256-step sequence was rejected: " + message);
    action = {};
    action.action = "limit";
    action.phase = "click";
    Require(dispatch().succeeded, "bounded sequence did not dispatch");
    asset.content.back() = sequence("limit", std::vector<std::string>(257, "prepare"));
    Check(!router.Bind({asset}, fixture.catalog, message), "257-step sequence was accepted");
    Check(dispatch().succeeded, "failed sequence Bind replaced the previous valid routes");
    asset.content = {prepare, sequence("pair", {"prepare", "prepare"}),
        sequence("expanded", std::vector<std::string>(128, "pair"))};
    Check(!router.Bind({asset}, fixture.catalog, message), "expanded nested sequence bypassed its 256-step budget");
    asset.content = {prepare, sequence("mixed", {"prepare"})};
    asset.content.back().children.push_back(Property("local", "set_values"));
    Check(!router.Bind({asset}, fixture.catalog, message), "sequence accepted a second execution target");

    Fixture commandFixture;
    auto initialize = Block("action", {Property("name", "initialize"), Property("phase", "click"),
        Property("program", "tools::set_rank"), Property("subject", "player"),
        Block("input", {Property("name", "amount"), Property("data", "draft.amount")})});
    asset.content = {initialize, begin, sequence("start", {"initialize", "begin"})};
    Require(router.Bind({asset}, commandFixture.catalog, message), "program-host sequence Bind failed: " + message);
    adapter::GuiCommandRouter::Subjects subjects{{"player", {AlgorithmSemanticScopeSubjectKind::Entity,
        commandFixture.nodeType.value, commandFixture.nodes[0].value, {}}}};
    const auto rank = commandFixture.catalog.ResolveComponentFieldSlot(commandFixture.profileType, 1, "rank");
    Require(rank.has_value(), "program-host sequence target field is missing");
    const auto currentRank = [&] {
        return commandFixture.runtime->Query().Components().FindField(
            commandFixture.nodes[0], commandFixture.profileType, *rank);
    };
    std::int64_t amount = 37;
    hostCalls = 0;
    hostSucceeded = true;
    const adapter::GuiCommandRouter::HostOperation afterProgram = [&](const std::string& operation,
        const gui::GuiActionContext& child, std::string& failure) {
        ++hostCalls;
        Check(operation == "begin" && child.action == "begin" && currentRank()
                && *currentRank() == MechanismValue(amount), "host ran before its declared Context program");
        if (!hostSucceeded) failure = "host rejected";
        return hostSucceeded;
    };
    action.action = "start";
    data->Set("draft.amount", amount);
    result = router.Dispatch(action, subjects, local, queries, commandFixture.runtime.get(), commandFixture.policy, afterProgram);
    Check(result.succeeded && result.transaction && hostCalls == 1,
        "program-host sequence did not retain the authoritative result");
    data->Set("draft.amount", std::int64_t{101});
    result = router.Dispatch(action, subjects, local, queries, commandFixture.runtime.get(), commandFixture.policy, afterProgram);
    Check(result.handled && !result.succeeded && hostCalls == 1 && currentRank()
            && *currentRank() == MechanismValue(amount), "failed Context program continued to its host child");
    amount = 42;
    data->Set("draft.amount", amount);
    hostSucceeded = false;
    result = router.Dispatch(action, subjects, local, queries, commandFixture.runtime.get(), commandFixture.policy, afterProgram);
    Check(result.handled && !result.succeeded && result.transaction && static_cast<bool>(*result.transaction)
            && hostCalls == 2 && currentRank() && *currentRank() == MechanismValue(amount),
        "host failure erased an already committed Context program or claimed cross-host atomicity");
}

void CheckRowSourceWidgetGuards(const Fixture& fixture)
{
    auto localAction = Block("action", {Property("name", "row.pick"), Property("phase", "click"),
        Property("list", "choices"), Property("local", "set_values"), Property("source_widget_source", "event_widget"),
        Block("parameter", {Property("name", "set.guard.result"), Property("value", "changed")})});
    auto hostAction = Block("action", {Property("name", "row.focus"), Property("phase", "click"),
        Property("list", "choices"), Property("host", "focus"), Property("source_widget_source", "event_widget")});
    auto sequence = Block("action", {Property("name", "row.sequence"), Property("phase", "click"),
        Property("list", "choices"), Property("source_widget_source", "event_widget"),
        Block("sequence", {Property("step", "row.pick"), Property("step", "row.focus")})});
    Asset asset;
    asset.kind = "gui_action_binding";
    asset.content = {localAction, hostAction, sequence};
    adapter::GuiCommandRouter router;
    std::string message;
    Require(router.Bind({asset}, fixture.catalog, message), "row source widget Bind failed: " + message);
    adapter::GuiQueryPublisher queries;
    gui::GuiDeclarativeDataStore local;
    auto& data = *local.Registry();
    constexpr std::uint64_t selectedId = 9007199254740993ULL;
    gui::GuiListModel rows;
    rows.items = {ListRow(42, {{"event_widget", std::string("other_button")}}),
        ListRow(selectedId, {{"event_widget", std::string("selected_button")}})};
    data.SetList("choices", rows);
    data.Set("event_widget", std::string("selected_button"));
    gui::GuiActionContext event;
    event.phase = "click";
    event.listName = "choices";
    event.hasListItemId = true;
    event.listItemId = selectedId;
    event.listIndex = 0;
    event.widgetName = "selected_button";
    std::size_t hostCalls = 0;
    const adapter::GuiCommandRouter::HostOperation host = [&](const std::string& operation,
        const gui::GuiActionContext&, std::string&) {
        ++hostCalls;
        return operation == "focus";
    };
    const auto dispatch = [&] { return router.Dispatch(event, {}, local, queries, nullptr, fixture.policy, host); };
    for (const auto* action : {"row.pick", "row.focus", "row.sequence"})
    {
        event.action = action;
        Check(dispatch().succeeded, "row source widget used an index or rounded a stable ID above 2^53");
    }
    Check(data.ResolveText("guard.result") == "changed" && hostCalls == 2,
        "valid row widget guard did not execute its local/host/sequence targets");
    const auto reject = [&](const std::string& reason) {
        for (const auto* action : {"row.pick", "row.focus", "row.sequence"})
        {
            event.action = action;
            data.Set("guard.result", std::string("unchanged"));
            const auto beforeHosts = hostCalls;
            const auto result = dispatch();
            Check(result.handled && !result.succeeded && !result.message.empty()
                    && data.ResolveText("guard.result") == "unchanged" && hostCalls == beforeHosts, reason);
        }
    };
    event.widgetName = "other_button";
    reject("row widget mismatch invoked a target");
    event.widgetName = "selected_button";
    event.listIndex = 1;
    event.listItemId = 999;
    reject("missing row ID fell back to the visual index");
    event.listItemId = 0;
    reject("zero row ID fell back to the visual index");
    event.listItemId = selectedId;
    event.hasListItemId = false;
    reject("row widget guard accepted an event without a stable identity");
    event.hasListItemId = true;
    auto duplicate = rows;
    duplicate.items.push_back(rows.items.back());
    data.SetList("choices", duplicate);
    reject("duplicate row IDs were accepted because their widget strings matched");
    auto missing = rows;
    missing.items.back().fields.clear();
    data.SetList("choices", missing);
    reject("missing row widget field fell back to a global key");
    auto invalidType = rows;
    invalidType.items.back().fields["event_widget"] = std::int64_t{37};
    data.SetList("choices", invalidType);
    event.widgetName = "37";
    reject("row widget field coerced a non-String value");
    invalidType.items.back().fields["event_widget"] = std::string{};
    data.SetList("choices", invalidType);
    event.widgetName.clear();
    reject("empty row and event widget names satisfied the source guard");
    event.widgetName = "selected_button";
    data.SetList("choices", rows);
    data.Set("choices.available", false);
    reject("unavailable list supplied a trusted event widget");
    data.Remove("choices.available");
    data.RemoveList("choices");
    reject("missing list supplied a trusted event widget");
    data.SetList("choices", rows);
    auto conflicting = localAction;
    conflicting.children.push_back(Property("source_widget", "selected_button"));
    asset.content = {conflicting};
    Check(!router.Bind({asset}, fixture.catalog, message), "literal and row-derived source widgets were accepted together");
    auto noList = localAction;
    noList.children.erase(std::remove_if(noList.children.begin(), noList.children.end(),
        [](const auto& property) { return property.key == "list"; }), noList.children.end());
    asset.content = {noList};
    Check(!router.Bind({asset}, fixture.catalog, message), "row source widget without a bound list was accepted");
    for (const auto* key : {"", "   "})
    {
        auto invalidSource = localAction;
        for (auto& property : invalidSource.children)
            if (property.key == "source_widget_source") property.value = key;
        asset.content = {invalidSource};
        Check(!router.Bind({asset}, fixture.catalog, message), "empty row source widget field was accepted");
    }
    event.action = "row.pick";
    Check(dispatch().succeeded, "failed row widget Bind replaced the previous valid routes");
}

void CheckDeclaredActionSubjects()
{
    Fixture fixture;
    QueryBindingDefinition query;
    query.subject = QuerySubjectKind::World;
    query.terminal = QueryTerminalKind::Expression;
    query.cardinality = QueryCardinality::ExactlyOne;
    auto parameter = Field("rows", MechanismValueKind::List);
    parameter.required = true;
    query.inputs.push_back(parameter);
    query.expression.emplace();
    query.expression->root = 0;
    query.expression->nodes.emplace_back();
    query.expression->nodes.front().kind = AlgorithmSemanticExpressionKind::InputParameter;
    query.expression->nodes.front().fieldName = "rows";
    auto rows = Binding("subject.rows", "", query);
    rows.content.push_back(Block("projection", {Property("query", "subject.rows"),
        Property("rows", "list"), Property("row_key", "id")}));
    Asset aliases;
    aliases.kind = "gui_subject_binding";
    aliases.content = {Block("subject", {Property("name", "selected"), Property("query", "subject.rows"),
        Property("row_source", "selection.id"), Property("field", "target")})};
    adapter::GuiQueryPublisher publisher;
    Bind(publisher, fixture, {rows, aliases});
    gui::GuiDeclarativeDataStore local;
    auto& data = *local.Registry();
    data.Set("selection.id", std::string("41"));
    data.Set("draft.amount", std::int64_t{37});
    const auto row = [&](std::int64_t id, EntityId entity) {
        return MechanismValue(MechanismValue::Object{{"id", MechanismValue(id)},
            {"target", MechanismValue(MechanismReference{MechanismReferenceKind::Entity, fixture.nodeType.value, entity.value})}});
    };
    MechanismValue::Object inputs{{"rows", MechanismValue(MechanismValue::List{
        row(41, fixture.nodes[1]), row(83, fixture.nodes[2])})}};
    const auto publish = [&] {
        publisher.Publish(fixture.runtime->Query(), fixture.catalog, {}, data, fixture.policy, inputs);
    };
    auto preview = Binding("alias.preview_rank", "selected", fixture.Read());
    preview.kind = "gui_preview_queries";
    Asset actions;
    actions.kind = "gui_action_binding";
    const auto command = [&](const std::string& name, const std::string& subject) {
        return Block("action", {Property("name", name), Property("phase", "click"),
            Property("program", "tools::set_rank"), Property("subject", subject),
            Block("input", {Property("name", "amount"), Property("data", "draft.amount")})});
    };
    actions.content = {command("commit", "selected"), command("preview", "selected"), command("legacy", "player")};
    actions.content[1].children.push_back(Property("preview_asset", preview.canonicalName));
    adapter::GuiCommandRouter router;
    std::string message;
    Require(router.Bind({actions, preview}, fixture.catalog, message), "subject router Bind failed: " + message);
    adapter::GuiCommandRouter::Subjects external{
        {"selected", {AlgorithmSemanticScopeSubjectKind::Entity, fixture.nodeType.value, fixture.nodes[0].value, {}}},
        {"player", {AlgorithmSemanticScopeSubjectKind::Entity, fixture.nodeType.value, fixture.nodes[0].value, {}}}};
    gui::GuiActionContext event;
    event.action = "commit";
    event.phase = "click";
    const auto dispatch = [&] {
        return router.Dispatch(event, external, local, publisher, fixture.runtime.get(), fixture.policy);
    };
    const auto initialRevision = fixture.world.Revision();
    Check(!dispatch().succeeded && fixture.world.Revision() == initialRevision,
        "unpublished declared subject fell back to a host alias");
    publish();
    event.action = "preview";
    auto result = dispatch();
    Check(result.succeeded && result.preview && data.ResolveNumber("alias.preview_rank") == 37
            && fixture.world.Revision() == initialRevision,
        "preview did not use the published subject or modified authoritative state");
    event.action = "commit";
    result = dispatch();
    const auto rank = fixture.catalog.ResolveComponentFieldSlot(fixture.profileType, 1, "rank");
    Require(rank.has_value(), "subject command target field is missing");
    const auto hasRank = [&](EntityId entity, std::int64_t value) {
        const auto* actual = fixture.runtime->Query().Components().FindField(entity, fixture.profileType, *rank);
        return actual && *actual == MechanismValue(value);
    };
    Check(result.succeeded && hasRank(fixture.nodes[1], 37) && hasRank(fixture.nodes[0], 1),
        "declared stable-row subject did not override the supplied host alias");
    const auto revision = fixture.world.Revision();
    Check(!dispatch().succeeded && fixture.world.Revision() == revision,
        "stale declared subject permitted a command or host fallback");
    data.Set("selection.id", std::string("999"));
    publish();
    Check(!dispatch().succeeded && fixture.world.Revision() == revision,
        "missing stable row permitted host subject fallback");
    data.Set("selection.id", std::string("41"));
    inputs["rows"] = MechanismValue(MechanismValue::List{row(83, fixture.nodes[2])});
    publish();
    Check(!dispatch().succeeded && fixture.world.Revision() == revision,
        "removed stable row retained its previous declared subject");
    event.action = "legacy";
    Check(dispatch().succeeded && hasRank(fixture.nodes[0], 37),
        "undeclared external subject compatibility was lost");
    actions.content.push_back(Block("action", {Property("name", "select"), Property("phase", "click"),
        Property("local", "set_values"), Block("parameter", {Property("name", "set.selection.id"), Property("value", "83")})}));
    actions.content.push_back(Block("action", {Property("name", "refresh"), Property("phase", "click"), Property("host", "refresh")}));
    actions.content.push_back(Block("action", {Property("name", "choose"), Property("phase", "click"),
        Block("sequence", {Property("step", "select"), Property("step", "refresh"), Property("step", "commit")})}));
    Require(router.Bind({actions, preview}, fixture.catalog, message), "subject sequence Bind failed: " + message);
    event.action = "choose";
    const adapter::GuiCommandRouter::HostOperation refresh = [&](const std::string& operation,
        const gui::GuiActionContext&, std::string&) {
        if (operation != "refresh") return false;
        publish();
        return true;
    };
    result = router.Dispatch(event, external, local, publisher, fixture.runtime.get(), fixture.policy, refresh);
    Check(result.succeeded && hasRank(fixture.nodes[2], 37),
        "sequence did not consume refreshed aliases after local selection");

    gui::GuiListModel routeRows;
    routeRows.items.push_back(ListRow(83, {{"kind", std::string("preview")}}));
    data.SetList("route.rows", routeRows);
    data.Set("route.id", std::string("83"));
    data.Set("route.ok", true);
    Asset routes;
    routes.kind = "gui_action_binding";
    routes.content = {
        Block("action", {Property("name", "entry"), Property("phase", "click"),
            Block("dispatch", {Block("case", {Property("when", "route.ok"), Property("step", "submit"),
                Property("list", "route.rows"), Property("row_source", "route.id")})})}),
        Block("action", {Property("name", "submit"), Property("phase", "click"), Property("list", "route.rows"),
            Block("dispatch", {Block("case", {Property("when", "item.kind == 'preview'"), Property("step", "do")})})}),
        Block("action", {Property("name", "do"), Property("phase", "click"), Property("host", "chosen")})};
    Require(router.Bind({routes}, fixture.catalog, message), "action dispatch Bind failed: " + message);
    auto routeEvent = event;
    routeEvent.action = "entry";
    int invocations = 0;
    const auto choose = [&] {
        return router.Dispatch(routeEvent, {}, local, publisher, fixture.runtime.get(), fixture.policy,
            [&](const std::string& operation, const gui::GuiActionContext& context, std::string&) {
                ++invocations;
                return operation == "chosen" && context.hasListItemId && context.listItemId == 83;
            });
    };
    Check(choose().succeeded && invocations == 1, "dispatch lost the selected stable row");
    data.Set("route.id", std::string("84"));
    Check(!choose().succeeded && invocations == 1, "dispatch reused a removed row");
    data.Set("route.id", std::int64_t{83});
    data.Set("route.ok", false);
    Check(!choose().succeeded && invocations == 1, "dispatch accepted an unmatched condition");

    auto currentLocal = Block("action", {Property("name", "current.local"), Property("phase", "click"),
        Property("local", "set_values"), Property("requires_current", "yes"), Property("context_subject", "selected"),
        Block("parameter", {Property("name", "set.guard.result"), Property("value", "changed")})});
    auto currentHost = Block("action", {Property("name", "current.host"), Property("phase", "click"),
        Property("host", "focus"), Property("requires_current", "yes"), Property("context_subject", "selected")});
    auto currentSequence = Block("action", {Property("name", "current.sequence"), Property("phase", "click"),
        Property("requires_current", "yes"), Property("context_subject", "selected"),
        Block("sequence", {Property("step", "current.local"), Property("step", "current.host")})});
    auto snapshotOnly = Block("action", {Property("name", "current.snapshot"), Property("phase", "click"),
        Property("local", "set_values"), Property("requires_current", "yes"),
        Block("parameter", {Property("name", "set.guard.result"), Property("value", "snapshot")})});
    auto legacyLocal = Block("action", {Property("name", "legacy.local"), Property("phase", "click"),
        Property("local", "set_values"), Property("requires_current", "no"),
        Block("parameter", {Property("name", "set.guard.result"), Property("value", "legacy")})});
    auto undeclared = currentLocal;
    for (auto& property : undeclared.children)
    {
        if (property.key == "name") property.value = "current.undeclared";
        if (property.key == "context_subject") property.value = "absent";
    }
    Asset guardedActions;
    guardedActions.kind = "gui_action_binding";
    guardedActions.content = {currentLocal, currentHost, currentSequence, snapshotOnly, legacyLocal, undeclared};
    Require(router.Bind({guardedActions}, fixture.catalog, message), "current-context guard Bind failed: " + message);
    std::size_t guardedHostCalls = 0;
    const adapter::GuiCommandRouter::HostOperation guardedHost = [&](const std::string& operation,
        const gui::GuiActionContext&, std::string&) {
        ++guardedHostCalls;
        return operation == "focus";
    };
    const auto guardedDispatch = [&](const std::string& name, const adapter::GuiCommandRouter::Subjects& provided,
        runtime::KernelRuntime* activeRuntime) {
        auto guardedEvent = event;
        guardedEvent.action = name;
        return router.Dispatch(guardedEvent, provided, local, publisher, activeRuntime, fixture.policy, guardedHost);
    };
    const auto rejectContext = [&](const std::string& name, const adapter::GuiCommandRouter::Subjects& provided,
        runtime::KernelRuntime* activeRuntime, const std::string& reason) {
        data.Set("guard.result", std::string("unchanged"));
        const auto beforeHosts = guardedHostCalls;
        const auto beforeRevision = fixture.world.Revision();
        const auto rejected = guardedDispatch(name, provided, activeRuntime);
        Check(rejected.handled && !rejected.succeeded && !rejected.message.empty()
                && data.ResolveText("guard.result") == "unchanged" && guardedHostCalls == beforeHosts
                && fixture.world.Revision() == beforeRevision, reason);
    };
    for (const auto* name : {"current.local", "current.host", "current.sequence"})
        rejectContext(name, {}, fixture.runtime.get(), "stale publication bypassed the local/host/sequence guard");
    publish();
    const adapter::GuiCommandRouter::Subjects matching = publisher.Subjects();
    for (const auto* name : {"current.local", "current.host", "current.sequence"})
    {
        rejectContext(name, {}, nullptr, "guarded action executed without a runtime");
        rejectContext(name, external, fixture.runtime.get(), "conflicting external player identity was accepted");
        Check(guardedDispatch(name, {}, fixture.runtime.get()).succeeded,
            "current declared context required a redundant external subject map");
        Check(guardedDispatch(name, matching, fixture.runtime.get()).succeeded,
            "matching external context was rejected");
    }
    auto wrongType = matching;
    ++wrongType.at("selected").type;
    rejectContext("current.local", wrongType, fixture.runtime.get(), "context type conflict was ignored");
    auto wrongKind = matching;
    wrongKind.at("selected").kind = AlgorithmSemanticScopeSubjectKind::Relation;
    rejectContext("current.host", wrongKind, fixture.runtime.get(), "context kind conflict was ignored");
    auto fakeAlias = matching;
    fakeAlias.emplace("absent", matching.at("selected"));
    rejectContext("current.undeclared", fakeAlias, fixture.runtime.get(), "context accepted an undeclared external alias");
    Fixture otherRuntime;
    rejectContext("current.local", matching, otherRuntime.runtime.get(), "context accepted a different world publication");
    data.Set("selection.id", std::string("999"));
    publish();
    for (const auto* name : {"current.local", "current.host", "current.sequence"})
        rejectContext(name, matching, fixture.runtime.get(), "Missing declared context fell back to an external alias");
    Check(guardedDispatch("current.snapshot", {}, fixture.runtime.get()).succeeded,
        "snapshot-only guard unexpectedly required a context alias");
    Check(guardedDispatch("legacy.local", {}, nullptr).succeeded && data.ResolveText("guard.result") == "legacy",
        "explicitly disabled current-context guard changed legacy local routing");
    for (const auto* flag : {"true", "", "no"})
    {
        auto invalidGuard = currentLocal;
        for (auto& property : invalidGuard.children)
            if (property.key == "requires_current") property.value = flag;
        Asset invalidActions;
        invalidActions.kind = "gui_action_binding";
        invalidActions.content = {invalidGuard};
        Check(!router.Bind({invalidActions}, fixture.catalog, message), "invalid current-context flag was accepted");
    }
    auto missingFlag = currentLocal;
    missingFlag.children.erase(std::remove_if(missingFlag.children.begin(), missingFlag.children.end(),
        [](const auto& property) { return property.key == "requires_current"; }), missingFlag.children.end());
    Asset invalidActions;
    invalidActions.kind = "gui_action_binding";
    invalidActions.content = {missingFlag};
    Check(!router.Bind({invalidActions}, fixture.catalog, message), "context_subject without requires_current=yes was accepted");
    Check(guardedDispatch("legacy.local", {}, nullptr).succeeded, "failed guard Bind replaced the previous valid routes");
}

void CheckDynamicListActions(const Fixture& fixture)
{
    Asset asset;
    asset.kind = "gui_action_binding";
    asset.content = {
        Block("action", {Property("name", "pick"), Property("phase", "click"), Property("list", "cards"),
            Property("local", "set_value"), Property("source_widget_source", "button"),
            Block("parameter", {Property("name", "target"), Property("value", "selection.id")}),
            Block("parameter", {Property("name", "type"), Property("value", "string")}),
            Block("parameter", {Property("name", "value"), Property("value", "$list_item_id")}),
            Block("parameter", {Property("name", "set.selection.tag"), Property("value", "$item:tag")}),
            Block("parameter", {Property("name", "set.selection.slot"), Property("value", "$list")})}),
        Block("action", {Property("name", "notify"), Property("phase", "click"), Property("host", "notify")}),
        Block("action", {Property("name", "external"), Property("phase", "click"), Property("list", "external.slot"),
            Property("event_source", "list"), Property("host", "notify")})};
    adapter::GuiCommandRouter router;
    std::string message;
    Require(router.Bind({asset}, fixture.catalog, message), "dynamic list Bind failed: " + message);
    adapter::GuiQueryPublisher queries;
    gui::GuiDeclarativeDataStore local;
    auto& data = *local.Registry();
    constexpr std::uint64_t selectedId = 9007199254740997ULL;
    gui::GuiListModel rows;
    rows.items = {ListRow(42, {{"tag", std::string("first")}}),
        ListRow(selectedId, {{"tag", std::string("chosen")}, {"button", std::string("pick_button")}})};
    data.SetList("view.all", rows);
    data.SetList("view.other", rows);
    data.Set("active.view", "view.all");
    gui::GuiActionContext event;
    event.action = "pick";
    event.phase = "click";
    event.widgetName = "pick_button";
    event.listName = "cards";
    event.listDataBinding = "{active.view}";
    event.listDataSource = data.ResolveDataPath(event.listDataBinding);
    event.listIndex = 0;
    event.hasListItemId = true;
    event.listItemId = selectedId;
    int calls = 0;
    const auto dispatch = [&] {
        return router.Dispatch(event, {}, local, queries, nullptr, fixture.policy,
            [&](const auto&, const auto&, auto&) { ++calls; return true; });
    };
    Require(dispatch().succeeded && data.ResolveText("selection.id") == std::to_string(selectedId)
            && data.ResolveText("selection.tag") == "chosen" && data.ResolveText("selection.slot") == "cards",
        "dynamic list action confused the routing name, resolved row and visual index");
    std::reverse(rows.items.begin(), rows.items.end());
    data.SetList("view.all", rows);
    event.listIndex = 1;
    data.Set("selection.tag", "reset");
    Check(dispatch().succeeded && data.ResolveText("selection.tag") == "chosen",
        "reordered dynamic list lost its stable row");
    data.SetList("cards", rows);
    data.Set("selection.id", "unchanged");
    data.Set("selection.tag", "unchanged");
    const auto reject = [&](const std::string& reason) {
        const auto result = dispatch();
        event.action = "notify";
        const auto fallback = dispatch();
        event.action = "pick";
        auto direct = event;
        direct.fallbackOperation = "set_values";
        direct.parameters = {{"set.selection.tag", "$item:tag"}};
        Check(result.handled && !result.succeeded && fallback.handled && !fallback.succeeded && !calls
                && !local.ApplyAction(direct) && data.ResolveText("selection.id") == "unchanged"
                && data.ResolveText("selection.tag") == "unchanged", reason);
    };
    data.Set("active.view", "view.other");
    reject("stale dynamic action followed the selector to another list with identical IDs");
    data.Set("active.view", "view.all");
    data.Set("view.all.available", false);
    reject("unavailable dynamic source fell back to the slot");
    data.Remove("view.all.available");
    auto invalid = rows;
    invalid.items.erase(invalid.items.begin());
    data.SetList("view.all", invalid);
    reject("removed dynamic row fell back to the slot");
    invalid = rows;
    invalid.items.push_back(rows.items.front());
    data.SetList("view.all", invalid);
    reject("duplicate dynamic row executed a local or host action");
    data.SetList("view.all", rows);
    data.SetList("duplicate.target", invalid);
    for (const auto* operation : {"erase_list_item", "update_list_item"})
    {
        auto edit = event;
        edit.fallbackOperation = operation;
        edit.parameters = {{"target", "duplicate.target"}, {"field.tag", "changed"}, {"set.selection.tag", "changed"}};
        Check(!local.ApplyAction(edit) && *data.FindList("duplicate.target") == invalid
                && data.ResolveText("selection.tag") == "unchanged",
            "ambiguous target ID changed rows or committed attached assignments");
    }
    event.listDataBinding.clear();
    reject("source without a binding bypassed dynamic validation");
    event.listDataBinding = "{active.view}";
    event.listDataSource.clear();
    reject("binding without a resolved source fell back to the slot");
    event.listDataBinding.clear();
    event.listName = "external.slot";
    event.action = "external";
    Check(dispatch().succeeded && calls == 1, "external host row unexpectedly required a registry list");
}

void CheckListActionRouting(const Fixture& fixture)
{
    const auto binding = [](const std::string& list, const std::string& phase, const std::string& value) {
        return Block("action", {Property("name", "select"), Property("phase", phase), Property("list", list),
            Property("local", "set_values"), Block("parameter", {Property("name", "set.draft.route"), Property("value", value)})});
    };
    Asset asset;
    asset.kind = "gui_action_binding";
    asset.content = {binding("first", "click", "first-click"), binding("second", "click", "second-click"),
        binding("first", "drag_end", "first-drag")};
    adapter::GuiCommandRouter router;
    std::string message;
    Require(router.Bind({asset}, fixture.catalog, message), "list-qualified router Bind failed: " + message);
    gui::GuiDeclarativeDataStore local;
    adapter::GuiQueryPublisher queries;
    gui::GuiListModel rows;
    rows.items.push_back({42, "", {}});
    local.Registry()->SetList("first", rows);
    local.Registry()->SetList("second", rows);
    gui::GuiActionContext action;
    action.action = "select";
    action.hasListItemId = true;
    action.listItemId = 42;
    for (const auto& route : {std::array<std::string, 3>{"first", "click", "first-click"},
        std::array<std::string, 3>{"second", "click", "second-click"},
        std::array<std::string, 3>{"first", "drag_end", "first-drag"}})
    {
        action.listName = route[0];
        action.phase = route[1];
        const auto result = router.Dispatch(action, {}, local, queries, nullptr, fixture.policy);
        Check(result.handled && result.succeeded && local.Registry()->ResolveText("draft.route") == route[2],
            "router conflated action name, phase or source list");
    }
    action.listName = "absent";
    Check(!router.Dispatch(action, {}, local, queries, nullptr, fixture.policy).handled,
        "unknown source list matched another list action");
    action.listName = "first";
    action.hasListItemId = false;
    Check(!router.Dispatch(action, {}, local, queries, nullptr, fixture.policy).succeeded,
        "list-qualified local route accepted missing identity");
    asset.content.push_back(asset.content.front());
    Check(!router.Bind({asset}, fixture.catalog, message), "duplicate action name/phase/list tuple was accepted");
    CheckActionGuardsAndSequences(fixture);
    CheckRowSourceWidgetGuards(fixture);
    CheckDynamicListActions(fixture);
    CheckDeclaredActionSubjects();
}

void CheckPreviewIsolation()
{
    Fixture fixture;
    const auto rank = fixture.catalog.ResolveComponentFieldSlot(fixture.profileType, 1, "rank");
    Require(rank.has_value(), "preview fixture has no rank field");
    const RngStreamId stream{93001};
    WorldTransaction seed;
    seed.commands = {WorldCommand::CreateRngStream(stream, 12345), WorldCommand::AdvanceRngStream(stream, 0, 5),
        WorldCommand::ScheduleEvent(AlgorithmEventTypeId{93002}, {}, fixture.world.Tick() + 10, 3, MechanismValue("pending"))};
    Require(static_cast<bool>(fixture.runtime->ApplyImmediate(seed, fixture.world.Tick())), "preview state seed failed");
    WorldTransaction queued;
    queued.commands.push_back(WorldCommand::SetComponentField(fixture.nodes[0], fixture.profileType, *rank,
        SharedMechanismValue(std::int64_t{99})));
    Require(fixture.runtime->Enqueue(std::move(queued), fixture.world.Tick() + 20, 2) != 0, "preview command queue seed failed");
    const auto save = [&] {
        std::vector<std::uint8_t> bytes;
        Require(static_cast<bool>(persistence::RuntimePersistenceService{}.Save(*fixture.runtime, bytes)), "preview isolation save failed");
        return bytes;
    };
    const auto before = save();
    const auto events = fixture.runtime->Events().Pending();
    const auto nextEvent = fixture.runtime->Events().NextSequence();
    const auto pendingAlgorithms = fixture.runtime->PendingAlgorithmEventCount();
    const auto original = fixture.runtime->AcquireQuerySnapshot();
    Require(!events.empty() && !fixture.world.AlgorithmEvents().Empty() && !fixture.runtime->Commands().Empty(),
        "preview isolation fixture requires nonempty queues");
    const auto eventsUnchanged = [&] {
        const auto& current = fixture.runtime->Events().Pending();
        if (current.size() != events.size() || fixture.runtime->Events().NextSequence() != nextEvent) return false;
        for (std::size_t index = 0; index < events.size(); ++index)
        {
            const auto& first = events[index];
            const auto& second = current[index];
            if (first.sequence != second.sequence || first.tick != second.tick
                || first.transactionSequence != second.transactionSequence || first.payload.index() != second.payload.index()) return false;
            if (const auto* created = std::get_if<RngStreamCreatedChange>(&first.payload))
            {
                const auto& other = std::get<RngStreamCreatedChange>(second.payload);
                if (created->stream != other.stream || created->seed != other.seed) return false;
            }
            else if (const auto* advanced = std::get_if<RngStreamAdvancedChange>(&first.payload))
            {
                const auto& other = std::get<RngStreamAdvancedChange>(second.payload);
                if (advanced->stream != other.stream || advanced->previousDrawCount != other.previousDrawCount
                    || advanced->currentDrawCount != other.currentDrawCount) return false;
            }
            else if (const auto* scheduled = std::get_if<ScheduledEventAddedChange>(&first.payload))
            {
                const auto& firstEvent = scheduled->event;
                const auto& secondEvent = std::get<ScheduledEventAddedChange>(second.payload).event;
                if (firstEvent.sequence != secondEvent.sequence || firstEvent.type != secondEvent.type
                    || firstEvent.target != secondEvent.target || firstEvent.dueTick != secondEvent.dueTick
                    || firstEvent.priority != secondEvent.priority || firstEvent.payload != secondEvent.payload) return false;
            }
            else if (const auto* committed = std::get_if<WorldTransactionCommittedEvent>(&first.payload))
            {
                const auto& other = std::get<WorldTransactionCommittedEvent>(second.payload);
                if (committed->changedInstances != other.changedInstances || committed->changedObjects != other.changedObjects) return false;
            }
            else return false;
        }
        return true;
    };
    const auto unchanged = [&] {
        return save() == before && eventsUnchanged() && fixture.runtime->PendingAlgorithmEventCount() == pendingAlgorithms
            && fixture.world.RngStreams().Find(stream) && fixture.world.RngStreams().Find(stream)->drawCount == 5
            && fixture.runtime->AcquireQuerySnapshot() == original;
    };
    runtime::SemanticEffectArguments arguments;
    arguments.subject = runtime::SemanticScopeSubject{AlgorithmSemanticScopeSubjectKind::Entity,
        fixture.nodeType.value, fixture.nodes[0].value, {}};
    arguments.inputs = {{"amount", MechanismValue(std::int64_t{37})}};
    const auto program = StableContextProgramId("tools::set_rank");
    runtime::WorldQuerySnapshotHandle projection;
    const auto preview = fixture.runtime->PreviewContextProgram(program, {}, arguments, fixture.policy, projection);
    Require(static_cast<bool>(preview) && projection, "same-program preview failed");
    const auto projected = projection;
    const auto* previewRank = projected->Components().FindField(fixture.nodes[0], fixture.profileType, *rank);
    Check(previewRank && *previewRank == MechanismValue(std::int64_t{37}) && unchanged(),
        "preview changed the source world, events, RNG, inbox, command queue or snapshot");
    auto invalid = arguments;
    invalid.inputs["amount"] = MechanismValue(std::int64_t{101});
    Check(!fixture.runtime->PreviewContextProgram(program, {}, invalid, fixture.policy, projection)
            && !projection && unchanged(), "failed preview returned an old success projection or mutated the source");
    projection = projected;
    Check(!fixture.runtime->PreviewContextProgram(StableContextProgramId("tools::absent"), {}, arguments, fixture.policy, projection)
            && !projection && unchanged(), "missing preview program retained a success projection");
    projection = projected;
    auto limited = fixture.policy;
    limited.instructionBudget = 0;
    Check(!fixture.runtime->PreviewContextProgram(program, {}, arguments, limited, projection)
            && !projection && unchanged(), "budget-failed preview retained a projection or source mutation");

    auto queries = Binding("preview.rank", "player", fixture.Read());
    queries.kind = "gui_preview_queries";
    Asset actions;
    actions.kind = "gui_action_binding";
    const auto command = [&](const std::string& phase) {
        return Block("action", {Property("name", "edit"), Property("phase", phase), Property("subject", "player"),
            Property("program", "tools::set_rank"), Block("input", {Property("name", "amount"), Property("data", "draft.amount")})});
    };
    actions.content = {command("drag"), command("drag_end")};
    actions.content.front().children.push_back(Property("preview_asset", queries.canonicalName));
    adapter::GuiCommandRouter router;
    std::string message;
    Require(router.Bind({actions, queries}, fixture.catalog, message), "preview router Bind failed: " + message);
    adapter::GuiCommandRouter::Subjects subjects{{"player", *arguments.subject}};
    adapter::GuiQueryPublisher publisher;
    gui::GuiDeclarativeDataStore local;
    auto& data = *local.Registry();
    gui::GuiActionContext action;
    action.action = "edit";
    action.phase = "drag";
    data.Set("draft.amount", std::int64_t{101});
    const auto refused = router.Dispatch(action, subjects, local, publisher, fixture.runtime.get(), fixture.policy);
    Check(refused.handled && !refused.succeeded && !refused.preview && !data.Find("preview.rank")
            && !data.ResolveBool("preview.rank.available") && unchanged(),
        "failed routed preview published a successful projection or changed authoritative state");
    data.Set("draft.amount", std::int64_t{37});
    const auto routed = router.Dispatch(action, subjects, local, publisher, fixture.runtime.get(), fixture.policy);
    Check(routed.handled && routed.succeeded && routed.preview
            && data.ResolveNumber("preview.rank") == 37 && data.ResolveBool("preview.rank.available") && unchanged(),
        "routed preview did not publish the projected world without committing");
    action.phase = "drag_end";
    const auto committed = router.Dispatch(action, subjects, local, publisher, fixture.runtime.get(), fixture.policy);
    const auto* finalRank = fixture.runtime->Query().Components().FindField(fixture.nodes[0], fixture.profileType, *rank);
    Check(committed.handled && committed.succeeded && !committed.preview && finalRank && previewRank && *finalRank == *previewRank,
        "preview and final dispatch of the same frozen program diverged");
    arguments.inputs["amount"] = MechanismValue(std::int64_t{44});
    Require(static_cast<bool>(fixture.runtime->ApplyContextProgram(program, {}, arguments, fixture.world.Tick(), fixture.policy)),
        "post-preview source update failed");
    Check(*projected->Components().FindField(fixture.nodes[0], fixture.profileType, *rank) == MechanismValue(std::int64_t{37})
            && *original->Components().FindField(fixture.nodes[0], fixture.profileType, *rank) == MechanismValue(std::int64_t{1}),
        "preview COW snapshot changed after an authoritative update");
}

void CheckGuardedSessionSaves(host::DeclaredSession& session, gui::GuiDeclarativeDataStore& local)
{
    adapter::GuiSessionOperations operations(session, local);
    auto& data = *local.Registry();
    gui::GuiActionContext request;
    request.parameters = {{"slot_source", "save.slot"}, {"confirm_target", "save.confirmed"},
        {"confirm_path_target", "save.pending"}, {"success_target", "save.result"}, {"success_value", "saved"}};
    data.Set("save.slot", "existing");
    data.Set("save.confirmed", false);
    data.Set("save.pending", "");
    data.Set("save.result", "before");
    const auto* active = session.Session();
    Require(active != nullptr, "save confirmation fixture has no active session");
    const auto publication = active->Runtime().Query().Publication();
    const auto paused = session.IsPaused();
    int writes = 0, inspections = 0;
    bool present = true, writable = true;
    std::string lastSlot, message;
    const adapter::GuiSessionOperations::SaveWriter writer = [&](const std::string& slot, const std::vector<std::uint8_t>& bytes, std::string& error) {
        ++writes;
        lastSlot = slot;
        Check(!bytes.empty(), "guarded save did not serialize its session");
        if (!writable) { error = "storage write rejected"; return false; }
        return true;
    };
    const adapter::GuiSessionOperations::SaveExists exists = [&](const std::string& slot, bool& found, std::string&) {
        ++inspections;
        Check(slot == data.ResolveText("save.slot"), "save existence query used a stale slot rather than the current source");
        found = present;
        return true;
    };
    const auto unchanged = [&] {
        return session.Session() == active && session.Session()->Runtime().Query().Publication() == publication
            && session.IsPaused() == paused && data.ResolveText("save.result") == "before";
    };
    Check(!operations.Dispatch("save", request, message, writer) && !message.empty() && writes == 0 && inspections == 0
        && !data.ResolveBool("save.confirmed") && data.ResolveText("save.pending").empty() && unchanged(),
        "guarded save without SaveExists wrote storage, confirmation or success state");
    for (const std::string target : {"confirm_target", "confirm_path_target"})
    {
        auto incomplete = request;
        incomplete.parameters.erase(target);
        Check(!operations.Dispatch("save", incomplete, message, writer, {}, exists) && writes == 0 && inspections == 0
            && unchanged(), "partially declared save confirmation policy was accepted");
    }
    Check(!operations.Dispatch("save", request, message, writer, {}, [](const auto&, bool& found, std::string& error) {
        found = true;
        error = "storage existence query failed";
        return false;
    }) && message == "storage existence query failed" && writes == 0 && !data.ResolveBool("save.confirmed")
        && data.ResolveText("save.pending").empty() && unchanged(), "failed SaveExists fabricated absence or leaked confirmation state");
    Check(!operations.Dispatch("save", request, message, writer, {}, exists) && writes == 0 && inspections == 1
        && data.Find("save.confirmed") && *data.Find("save.confirmed") == gui::GuiDataValue(true)
        && data.ResolveText("save.pending") == "existing" && unchanged(),
        "existing slot was overwritten before publishing an explicit confirmation request");
    request.parameters["overwrite"] = "yes";
    data.Set("save.slot", "changed");
    Check(!operations.Dispatch("save", request, message, writer, {}, exists) && writes == 0
        && data.ResolveBool("save.confirmed") && data.ResolveText("save.pending") == "existing" && unchanged(),
        "changing the slot reused confirmation for a different path");
    data.Set("save.slot", "existing");
    data.Set("save.confirmed", false);
    Check(!operations.Dispatch("save", request, message, writer, {}, exists) && writes == 0 && unchanged(),
        "matching pending path bypassed the explicit confirmation flag");
    data.Set("save.confirmed", true);
    data.Set("save.pending", std::int64_t{1});
    Check(!operations.Dispatch("save", request, message, writer, {}, exists) && writes == 0 && unchanged(),
        "non-String pending path authorized an overwrite");
    data.Set("save.pending", "existing");
    writable = false;
    Check(!operations.Dispatch("save", request, message, writer, {}, exists) && writes == 1
        && data.ResolveBool("save.confirmed") && data.ResolveText("save.pending") == "existing" && unchanged(),
        "failed save cleared its pending confirmation or published success");
    writable = true;
    Check(operations.Dispatch("save", request, message, writer, {}, exists) && writes == 2 && lastSlot == "existing"
        && data.Find("save.confirmed") && *data.Find("save.confirmed") == gui::GuiDataValue(false)
        && data.ResolveText("save.pending").empty() && data.ResolveText("save.result") == "saved",
        "confirmed overwrite failed or retained reusable confirmation state");
    Check(!operations.Dispatch("save", request, message, writer, {}, exists) && writes == 2,
        "completed overwrite reused a consumed confirmation");
    present = false;
    request.parameters.erase("overwrite");
    data.Set("save.slot", "fresh");
    Check(operations.Dispatch("save", request, message, writer, {}, exists) && writes == 3 && lastSlot == "fresh"
        && !data.ResolveBool("save.confirmed") && data.ResolveText("save.pending").empty(),
        "absent slot incorrectly required overwrite confirmation");
    Check(session.Session() == active && session.Session()->Runtime().Query().Publication() == publication
        && session.IsPaused() == paused, "save confirmation or serialization mutated the active session");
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
    Require(!data.FindList(event.listName), "Query-only command fixture unexpectedly has a registry slot");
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
    CheckGuardedSessionSaves(session, local);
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

void CheckDeclaredSubjects(const Fixture& fixture)
{
    const auto reference = [&](std::size_t index) {
        return MechanismValue(MechanismReference{MechanismReferenceKind::Entity, fixture.nodeType.value, fixture.nodes[index].value});
    };
    const auto inputQuery = [&](const std::string& name, const std::string& input, MechanismValueKind kind) {
        QueryBindingDefinition query;
        query.subject = QuerySubjectKind::World;
        query.terminal = QueryTerminalKind::Expression;
        auto schema = Field(input, kind);
        schema.required = true;
        query.inputs.push_back(schema);
        query.expression = Constant(MechanismValue{});
        query.expression->nodes.front().kind = AlgorithmSemanticExpressionKind::InputParameter;
        query.expression->nodes.front().fieldName = input;
        return Binding(name, "", query);
    };
    auto primary = inputQuery("origin", "payload", MechanismValueKind::Object);
    auto rows = inputQuery("choices", "entries", MechanismValueKind::List);
    rows.content = {Block("projection", {Property("query", "choices"), Property("rows", "list"), Property("row_key", "id"),
        Block("field", {Property("name", "shown"), Property("path", "target")})})};
    QueryBindingDefinition baseQuery;
    baseQuery.subject = QuerySubjectKind::World;
    baseQuery.terminal = QueryTerminalKind::Expression;
    baseQuery.expression = Constant(reference(0));
    auto base = Binding("initial", "", baseQuery);
    Asset aliases;
    aliases.kind = "gui_subject_binding";
    aliases.content = {
        Block("subject", {Property("name", "selected"),
            Block("candidate", {Property("query", "choices"), Property("field", "target"), Property("row_source", "selection.row")}),
            Block("candidate", {Property("source", "player")})}),
        Block("subject", {Property("name", "player"), Block("candidate", {Property("query", "origin"), Property("field", "target")}),
            Block("candidate", {Property("source", "initial_subject")})}),
        Block("subject", {Property("name", "initial_subject"), Property("query", "initial")})};
    auto read = fixture.Read();
    read.subjectEntityType = fixture.nodeType;
    auto roleRead = fixture.Read();
    roleRead.subject = QuerySubjectKind::World;
    AlgorithmSemanticContextRole role;
    role.schema.name = "chosen";
    role.schema.referenceKind = MechanismReferenceKind::Entity;
    role.schema.referenceType = fixture.nodeType.value;
    role.schema.minimumCount = 1;
    roleRead.roles.push_back(role);
    AlgorithmSemanticScope scope;
    scope.root = AlgorithmSemanticScopeRootKind::Role;
    scope.role = "chosen";
    scope.name = "chosen_scope";
    roleRead.scopes.push_back(scope);
    auto roleAsset = Binding("role.rank", "", roleRead);
    roleAsset.content = {Block("role", {Property("name", "chosen"), Property("source", "selected")})};
    const auto row = [&](std::int64_t id, std::size_t target) {
        return MechanismValue(MechanismValue::Object{{"id", MechanismValue(id)}, {"target", reference(target)}});
    };
    constexpr std::int64_t selectedId = 9007199254740997LL;
    MechanismValue::Object inputs{{"payload", MechanismValue(MechanismValue::Object{{"target", reference(3)}})},
        {"entries", MechanismValue(MechanismValue::List{row(83, 2), row(selectedId, 1)})}};
    adapter::GuiQueryPublisher publisher;
    const std::vector<Asset> assets{Binding("alias.rank", "selected", read), roleAsset, aliases, primary, rows, base};
    Bind(publisher, fixture, assets);
    gui::GuiDataRegistry data;
    data.Set("selection.row", std::to_string(selectedId));
    const auto publish = [&] {
        publisher.Publish(fixture.runtime->Query(), fixture.catalog, {{"selected", fixture.Subject(0)}}, data, fixture.policy, inputs);
    };
    const auto selected = [&](std::size_t index, const std::string& phase) {
        const auto found = publisher.Subjects().find("selected");
        const auto detail = phase + ": " + data.ResolveText("selected.status") + ": " + data.ResolveText("selected.message");
        Check(found != publisher.Subjects().end() && found->second.kind == AlgorithmSemanticScopeSubjectKind::Entity
            && found->second.type == fixture.nodeType.value && found->second.id == fixture.nodes[index].value,
            "declared subject lost its real Reference kind/type/identity or used the caller's alias: " + detail);
        SameResult(publisher.Results().at("alias.rank"), fixture.Evaluate(read, fixture.Subject(index)), "declared Entity subject (" + phase + ")");
        Check(publisher.Results().at("role.rank").status == Status::Ok
            && !publisher.Results().at("role.rank").items.empty() && !publisher.Results().at("alias.rank").items.empty()
            && publisher.Results().at("role.rank").items.front().value == publisher.Results().at("alias.rank").items.front().value,
            "Query role did not resolve through the same declared alias DAG: " + detail);
    };
    publish();
    selected(1, "string row selector");
    publish();
    CheckCacheUse(publisher, "alias.rank", true);
    CheckCacheUse(publisher, "role.rank", true);
    Check(publisher.HasSubjectBinding("selected") && !publisher.HasSubjectBinding("undeclared")
        && publisher.SubjectResults().at("selected").status == Status::Ok, "declared subject discovery/diagnostics are unavailable");
    inputs["entries"] = MechanismValue(MechanismValue::List{row(selectedId, 1), row(83, 2)});
    publish();
    selected(1, "reordered rows");
    data.Set("selection.row", std::int64_t{83});
    publish();
    selected(2, "integer row selector");
    CheckCacheUse(publisher, "alias.rank", false);
    CheckCacheUse(publisher, "role.rank", false);
    data.Set("selection.row", std::int64_t{0});
    publish();
    selected(3, "zero selector fallback");
    inputs["payload"] = MechanismValue(MechanismValue::Object{});
    publish();
    selected(0, "missing field fallback");
    inputs.erase("payload");
    publish();
    selected(0, "missing query fallback");
    inputs["payload"] = MechanismValue(MechanismValue::Object{{"target", MechanismValue("not a Reference")}});
    publish();
    Check(publisher.SubjectResults().at("player").status == Status::Fault
        && publisher.SubjectResults().at("selected").status == Status::Fault && !publisher.Subjects().count("selected")
        && publisher.Results().at("alias.rank").status == Status::Fault && !data.ResolveBool("selected.available"),
        "Fault candidate fell back, retained an old alias or used a same-named external subject");
    inputs["payload"] = MechanismValue(MechanismValue::Object{{"target", MechanismValue(MechanismReference{
        MechanismReferenceKind::Entity, fixture.staticType.value, fixture.nodes[0].value})}});
    publish();
    Check(publisher.SubjectResults().at("player").status == Status::Fault, "subject fabricated the Reference type from an existing target ID");
    inputs["payload"] = MechanismValue(MechanismValue::Object{{"target", reference(0)}});
    data.Set("selection.row", 83.0);
    publish();
    Check(publisher.SubjectResults().at("selected").status == Status::Fault, "floating-point row selector was rounded or silently fell back");
    data.Set("selection.row", std::int64_t{83});
    inputs["entries"] = MechanismValue(MechanismValue::List{row(83, 1), row(83, 2)});
    publish();
    Check(publisher.Results().at("choices").status == Status::Fault && publisher.SubjectResults().at("selected").status == Status::Fault,
        "faulted stable-row producer was replaced by a fallback alias");
    inputs["entries"] = MechanismValue(MechanismValue::List{});
    publish();
    selected(0, "empty rows fallback");
    auto limited = fixture.policy;
    limited.instructionBudget = 0;
    publisher.Publish(fixture.runtime->Query(), fixture.catalog, {}, data, limited, inputs);
    Check(publisher.SubjectResults().at("selected").status == Status::BudgetExceeded && publisher.Subjects().empty(),
        "subject candidates reset the shared budget or retained a previous publication");
    auto generatedAssets = assets;
    generatedAssets[3].queries.front().binding.missing = QueryMissingPolicy::Empty;
    auto selectionQuery = baseQuery;
    selectionQuery.expression = Constant(MechanismValue(std::int64_t{83}));
    generatedAssets.push_back(Binding("selection.row", "", selectionQuery));
    Bind(publisher, fixture, generatedAssets);
    inputs.erase("payload");
    inputs["entries"] = MechanismValue(MechanismValue::List{row(83, 2), row(selectedId, 1)});
    data.Set("selection.row", "stale external selector");
    publisher.Publish(fixture.runtime->Query(), fixture.catalog, {}, data, fixture.policy, inputs);
    selected(2, "Query integer selector DAG without host aliases");
    generatedAssets.back().queries.front().binding.expression = Constant(MechanismValue(std::to_string(selectedId)));
    Bind(publisher, fixture, generatedAssets);
    publisher.Publish(fixture.runtime->Query(), fixture.catalog, {}, data, fixture.policy, inputs);
    selected(1, "Query full-width string selector DAG without host aliases");
    Check(publisher.Results().at("origin").status == Status::Empty
            && publisher.Subjects().at("player").id == fixture.nodes[0].value,
        "Empty candidate did not fall back without host aliases, or Query row_source missed its DAG dependency");
    const auto reject = [&](std::vector<Node> content, std::vector<Asset> extra = {}) {
        Asset invalid;
        invalid.kind = "gui_subject_binding";
        invalid.content = std::move(content);
        extra.push_back(std::move(invalid));
        std::string message;
        Check(!publisher.Bind(extra, fixture.catalog, message) && !message.empty(), "invalid/cyclic subject binding was accepted");
    };
    reject({Block("subject", {Property("name", "first"), Property("source", "second")}),
        Block("subject", {Property("name", "second"), Property("source", "first")})});
    reject({Block("subject", {Property("name", "selected"), Property("query", "loop")})}, {Binding("loop", "selected", read)});
    reject({Block("subject", {Property("name", "selected"), Property("source", "external")})});
    reject({Block("subject", {Property("name", "selected"), Property("query", "absent")})});
    reject({Block("subject", {Property("name", "initial"), Property("query", "initial")})}, {base});
    reject({Block("subject", {Property("name", "selected"), Property("query", "initial"),
        Block("candidate", {Property("query", "initial")})})}, {base});
    Bind(publisher, fixture, {});
    publish();
    Check(!publisher.HasSubjectBinding("selected") && publisher.Subjects().empty() && publisher.SubjectResults().empty()
        && !data.Find("selected") && !data.Find("selected.status"), "subject rebind retained old aliases or diagnostics");
}

void CheckInputAbsencePolicies(const Fixture& fixture)
{
    const auto consumer = [&](const std::string& name, QueryMissingPolicy missing, const std::string& source) {
        QueryBindingDefinition query;
        query.subject = QuerySubjectKind::World;
        query.terminal = QueryTerminalKind::Expression;
        query.missing = missing;
        query.declaration = Span(102);
        auto parameter = Field("value", MechanismValueKind::Integer);
        parameter.required = true;
        query.inputs.push_back(parameter);
        query.expression = Constant(MechanismValue{});
        query.expression->nodes.front().kind = AlgorithmSemanticExpressionKind::InputParameter;
        query.expression->nodes.front().fieldName = "value";
        auto result = Binding(name, "", query);
        result.content = {Block("input", {Property("name", "value"), Property("data", source)})};
        return result;
    };
    for (const auto upstream : {QueryMissingPolicy::Skip, QueryMissingPolicy::Empty, QueryMissingPolicy::Fault})
    {
        auto query = fixture.Read("optional");
        query.missing = upstream;
        std::vector<Asset> assets{consumer("keep", QueryMissingPolicy::Skip, "upstream"),
            consumer("empty", QueryMissingPolicy::Empty, "upstream"), consumer("strict", QueryMissingPolicy::Fault, "upstream"),
            Binding("upstream", "player", query)};
        adapter::GuiQueryPublisher publisher;
        Bind(publisher, fixture, assets);
        gui::GuiDataRegistry data;
        Publish(publisher, fixture, {{"player", fixture.Subject(0)}}, data);
        const auto expected = upstream == QueryMissingPolicy::Fault ? Status::Fault
            : upstream == QueryMissingPolicy::Empty ? Status::Empty : Status::Missing;
        CheckStatus(publisher, data, "keep", expected, expected == Status::Fault ? "fault" : expected == Status::Empty ? "empty" : "missing", Span(102));
        CheckStatus(publisher, data, "empty", upstream == QueryMissingPolicy::Fault ? Status::Fault : Status::Empty,
            upstream == QueryMissingPolicy::Fault ? "fault" : "empty", Span(102));
        CheckStatus(publisher, data, "strict", Status::Fault, "fault", Span(102));
        auto limited = fixture.policy;
        limited.instructionBudget = 0;
        publisher.Publish(fixture.runtime->Query(), fixture.catalog, {{"player", fixture.Subject(0)}}, data, limited);
        CheckStatus(publisher, data, "empty", Status::BudgetExceeded, "budget_exceeded", Span(102));
    }
    adapter::GuiQueryPublisher publisher;
    Bind(publisher, fixture, {consumer("copy", QueryMissingPolicy::Empty, "draft.value")});
    gui::GuiDataRegistry data;
    for (const bool null : {false, true})
    {
        if (null) data.Set("draft.value", gui::GuiDataValue{});
        Publish(publisher, fixture, {}, data);
        CheckStatus(publisher, data, "copy", Status::Empty, "empty", Span(102));
    }
    data.Set("draft.value", "wrong type");
    Publish(publisher, fixture, {}, data);
    CheckStatus(publisher, data, "copy", Status::Fault, "fault", Span(102));
    data.Set("draft.value", std::int64_t{9});
    data.Set("draft.value.available", false);
    Publish(publisher, fixture, {}, data);
    CheckStatus(publisher, data, "copy", Status::Empty, "empty", Span(102));
    data.Set("draft.value.status", "fault");
    Publish(publisher, fixture, {}, data);
    CheckStatus(publisher, data, "copy", Status::Fault, "fault", Span(102));
    data.Set("draft.value.status", "budget_exceeded");
    Publish(publisher, fixture, {}, data);
    CheckStatus(publisher, data, "copy", Status::BudgetExceeded, "budget_exceeded", Span(102));
    data.Remove("draft.value.status");
    data.Set("draft.value.available", true);
    Publish(publisher, fixture, {}, data);
    Check(data.ResolveNumber("copy") == 9 && data.ResolveBool("copy.available"), "missing input did not recover when a typed value became available");
    auto mixed = consumer("mixed", QueryMissingPolicy::Empty, "draft.value");
    auto other = Field("other", MechanismValueKind::Integer);
    other.required = true;
    mixed.queries.front().binding.inputs.push_back(other);
    mixed.content.push_back(Block("input", {Property("name", "other"), Property("data", "draft.other")}));
    Bind(publisher, fixture, {mixed});
    data.Remove("draft.value");
    data.Set("draft.other", "wrong type");
    Publish(publisher, fixture, {}, data);
    CheckStatus(publisher, data, "mixed", Status::Fault, "fault", Span(102));
    data.Set("draft.other", std::int64_t{7});
    Publish(publisher, fixture, {}, data);
    CheckStatus(publisher, data, "mixed", Status::Empty, "empty", Span(102));
}

void CheckTextDivisors()
{
    Asset asset;
    asset.kind = "gui_text_binding";
    asset.content = {
        Block("format", {Property("name", "milli"), Property("source", "raw"), Property("divisor", "1000"),
            Property("precision", "2"), Property("rounding", "truncate")}),
        Block("format", {Property("name", "fraction"), Property("source", "fixed"), Property("divisor", "32768"), Property("precision", "2")}),
        Block("format", {Property("name", "ratio"), Property("source", "numerator"), Property("divisor_source", "denominator"), Property("precision", "3")})};
    adapter::GuiTextPublisher publisher;
    std::string message;
    const bool bound = publisher.Bind({asset}, message);
    Require(bound, "text divisor Bind failed: " + message);
    gui::GuiDataRegistry data;
    data.Set("fixed", std::int64_t{3277});
    data.Set("numerator", std::int64_t{2999});
    data.Set("denominator", std::int64_t{2 * (1000 + 100 + 200)});
    for (const auto& [raw, expected] : std::vector<std::pair<std::int64_t, std::string>>{{1239, "1.23"}, {-1239, "-1.23"}, {1230, "1.23"}})
    {
        data.Set("raw", raw);
        publisher.Publish(data, {});
        Check(data.ResolveText("milli") == expected && data.ResolveText("fraction") == "0.10" && data.ResolveText("ratio") == "1.153",
            "numeric text divisor rounded through Kernel decimals or lost a truncation boundary");
    }
    for (const gui::GuiDataValue& invalid : {gui::GuiDataValue(std::int64_t{0}), gui::GuiDataValue(std::numeric_limits<double>::quiet_NaN()),
        gui::GuiDataValue(std::string("2600")), gui::GuiDataValue(true)})
    {
        data.Set("denominator", invalid);
        publisher.Publish(data, {});
        Check(data.ResolveText("ratio.status") == "fault" && !data.ResolveBool("ratio.available"), "invalid dynamic divisor did not fault");
    }
    data.Set("denominator.available", false);
    publisher.Publish(data, {});
    Check(data.ResolveText("ratio.status") == "missing", "unavailable divisor did not retain missing semantics");
    data.Remove("denominator.available");
    data.Remove("denominator");
    publisher.Publish(data, {});
    Check(data.ResolveText("ratio.status") == "missing", "missing dynamic divisor became zero");
    for (const std::string invalid : {"0", "nan", "inf", "wrong"})
    {
        auto bad = asset;
        bad.content.front().children[2].value = invalid;
        Check(!publisher.Bind({bad}, message), "invalid literal divisor was accepted");
    }
}

void CheckTextFallbackAndOptionalParts()
{
    Asset asset;
    asset.kind = "gui_text_binding";
    asset.content = {
        Block("text", {Property("name", "echo"), Property("key_source", "key"), Property("key_echo_missing", "yes"), Property("fallback_source", "numeric_name")}),
        Block("text", {Property("name", "first"), Property("key", "REPEAT"), Property("token_mode", "first"),
            Block("token", {Property("name", "VALUE"), Property("source", "amount")})}),
        Block("text", {Property("name", "plain"), Property("key", "PLAIN"), Property("no_token_source", "numeric_name"),
            Block("token", {Property("name", "VALUE"), Property("source", "amount")})}),
        Block("text", {Property("name", "partial"), Property("key", "PARTIAL"), Property("fallback_source", "numeric_name"),
            Block("token", {Property("name", "VALUE"), Property("source", "amount")})}),
        Block("join", {Property("name", "joined"), Property("separator", "|"),
            Block("part", {Property("source", "prefix"), Property("optional", "yes")}),
            Block("part", {Property("source", "body")}),
            Block("part", {Property("source", "suffix"), Property("optional", "yes")})})};
    adapter::GuiTextPublisher publisher;
    std::string message;
    const bool bound = publisher.Bind({asset}, message);
    Require(bound, "fallback/optional text Bind failed: " + message);
    gui::GuiDataRegistry data;
    data.Set("key", "ECHO_KEY");
    data.Set("numeric_name", std::int64_t{17});
    data.Set("amount", std::int64_t{3});
    data.Set("body", "Body");
    const adapter::GuiTextPublisher::Localizer localize = [](std::string_view key) -> std::optional<std::string> {
        if (key == "ECHO_KEY") return "ECHO_KEY";
        if (key == "REPEAT") return "$VALUE$/$VALUE$";
        if (key == "PLAIN") return "no declared tokens";
        if (key == "PARTIAL") return "$VALUE$/$UNKNOWN$";
        return std::nullopt;
    };
    publisher.Publish(data, localize);
    Check(data.ResolveText("echo") == "17" && data.ResolveBool("echo.key_echo") && data.ResolveBool("echo.available"),
        "key echo was not recorded or did not use its explicit numeric fallback");
    Check(data.ResolveText("first") == "3/$VALUE$" && data.ResolveBool("first.available")
        && data.ResolveText("plain") == "17" && !data.ResolveBool("plain.key_echo"),
        "first-token substitution or no-token fallback changed its declared semantics");
    Check(data.ResolveText("partial") == "3/$UNKNOWN$" && data.ResolveText("partial.status") == "missing",
        "missing token silently fell back to an apparently successful label");
    Check(data.ResolveText("joined") == "Body" && data.ResolveBool("joined.available"), "optional missing parts added separators or failed the join");
    data.Set("prefix", "");
    data.Set("suffix", "Tail");
    publisher.Publish(data, localize);
    Check(data.ResolveText("joined") == "Body|Tail", "optional available empty part added a spurious separator");
    data.Set("prefix", "Head");
    data.Set("suffix.available", false);
    data.Set("suffix.status", "empty");
    publisher.Publish(data, localize);
    Check(data.ResolveText("joined") == "Head|Body", "optional Empty part retained an extra separator");
    data.Set("suffix.status", "fault");
    publisher.Publish(data, localize);
    Check(data.ResolveText("joined.status") == "fault" && !data.ResolveBool("joined.available"), "optional part swallowed a source Fault");
    data.Set("amount.available", false);
    data.Set("amount.status", "fault");
    publisher.Publish(data, localize);
    Check(data.ResolveText("first.status") == "fault" && data.ResolveText("partial.status") == "fault"
        && !data.ResolveBool("partial.available"), "token source Fault was downgraded or hidden by a fallback");
    data.Set("key", std::int64_t{1});
    publisher.Publish(data, localize);
    Check(data.ResolveText("echo.status") == "fault" && !data.ResolveBool("echo.key_echo"), "wrong-type localization key was hidden by a fallback");
}

void CheckMixedQuerySubjects(const Fixture& fixture)
{
    QueryBindingDefinition world;
    world.subject = QuerySubjectKind::World;
    world.terminal = QueryTerminalKind::Expression;
    world.expression = Constant(MechanismValue("world result"));
    const auto entity = fixture.Read();
    auto mixed = Binding("mixed.entity", "player", entity);
    mixed.queries.push_back({"mixed.world", {}, world});
    adapter::GuiQueryPublisher publisher;
    Bind(publisher, fixture, {mixed});
    gui::GuiDataRegistry data;
    const auto worldResult = fixture.Evaluate(world, {QuerySubjectKind::World, 0});
    for (const std::size_t selected : {std::size_t{0}, std::size_t{1}})
    {
        Publish(publisher, fixture, {{"player", fixture.Subject(selected)}}, data);
        SameResult(publisher.Results().at("mixed.world"), worldResult, "mixed asset World subject");
        SameResult(publisher.Results().at("mixed.entity"), fixture.Evaluate(entity, fixture.Subject(selected)), "mixed asset Entity alias");
        Check(data.ResolveText("mixed.world") == "world result" && data.ResolveBool("mixed.world.available")
            && data.ResolveBool("mixed.entity.available"), "mixed World Query received the asset's Entity subject_role");
    }
    Publish(publisher, fixture, {}, data);
    SameResult(publisher.Results().at("mixed.world"), worldResult, "mixed asset World without alias");
    CheckStatus(publisher, data, "mixed.entity", Status::Missing, "missing", entity.declaration);
    Check(data.ResolveText("mixed.world") == "world result", "missing Entity alias blocked an independent World Query in the same asset");
}

void CheckWorldInvalidation()
{
    Fixture fixture;
    QueryBindingDefinition query;
    query.subject = QuerySubjectKind::World;
    query.terminal = QueryTerminalKind::Expression;
    auto input = Field("ready", MechanismValueKind::Boolean);
    input.required = true;
    query.inputs.push_back(input);
    query.expression = Constant(MechanismValue{});
    query.expression->nodes.front().kind = AlgorithmSemanticExpressionKind::InputParameter;
    query.expression->nodes.front().fieldName = "ready";
    auto observer = Binding("observed.ready", "", query);
    observer.content = {Block("input", {Property("query", "observed.ready"), Property("name", "ready"), Property("data", "draft.ready")})};
    Asset invalidation;
    invalidation.kind = "gui_invalidation_binding";
    invalidation.properties["event"] = "world_changed";
    invalidation.content = {
        Block("reset", {Property("target", "draft.ready"), Property("type", "bool"), Property("value", "no")}),
        Block("reset", {Property("target", "draft.amount"), Property("type", "integer"), Property("value", "9007199254740993")}),
        Block("reset", {Property("target", "draft.ratio"), Property("type", "number"), Property("value", "1.25")}),
        Block("reset", {Property("target", "draft.label"), Property("type", "string"), Property("value", "")}),
        Block("erase", {Property("target", "preview.value")}),
        Block("erase", {Property("target", "preview.rows")})};
    adapter::GuiQueryPublisher publisher, withoutRules;
    Bind(publisher, fixture, {observer, invalidation});
    Bind(withoutRules, fixture, {observer});
    gui::GuiDataRegistry data, plain;
    const auto seed = [](gui::GuiDataRegistry& target) {
        target.Set("draft.ready", true);
        target.Set("draft.amount", std::int64_t{9});
        target.Set("draft.ratio", 7.5);
        target.Set("draft.label", "pending");
        target.Set("preview.value", "cached");
        gui::GuiListModel rows;
        rows.items = {ListRow(41, {{"value", std::int64_t{3}}})};
        target.SetList("preview.rows", rows);
        target.Set("external.keep", "untouched");
        rows.items.front().id = 83;
        target.SetList("external.rows", rows);
    };
    const auto reset = [&](const std::string& phase) {
        Check(data.Find("draft.ready") && *data.Find("draft.ready") == gui::GuiDataValue(false)
            && data.Find("draft.amount") && *data.Find("draft.amount") == gui::GuiDataValue(std::int64_t{9007199254740993LL})
            && data.Find("draft.ratio") && *data.Find("draft.ratio") == gui::GuiDataValue(1.25)
            && data.Find("draft.label") && *data.Find("draft.label") == gui::GuiDataValue(std::string{})
            && !data.Find("preview.value") && !data.FindList("preview.rows")
            && data.ResolveText("external.keep") == "untouched" && ListIds(data.FindList("external.rows")) == std::vector<std::uint64_t>{83},
            phase + " did not apply exact typed resets/erasures or modified undeclared keys");
        Check(data.Find("observed.ready") && *data.Find("observed.ready") == gui::GuiDataValue(false)
            && data.ResolveBool("observed.ready.available"), phase + " invalidated after Query input evaluation rather than before it");
    };
    const auto retained = [](const gui::GuiDataRegistry& target, const std::string& phase) {
        Check(target.ResolveBool("draft.ready") && target.Find("draft.amount")
            && *target.Find("draft.amount") == gui::GuiDataValue(std::int64_t{9})
            && target.ResolveNumber("draft.ratio") == 7.5 && target.ResolveText("draft.label") == "pending"
            && target.ResolveText("preview.value") == "cached" && ListIds(target.FindList("preview.rows")) == std::vector<std::uint64_t>{41}
            && target.ResolveBool("observed.ready"), phase + " cleared local values without an invalidation event/rule");
    };
    seed(data);
    Publish(publisher, fixture, {}, data);
    reset("first publication");
    seed(plain);
    Publish(withoutRules, fixture, {}, plain);
    retained(plain, "publisher with no declared invalidation");
    seed(data);
    Publish(publisher, fixture, {}, data);
    retained(data, "unchanged world publication");
    const auto slot = fixture.catalog.ResolveComponentFieldSlot(fixture.profileType, 1, "rank");
    Require(slot.has_value(), "invalidation write fixture has no rank field");
    const auto revision = fixture.world.Revision();
    WorldTransaction transaction;
    transaction.commands.push_back(WorldCommand::SetComponentField(fixture.nodes[0], fixture.profileType, *slot,
        MechanismValue(std::int64_t{17})));
    Require(static_cast<bool>(fixture.runtime->ApplyImmediate(transaction, fixture.world.Tick())), "invalidation write fixture failed");
    Check(fixture.world.Revision() != revision, "invalidation write did not advance world revision");
    Publish(publisher, fixture, {}, data);
    reset("world write");
    Publish(withoutRules, fixture, {}, plain);
    retained(plain, "changed-world publisher with no invalidation rules");
    seed(data);
    const auto nextTick = fixture.world.Tick() + 1;
    Require(static_cast<bool>(fixture.runtime->RunTick(nextTick)), "invalidation tick fixture failed");
    Check(fixture.runtime->Query().Tick() == nextTick, "invalidation tick did not advance the published world");
    Publish(publisher, fixture, {}, data);
    reset("world tick");
    seed(data);
    std::vector<std::uint8_t> snapshot;
    Require(static_cast<bool>(persistence::RuntimePersistenceService{}.Save(*fixture.runtime, snapshot)), "invalidation snapshot save failed");
    const auto savedRevision = fixture.runtime->Query().Revision(), savedTick = fixture.runtime->Query().Tick();
    const auto savedPublication = fixture.runtime->Query().Publication();
    Require(static_cast<bool>(persistence::RuntimePersistenceService{}.Load(*fixture.runtime, snapshot)), "invalidation same-revision reload failed");
    Check(fixture.runtime->Query().Revision() == savedRevision && fixture.runtime->Query().Tick() == savedTick
        && fixture.runtime->Query().Publication() != savedPublication, "reload fixture did not isolate a same-revision/tick publication change");
    Publish(publisher, fixture, {}, data);
    reset("same-revision reload");
    Publish(withoutRules, fixture, {}, plain);
    retained(plain, "reloaded publisher with no invalidation rules");
}

void CheckContextInvalidation()
{
    Fixture fixture;
    const auto inputQuery = [](const std::string& name, const std::string& input, MechanismValueKind kind) {
        QueryBindingDefinition query;
        query.subject = QuerySubjectKind::World;
        query.terminal = QueryTerminalKind::Expression;
        query.missing = QueryMissingPolicy::Empty;
        auto schema = Field(input, kind);
        schema.required = true;
        query.inputs.push_back(schema);
        query.expression = Constant(MechanismValue{});
        query.expression->nodes.front().kind = AlgorithmSemanticExpressionKind::InputParameter;
        query.expression->nodes.front().fieldName = input;
        return Binding(name, "", query);
    };
    auto observer = inputQuery("observed.ready", "ready", MechanismValueKind::Boolean);
    observer.content = {Block("input", {Property("name", "ready"), Property("data", "draft.ready")})};
    auto producer = inputQuery("context.reference", "context_ref", MechanismValueKind::Reference);
    producer.queries.front().binding.inputs.front().referenceKind = MechanismReferenceKind::Entity;
    producer.queries.front().binding.inputs.front().referenceType = fixture.nodeType.value;
    Asset aliases;
    aliases.kind = "gui_subject_binding";
    aliases.content = {Block("subject", {Property("name", "active"), Property("query", "context.reference")})};
    Asset invalidation;
    invalidation.kind = "gui_invalidation_binding";
    invalidation.properties = {{"event", "context_changed"}, {"subject", "active"}};
    invalidation.content = {
        Block("reset", {Property("target", "draft.ready"), Property("type", "bool"), Property("value", "no")}),
        Block("reset", {Property("target", "draft.rows"), Property("type", "list")}),
        Block("erase", {Property("target", "preview.rows")}),
        Block("erase", {Property("target", "preview.value")})};
    const std::vector<Asset> assets{observer, invalidation, aliases, producer};
    adapter::GuiQueryPublisher publisher;
    Bind(publisher, fixture, assets);
    gui::GuiDataRegistry data;
    const auto reference = [&](std::size_t index) {
        return MechanismValue(MechanismReference{MechanismReferenceKind::Entity, fixture.nodeType.value, fixture.nodes[index].value});
    };
    MechanismValue::Object inputs{{"context_ref", reference(0)}};
    const auto publish = [&] {
        publisher.Publish(fixture.runtime->Query(), fixture.catalog, {}, data, fixture.policy, inputs);
    };
    const auto seed = [&] {
        data.Set("draft.ready", true);
        data.Set("preview.value", "cached");
        data.Set("external.keep", "untouched");
        gui::GuiListModel rows;
        rows.items = {ListRow(41, {{"value", std::int64_t{3}}})};
        rows.revision = 7;
        data.SetList("draft.rows", rows);
        data.SetList("preview.rows", rows);
    };
    const auto check = [&](bool reset, const std::string& phase) {
        const auto* rows = data.FindList("draft.rows");
        Check(rows && (reset ? rows->items.empty() && rows->revision == 8
                : ListIds(rows) == std::vector<std::uint64_t>{41} && rows->revision == 7)
                && !data.Find("draft.rows"), phase + " did not preserve/reset a real local list");
        Check(data.ResolveBool("draft.ready") == !reset && data.ResolveBool("observed.ready") == !reset
                && data.ResolveBool("observed.ready.available"), phase + " mixed pre-reset and post-reset Query input values");
        Check(reset ? !data.Find("preview.value") && !data.FindList("preview.rows")
                : data.ResolveText("preview.value") == "cached" && ListIds(data.FindList("preview.rows")) == std::vector<std::uint64_t>{41},
            phase + " did not preserve/reset erased scalar/list targets");
        Check(data.ResolveText("external.keep") == "untouched", phase + " changed an undeclared key");
    };
    seed();
    publish();
    check(true, "first context publication");
    const auto earlier = fixture.runtime->AcquireQuerySnapshot();
    seed();
    publish();
    check(false, "same context publication");
    const runtime::WorldQuerySnapshot sameStamp = *earlier;
    Check(&sameStamp != earlier.get() && sameStamp.Publication() == earlier->Publication()
            && sameStamp.Tick() == earlier->Tick() && sameStamp.Revision() == earlier->Revision(),
        "same-stamp replacement fixture did not isolate snapshot identity");
    publisher.Publish(sameStamp, fixture.catalog, {}, data, fixture.policy, inputs);
    check(true, "different snapshot with identical stamp and nonadvancing publication");
    seed();
    publisher.Publish(sameStamp, fixture.catalog, {}, data, fixture.policy, inputs);
    check(false, "repeated publication of the replacement snapshot");
    const auto slot = fixture.catalog.ResolveComponentFieldSlot(fixture.profileType, 1, "rank");
    Require(slot.has_value(), "context invalidation fixture has no rank field");
    WorldTransaction transaction;
    transaction.commands.push_back(WorldCommand::SetComponentField(fixture.nodes[0], fixture.profileType, *slot,
        MechanismValue(std::int64_t{17})));
    Require(static_cast<bool>(fixture.runtime->ApplyImmediate(transaction, fixture.world.Tick())), "context invalidation forward write failed");
    publish();
    check(false, "forward world revision with the same subject");
    const auto beforeTick = fixture.runtime->AcquireQuerySnapshot();
    Require(static_cast<bool>(fixture.runtime->RunTick(fixture.world.Tick() + 1)), "context invalidation forward tick failed");
    Check(&fixture.runtime->Query() != beforeTick.get() && fixture.runtime->Query().Publication() > beforeTick->Publication()
            && fixture.runtime->Query().Tick() > beforeTick->Tick(), "forward tick fixture did not advance snapshot/publication");
    publish();
    check(false, "normal forward tick with the same subject");
    inputs["context_ref"] = reference(1);
    publish();
    check(true, "same-world subject identity change");
    seed();
    publish();
    check(false, "unchanged replacement subject");
    inputs.erase("context_ref");
    publish();
    check(true, "subject becoming unavailable");
    seed();
    publish();
    check(false, "unchanged unavailable subject");
    inputs["context_ref"] = reference(1);
    publish();
    check(true, "subject becoming available");
    seed();
    publisher.Publish(*earlier, fixture.catalog, {}, data, fixture.policy, inputs);
    check(true, "snapshot stamp rollback");
    seed();
    publish();
    check(false, "monotonic advancement after rollback");
    std::vector<std::uint8_t> snapshot;
    Require(static_cast<bool>(persistence::RuntimePersistenceService{}.Save(*fixture.runtime, snapshot)), "context invalidation save failed");
    const auto savedRevision = fixture.runtime->Query().Revision(), savedTick = fixture.runtime->Query().Tick();
    const auto savedPublication = fixture.runtime->Query().Publication();
    Require(static_cast<bool>(persistence::RuntimePersistenceService{}.Load(*fixture.runtime, snapshot)), "context invalidation reload failed");
    Check(fixture.runtime->Query().Revision() == savedRevision && fixture.runtime->Query().Tick() == savedTick
            && fixture.runtime->Query().Publication() != savedPublication, "context reload fixture changed revision/tick");
    publish();
    check(true, "new publication without revision/tick advancement");
    seed();
    Bind(publisher, fixture, assets);
    publish();
    check(true, "freshly bound context");
    seed();
    const std::set<std::string> observerOnly{observer.canonicalName};
    publisher.Publish(fixture.runtime->Query(), fixture.catalog, {}, data, fixture.policy, inputs, nullptr, &observerOnly);
    check(true, "closing the context producer while retaining its observer");
    Check(!publisher.SubjectResults().count("active"), "a reset dependency activated a closed subject package");
    seed();
    publish();
    check(true, "reopened context producer");
    const auto reject = [&](std::vector<Asset> invalid, const std::string& reason) {
        std::string message;
        Check(!publisher.Bind(invalid, fixture.catalog, message) && !message.empty(), reason);
    };
    auto cyclic = assets;
    cyclic.back().content = {Block("input", {Property("name", "context_ref"), Property("data", "draft.ready")})};
    reject(cyclic, "context reset/alias input dependency cycle was accepted");
    auto unknown = assets;
    unknown[1].properties["subject"] = "undeclared";
    reject(unknown, "context invalidation accepted an undeclared subject alias");
    auto malformed = assets;
    malformed[1].content[1].children.push_back(Property("value", "nonempty"));
    reject(malformed, "list reset accepted a nonempty scalar value");
    auto conflict = assets;
    conflict[1].content.front().children.front().value = "context.reference";
    reject(conflict, "context invalidation silently overwrote a typed Query output");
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
        const auto stage = [](const char* name, auto&& check) {
            std::cerr << "gui query publisher: BEGIN " << name << std::endl;
            check();
            std::cerr << "gui query publisher: END " << name << std::endl;
        };
        std::cerr << "gui query publisher: BEGIN Fixture" << std::endl;
        Fixture fixture;
        std::cerr << "gui query publisher: END Fixture" << std::endl;
        stage("CheckReuseAndRoles", [&] { CheckReuseAndRoles(fixture); });
        stage("CheckTypedCollections", [&] { CheckTypedCollections(fixture); });
        stage("CheckFailures", [&] { CheckFailures(fixture); });
        stage("CheckCleanup", [&] { CheckCleanup(fixture); });
        stage("CheckBindingRejection", [&] { CheckBindingRejection(fixture); });
        stage("CheckCollectionIdentityRejection", [&] { CheckCollectionIdentityRejection(fixture); });
        stage("CheckWorldSubjectAndBudget", [&] { CheckWorldSubjectAndBudget(fixture); });
        stage("CheckQueryCacheInputs", [&] { CheckQueryCacheInputs(fixture); });
        stage("CheckQueryCachePreloadAndWorld", [] { CheckQueryCachePreloadAndWorld(); });
        stage("CheckQueryCacheDependencies", [] { CheckQueryCacheDependencies(); });
        stage("CheckQueryCacheSnapshotReuse", [] { CheckQueryCacheSnapshotReuse(); });
        stage("CheckQueryCacheBudget", [&] { CheckQueryCacheBudget(fixture); });
        stage("CheckTemporaryQueryPublication", [&] { CheckTemporaryQueryPublication(fixture); });
        stage("CheckMixedQuerySubjects", [&] { CheckMixedQuerySubjects(fixture); });
        stage("CheckDeclaredSubjects", [&] { CheckDeclaredSubjects(fixture); });
        stage("CheckInputAbsencePolicies", [&] { CheckInputAbsencePolicies(fixture); });
        stage("CheckQueryDependencyOrder", [&] { CheckQueryDependencyOrder(fixture); });
        stage("CheckTypedQueryDependencies", [&] { CheckTypedQueryDependencies(fixture); });
        stage("CheckDefinitionSourceProjection", [&] { CheckDefinitionSourceProjection(fixture); });
        stage("CheckStringRowIdentity", [&] { CheckStringRowIdentity(fixture); });
        stage("CheckListPublication", [] { CheckListPublication(); });
        stage("CheckNaturalListSorting", [] { CheckNaturalListSorting(); });
        stage("CheckListTreePublication", [] { CheckListTreePublication(); });
        stage("CheckResourcePublication", [] { CheckResourcePublication(); });
        stage("CheckGuiResourceMetadata", [] { Check(dillen::tests::CheckGuiResourceMetadata(), "resource metadata checks failed"); });
        stage("CheckGuiBinaryTable", [] { Check(dillen::tests::CheckGuiBinaryTable(), "binary table checks failed"); });
        stage("CheckListActionRouting", [&] { CheckListActionRouting(fixture); });
        stage("CheckPreviewIsolation", [] { CheckPreviewIsolation(); });
        stage("CheckStructuredProjectionAndActions", [&] { CheckStructuredProjectionAndActions(fixture); });
        stage("CheckProjectedDataFreshness", [&] { CheckProjectedDataFreshness(fixture); });
        stage("CheckWorldInvalidation", [] { CheckWorldInvalidation(); });
        stage("CheckContextInvalidation", [] { CheckContextInvalidation(); });
        stage("CheckGuiNumericConditions", [] { CheckGuiNumericConditions(); });
        stage("CheckTextRelationalSources", [] { CheckTextRelationalSources(); });
        stage("CheckTextPublication", [] { CheckTextPublication(); });
        stage("CheckTextVariantsAndJoins", [] { CheckTextVariantsAndJoins(); });
        stage("CheckRowTextPublication", [] { CheckRowTextPublication(); });
        stage("CheckListTextJoin", [] { CheckListTextJoin(); });
        stage("CheckMatchedListTextJoin", [] { CheckMatchedListTextJoin(); });
        stage("CheckEmptyQueryTextJoin", [&] { CheckEmptyQueryTextJoin(fixture); });
        stage("CheckGeneralTextNotation", [] { CheckGeneralTextNotation(); });
        stage("CheckTextDivisors", [] { CheckTextDivisors(); });
        stage("CheckTextFallbackAndOptionalParts", [] { CheckTextFallbackAndOptionalParts(); });
        stage("CheckRomanTextNotation", [] { CheckRomanTextNotation(); });
        stage("CheckConsoleBindings", [] { CheckConsoleBindings(); });
        stage("CheckConditionBindings", [] { CheckConditionBindings(); });
        stage("CheckListItemActionValues", [] { CheckListItemActionValues(); });
        stage("CheckLocalListTransactions", [] { CheckLocalListTransactions(); });
        stage("CheckListSelectionByIdentity", [] { CheckListSelectionByIdentity(); });
        stage("CheckStableListToggleAndUpsert", [] { CheckStableListToggleAndUpsert(); });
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
