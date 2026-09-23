// A failure says what it is about.
//
// This is what the symbol table was built for. Everything before it was
// plumbing: the hash moved into one module, the names got recorded at compile
// time, the catalog learned to hold them. None of that is worth anything
// until a diagnostic actually uses it.
//
// The failure shape being defended: a Query Binding compiled against one
// Mechanism Definition, handed an instance of another. Before, that produced
// "Mechanism Query subject has the wrong Definition" -- a sentence that tells
// a reader two 64-bit numbers differ, which they could already see. Now it
// names both sides.
//
// The second half is the one that matters more in practice. Most ids a
// diagnostic holds have NO symbol -- instance ids and entity ids are derived
// from an ordinal, not interned from a name -- so a naming layer that
// returned an empty string for those would turn every such message into
// "expects  and was handed ". The fallback to hexadecimal is what keeps a
// diagnostic readable for the ids it cannot name, and it is asserted here
// rather than assumed.
#include <cstdint>
#include <iostream>
#include <string>

#include "algorithm_execution_budget.hpp"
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
        std::cerr << "diagnostic naming: " << what << '\n';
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

MechanismDefinition Definition(
    MechanismTypeId type,
    const std::string& name
)
{
    MechanismDefinition definition;
    definition.type = type;
    definition.canonicalName = name;
    definition.id = StableMechanismDefinitionId(type, name);
    definition.schemaVersion = 1;
    definition.source.sourceName = "diagnostic_naming_probe";
    return definition;
}

}

