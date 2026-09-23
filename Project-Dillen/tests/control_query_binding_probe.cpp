// A control bound to a named Query.
//
// This is where the four previous cuts arrive. §4.9.5 made the Scope
// machinery callable without an Algorithm, §4.9.6 let a Query Binding carry a
// Scope, §4.9.7 let a Package write one, §4.9.8 let a map mode name one. A
// PANEL still could not: MechanismPanel was handed a Definition and a list of
// field names and compiled its own bindings from them, so a binding that has
// no field name -- which every Query rooted on an Entity is -- had no way
// through.
//
// Two things had to change and both are asserted here:
//
//   - the compiled view carries the BINDING, not a name for one. The reader
//     evaluates what the compiler produced instead of deriving the same fact
//     a second time from a string;
//   - a view whose bindings are not all about one Mechanism is legal. A
//     `query_value` control rooted on an Entity reads the province itself,
//     and a panel made of those has no Definition at all.
//
// The discriminating check is the last one: the field control and the query
// control must read DIFFERENT things through the same view. A view that
// silently resolved both to the same Mechanism field would satisfy everything
// else.
#include <algorithm>
#include <cstdint>
#include <iostream>
#include <string>
#include <variant>
#include <vector>

#include "algorithm_execution_budget.hpp"
#include "authoring_parser.hpp"
#include "component_schema.hpp"
#include "control_tree.hpp"
#include "diagnostic.hpp"
#include "entity_definition_registry.hpp"
#include "frozen_presentation_catalog.hpp"
#include "initial_world_builder.hpp"
#include "kernel_runtime.hpp"
#include "mechanism_definition_registry.hpp"
#include "mechanism_panel.hpp"
#include "mechanism_schema_registry.hpp"
#include "mechanism_spawn_definition_registry.hpp"
#include "package_lock.hpp"
#include "package_manifest.hpp"
#include "parse_result.hpp"
#include "parser_cursor.hpp"
#include "presentation_compiler.hpp"
#include "presentation_schema.hpp"
#include "query_binding.hpp"
#include "query_evaluator.hpp"
#include "relation_definition_registry.hpp"
#include "relation_schema.hpp"
#include "ruleset.hpp"
#include "runtime_capability_contract.hpp"
#include "runtime_compiler.hpp"
#include "source_buffer.hpp"
#include "source_lock.hpp"
#include "static_definition_registry.hpp"

namespace {

using namespace dillen;
using namespace dillen::kernel;
using namespace dillen::presentation_contract;

int failures = 0;

void Check(bool condition, const std::string& what)
{
    if (!condition)
    {
        std::cerr << "control query binding: " << what << '\n';
        ++failures;
    }
}

// `%CARDINALITY%` and `%QUERY_NAME%` are substituted so the two rejection
// cases differ from the accepted one in exactly one token.
const char* kAssetTemplate = R"ASSET(
presentation_asset = {
    name = dillen.test.mixed_panel
    kind = ui_binding
    requires = {
        mechanism_field = {
            mechanism = dillen.test.panel_controller
            definition = dillen.test.panel_controller.main
            field = level
        }
    }
    queries = {
        query = {
            name = neighbour_rank
            subject = entity
            cardinality = %CARDINALITY%
            scope = {
                root = subject
                name = neighbour
                steps = {
                    relation = {
                        type = dillen.test.panel_link
                        direction = outgoing
                    }
                }
            }
            component = dillen.test.panel_profile
            component_field = rank
            component_version = 1
        }
    }
    properties = { subject_role = province }
    content = {
        panel = {
            value = { field = level }
            %QUERY_CONTROL%
        }
    }
}
)ASSET";

