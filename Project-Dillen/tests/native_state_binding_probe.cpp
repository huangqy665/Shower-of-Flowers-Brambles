#include <iostream>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "algorithm_registry.hpp"
#include "component_schema.hpp"
#include "entity_definition_registry.hpp"
#include "mechanism_definition_registry.hpp"
#include "mechanism_schema_registry.hpp"
#include "mechanism_spawn_definition_registry.hpp"
#include "native_source_layout.hpp"
#include "native_state_binding.hpp"
#include "package_lock.hpp"
#include "package_manifest.hpp"
#include "runtime_capability_contract.hpp"
#include "runtime_compiler.hpp"
#include "initial_world_builder.hpp"
#include "relation_definition_registry.hpp"
#include "world_transaction_executor.hpp"

namespace {

using namespace dillen;

std::shared_ptr<parser::NativeSourceDocument> ParseHistory(
    std::string physicalPath,
    std::string body,
    parser::DiagnosticBag& diagnostics,
    const std::string& stateDeclaration = {}
)
{
    parser::TemplateRegistry layoutTemplates;
    parser::ParserRegistry layoutParsers;
    if (!parser::RegisterSourceLayoutFrontend(
            layoutTemplates, layoutParsers)) return {};
    const parser::ParserDescriptor* layoutParser = layoutParsers.Find(
        parser::kSourceLayoutParser
    );
    parser::ParseArtifact layoutArtifact;
    const parser::SourceBuffer layoutSource(
        821, "sample/source_layout.dsource",
        "sample/source_layout.dsource",
        stateDeclaration.empty() ? R"(source_layout = {
            binding = {
                name = sample.history
                pattern = sample/**/*.txt
                content_type = sample.history
                mode = document_or_tokens
                state = {
                    subject_type = sample.actor
                    identity_component = sample.identity
                    identity_field = code
                    identity_prefix_bytes = 3
                    date_format = ymd_dots
                    precedence = baseline_then_chronological
                    field = {
                        source = neutrality
                        component = sample.state
                        target = neutrality
                    }
                    field = {
                        source = settings
                        component = sample.state
                        target = settings
                    }
                    field = {
                        source = entries
                        component = sample.state
                        target = entries
                    }
                    field = {
                        source = numbers
                        component = sample.state
                        target = numbers
                    }
                }
            }
        })" : "source_layout = { binding = { name = sample.history pattern = sample/**/*.txt "
            "content_type = sample.history mode = document_or_tokens state = { " + stateDeclaration + " } } }"
    );
    if (!layoutParser || !layoutParser->parseSource(
            layoutSource, diagnostics, layoutArtifact)) return {};
    const auto* bindings = layoutArtifact.As<
        std::vector<parser::NativeSourceBinding>>();
    parser::TemplateRegistry templates;
    parser::ParserRegistry parsers;
    if (!bindings || !parser::RegisterNativeSourceBindings(
            *bindings, templates, parsers, diagnostics)) return {};
    const parser::SourceBuffer source(
        822, "sample/actor.txt", std::move(physicalPath),
        std::move(body)
    );
    parser::ParseArtifact artifact;
    if (!parsers.All().front().parseSource(
            source, diagnostics, artifact)) return {};
    const auto* document = artifact.As<
        std::shared_ptr<parser::NativeSourceDocument>>();
    return document ? *document : nullptr;
}

bool BuildCatalog(
    const std::vector<std::pair<std::string, std::string>>& actors,
    kernel::FrozenRuntimeCatalog& output,
    bool withRelations = false
)
{
    const kernel::ComponentTypeId identityType =
        kernel::StableComponentTypeId("sample.identity");
    kernel::ComponentSchema identity;
    identity.type = identityType;
    identity.canonicalName = "sample.identity";
    identity.version = 1;
    kernel::MechanismFieldSchema code;
    code.name = "code";
    code.kind = kernel::MechanismValueKind::String;
    code.required = true;
    identity.fields.push_back(std::move(code));
    if (withRelations)
    {
        kernel::MechanismFieldSchema sourceId;
        sourceId.name = "source_id";
        sourceId.kind = kernel::MechanismValueKind::Integer;
        sourceId.required = true;
        identity.fields.push_back(std::move(sourceId));
    }
    kernel::ComponentSchemaRegistry componentSchemas;
    if (componentSchemas.Register(std::move(identity))
        != kernel::ComponentSchemaRegisterResult::Added) return false;
    const kernel::ComponentTypeId stateType =
        kernel::StableComponentTypeId("sample.state");
    kernel::ComponentSchema state;
    state.type = stateType;
    state.canonicalName = "sample.state";
    state.version = 1;
    kernel::MechanismFieldSchema neutrality;
    neutrality.name = "neutrality";
    neutrality.kind = kernel::MechanismValueKind::Integer;
    state.fields.push_back(std::move(neutrality));
    kernel::MechanismFieldSchema settings;
    settings.name = "settings";
    settings.kind = kernel::MechanismValueKind::Object;
    settings.defaultValue = kernel::MechanismValue(
        kernel::MechanismValue::Object{
            {"version", kernel::MechanismValue(std::int64_t{1})},
            {"nested", kernel::MechanismValue(kernel::MechanismValue::Object{
                {"keep", kernel::MechanismValue(true)},
                {"replace", kernel::MechanismValue(std::int64_t{8})}
            })}
        }
    );
    state.fields.push_back(std::move(settings));
    kernel::MechanismFieldSchema entries;
    entries.name = "entries";
    entries.kind = kernel::MechanismValueKind::List;
    entries.defaultValue = kernel::MechanismValue(
        kernel::MechanismValue::List{kernel::MechanismValue(std::int64_t{0})}
    );
    entries.minimumSize = 1;
    entries.maximumSize = 5;
    state.fields.push_back(std::move(entries));
    kernel::MechanismFieldSchema numbers;
    numbers.name = "numbers";
    numbers.kind = kernel::MechanismValueKind::List;
    numbers.listElementKind = kernel::MechanismValueKind::Integer;
    numbers.defaultValue = kernel::MechanismValue(kernel::MechanismValue::List{});
    state.fields.push_back(std::move(numbers));
    if (componentSchemas.Register(std::move(state))
        != kernel::ComponentSchemaRegisterResult::Added) return false;
    componentSchemas.Freeze();

    const kernel::EntityTypeId actorType =
        kernel::StableEntityTypeId("sample.actor");
    kernel::EntityDefinitionRegistry entities;
    kernel::RulesetDefinition ruleset;
    ruleset.canonicalName = "sample.ruleset";
    ruleset.id = kernel::StableRulesetId(ruleset.canonicalName);
    ruleset.version = 1;
    ruleset.requiredComponents.push_back({identityType, 1});
    ruleset.requiredComponents.push_back({stateType, 1});
    std::int64_t sourceId = 101;
    for (const auto& actor : actors)
    {
        kernel::EntityDefinition entity;
        entity.type = actorType;
        entity.canonicalName = "sample.actor." + actor.first;
        entity.id = kernel::StableEntityDefinitionId(
            actorType, entity.canonicalName
        );
        entity.source.sourceName = "probe";
        kernel::EntityComponentDefinition component;
        component.type = identityType;
        component.schemaVersion = 1;
        component.fields.emplace("code", kernel::MechanismValue(
            actor.second
        ));
        if (withRelations)
            component.fields.emplace("source_id", kernel::MechanismValue(sourceId++));
        entity.components.push_back(std::move(component));
        kernel::EntityComponentDefinition stateComponent;
        stateComponent.type = stateType;
        stateComponent.schemaVersion = 1;
        entity.components.push_back(std::move(stateComponent));
        ruleset.requiredEntityDefinitions.push_back(entity.id);
        if (entities.Declare(std::move(entity), componentSchemas)
            != kernel::EntityDefinitionDeclareResult::Added) return false;
    }
    entities.Freeze();
    kernel::RelationSchemaRegistry relationSchemas;
    kernel::RelationDefinitionRegistry relations;
    if (withRelations)
    {
        for (const std::string name : {"sample.owner", "sample.control", "sample.core", "sample.capital"})
        {
            kernel::RelationSchema schema;
            schema.canonicalName = name;
            schema.type = kernel::StableRelationTypeId(name);
            schema.version = 1;
            schema.sourceType = actorType;
            schema.targetType = actorType;
            schema.allowSelf = true;
            ruleset.requiredRelations.push_back({schema.type, 1});
            if (relationSchemas.Register(std::move(schema))
                != kernel::RelationSchemaRegisterResult::Added) return false;
        }
    }
    relationSchemas.Freeze();
    if (withRelations)
    {
        for (const auto& endpoints : std::vector<std::vector<std::string>>{
                {"sample.owner", "second", "first"},
                {"sample.core", "third", "first"},
                {"sample.capital", "first", "third"}})
        {
            kernel::RelationDefinition relation;
            relation.canonicalName = endpoints[0] + ".initial";
            relation.type = kernel::StableRelationTypeId(endpoints[0]);
            relation.id = kernel::StableRelationDefinitionId(relation.type, relation.canonicalName);
            relation.schemaVersion = 1;
            relation.source = kernel::StableEntityDefinitionId(actorType, "sample.actor." + endpoints[1]);
            relation.target = kernel::StableEntityDefinitionId(actorType, "sample.actor." + endpoints[2]);
            relation.origin.sourceName = "probe";
            ruleset.requiredRelationDefinitions.push_back(relation.id);
            if (relations.Declare(std::move(relation), relationSchemas, entities)
                != kernel::RelationDefinitionDeclareResult::Added) return false;
        }
    }
    relations.Freeze();
    kernel::MechanismSchemaRegistry mechanismSchemas;
    mechanismSchemas.Freeze();
    kernel::AlgorithmRegistry algorithms;
    algorithms.Freeze();
    kernel::MechanismDefinitionRegistry definitions;
    definitions.Freeze();
    kernel::MechanismSpawnDefinitionRegistry spawns;
    spawns.Freeze();
    kernel::RuntimeCapabilityContractRegistry capabilities;
    capabilities.Freeze();
    kernel::PackageManifestRegistry packages;
    packages.Freeze();
    kernel::PackageLock packageLock;
    kernel::PackageLockReport lockReport;
    kernel::RuntimeCompileReport compileReport;
    return kernel::PackageLockBuilder{}.Resolve(
            packages, ruleset, packageLock, lockReport)
        && kernel::RuntimeCompiler{}.Compile(
            ruleset, packageLock, mechanismSchemas, componentSchemas,
            relationSchemas, algorithms, definitions, entities, relations, spawns, capabilities,
            output, compileReport);
}

bool HasCode(
    const parser::DiagnosticBag& diagnostics,
    std::string_view code
)
{
    for (const parser::Diagnostic& diagnostic : diagnostics.All())
    {
        if (diagnostic.code == code) return true;
    }
    return false;
}

bool TestStructuredState(const kernel::FrozenRuntimeCatalog& catalog)
{
    using Value = kernel::MechanismValue;
    parser::DiagnosticBag diagnostics;
    const auto document = ParseHistory("sample/ABC - actor.txt", R"(
        settings = {
            nested = { object = { replace = "text" first = 2 } }
            items = { list = { 1 } }
            empty_object = { object = {} }
            empty_list = { list = {} }
        }
        entries = { 1 item = { object = { flag = yes } } "2" }
        1937.1.1 = { settings = { future = yes } }
        1936.1.1 = {
            settings = {
                nested = { object = { first = 3 second = 4 } }
                items = { list = { 2 } }
                version = { object = { value = no } }
            }
            entries = { item = { list = {} } }
        }
        1936.1.1 = { settings = { nested = { object = { second = 5 } } } }
    )", diagnostics);
    std::vector<authoring::BoundNativeStateWrite> writes;
    if (!document || !authoring::BindNativeStateWrites(
            *document, catalog, {1936, 1, 1}, writes, diagnostics)
        || diagnostics.HasErrors() || writes.size() != 5) return false;
    const Value expectedObject(Value::Object{
        {"nested", Value(Value::Object{
            {"keep", Value(true)}, {"replace", Value(std::string("text"))},
            {"first", Value(std::int64_t{3})},
            {"second", Value(std::int64_t{5})}
        })},
        {"items", Value(Value::List{
            Value(std::int64_t{1}), Value(std::int64_t{2})})},
        {"empty_object", Value(Value::Object{})},
        {"empty_list", Value(Value::List{})},
        {"version", Value(Value::Object{{"value", Value(false)}})}
    });
    const Value expectedList(Value::List{
        Value(std::int64_t{0}), Value(std::int64_t{1}),
        Value(Value::Object{{"flag", Value(true)}}),
        Value(std::string("2")), Value(Value::List{})
    });
    if (std::get<kernel::ComponentSetFieldCommand>(
            writes[4].command.payload).value != expectedObject
        || std::get<kernel::ComponentSetFieldCommand>(
            writes[3].command.payload).value != expectedList) return false;
    const auto empty = ParseHistory("sample/ABC - actor.txt",
        "entries = {} settings = {}", diagnostics);
    if (!empty || !authoring::BindNativeStateWrites(
            *empty, catalog, {1936, 1, 1}, writes, diagnostics)
        || writes.size() != 2
        || std::get<kernel::ComponentSetFieldCommand>(
            writes.front().command.payload).value
            != Value(Value::List{Value(std::int64_t{0})})) return false;
    for (const std::string& body : {
            "entries = { 1 2 3 } entries = { 4 5 }",
            "numbers = { 1 \"2\" }",
            "settings = { nested = { key = 1 } }",
            "settings = { key = 1 key = 2 }",
            "settings = { key > 1 }",
            "entries = { unsupported = 1 }",
            "entries = { 1e999 }",
            "settings = { nested = { reference = { name = unknown } } }"})
    {
        parser::DiagnosticBag invalidDiagnostics;
        const auto invalid = ParseHistory("sample/ABC - actor.txt",
            "neutrality = 8 " + body, invalidDiagnostics);
        if (!invalid || authoring::BindNativeStateWrites(
                *invalid, catalog, {1936, 1, 1}, writes, invalidDiagnostics)
            || !writes.empty() || !HasCode(invalidDiagnostics,
                "native_state.field_value_invalid")) return false;
    }
    const auto signedNumbers = ParseHistory("sample/ABC - actor.txt",
        "\"numbers\" = { +1 -2 }", diagnostics);
    if (!signedNumbers || !authoring::BindNativeStateWrites(
            *signedNumbers, catalog, {1936, 1, 1}, writes, diagnostics)
        || writes.size() != 1
        || std::get<kernel::ComponentSetFieldCommand>(writes[0].command.payload)
            .value != Value(Value::List{
                Value(std::int64_t{1}), Value(std::int64_t{-2})})) return false;
    return true;
}

bool TestDocumentConflicts(const kernel::FrozenRuntimeCatalog& catalog)
{
    parser::DiagnosticBag diagnostics;
    const auto first = ParseHistory("sample/ABC - first.txt",
        "neutrality = 1 neutrality = 2", diagnostics);
    const auto second = ParseHistory("sample/ABC - second.txt",
        "entries = { 1 }", diagnostics);
    const auto otherSubject = ParseHistory("sample/DEF - third.txt",
        "neutrality = 3", diagnostics);
    const auto conflict = ParseHistory("sample/ABC - conflict.txt",
        "1936.1.1 = { neutrality = 4 }", diagnostics);
    std::vector<authoring::BoundNativeStateWrite> writes;
    if (!first || !second || !otherSubject || !conflict
        || !authoring::BindNativeStateDocuments(
            {first.get(), second.get(), otherSubject.get(), conflict.get()},
            catalog, {1935, 1, 1}, writes, diagnostics)
        || writes.size() != 4 || diagnostics.HasErrors()) return false;
    if (authoring::BindNativeStateDocuments(
            {first.get(), second.get(), otherSubject.get(), conflict.get()},
            catalog, {1936, 1, 1}, writes, diagnostics)
        || !writes.empty() || !HasCode(diagnostics,
            "native_state.cross_document_conflict")
        || !HasCode(diagnostics, "native_state.previous_document_write"))
        return false;
    parser::DiagnosticBag reverseDiagnostics;
    if (authoring::BindNativeStateDocuments({conflict.get(), first.get()},
            catalog, {1936, 1, 1}, writes, reverseDiagnostics)
        || !writes.empty() || !HasCode(reverseDiagnostics,
            "native_state.cross_document_conflict")) return false;
    return true;
}

bool TestRelationInitialization()
{
    kernel::FrozenRuntimeCatalog catalog;
    if (!BuildCatalog({{"first", "ABC"}, {"second", "DEF"}, {"third", "XYZ"}}, catalog, true)) return false;
    const std::string provinceDeclaration = R"(
        subject_type = sample.actor identity_component = sample.identity
        identity_field = source_id identity_filename_token = unsigned_integer
        date_format = ymd_dots precedence = baseline_then_chronological relation_baseline = empty
        relation = { source = owner type = sample.owner direction = incoming operation = set
            entity_type = sample.actor identity_component = sample.identity identity_field = code case_insensitive = yes }
        relation = { source = controller type = sample.control direction = incoming operation = set
            entity_type = sample.actor identity_component = sample.identity identity_field = code case_insensitive = yes }
        relation = { source = add_core type = sample.core direction = incoming operation = add
            entity_type = sample.actor identity_component = sample.identity identity_field = code case_insensitive = yes }
        relation = { source = remove_core type = sample.core direction = incoming operation = remove
            entity_type = sample.actor identity_component = sample.identity identity_field = code case_insensitive = yes }
    )";
    const std::string countryDeclaration = R"(
        subject_type = sample.actor identity_component = sample.identity
        identity_field = code identity_prefix_bytes = 3 identity_case_insensitive = yes
        date_format = ymd_dots precedence = baseline_then_chronological relation_baseline = empty
        relation = { source = capital type = sample.capital direction = outgoing operation = set
            entity_type = sample.actor identity_component = sample.identity identity_field = source_id }
    )";
    parser::DiagnosticBag diagnostics;
    const auto province = ParseHistory("sample/0101 - province.txt", R"(
        owner = abc controller = DEF add_core = ABC add_core = ABC add_core = DEF
        1937.1.1 = { owner = XYZ add_core = XYZ }
        1936.1.1 = { owner = DEF controller = abc remove_core = ABC }
    )", diagnostics, provinceDeclaration);
    const auto country = ParseHistory("sample/abc - country.txt",
        "capital = 102 1936.1.1 = { capital = 103 }", diagnostics, countryDeclaration);
    if (!province || !country || diagnostics.HasErrors()) return false;
    const auto type = kernel::StableEntityTypeId("sample.actor");
    const auto first = kernel::StableEntityId(kernel::StableEntityDefinitionId(type, "sample.actor.first"));
    const auto second = kernel::StableEntityId(kernel::StableEntityDefinitionId(type, "sample.actor.second"));
    const auto third = kernel::StableEntityId(kernel::StableEntityDefinitionId(type, "sample.actor.third"));
    for (const auto date : {parser::NativeStateDate{1935, 12, 31}, parser::NativeStateDate{1936, 1, 1}})
    {
        std::vector<authoring::BoundNativeStateWrite> writes;
        if (!authoring::BindNativeStateDocuments({province.get(), country.get()}, catalog, date, writes, diagnostics)) return false;
        kernel::WorldTransaction transaction;
        for (const auto& write : writes)
        {
            if (!write.sourceSpan.IsKnown()) return false;
            transaction.commands.push_back(write.command);
        }
        world::AuthoritativeWorld initialized;
        world::InitialWorldBuildReport report;
        if (!world::InitialWorldBuilder{}.Build(catalog, initialized, report)
            || !world::WorldTransactionExecutor{}.Apply(initialized, transaction, catalog, 0)) return false;
        const bool early = date.year == 1935;
        const auto contains = [&](const std::string& name, kernel::EntityId source, kernel::EntityId target)
        {
            return initialized.Relations().Find(kernel::StableRelationId(kernel::StableRelationTypeId(name), source, target)) != nullptr;
        };
        if (!contains("sample.owner", early ? first : second, first)
            || !contains("sample.control", early ? second : first, first)
            || !contains("sample.capital", first, early ? second : third)
            || contains("sample.core", third, first)
            || contains("sample.core", first, first) != early
            || !contains("sample.core", second, first)
            || initialized.Relations().Size() != (early ? 5 : 4)) return false;
        parser::DiagnosticBag reversedDiagnostics;
        std::vector<authoring::BoundNativeStateWrite> reversed;
        if (!authoring::BindNativeStateDocuments({country.get(), province.get()}, catalog, date, reversed, reversedDiagnostics)
            || reversed.size() != writes.size()) return false;
        for (std::size_t index = 0; index < writes.size(); ++index)
        {
            const auto* removed = std::get_if<kernel::RelationRemoveCommand>(&writes[index].command.payload);
            const auto* reverseRemoved = std::get_if<kernel::RelationRemoveCommand>(&reversed[index].command.payload);
            if (removed)
            {
                if (!reverseRemoved || removed->relation != reverseRemoved->relation) return false;
            }
            else
            {
                const auto& added = std::get<kernel::RelationAddCommand>(writes[index].command.payload);
                const auto* reverseAdded = std::get_if<kernel::RelationAddCommand>(&reversed[index].command.payload);
                if (!reverseAdded || added.type != reverseAdded->type
                    || added.source != reverseAdded->source || added.target != reverseAdded->target) return false;
            }
        }
    }
    std::vector<authoring::BoundNativeStateWrite> writes;
    parser::DiagnosticBag emptyDiagnostics;
    const auto empty = ParseHistory("sample/101 - empty.txt", "unmapped = yes", emptyDiagnostics, provinceDeclaration);
    if (!empty || !authoring::BindNativeStateWrites(*empty, catalog, {1935, 1, 1}, writes, emptyDiagnostics)
        || writes.size() != 2) return false;
    parser::DiagnosticBag catalogDiagnostics;
    empty->state->layout.relationBaseline = "catalog";
    if (!authoring::BindNativeStateWrites(*empty, catalog, {1935, 1, 1}, writes, catalogDiagnostics)
        || !writes.empty()) return false;
    parser::DiagnosticBag conflictDiagnostics;
    if (authoring::BindNativeStateDocuments({province.get(), empty.get()}, catalog, {1936, 1, 1}, writes, conflictDiagnostics)
        || !writes.empty() || !HasCode(conflictDiagnostics, "native_state.cross_document_conflict")) return false;
    for (const std::string body : {"owner = UNKNOWN", "controller = {}", "owner > ABC"})
    {
        parser::DiagnosticBag invalidDiagnostics;
        const auto invalid = ParseHistory("sample/101 - invalid.txt", body, invalidDiagnostics, provinceDeclaration);
        if (!invalid || authoring::BindNativeStateWrites(*invalid, catalog, {1935, 1, 1}, writes, invalidDiagnostics)
            || !writes.empty() || !invalidDiagnostics.HasErrors()) return false;
    }
    parser::DiagnosticBag invalidIdentityDiagnostics;
    const auto invalidIdentity = ParseHistory("sample/ABC - invalid.txt", "owner = ABC", invalidIdentityDiagnostics, provinceDeclaration);
    return !invalidIdentity && invalidIdentityDiagnostics.HasErrors();
}

}