int main()
{
    const MechanismTypeId type =
        StableMechanismTypeId("dillen.test.naming_controller");

    MechanismSchema schema;
    schema.type = type;
    schema.canonicalName = "dillen.test.naming_controller";
    schema.version = 1;
    schema.fields.push_back(Field("level"));
    MechanismSchemaRegistry schemas;
    if (schemas.Register(std::move(schema))
        != MechanismSchemaRegisterResult::Added)
    {
        return 1;
    }
    schemas.Freeze();

    AlgorithmRegistry algorithms;
    algorithms.Freeze();

    // Two Definitions of one type: the Query is compiled against the first
    // and handed an instance of the second.
    MechanismDefinition mine =
        Definition(type, "dillen.test.naming_controller.mine");
    MechanismDefinition theirs =
        Definition(type, "dillen.test.naming_controller.theirs");
    const MechanismDefinitionId mineId = mine.id;
    const MechanismDefinitionId theirsId = theirs.id;
    MechanismDefinitionRegistry definitions;
    for (MechanismDefinition* definition : {&mine, &theirs})
    {
        if (definitions.Declare(*definition, schemas, algorithms)
            != MechanismDefinitionDeclareResult::Added)
        {
            return 2;
        }
    }
    definitions.Freeze();

    MechanismSpawnDefinition spawn;
    spawn.canonicalName = "dillen.test.naming_controller.theirs.initial";
    spawn.definition = theirsId;
    spawn.id = StableMechanismSpawnDefinitionId(theirsId, spawn.canonicalName);
    spawn.source.sourceName = "diagnostic_naming_probe";
    const MechanismSpawnDefinitionId spawnId = spawn.id;
    MechanismSpawnDefinitionRegistry spawns;
    if (spawns.Declare(spawn, definitions, schemas)
        != MechanismSpawnDeclareResult::Added)
    {
        return 3;
    }
    spawns.Freeze();

    ComponentSchemaRegistry components;
    components.Freeze();
    RelationSchemaRegistry relationSchemas;
    relationSchemas.Freeze();
    RelationDefinitionRegistry relations;
    relations.Freeze();
    EntityDefinitionRegistry entities;
    entities.Freeze();
    StaticDefinitionSchemaRegistry staticSchemas;
    staticSchemas.Freeze();
    StaticDefinitionRegistry staticDefinitions;
    StaticDefinitionFreezeReport staticReport;
    if (!staticDefinitions.Freeze(staticReport)) return 4;
    RuntimeCapabilityContractRegistry capabilities;
    capabilities.Freeze();

    RulesetDefinition ruleset;
    ruleset.id = StableRulesetId("dillen.test.naming_ruleset");
    ruleset.canonicalName = "dillen.test.naming_ruleset";
    ruleset.version = 1;
    ruleset.requiredSchemas.push_back({type, 1});
    ruleset.requiredDefinitions = {mineId, theirsId};
    ruleset.requiredMechanismSpawns.push_back(spawnId);

    PackageManifestRegistry manifests;
    manifests.Freeze();
    PackageLock packageLock;
    PackageLockReport packageReport;
    if (!PackageLockBuilder{}.Resolve(
            manifests, ruleset, packageLock, packageReport))
    {
        return 5;
    }
    SourceLock sourceLock;
    std::string sourceLockMessage;
    if (!SourceLockBuilder{}.Build({}, sourceLock, sourceLockMessage))
    {
        return 6;
    }

    FrozenRuntimeCatalog catalog;
    RuntimeCompileReport compileReport;
    if (!RuntimeCompiler{}.Compile(
            ruleset, packageLock, sourceLock,
            schemas, components, relationSchemas, staticSchemas,
            algorithms, definitions, entities, relations, staticDefinitions,
            spawns, capabilities, catalog, compileReport))
    {
        std::cerr << "diagnostic naming: compilation failed";
        if (!compileReport.issues.empty())
        {
            std::cerr << ": " << compileReport.issues.front().message;
        }
        std::cerr << '\n';
        return 7;
    }

    world::AuthoritativeWorld world;
    world::InitialWorldBuildReport initialReport;
    if (!world::InitialWorldBuilder{}.Build(catalog, world, initialReport))
    {
        return 8;
    }
    runtime::KernelRuntime kernelRuntime(world, catalog);

    // --- the catalog can name what it compiled -----------------------------
    Check(catalog.Describe(mineId)
            == "mechanism_definition:dillen.test.naming_controller.mine",
        "the catalog cannot name a Definition it compiled: "
            + catalog.Describe(mineId));
    // An id with no symbol behind it. Instance ids are derived from an
    // ordinal, so this is the common case in a runtime diagnostic -- and a
    // naming layer that returned an empty string here would turn every
    // message into "expects  and was handed ".
    const MechanismInstanceId instanceId =
        StableMechanismInstanceId(theirsId, 0);
    Check(catalog.Describe(instanceId).rfind("0x", 0) == 0
            && catalog.Describe(instanceId).size() == 18,
        "an id with no symbol did not fall back to a readable hexadecimal "
        "form: '" + catalog.Describe(instanceId) + "'");

    // --- the failure names both sides --------------------------------------
    {
        QueryBindingDefinition definition;
        definition.subject = QuerySubjectKind::MechanismInstance;
        definition.mechanismDefinition = mineId;
        definition.field = "level";
        CompiledQueryBinding compiled;
        std::string why;
        if (!CompileQueryBinding(definition, catalog, compiled, why))
        {
            std::cerr << "diagnostic naming: the binding did not compile: "
                      << why << '\n';
            return 9;
        }

        const MechanismInstance* instance =
            kernelRuntime.Snapshot().Find(instanceId);
        Check(instance != nullptr, "the spawned instance is missing");
        if (instance != nullptr)
        {
            AlgorithmExecutionPolicy policy;
            runtime::AlgorithmExecutionBudget budget(policy);
            runtime::QuerySubject subject;
            subject.kind = QuerySubjectKind::MechanismInstance;
            subject.id = instanceId.value;
            const runtime::QueryEvaluationResult result =
                runtime::EvaluateQueryBinding(
                    compiled,
                    kernelRuntime.Query(),
                    catalog,
                    subject,
                    budget
                );
            Check(result.status == runtime::QueryEvaluationStatus::Fault,
                "handing a Query an instance of another Definition did not "
                "fault");
            // BOTH sides. Naming only what was expected would leave the
            // reader knowing what should have been there and not what was.
            Check(result.message.find(
                      "dillen.test.naming_controller.mine")
                    != std::string::npos,
                "the fault does not name the Definition the Query expects: "
                    + result.message);
            Check(result.message.find(
                      "dillen.test.naming_controller.theirs")
                    != std::string::npos,
                "the fault does not name the Definition it was handed: "
                    + result.message);
            // And the two must be distinguishable in the text. `.mine` is a
            // substring of nothing else here, but `.theirs` contains neither,
            // so a message that printed one name twice would pass the two
            // checks above only if it printed BOTH -- which is the point.
            Check(result.message.find("expects") != std::string::npos
                    && result.message.find("handed") != std::string::npos,
                "the fault does not say which name is which: "
                    + result.message);
        }
    }

    if (failures != 0)
    {
        std::cerr << "diagnostic naming: " << failures << " failure(s)\n";
        return 10;
    }
    std::cout << "diagnostic naming: passed (a Query fault names both "
                 "Definitions, and an un-interned id still reads)\n";
    return 0;
}
