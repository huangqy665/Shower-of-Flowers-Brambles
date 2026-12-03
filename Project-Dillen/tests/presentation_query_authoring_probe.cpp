// A Presentation Package can WRITE a nested Scope.
//
// §4.9.5 made the Scope machinery callable without an Algorithm; §4.9.6 let a
// Query Binding carry one. Both were reachable only from C++ -- the Scopes in
// those probes are built by hand, which is not how anybody authors content. A
// Presentation Package could still say exactly one thing: "this subject, at
// most one relation hop, one field".
//
// The rule this probe defends is that `scope = { ... }` means ONE thing in
// this project. The `.dasset` below is read by the same ParseSemanticScope
// that reads a `.dalgorithm`, so a Scope cut from an Algorithm and pasted into
// a panel keeps its meaning and its diagnostics. A second reader living in
// src/presentation would have agreed on the day it was written.
//
// Four claims:
//
//   - an authored Scope with a filter compiles and evaluates to the same
//     answer the hand-built one did;
//   - the single-hop form every binding could already express still works,
//     unchanged;
//   - the presentation FINGERPRINT moves when a query changes. A skin that
//     starts reading a different thing is a different skin, and a fingerprint
//     that missed it would let two of them share an identity;
//   - `root = invocation` PARSES and fails to COMPILE, with a message naming
//     the context. Syntax and meaning are separate passes: a Scope pasted
//     from an Algorithm should fail with "a Query Binding has a subject
//     instead", not "unknown root".
#include <algorithm>
#include <cstdint>
#include <iostream>
#include <string>
#include <variant>
#include <vector>

#include "algorithm_execution_budget.hpp"
#include "authoring_parser.hpp"
#include "component_schema.hpp"
#include "diagnostic.hpp"
#include "entity_definition_registry.hpp"
#include "initial_world_builder.hpp"
#include "kernel_runtime.hpp"
#include "mechanism_definition_registry.hpp"
#include "mechanism_schema_registry.hpp"
#include "mechanism_spawn_definition_registry.hpp"
#include "package_lock.hpp"
#include "package_manifest.hpp"
#include "parse_result.hpp"
#include "parser_cursor.hpp"
#include "presentation_asset.hpp"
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
        std::cerr << "presentation query authoring: " << what << '\n';
        ++failures;
    }
}

// `%THRESHOLD%` is substituted so the fingerprint check can produce a variant
// that differs in exactly one authored value and nothing else.
const char* kAssetTemplate = R"(
presentation_asset = {
    name = dillen.test.scope_panel
    kind = ui_binding
    queries = {
        query = {
            name = strong_neighbours
            subject = entity
            cardinality = many
            scope = {
                root = subject
                name = neighbour
                steps = {
                    relation = {
                        type = dillen.test.author_link
                        direction = outgoing
                    }
                }
                filters = {
                    compare = {
                        left = {
                            field = {
                                source = component
                                component = dillen.test.author_profile
                                name = rank
                            }
                        }
                        op = gt
                        right = { constant = %THRESHOLD% }
                    }
                }
            }
            component = dillen.test.author_profile
            component_field = rank
            component_version = 1
        }
        query = {
            name = own_rank
            subject = entity
            component = dillen.test.author_profile
            component_field = rank
            component_version = 1
        }
        query = {
            name = neighbour_references
            subject = entity
            result = scope_value
            cardinality = many
            scope = {
                root = subject
                name = neighbour_reference
                steps = {
                    relation = {
                        type = dillen.test.author_link
                        direction = outgoing
                    }
                }
            }
        }
        query = {
            name = relation_target
            subject = relation
            relation_type = dillen.test.author_link
            result = scope_value
            scope = {
                root = subject
                name = target
                steps = { endpoint = target }
            }
        }
    }
}
)";

// A Scope an Algorithm could write and a Query Binding cannot.
const char* kInvocationAsset = R"(
presentation_asset = {
    name = dillen.test.bad_panel
    kind = ui_binding
    queries = {
        query = {
            name = borrowed_from_an_algorithm
            subject = entity
            scope = {
                root = invocation
                name = self
            }
            component = dillen.test.author_profile
            component_field = rank
            component_version = 1
        }
    }
}
)";

