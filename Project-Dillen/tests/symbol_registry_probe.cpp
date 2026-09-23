// The engine can say what an id IS.
//
// Compiling drops names on purpose -- after it, nothing looks a field up by
// string. The cost was that a compiled world could not name anything: a
// runtime fault, a save that failed validation and a desync report could all
// print 64 bits and no more. The Symbol Registry is the one table that keeps
// the mapping, frozen with the catalog that owns it.
//
// Two halves, and the second is what makes the first worth having:
//
//   - the MECHANISM: interning the same symbol twice is ordinary, interning a
//     different symbol under an id that already has one is a collision and is
//     refused, and a frozen registry refuses everything. Tested directly,
//     because a hash collision cannot be produced on demand in a fixture --
//     that is the whole point of the hash.
//   - the WIRING: after a real compile, the catalog's registry names every
//     symbol the Ruleset declared. Checked by asking for the names back AND
//     by counting, because a compiler that interned three of eleven
//     declarations would answer the first three questions correctly.
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

#include "component_schema.hpp"
#include "entity_definition_registry.hpp"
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
#include "symbol_registry.hpp"

namespace {

using namespace dillen;
using namespace dillen::kernel;

int failures = 0;

void Check(bool condition, const std::string& what)
{
    if (!condition)
    {
        std::cerr << "symbol registry: " << what << '\n';
        ++failures;
    }
}

MechanismFieldSchema Field(std::string name)
{
    MechanismFieldSchema field;
    field.name = std::move(name);
    field.kind = MechanismValueKind::Integer;
    field.defaultValue = MechanismValue(std::int64_t{0});
    return field;
}

}