int main()
{
    parser::DiagnosticBag diagnostics;
    auto document = ParseHistory(
        "sample/ABC - actor.txt",
        "neutrality = 90 1936.1.1 = { neutrality = 80 }",
        diagnostics
    );
    kernel::FrozenRuntimeCatalog catalog;
    if (!document || !document->state
        || !BuildCatalog({{"first", "ABC"}, {"second", "DEF"}}, catalog))
    {
        std::cerr << "Native state binding fixture failed\n";
        return 1;
    }
    if (!TestStructuredState(catalog) || !TestDocumentConflicts(catalog))
    {
        std::cerr << "Structured state or cross-document conflict contract failed\n";
        return 11;
    }
    if (!TestRelationInitialization())
    {
        std::cerr << "Typed state relation initialization contract failed\n";
        return 12;
    }
    authoring::BoundNativeStateSubject bound;
    if (!authoring::BindNativeStateSubject(
            *document, catalog, bound, diagnostics)
        || diagnostics.HasErrors()
        || bound.entityDefinition != kernel::StableEntityDefinitionId(
            kernel::StableEntityTypeId("sample.actor"),
            "sample.actor.first")
        || bound.timeline != &*document->state)
    {
        std::cerr << "Native state subject did not resolve by typed identity\n";
        return 2;
    }
    std::vector<authoring::BoundNativeStateWrite> writes;
    if (!authoring::BindNativeStateWrites(
            *document, catalog, {1935, 12, 31}, writes, diagnostics)
        || writes.size() != 1
        || !authoring::BindNativeStateWrites(
            *document, catalog, {1936, 1, 1}, writes, diagnostics)
        || writes.size() != 2)
    {
        std::cerr << "Native state date or field binding failed\n";
        return 7;
    }
    world::AuthoritativeWorld world;
    world::InitialWorldBuildReport worldReport;
    kernel::WorldTransaction transaction;
    for (const authoring::BoundNativeStateWrite& write : writes)
    {
        transaction.commands.push_back(write.command);
    }
    const kernel::ComponentTypeId stateType =
        kernel::StableComponentTypeId("sample.state");
    const auto neutralitySlot = catalog.ResolveComponentFieldSlot(
        stateType, 1, "neutrality"
    );
    if (!neutralitySlot
        || !world::InitialWorldBuilder{}.Build(
            catalog, world, worldReport)
        || !world::WorldTransactionExecutor{}.Apply(
            world, transaction, catalog, 0))
    {
        std::cerr << "Native state transaction did not initialize world\n";
        return 8;
    }
    const world::ComponentRecord* stateRecord = world.Components().Find(
        kernel::StableEntityId(bound.entityDefinition), stateType
    );
    if (!stateRecord
        || stateRecord->values[neutralitySlot->value]
            != kernel::MechanismValue(std::int64_t{80}))
    {
        std::cerr << "Dated native state did not override the baseline\n";
        return 9;
    }
    parser::DiagnosticBag valueDiagnostics;
    auto invalidValue = ParseHistory(
        "sample/ABC - actor.txt", "neutrality = invalid",
        valueDiagnostics
    );
    if (!invalidValue || authoring::BindNativeStateWrites(
            *invalidValue, catalog, {1936, 1, 1}, writes,
            valueDiagnostics)
        || !writes.empty()
        || !HasCode(
            valueDiagnostics, "native_state.field_value_invalid"))
    {
        std::cerr << "Invalid native state scalar was not rejected\n";
        return 10;
    }
    parser::DiagnosticBag fieldDiagnostics;
    document->state->layout.identityField = "missing";
    if (authoring::BindNativeStateSubject(
            *document, catalog, bound, fieldDiagnostics)
        || !HasCode(
            fieldDiagnostics, "native_state.identity_field_invalid")
        || bound.entityDefinition)
    {
        std::cerr << "Invalid native state identity field was accepted\n";
        return 6;
    }
    document->state->layout.identityField = "code";
    parser::DiagnosticBag missingDiagnostics;
    auto missing = ParseHistory(
        "sample/XYZ - actor.txt", "neutrality = 90",
        missingDiagnostics
    );
    if (!missing || authoring::BindNativeStateSubject(
            *missing, catalog, bound, missingDiagnostics)
        || bound.entityDefinition
        || !HasCode(
            missingDiagnostics, "native_state.identity_unresolved"))
    {
        std::cerr << "Unknown native state identity was not rejected\n";
        return 3;
    }
    kernel::FrozenRuntimeCatalog duplicates;
    parser::DiagnosticBag duplicateDiagnostics;
    if (!BuildCatalog({{"first", "ABC"}, {"second", "ABC"}},
            duplicates)
        || authoring::BindNativeStateSubject(
            *document, duplicates, bound, duplicateDiagnostics)
        || !HasCode(
            duplicateDiagnostics, "native_state.identity_ambiguous"))
    {
        std::cerr << "Ambiguous native state identity was not rejected\n";
        return 4;
    }
    parser::DiagnosticBag recoveredDiagnostics;
    auto recovered = ParseHistory(
        "sample/ABC - actor.txt", "1936.1.1 = { neutrality = 80 }}",
        recoveredDiagnostics
    );
    if (!recovered || recovered->structured
        || !recovered->stateLayout
        || authoring::BindNativeStateSubject(
            *recovered, catalog, bound, recoveredDiagnostics)
        || !HasCode(
            recoveredDiagnostics, "native_state.structure_unavailable"))
    {
        std::cerr << "Recovered native state was not rejected strictly\n";
        return 5;
    }
    std::cout << "Native state binding probe: passed\n";
    return 0;
}