std::string WithThreshold(const std::string& text, const std::string& value)
{
    std::string out = text;
    const std::string token = "%THRESHOLD%";
    for (std::size_t at = out.find(token);
         at != std::string::npos;
         at = out.find(token, at))
    {
        out.replace(at, token.size(), value);
        at += value.size();
    }
    return out;
}

bool ParseAsset(
    const std::string& text,
    const std::string& path,
    PresentationAsset& output,
    bool reportDiagnostics = true
)
{
    parser::SourceBuffer source(1, path, path, text);
    parser::DiagnosticBag diagnostics;
    parser::ParserCursor cursor(source, diagnostics);
    parser::ParseArtifact artifact;
    if (!authoring::ParsePresentationAsset(cursor, artifact)
        || !cursor.AtEnd()
        || diagnostics.HasErrors())
    {
        if (reportDiagnostics)
        {
            for (const parser::Diagnostic& diagnostic : diagnostics.All())
            {
                std::cerr << "  " << parser::FormatDiagnostic(diagnostic)
                          << '\n';
            }
        }
        return false;
    }
    const auto* document =
        artifact.As<authoring::PresentationAssetDocument>();
    if (document == nullptr) return false;
    output = document->value;
    return true;
}

const PresentationAssetQuery* FindQuery(
    const PresentationAsset& asset,
    const std::string& name
)
{
    for (const PresentationAssetQuery& query : asset.queries)
    {
        if (query.name == name) return &query;
    }
    return nullptr;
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
    entity.source.sourceName = "presentation_query_authoring_probe";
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
    relation.origin.sourceName = "presentation_query_authoring_probe";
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

}