std::string Fill(
    const std::string& cardinality,
    const std::string& queryName,
    const std::string& control = "query_value"
)
{
    std::string out = kAssetTemplate;
    const auto swap = [&out](const std::string& token,
                             const std::string& with)
    {
        for (std::size_t at = out.find(token);
             at != std::string::npos;
             at = out.find(token, at + with.size()))
        {
            out.replace(at, token.size(), with);
        }
    };
    swap("%CARDINALITY%", cardinality);
    swap("%QUERY_NAME%", queryName);
    swap(
        "%QUERY_CONTROL%",
        control == "query_list"
            ? "query_list = { query = " + queryName
                + " size = 40 row_size = 20 text = \"Rank: \" "
                  "empty_text = none fault_text = fault }"
            : "query_value = { query = " + queryName + " }"
    );
    return out;
}

bool ParseAsset(const std::string& text, PresentationAsset& output)
{
    parser::SourceBuffer buffer(1, "tests/mixed_panel.dasset",
        "tests/mixed_panel.dasset", text);
    parser::DiagnosticBag diagnostics;
    parser::ParserCursor cursor(buffer, diagnostics);
    parser::ParseArtifact artifact;
    if (!authoring::ParsePresentationAsset(cursor, artifact)
        || !cursor.AtEnd()
        || diagnostics.HasErrors())
    {
        for (const parser::Diagnostic& diagnostic : diagnostics.All())
        {
            std::cerr << "  " << parser::FormatDiagnostic(diagnostic) << '\n';
        }
        return false;
    }
    const auto* document =
        artifact.As<authoring::PresentationAssetDocument>();
    if (document == nullptr) return false;
    output = document->value;
    return true;
}

MechanismFieldSchema Field(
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
    const std::string& name,
    std::int64_t rank
)
{
    EntityDefinition entity;
    entity.type = type;
    entity.canonicalName = name;
    entity.id = StableEntityDefinitionId(type, entity.canonicalName);
    entity.source.sourceName = "control_query_binding_probe";
    entity.components.push_back({profile, 1, {{"rank", MechanismValue(rank)}}});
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
    relation.origin.sourceName = "control_query_binding_probe";
    return relation;
}

}