int main()
{
    using Result = hash_register::SymbolRegistry::InternResult;

    // --- the mechanism, on its own ----------------------------------------
    {
        hash_register::SymbolRegistry registry;
        Check(registry.Intern("a:", "one", 10) == Result::Added,
            "a first symbol was not Added");
        // The same symbol again is ordinary: a Package may name one thing in
        // two files and mean one thing.
        Check(registry.Intern("a:", "one", 10) == Result::Existing,
            "re-interning an identical symbol was not Existing");
        // A different TEXT under the same id.
        Check(registry.Intern("a:", "two", 10) == Result::Collision,
            "two different names under one id were accepted -- everything "
            "downstream would treat them as one thing");
        // A different DOMAIN under the same id. Just as fatal: the domain is
        // what separates an Entity type from a Component type of one name.
        Check(registry.Intern("b:", "one", 10) == Result::Collision,
            "two different domains under one id were accepted");
        // A different id for the same text is fine -- that is two domains
        // doing their job.
        Check(registry.Intern("b:", "one", 11) == Result::Added,
            "the same text in another domain was refused");

        hash_register::SymbolRegistry boundaries;
        Check(boundaries.Intern("a", "bc", 21) == Result::Added
                && boundaries.Intern("ab", "c", 22) == Result::Added
                && boundaries.Find("a", "bc") == 21
                && boundaries.Find("ab", "c") == 22,
            "domain/text boundaries were flattened into one reverse key");
        Check(boundaries.Intern("a", "bc", 23) == Result::Collision,
            "one symbol name was accepted under two different ids");

        Check(registry.Text(10) == "one", "the id does not name its symbol");
        Check(registry.Domain(10) == "a:", "the id does not name its domain");
        Check(registry.Describe(10) == "a:one",
            "Describe does not render domain and text");
        Check(registry.Find("a:", "one") == 10,
            "the reverse direction does not find the id");
        Check(registry.Find("a:", "absent") == 0,
            "an unknown symbol resolved to something");

        // An unknown id is an ordinary answer, not an error: instance and
        // entity ids are derived from an ordinal and have no text at all.
        Check(registry.Text(999).empty(), "an unknown id invented a name");
        Check(registry.Describe(999) == "0x00000000000003e7",
            "an unknown id does not fall back to hex: "
                + registry.Describe(999));

        // Interned out of order on purpose: 9 arrives after 10 and 11.
        // Ascending id order is what Freeze() establishes, and it has to be
        // the ID's order rather than arrival's -- the compiler walks its
        // registries in whatever order they happen to be declared, and a
        // desync report built from this table has to read the same on two
        // machines that loaded their Packages in different orders.
        Check(registry.Intern("a:", "zero", 9) == Result::Added,
            "a lower id arriving late was refused");

        registry.Freeze();
        Check(registry.Entries().size() == 3
                && registry.Entries()[0].id == 9
                && registry.Entries()[1].id == 10
                && registry.Entries()[2].id == 11,
            "freezing did not put the entries in ascending id order");
        // The id index has to survive the sort. It is rebuilt there, and a
        // stale one would name the wrong symbol rather than fail.
        Check(registry.Text(10) == "one" && registry.Text(9) == "zero"
                && registry.Text(11) == "one",
            "the id index did not survive the sort");
        Check(registry.IsFrozen(), "Freeze did not take");
        Check(registry.Intern("c:", "three", 12) == Result::Frozen,
            "a frozen registry still accepted a symbol -- it is frozen for "
            "the same reason every other registry here is, and a table that "
            "grows during a tick puts a lock inside the simulation");
        Check(registry.Size() == 3, "a frozen registry grew anyway");
    }

    // --- the wiring: a real compile ---------------------------------------
    const MechanismTypeId mechanismType =
        StableMechanismTypeId("dillen.test.symbol_controller");
    const ComponentTypeId componentType =
        StableComponentTypeId("dillen.test.symbol_profile");
    const RelationTypeId relationType =
        StableRelationTypeId("dillen.test.symbol_link");

    ComponentSchema profile;
    profile.type = componentType;
    profile.canonicalName = "dillen.test.symbol_profile";
    profile.version = 1;
    profile.fields.push_back(Field("rank"));
    ComponentSchemaRegistry componentSchemas;
    if (componentSchemas.Register(std::move(profile))
        != ComponentSchemaRegisterResult::Added)
    {
        return 1;
    }
    componentSchemas.Freeze();

    EntityDefinition alpha;
    alpha.type = StableEntityTypeId("dillen.test.symbol_node");
    alpha.canonicalName = "dillen.test.symbol_alpha";
    alpha.id = StableEntityDefinitionId(alpha.type, alpha.canonicalName);
    alpha.source.sourceName = "symbol_registry_probe";
    alpha.components.push_back({componentType, 1, {{"rank", MechanismValue(
        std::int64_t{1})}}});
    const EntityDefinitionId alphaId = alpha.id;
    EntityDefinitionRegistry entities;
    if (entities.Declare(alpha, componentSchemas)
        != EntityDefinitionDeclareResult::Added)
    {
        return 2;
    }
    entities.Freeze();

    MechanismSchema mechanism;
    mechanism.type = mechanismType;
    mechanism.canonicalName = "dillen.test.symbol_controller";
    mechanism.version = 1;
    mechanism.fields.push_back(Field("level"));
    MechanismSchemaRegistry mechanismSchemas;
    if (mechanismSchemas.Register(std::move(mechanism))
        != MechanismSchemaRegisterResult::Added)
    {
        return 3;
    }
    mechanismSchemas.Freeze();

    AlgorithmRegistry algorithms;
    algorithms.Freeze();

    MechanismDefinition definition;
    definition.type = mechanismType;
    definition.canonicalName = "dillen.test.symbol_controller.main";
    definition.id = StableMechanismDefinitionId(
        mechanismType, definition.canonicalName);
    definition.schemaVersion = 1;
    definition.source.sourceName = "symbol_registry_probe";
    const MechanismDefinitionId definitionId = definition.id;
    MechanismDefinitionRegistry definitions;
    if (definitions.Declare(definition, mechanismSchemas, algorithms)
        != MechanismDefinitionDeclareResult::Added)
    {
        return 4;
    }
    definitions.Freeze();

    MechanismSpawnDefinition spawn;
    spawn.canonicalName = "dillen.test.symbol_controller.initial";
    spawn.definition = definitionId;
    spawn.id = StableMechanismSpawnDefinitionId(
        definitionId, spawn.canonicalName);
    spawn.source.sourceName = "symbol_registry_probe";
    const MechanismSpawnDefinitionId spawnId = spawn.id;
    MechanismSpawnDefinitionRegistry spawns;
    if (spawns.Declare(spawn, definitions, mechanismSchemas)
        != MechanismSpawnDeclareResult::Added)
    {
        return 5;
    }
    spawns.Freeze();

    RelationSchema link;
    link.type = relationType;
    link.canonicalName = "dillen.test.symbol_link";
    link.version = 1;
    RelationSchemaRegistry relationSchemas;
    if (relationSchemas.Register(std::move(link))
        != RelationSchemaRegisterResult::Added)
    {
        return 6;
    }
    relationSchemas.Freeze();
    RelationDefinitionRegistry relations;
    relations.Freeze();
    StaticDefinitionSchemaRegistry staticSchemas;
    staticSchemas.Freeze();
    StaticDefinitionRegistry staticDefinitions;
    StaticDefinitionFreezeReport staticReport;
    if (!staticDefinitions.Freeze(staticReport)) return 7;
    RuntimeCapabilityContractRegistry capabilities;
    capabilities.Freeze();

    RulesetDefinition ruleset;
    ruleset.id = StableRulesetId("dillen.test.symbol_ruleset");
    ruleset.canonicalName = "dillen.test.symbol_ruleset";
    ruleset.version = 1;
    ruleset.requiredComponents.push_back({componentType, 1});
    ruleset.requiredRelations.push_back({relationType, 1});
    ruleset.requiredSchemas.push_back({mechanismType, 1});
    ruleset.requiredDefinitions.push_back(definitionId);
    ruleset.requiredMechanismSpawns.push_back(spawnId);
    ruleset.requiredEntityDefinitions = {alphaId};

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
            ruleset, packageLock, sourceLock,
            mechanismSchemas, componentSchemas, relationSchemas, staticSchemas,
            algorithms, definitions, entities, relations, staticDefinitions,
            spawns, capabilities, catalog, compileReport))
    {
        std::cerr << "symbol registry: compilation failed";
        if (!compileReport.issues.empty())
        {
            std::cerr << ": " << compileReport.issues.front().message;
        }
        std::cerr << '\n';
        return 10;
    }

    const hash_register::SymbolRegistry& symbols = catalog.Symbols();
    Check(symbols.IsFrozen(),
        "the catalog's symbol table is not frozen with the catalog");

    // Every declaration this Ruleset made, named back.
    const std::vector<std::pair<std::uint64_t, std::string>> expected{
        {mechanismType.value, "dillen.test.symbol_controller"},
        {componentType.value, "dillen.test.symbol_profile"},
        {relationType.value, "dillen.test.symbol_link"},
        {definitionId.value, "dillen.test.symbol_controller.main"},
        {alphaId.value, "dillen.test.symbol_alpha"},
        {spawnId.value,
            "dillen.test.symbol_controller.main/"
            "dillen.test.symbol_controller.initial"},
        {ruleset.id.value, "dillen.test.symbol_ruleset"},
    };
    for (const auto& entry : expected)
    {
        Check(symbols.Text(entry.first) == entry.second,
            "the catalog cannot name " + entry.second + ", it says '"
                + std::string(symbols.Text(entry.first)) + "'");
    }
    // The count, separately. A compiler that interned the first three
    // declarations and stopped would answer the first three questions above
    // perfectly well.
    Check(symbols.Size() == expected.size(),
        "the catalog interned " + std::to_string(symbols.Size())
            + " symbols, and this Ruleset declares "
            + std::to_string(expected.size()));

    // The payoff, stated as the thing a diagnostic would do.
    Check(symbols.Describe(definitionId.value)
            == "mechanism_definition:dillen.test.symbol_controller.main",
        "a diagnostic cannot render a Definition id as its symbol");
    // An id that was never a symbol still renders. Instance ids are derived
    // from an ordinal and will reach a fault message exactly like this one.
    const MechanismInstanceId instance =
        StableMechanismInstanceId(definitionId, 0);
    Check(symbols.Describe(instance.value).rfind("0x", 0) == 0,
        "a derived id did not fall back to hex, so it found a name it should "
        "not have");
    Check(catalog.Describe(MechanismInstanceId{definitionId.value})
            .rfind("0x", 0) == 0,
        "typed diagnostic lookup mistook a derived id for a Definition");

    if (failures != 0)
    {
        std::cerr << "symbol registry: " << failures << " failure(s)\n";
        return 11;
    }
    std::cout << "symbol registry: passed (" << symbols.Size()
              << " symbols interned at compile time, every one nameable)\n";
    return 0;
}