int main()
{
    const EntityTypeId nodeType =
        StableEntityTypeId("dillen.test.author_node");
    const ComponentTypeId profileType =
        StableComponentTypeId("dillen.test.author_profile");
    const RelationTypeId linkType =
        StableRelationTypeId("dillen.test.author_link");

    // --- the authored side --------------------------------------------------
    PresentationAsset asset;
    if (!ParseAsset(
            WithThreshold(kAssetTemplate, "2"),
            "tests/scope_panel.dasset",
            asset))
    {
        std::cerr << "presentation query authoring: the asset did not parse\n";
        return 1;
    }
    Check(asset.queries.size() == 4,
        "the asset declares " + std::to_string(asset.queries.size())
            + " queries, expected 4");
    const PresentationAssetQuery* strong =
        FindQuery(asset, "strong_neighbours");
    const PresentationAssetQuery* own = FindQuery(asset, "own_rank");
    const PresentationAssetQuery* references =
        FindQuery(asset, "neighbour_references");
    const PresentationAssetQuery* relationTarget =
        FindQuery(asset, "relation_target");
    if (strong == nullptr || own == nullptr || references == nullptr
        || relationTarget == nullptr)
    {
        std::cerr << "presentation query authoring: a query is missing\n";
        return 2;
    }
    Check(!strong->binding.scopes.empty(),
        "the authored query carries no Scope at all");
    Check(own->binding.scopes.empty(),
        "a query with no scope block somehow grew one");
    Check(strong->binding.cardinality == QueryCardinality::Many,
        "cardinality = many did not survive parsing");
    Check(own->binding.cardinality == QueryCardinality::ExactlyOne,
        "an omitted cardinality did not default to exactly one");
    Check(references->binding.terminal == QueryTerminalKind::ScopeValue,
        "result = scope_value did not survive parsing");
    Check(relationTarget->binding.subject == QuerySubjectKind::Relation
            && relationTarget->binding.relationType == linkType,
        "authored Relation subject lost its Relation type");
    Check(relationTarget->binding.scopes.size() == 1
            && relationTarget->binding.scopes.front().steps.size() == 1
            && relationTarget->binding.scopes.front().steps.front().kind
                == AlgorithmSemanticScopeStepKind::RelationEndpoint
            && relationTarget->binding.scopes.front().steps.front().endpoint
                == AlgorithmSemanticRelationEndpoint::Target,
        "authored Relation endpoint did not survive parsing");
    Check(strong->binding.declaration.begin.line > 0,
        "the authored query carries no source line");
    Check(!strong->source.empty(),
        "the authored subtree was not kept, so the fingerprint has nothing "
        "to hash");

    // --- a world to ask ------------------------------------------------------
    ComponentSchema profile;
    profile.type = profileType;
    profile.canonicalName = "dillen.test.author_profile";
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
        return 3;
    }
    componentSchemas.Freeze();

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
            return 4;
        }
    }
    entities.Freeze();
    const EntityId aEntity = StableEntityId(aDefinition);
    const EntityId bEntity = StableEntityId(bDefinition);
    const EntityId cEntity = StableEntityId(cDefinition);
    const EntityId dEntity = StableEntityId(dDefinition);

    RelationSchema link;
    link.type = linkType;
    link.canonicalName = "dillen.test.author_link";
    link.version = 1;
    link.sourceType = nodeType;
    link.targetType = nodeType;
    RelationSchemaRegistry relationSchemas;
    if (relationSchemas.Register(std::move(link))
        != RelationSchemaRegisterResult::Added)
    {
        return 5;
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
            "dillen.test.author_link_" + std::to_string(relationIds.size()),
            edge.first,
            edge.second
        );
        relationIds.push_back(relation.id);
        if (relations.Declare(relation, relationSchemas, entities)
            != RelationDefinitionDeclareResult::Added)
        {
            return 6;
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
    if (!staticDefinitions.Freeze(staticReport)) return 7;
    RuntimeCapabilityContractRegistry capabilities;
    capabilities.Freeze();

    RulesetDefinition ruleset;
    ruleset.id = StableRulesetId("dillen.test.author_ruleset");
    ruleset.canonicalName = "dillen.test.author_ruleset";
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
        return 8;
    }
    SourceLock sourceLock;
    std::string sourceLockMessage;
    if (!SourceLockBuilder{}.Build({}, sourceLock, sourceLockMessage))
    {
        return 9;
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
        std::cerr << "presentation query authoring: compilation failed";
        if (!compileReport.issues.empty())
        {
            std::cerr << ": " << compileReport.issues.front().message;
        }
        std::cerr << '\n';
        return 10;
    }

    world::AuthoritativeWorld world;
    world::InitialWorldBuildReport initialReport;
    if (!world::InitialWorldBuilder{}.Build(catalog, world, initialReport))
    {
        return 11;
    }
    runtime::KernelRuntime kernelRuntime(world, catalog);

    AlgorithmExecutionPolicy policy;
    policy.instructionBudget = 256;
    const auto ask = [&](const QueryBindingDefinition& definition,
                         EntityId subject,
                         runtime::QueryEvaluationResult& result)
    {
        CompiledQueryBinding compiled;
        std::string why;
        if (!CompileQueryBinding(definition, catalog, compiled, why))
        {
            std::cerr << "presentation query authoring: a binding did not "
                         "compile: " << why << '\n';
            return false;
        }
        runtime::AlgorithmExecutionBudget budget(policy);
        runtime::QuerySubject value;
        value.kind = QuerySubjectKind::Entity;
        value.id = subject.value;
        result = runtime::EvaluateQueryBinding(
            compiled, kernelRuntime.Query(), catalog, value, budget);
        return true;
    };

    {
        const std::string prefix = "presentation_asset = { name = dillen.test.aggregate kind = ui_binding queries = { query = { "
            "name = total subject = entity result = expression cardinality = exactly_one expression = { aggregate = { "
            "scope = { root = subject name = neighbor steps = { relation = { type = dillen.test.author_link direction = outgoing } } } "
            "reduce = sum value = { field = { source = component component = dillen.test.author_profile name = rank context = neighbor } } } } ";
        PresentationAsset expressionAsset;
        Check(ParseAsset(prefix + "} } }", "assets/aggregate.dasset", expressionAsset), "expression Query did not parse");
        const auto* expressionQuery = FindQuery(expressionAsset, "total");
        runtime::QueryEvaluationResult result;
        Check(expressionQuery && ask(expressionQuery->binding, aEntity, result)
            && result.status == runtime::QueryEvaluationStatus::Ok
            && Ranks(result) == std::vector<std::int64_t>{5}, "expression Query did not sum real neighbor ranks");
        PresentationAsset invalid;
        Check(!ParseAsset(prefix + "field = rank } } }", "assets/invalid_expression.dasset", invalid, false),
            "expression Query accepted a second field terminal");
        Check(!ParseAsset(prefix + "scope = { root = subject } } } }", "assets/invalid_expression.dasset", invalid, false),
            "expression Query accepted an outer scope");
        auto changed = prefix;
        const auto reducer = changed.find("reduce = sum");
        changed.replace(reducer, std::string("reduce = sum").size(), "reduce = max");
        PresentationAsset maximum;
        Check(ParseAsset(changed + "} } }", "assets/aggregate.dasset", maximum)
            && ComputePresentationFingerprint({expressionAsset}) != ComputePresentationFingerprint({maximum}),
            "expression Query change did not affect presentation fingerprint");
    }

    {
        const std::string graphSource = R"(
presentation_asset = {
    name = dillen.test.graph_distances kind = ui_binding
    queries = { query = {
        name = distances subject = entity result = graph_distance cardinality = many
        scopes = {
            scope = { root = entity_type type = dillen.test.author_node name = start
                filters = { compare = {
                    left = { field = { source = component component = dillen.test.author_profile name = rank } }
                    op = eq right = { constant = 1 }
                } }
            }
            scope = { root = graph name = route_node graph = {
                start = { scope_value = start } from = origin node_limit = 4 include_start = yes order = distance_desc
                neighbors = { root = current steps = { relation = { type = dillen.test.author_link direction = outgoing } } }
                cost = { field = { source = component component = dillen.test.author_profile name = rank } }
            } filters = { compare = { left = { graph_distance = route_node } op = gte right = { constant = 0.0 } } } }
            scope = { root = current
                filters = { compare = { left = { graph_distance = current } op = gte right = { constant = 0.0 } } }
            }
        }
    } }
})";
        PresentationAsset graphAsset;
        Check(ParseAsset(graphSource, "assets/graph.dasset", graphAsset), "authored graph distance Query did not parse");
        const auto* graphQuery = FindQuery(graphAsset, "distances");
        runtime::QueryEvaluationResult result;
        const bool evaluated = graphQuery && ask(graphQuery->binding, aEntity, result);
        Check(evaluated && result.status == runtime::QueryEvaluationStatus::Ok
            && result.items.size() == 4 && result.valueKind == MechanismValueKind::Decimal,
            "authored graph distance Query did not evaluate");
        const std::vector<std::uint64_t> descending{dEntity.value, cEntity.value, bEntity.value, aEntity.value};
        const std::vector<double> distances{6.0, 3.0, 2.0, 0.0};
        for (std::size_t index = 0; index < std::min(result.items.size(), descending.size()); ++index)
            Check(result.items[index].subject.id == descending[index]
                && result.items[index].value == MechanismValue(distances[index]),
                "authored graph Query lost named/current distance or descending order");
        auto ascendingSource = graphSource;
        ascendingSource.replace(ascendingSource.find("distance_desc"), std::string("distance_desc").size(), "distance_asc");
        PresentationAsset ascendingAsset;
        Check(ParseAsset(ascendingSource, "assets/graph.dasset", ascendingAsset)
            && ComputePresentationFingerprint({graphAsset}) != ComputePresentationFingerprint({ascendingAsset}),
            "graph order did not participate in the presentation fingerprint");
        const auto* ascendingQuery = FindQuery(ascendingAsset, "distances");
        result = {};
        Check(ascendingQuery && ask(ascendingQuery->binding, aEntity, result)
            && result.status == runtime::QueryEvaluationStatus::Ok && result.items.size() == 4,
            "authored ascending graph Query failed");
        for (std::size_t index = 0; index < std::min(result.items.size(), descending.size()); ++index)
            Check(result.items[index].subject.id == descending[descending.size() - 1 - index],
                "authored ascending graph Query did not preserve order");
        for (const auto* invalidOrder : {"nearest", "distance_asc order = distance_desc"})
        {
            auto invalidSource = graphSource;
            invalidSource.replace(invalidSource.find("distance_desc"), std::string("distance_desc").size(), invalidOrder);
            PresentationAsset invalid;
            Check(!ParseAsset(invalidSource, "assets/invalid_graph.dasset", invalid, false),
                "graph parser accepted invalid or duplicate ordering");
        }
        PresentationAsset unscoped;
        Check(!ParseAsset("presentation_asset = { name = dillen.test.invalid_graph kind = ui_binding queries = { "
            "query = { name = invalid subject = entity result = graph_distance } } }",
            "assets/invalid_graph.dasset", unscoped, false), "graph distance Query parser accepted no Scope");
    }

    // --- the authored Scope answers -----------------------------------------
    {
        runtime::QueryEvaluationResult result;
        if (!ask(strong->binding, aEntity, result)) return 12;
        Check(Ranks(result) == std::vector<std::int64_t>({3}),
            "the authored Scope read " + Join(Ranks(result))
                + " from a, expected {3} (neighbours above rank 2)");
    }
    {
        runtime::QueryEvaluationResult result;
        if (!ask(own->binding, aEntity, result)) return 13;
        Check(result.status == runtime::QueryEvaluationStatus::Ok
                && Ranks(result) == std::vector<std::int64_t>({1}),
            "the scope-less authored query no longer reads the subject's own "
            "field");
    }
    {
        runtime::QueryEvaluationResult result;
        if (!ask(references->binding, aEntity, result)) return 17;
        std::vector<std::uint64_t> actual;
        bool typed = result.valueKind == MechanismValueKind::Reference;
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
            cEntity.value
        };
        std::sort(expected.begin(), expected.end());
        Check(result.status == runtime::QueryEvaluationStatus::Ok,
            "authored scope_value Query faulted: " + result.message);
        Check(typed, "authored scope_value Query lost reference types");
        Check(actual == expected,
            "authored scope_value Query returned the wrong neighbours");
    }
    {
        const std::vector<RelationId>& runtimeRelations =
            kernelRuntime.Query().Relations().FindByType(linkType);
        if (runtimeRelations.empty()) return 18;
        const RelationId relationId = runtimeRelations.front();
        const world::RelationRecord* relation =
            kernelRuntime.Query().Relations().Find(relationId);
        if (relation == nullptr) return 19;
        CompiledQueryBinding compiled;
        std::string why;
        if (!CompileQueryBinding(
                relationTarget->binding, catalog, compiled, why))
        {
            std::cerr << "presentation query authoring: Relation binding did "
                         "not compile: " << why << '\n';
            return 20;
        }
        runtime::AlgorithmExecutionBudget budget(policy);
        const runtime::QueryEvaluationResult result =
            runtime::EvaluateQueryBinding(
                compiled,
                kernelRuntime.Query(),
                catalog,
                {QuerySubjectKind::Relation, relationId.value},
                budget);
        const auto* reference = result.items.size() == 1
            ? std::get_if<MechanismReference>(
                &result.items.front().value.data)
            : nullptr;
        Check(result.status == runtime::QueryEvaluationStatus::Ok,
            "authored Relation endpoint Query faulted: " + result.message);
        Check(reference != nullptr
                && reference->kind == MechanismReferenceKind::Entity
                && reference->type == nodeType.value
                && reference->value == relation->target.value,
            "authored Relation endpoint Query returned the wrong target");
    }

    // --- the fingerprint covers what the author wrote -----------------------
    {
        PresentationAsset shifted;
        if (!ParseAsset(
                WithThreshold(kAssetTemplate, "3"),
                "tests/scope_panel.dasset",
                shifted))
        {
            return 14;
        }
        const PresentationFingerprint original =
            ComputePresentationFingerprint({asset});
        const PresentationFingerprint moved =
            ComputePresentationFingerprint({shifted});
        Check(original && moved, "a fingerprint came back empty");
        Check(original != moved,
            "changing a Scope's filter threshold left the presentation "
            "fingerprint unchanged -- two skins reading different things "
            "would share an identity");

        // And the change is real, not just a different hash: the shifted
        // query answers differently.
        const PresentationAssetQuery* shiftedStrong =
            FindQuery(shifted, "strong_neighbours");
        if (shiftedStrong == nullptr) return 15;
        runtime::QueryEvaluationResult result;
        if (!ask(shiftedStrong->binding, aEntity, result)) return 16;
        Check(result.status == runtime::QueryEvaluationStatus::Empty,
            "a's neighbours above rank 3 should be none, got "
                + Join(Ranks(result)));
    }

    // --- syntax and meaning are separate passes ------------------------------
    {
        PresentationAsset borrowed;
        Check(ParseAsset(
                kInvocationAsset,
                "tests/bad_panel.dasset",
                borrowed,
                false),
            "`root = invocation` failed to PARSE -- it is valid Scope syntax, "
            "and rejecting it in the parser would mean the panel author gets "
            "'unknown root' instead of a message about context");
        const PresentationAssetQuery* query =
            FindQuery(borrowed, "borrowed_from_an_algorithm");
        if (query != nullptr)
        {
            CompiledQueryBinding compiled;
            std::string why;
            Check(!CompileQueryBinding(query->binding, catalog, compiled, why),
                "a panel Query rooted on an invoking Mechanism compiled");
            Check(why.find("invocation") != std::string::npos
                    && why.find("subject") != std::string::npos,
                "the rejection does not tell the author what to write "
                "instead: " + why);
        }
    }

    {
        PresentationAsset parameters;
        Check(ParseAsset(R"(
presentation_asset = {
 name = tools.preview kind = gui_query_binding
 properties = { subject_role = selected }
 queries = {
  query = { name = preview subject = entity result = expression cardinality = exactly_one
   context_input = { name = quantity kind = integer minimum_number = 0 maximum_number = 100 }
   expression = { input = quantity }
  }
  query = { name = items subject = entity result = expression cardinality = exactly_one
   context_input = { name = values kind = list list_element_kind = integer }
   expression = { input = values }
  }
 }
}
)", "tests/typed_preview.dasset", parameters), "authored Query inputs did not parse");
        const auto* query = FindQuery(parameters, "preview");
        if (query)
        {
            CompiledQueryBinding compiled;
            std::string message;
            Check(CompileQueryBinding(query->binding, catalog, compiled, message), "authored Query inputs did not compile: " + message);
            kernel::MechanismValue::Object inputs{{"quantity", MechanismValue(std::int64_t{17})}};
            AlgorithmExecutionPolicy policy;
            runtime::AlgorithmExecutionBudget budget(policy);
            const auto result = runtime::EvaluateQueryBinding(compiled, kernelRuntime.Query(), catalog,
                {QuerySubjectKind::Entity, aEntity.value}, budget, {}, &inputs);
            Check(result && result.items.size() == 1 && result.items.front().value == MechanismValue(std::int64_t{17}),
                "authored Query did not read its typed external input");
        }
        const auto* listQuery = FindQuery(parameters, "items");
        if (listQuery)
        {
            CompiledQueryBinding compiled;
            std::string message;
            Check(CompileQueryBinding(listQuery->binding, catalog, compiled, message), "typed List Query did not compile: " + message);
            MechanismValue::Object inputs{{"values", MechanismValue(MechanismValue::List(64, MechanismValue(std::int64_t{1})))}};
            AlgorithmExecutionPolicy policy;
            policy.instructionBudget = 16;
            runtime::AlgorithmExecutionBudget budget(policy);
            const auto result = runtime::EvaluateQueryBinding(compiled, kernelRuntime.Query(), catalog,
                {QuerySubjectKind::Entity, aEntity.value}, budget, {}, &inputs);
            Check(result.status == runtime::QueryEvaluationStatus::BudgetExceeded && result.items.empty(),
                "typed List Query traversed input elements beyond its budget");
        }
    }

    if (failures != 0)
    {
        std::cerr << "presentation query authoring: " << failures
                  << " failure(s)\n";
        return 17;
    }
    std::cout << "presentation query authoring: passed (a .dasset Scope reads "
                 "the world, and the fingerprint follows it)\n";
    return 0;
}