int main()
{
    const EntityTypeId nodeType =
        StableEntityTypeId("dillen.test.panel_node");
    const ComponentTypeId profileType =
        StableComponentTypeId("dillen.test.panel_profile");
    const RelationTypeId linkType =
        StableRelationTypeId("dillen.test.panel_link");
    const MechanismTypeId mechanismType =
        StableMechanismTypeId("dillen.test.panel_controller");

    ComponentSchema profile;
    profile.type = profileType;
    profile.canonicalName = "dillen.test.panel_profile";
    profile.version = 1;
    profile.fields.push_back(Field(
        "rank", MechanismValueKind::Integer, MechanismValue(std::int64_t{0})));
    ComponentSchemaRegistry componentSchemas;
    if (componentSchemas.Register(std::move(profile))
        != ComponentSchemaRegisterResult::Added)
    {
        return 1;
    }
    componentSchemas.Freeze();

    // a(1) -> b(2), a(1) -> c(3), b(2) -> c(3)
    EntityDefinition a = MakeEntity(nodeType, profileType, "dillen.test.a", 1);
    EntityDefinition b = MakeEntity(nodeType, profileType, "dillen.test.b", 2);
    EntityDefinition c = MakeEntity(nodeType, profileType, "dillen.test.c", 3);
    const EntityDefinitionId aDefinition = a.id;
    const EntityDefinitionId bDefinition = b.id;
    const EntityDefinitionId cDefinition = c.id;
    EntityDefinitionRegistry entities;
    for (EntityDefinition* entity : {&a, &b, &c})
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

    RelationSchema link;
    link.type = linkType;
    link.canonicalName = "dillen.test.panel_link";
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
            std::make_pair(bDefinition, cDefinition)})
    {
        RelationDefinition relation = MakeRelation(
            linkType,
            "dillen.test.panel_link_" + std::to_string(relationIds.size()),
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

    MechanismSchema mechanism;
    mechanism.type = mechanismType;
    mechanism.canonicalName = "dillen.test.panel_controller";
    mechanism.version = 1;
    mechanism.fields.push_back(Field(
        "level", MechanismValueKind::Integer, MechanismValue(std::int64_t{7})));
    MechanismSchemaRegistry mechanismSchemas;
    if (mechanismSchemas.Register(std::move(mechanism))
        != MechanismSchemaRegisterResult::Added)
    {
        return 5;
    }
    mechanismSchemas.Freeze();

    AlgorithmRegistry algorithms;
    algorithms.Freeze();

    MechanismDefinition definition;
    definition.type = mechanismType;
    definition.canonicalName = "dillen.test.panel_controller.main";
    definition.id = StableMechanismDefinitionId(
        mechanismType, definition.canonicalName);
    definition.schemaVersion = 1;
    definition.source.sourceName = "control_query_binding_probe";
    const MechanismDefinitionId definitionId = definition.id;
    MechanismDefinitionRegistry definitions;
    if (definitions.Declare(definition, mechanismSchemas, algorithms)
        != MechanismDefinitionDeclareResult::Added)
    {
        return 6;
    }
    definitions.Freeze();

    MechanismSpawnDefinition spawn;
    spawn.canonicalName = "dillen.test.panel_controller.initial";
    spawn.definition = definitionId;
    spawn.id = StableMechanismSpawnDefinitionId(
        definitionId, spawn.canonicalName);
    spawn.source.sourceName = "control_query_binding_probe";
    const MechanismSpawnDefinitionId spawnId = spawn.id;
    MechanismSpawnDefinitionRegistry spawns;
    if (spawns.Declare(spawn, definitions, mechanismSchemas)
        != MechanismSpawnDeclareResult::Added)
    {
        return 7;
    }
    spawns.Freeze();

    StaticDefinitionSchemaRegistry staticSchemas;
    staticSchemas.Freeze();
    StaticDefinitionRegistry staticDefinitions;
    StaticDefinitionFreezeReport staticReport;
    if (!staticDefinitions.Freeze(staticReport)) return 8;
    RuntimeCapabilityContractRegistry capabilities;
    capabilities.Freeze();

    RulesetDefinition ruleset;
    ruleset.id = StableRulesetId("dillen.test.panel_ruleset");
    ruleset.canonicalName = "dillen.test.panel_ruleset";
    ruleset.version = 1;
    ruleset.requiredComponents.push_back({profileType, 1});
    ruleset.requiredRelations.push_back({linkType, 1});
    ruleset.requiredSchemas.push_back({mechanismType, 1});
    ruleset.requiredDefinitions.push_back(definitionId);
    ruleset.requiredMechanismSpawns.push_back(spawnId);
    ruleset.requiredEntityDefinitions = {
        aDefinition, bDefinition, cDefinition};
    ruleset.requiredRelationDefinitions = relationIds;

    PackageManifestRegistry manifests;
    manifests.Freeze();
    PackageLock packageLock;
    PackageLockReport packageReport;
    if (!PackageLockBuilder{}.Resolve(
            manifests, ruleset, packageLock, packageReport))
    {
        return 9;
    }
    SourceLock sourceLock;
    std::string sourceLockMessage;
    if (!SourceLockBuilder{}.Build({}, sourceLock, sourceLockMessage))
    {
        return 10;
    }

    FrozenRuntimeCatalog catalog;
    RuntimeCompileReport compileReport;
    if (!RuntimeCompiler{}.Compile(
            ruleset, packageLock, sourceLock,
            mechanismSchemas, componentSchemas, relationSchemas, staticSchemas,
            algorithms, definitions, entities, relations, staticDefinitions,
            spawns, capabilities, catalog, compileReport))
    {
        std::cerr << "control query binding: compilation failed";
        if (!compileReport.issues.empty())
        {
            std::cerr << ": " << compileReport.issues.front().message;
        }
        std::cerr << '\n';
        return 11;
    }

    world::AuthoritativeWorld world;
    world::InitialWorldBuildReport initialReport;
    if (!world::InitialWorldBuilder{}.Build(catalog, world, initialReport))
    {
        return 12;
    }
    runtime::KernelRuntime kernelRuntime(world, catalog);

    // --- the view --------------------------------------------------------
    presentation::PresentationSchemaRegistry schema;
    presentation::RegisterBuiltinControls(schema);

    const auto compile = [&](const std::string& text,
                             presentation::FrozenPresentationCatalog& out,
                             std::string& why)
    {
        PresentationAsset asset;
        if (!ParseAsset(text, asset))
        {
            why = "the asset did not parse";
            return presentation::PresentationCompileStatus::ViewRootInvalid;
        }
        presentation::PresentationCompiler compiler;
        return compiler.Compile(schema, {asset}, catalog, out, why);
    };

    presentation::FrozenPresentationCatalog views;
    std::string why;
    if (compile(Fill("zero_or_one", "neighbour_rank"), views, why)
        != presentation::PresentationCompileStatus::Ok)
    {
        std::cerr << "control query binding: the view did not compile: "
                  << why << '\n';
        return 13;
    }
    const presentation::CompiledPresentationView* view =
        views.FindView("dillen.test.mixed_panel");
    if (view == nullptr)
    {
        std::cerr << "control query binding: the view is not in the catalog\n";
        return 14;
    }

    Check(view->bindings.size() == 2,
        "the view carries " + std::to_string(view->bindings.size())
            + " bindings, expected a field and a query");
    if (view->bindings.size() != 2) return 15;

    const presentation::CompiledViewBinding& fieldBinding = view->bindings[0];
    const presentation::CompiledViewBinding& queryBinding = view->bindings[1];
    Check(fieldBinding.field == "level",
        "the first binding is not the field control's");
    Check(fieldBinding.query.subject
            == QuerySubjectKind::MechanismInstance,
        "the field binding is not about a Mechanism instance");
    Check(queryBinding.field.empty(),
        "the query binding invented a field name, which is what tells the "
        "reader not to look one up");
    Check(queryBinding.query.subject == QuerySubjectKind::Entity,
        "the query binding is not about an Entity");
    Check(!queryBinding.query.scopes.empty(),
        "the query binding carries no Scope, so nothing was gained");
    Check(queryBinding.declaration.begin.line
            != fieldBinding.declaration.begin.line,
        "the two controls report the same line, so one of them is not "
        "carrying its own");

    // --- what each binding actually reads ---------------------------------
    //
    // The discriminating check. Both bindings hang off one view; if the
    // compiler had quietly resolved the query control to the Mechanism field
    // as well, every assertion above would still pass.
    {
        AlgorithmExecutionPolicy policy;
        policy.instructionBudget = 128;
        runtime::AlgorithmExecutionBudget budget(policy);
        runtime::QuerySubject subject;
        subject.kind = QuerySubjectKind::Entity;
        subject.id = bEntity.value;
        const runtime::QueryEvaluationResult result =
            runtime::EvaluateQueryBinding(
                queryBinding.query,
                kernelRuntime.Query(),
                catalog,
                subject,
                budget
            );
        Check(result.status == runtime::QueryEvaluationStatus::Ok,
            "the query control's binding did not evaluate: " + result.message);
        // b's only outgoing link is to c, whose rank is 3. The Mechanism
        // field is 7, so a binding that had collapsed onto it would say 7.
        Check(result.items.size() == 1
                && result.items.front().value
                    == MechanismValue(std::int64_t{3}),
            "the query control read something other than b's neighbour's "
            "rank of 3");
    }

    // --- the panel accepts a view that is not all one Mechanism -----------
    {
        presentation::MechanismPanel panel;
        std::string bindMessage;
        Check(panel.Bind(catalog, *view, bindMessage)
                == presentation::MechanismPanelStatus::Ok,
            "the panel refused a view mixing a field and a Query: "
                + bindMessage);
    }

    // --- teeth -------------------------------------------------------------
    {
        presentation::FrozenPresentationCatalog rejected;
        std::string message;
        Check(compile(Fill("zero_or_one", "no_such_query"), rejected, message)
                != presentation::PresentationCompileStatus::Ok,
            "a control bound to an undeclared query compiled");
        Check(message.find("no_such_query") != std::string::npos,
            "the rejection does not name the query: " + message);
    }
    {
        presentation::FrozenPresentationCatalog rejected;
        std::string message;
        Check(compile(Fill("many", "neighbour_rank"), rejected, message)
                != presentation::PresentationCompileStatus::Ok,
            "a control bound to a `many` query compiled -- no control renders "
            "a list, so this would go blank at read time instead");
        Check(message.find("many") != std::string::npos,
            "the rejection does not say what was wrong: " + message);
    }
    {
        presentation::FrozenPresentationCatalog listViews;
        std::string message;
        Check(compile(
                Fill("many", "neighbour_rank", "query_list"),
                listViews,
                message)
                == presentation::PresentationCompileStatus::Ok,
            "a query_list refused a many Query: " + message);
        const presentation::CompiledPresentationView* listView =
            listViews.FindView("dillen.test.mixed_panel");
        if (listView == nullptr || listView->bindings.size() != 2)
        {
            return 17;
        }
        AlgorithmExecutionPolicy policy;
        policy.instructionBudget = 128;
        runtime::AlgorithmExecutionBudget budget(policy);
        const runtime::QueryEvaluationResult result =
            runtime::EvaluateQueryBinding(
                listView->bindings[1].query,
                kernelRuntime.Query(),
                catalog,
                {QuerySubjectKind::Entity, aEntity.value},
                budget);
        Check(result.status == runtime::QueryEvaluationStatus::Ok
                && result.items.size() == 2,
            "the list Query did not produce a's two neighbours");

        presentation::ControlTree tree;
        Check(tree.Bind(
                listViews,
                listView->id,
                catalog,
                message) == presentation::ControlTreeStatus::Ok,
            "the query_list tree did not bind: " + message);
        tree.Layout(120, 60);
        presentation::MechanismPanelReadout readout;
        readout.valid = true;
        presentation::MechanismPanelField field;
        field.binding = 1;
        field.status = result.status;
        field.valueKind = result.valueKind;
        field.items = result.items;
        readout.fields.push_back(std::move(field));
        const std::vector<presentation::ControlDraw> draws =
            tree.Draw(readout);
        std::vector<const presentation::ControlDraw*> rows;
        for (const presentation::ControlDraw& draw : draws)
        {
            if (draw.hasItemKey) rows.push_back(&draw);
        }
        Check(rows.size() == 2,
            "query_list emitted " + std::to_string(rows.size())
                + " keyed rows, expected 2");
        if (rows.size() == 2)
        {
            Check(rows[0]->text == "Rank: "
                        + presentation::FormatPresentationValue(
                            result.items[0].value)
                    && rows[1]->text == "Rank: "
                        + presentation::FormatPresentationValue(
                            result.items[1].value),
                "query_list changed the Query's stable iteration order");
            Check(rows[0]->itemKey.id == result.items[0].subject.id
                    && rows[1]->itemKey.id == result.items[1].subject.id,
                "query_list derived row identity from position or value");
        }

        readout.fields.front().status =
            runtime::QueryEvaluationStatus::Empty;
        readout.fields.front().items.clear();
        const std::vector<presentation::ControlDraw> emptyDraws =
            tree.Draw(readout);
        bool showedEmpty = false;
        for (const presentation::ControlDraw& draw : emptyDraws)
        {
            showedEmpty = showedEmpty || draw.text == "none";
        }
        Check(showedEmpty, "query_list did not render its empty state");

        readout.fields.front().status =
            runtime::QueryEvaluationStatus::Fault;
        const std::vector<presentation::ControlDraw> faultDraws =
            tree.Draw(readout);
        bool showedFault = false;
        for (const presentation::ControlDraw& draw : faultDraws)
        {
            showedFault = showedFault || draw.text == "fault";
        }
        Check(showedFault, "query_list did not render its fault state");
    }

    if (failures != 0)
    {
        std::cerr << "control query binding: " << failures << " failure(s)\n";
        return 18;
    }
    std::cout << "control query binding: passed (one view, a field binding "
                 "and a Scope binding, reading different things)\n";
    return 0;
}
