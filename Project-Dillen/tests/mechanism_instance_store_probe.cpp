#include <cstdint>
#include <iostream>
#include <string>

#include "algorithm_registry.hpp"
#include "definition_registry.hpp"
#include "mechanism_definition_registry.hpp"
#include "mechanism_instance_store.hpp"
#include "mechanism_schema_registry.hpp"
#include "mechanism_spawn_definition_registry.hpp"
#include "package_lock.hpp"
#include "package_manifest.hpp"
#include "ruleset.hpp"
#include "runtime_compiler.hpp"
#include "world_builder.hpp"

namespace {

dillen::kernel::MechanismDefinition MakeDefinition(
    dillen::kernel::MechanismTypeId type,
    std::uint64_t ownerType,
    std::string name,
    std::uint64_t owner
)
{
    using namespace dillen::kernel;

    MechanismDefinition definition;
    definition.type = type;
    definition.canonicalName = std::move(name);
    definition.id = StableMechanismDefinitionId(
        type,
        definition.canonicalName
    );
    definition.schemaVersion = 1;
    definition.fields["label"] = MechanismValue(
        definition.canonicalName
    );
    definition.roles["owner"] = {{
        MechanismReferenceKind::Entity,
        ownerType,
        owner
    }};
    definition.source.sourceName = "probe";
    definition.source.virtualPath = "tests/mechanism_instances.txt";
    return definition;
}

bool CompileCatalog(
    const dillen::kernel::MechanismSchemaRegistry& schemas,
    const dillen::kernel::AlgorithmRegistry& algorithms,
    const dillen::kernel::MechanismDefinitionRegistry& definitions,
    dillen::kernel::FrozenRuntimeCatalog& catalog
)
{
    using namespace dillen::kernel;
    PackageManifestRegistry manifests;
    manifests.Freeze();
    RulesetDefinition ruleset;
    ruleset.canonicalName = "dillen.test.instance_store";
    ruleset.id = StableRulesetId(ruleset.canonicalName);
    ruleset.version = 1;
    // Select what this probe declares.
    //
    // A Ruleset that names nothing selects nothing -- closure pruning is not
    // a filter applied to a default of "everything", it is the whole of what
    // a build contains. This probe declares its Spawns into the registry and
    // then compiled a Ruleset that asked for none of them, so the compiler
    // correctly produced an empty Catalog and correctly reported success:
    // an empty selection is not an error. Every slot lookup below then came
    // back empty, and the unchecked dereferences turned that into a
    // 0xc0000409 fastfail with no output at all. This flag is exactly the
    // "everything the locked Packages declared" form that case wants.
    ruleset.requireAllMechanismSpawns = true;
    PackageLock packageLock;
    PackageLockReport lockReport;
    RuntimeCompileReport compileReport;
    ComponentSchemaRegistry componentSchemas;
    EntityDefinitionRegistry entityDefinitions;
    MechanismSpawnDefinitionRegistry spawns;
    RuntimeCapabilityContractRegistry capabilityContracts;
    componentSchemas.Freeze();
    entityDefinitions.Freeze();
    for (const MechanismDefinition& definition : definitions.All())
    {
        MechanismSpawnDefinition spawn;
        spawn.canonicalName = definition.canonicalName + "_initial";
        spawn.definition = definition.id;
        spawn.id = StableMechanismSpawnDefinitionId(
            spawn.definition,
            spawn.canonicalName
        );
        spawn.source.sourceName = "probe";
        if (spawns.Declare(spawn, definitions, schemas)
            != MechanismSpawnDeclareResult::Added)
        {
            return false;
        }
    }
    spawns.Freeze();
    capabilityContracts.Freeze();
    return PackageLockBuilder{}.Resolve(
            manifests,
            ruleset,
            packageLock,
            lockReport)
        && RuntimeCompiler{}.Compile(
            ruleset,
            packageLock,
            schemas,
            componentSchemas,
            algorithms,
            definitions,
            entityDefinitions,
            spawns,
            capabilityContracts,
            catalog,
            compileReport
        );
}

}

int main()
{
    using namespace dillen;
    using namespace dillen::kernel;

    const std::string typeName = "dillen.test.runtime_counter";
    const MechanismTypeId type = StableMechanismTypeId(typeName);
    const std::uint64_t ownerType =
        StableMechanismTypeId("dillen.entity.country").value;

    MechanismSchema schema;
    schema.type = type;
    schema.canonicalName = typeName;
    schema.version = 1;

    MechanismFieldSchema label;
    label.name = "label";
    label.kind = MechanismValueKind::String;
    label.required = true;
    schema.fields.push_back(label);

    MechanismFieldSchema counter;
    counter.name = "counter";
    counter.kind = MechanismValueKind::Integer;
    counter.defaultValue = MechanismValue(std::int64_t{0});
    schema.fields.push_back(counter);

    MechanismRoleSchema owner;
    owner.name = "owner";
    owner.referenceKind = MechanismReferenceKind::Entity;
    owner.referenceType = ownerType;
    owner.minimumCount = 1;
    owner.maximumCount = 1;
    schema.roles.push_back(owner);

    MechanismSchemaRegistry schemas;
    AlgorithmRegistry algorithms;
    if (schemas.Register(std::move(schema))
        != MechanismSchemaRegisterResult::Added)
    {
        std::cerr << "Mechanism instance Schema registration failed\n";
        return 1;
    }
    schemas.Freeze();
    algorithms.Freeze();

    MechanismDefinition alpha = MakeDefinition(type, ownerType, "alpha", 1);
    MechanismDefinition beta = MakeDefinition(type, ownerType, "beta", 2);
    const MechanismDefinitionId alphaDefinition = alpha.id;
    const MechanismDefinitionId betaDefinition = beta.id;
    MechanismDefinitionRegistry definitions;
    if (definitions.Declare(alpha, schemas, algorithms)
            != MechanismDefinitionDeclareResult::Added
        || definitions.Declare(beta, schemas, algorithms)
            != MechanismDefinitionDeclareResult::Added)
    {
        std::cerr << "Mechanism instance Definition registration failed\n";
        return 2;
    }
    definitions.Freeze();

    FrozenRuntimeCatalog catalog;
    if (!CompileCatalog(schemas, algorithms, definitions, catalog))
    {
        std::cerr << "Mechanism Runtime Catalog compilation failed\n";
        return 3;
    }
    // Checked, not dereferenced blind.
    //
    // An empty Catalog used to reach these as empty optionals, and `*` on one
    // is a fastfail: the probe died with exit 0xc0000409 and no output, which
    // says nothing about what went wrong. A missing slot is a real answer
    // about the Catalog and deserves to be reported as one.
    const auto counterSlotFound =
        catalog.ResolveDefinitionFieldSlot(alphaDefinition, "counter");
    const auto ownerSlotFound = catalog.ResolveRoleSlot(type, 1, "owner");
    if (!counterSlotFound || !ownerSlotFound)
    {
        std::cerr << "Frozen Catalog resolved no slots (definitions="
                  << catalog.Definitions().size()
                  << ") -- the Ruleset selected nothing" << std::endl;
        return 3;
    }
    const MechanismFieldSlotId counterSlot = *counterSlotFound;
    const MechanismRoleSlotId ownerSlot = *ownerSlotFound;

    MechanismInstanceStore store;
    MechanismInstanceId alphaFirst;
    MechanismInstanceId betaFirst;
    MechanismInstanceId alphaSecond;
    if (store.CreateFromDefinition(
            alphaDefinition,
            catalog,
            7,
            alphaFirst) != MechanismInstanceCreateResult::Created
        || store.CreateFromDefinition(
            betaDefinition,
            catalog,
            8,
            betaFirst) != MechanismInstanceCreateResult::Created
        || store.CreateFromDefinition(
            alphaDefinition,
            catalog,
            9,
            alphaSecond) != MechanismInstanceCreateResult::Created)
    {
        std::cerr << "Mechanism instance creation failed\n";
        return 3;
    }

    const MechanismInstance* first = store.Find(alphaFirst);
    if (store.Size() != 3
        || first == nullptr
        || first->definition != alphaDefinition
        || first->type != type
        || first->creationOrdinal != 0
        || first->lifecycle != MechanismLifecycleState::Created
        || first->createdTick != 7
        || first->updatedTick != 7
        || first->values.at(counterSlot.value)
            != MechanismValue(std::int64_t{0})
        || first->roles.at(ownerSlot.value).front().value != 1
        || alphaFirst != StableMechanismInstanceId(alphaDefinition, 0)
        || alphaSecond != StableMechanismInstanceId(alphaDefinition, 1)
        || betaFirst != StableMechanismInstanceId(betaDefinition, 0)
        || store.FindByDefinition(alphaDefinition).size() != 2
        || store.FindByDefinition(betaDefinition).size() != 1
        || store.FindByType(type).size() != 3)
    {
        std::cerr << "Mechanism instance state or index mismatch\n";
        return 4;
    }

    MechanismInstanceId rejected;
    FrozenRuntimeCatalog unfrozenCatalog;
    if (store.CreateFromDefinition(
            alphaDefinition,
            unfrozenCatalog,
            10,
            rejected)
            != MechanismInstanceCreateResult::RuntimeCatalogNotFrozen
        || rejected
        || store.CreateFromDefinition(
            StableMechanismDefinitionId(type, "missing"),
            catalog,
            10,
            rejected) != MechanismInstanceCreateResult::DefinitionMissing)
    {
        std::cerr << "Mechanism instance creation barrier mismatch\n";
        return 5;
    }

    store.Clear();
    MechanismInstanceId recreated;
    if (!store.Empty()
        || store.CreateFromDefinition(
            alphaDefinition,
            catalog,
            11,
            recreated) != MechanismInstanceCreateResult::Created
        || recreated != alphaFirst)
    {
        std::cerr << "Mechanism instance deterministic reset mismatch\n";
        return 6;
    }

    dillen::compatibility::hoi3::content::DefinitionRegistry contentDefinitions;
    contentDefinitions.Freeze();
    compatibility::hoi3::worldbuilder::WorldBuilder builder;
    compatibility::hoi3::worldbuilder::WorldBuildReport report;
    compatibility::hoi3::worldbuilder::Hoi3WorldState world;
    if (!builder.Build(
            contentDefinitions,
            catalog,
            {1936, 1, 1},
            world,
            report)
        || report.HasErrors()
        || world.Mechanisms().Size() != catalog.SpawnDefinitionCount()
        || world.Mechanisms().FindByDefinition(alphaDefinition).size() != 1
        || world.Mechanisms().FindByDefinition(betaDefinition).size() != 1)
    {
        std::cerr << "WorldBuilder mechanism instantiation failed\n";
        return 7;
    }

    const std::size_t committedSize = world.Mechanisms().Size();
    if (builder.Build(
            contentDefinitions,
            unfrozenCatalog,
            {1936, 1, 2},
            world,
            report)
        || !report.HasErrors()
        || world.Mechanisms().Size() != committedSize)
    {
        std::cerr << "WorldBuilder mechanism transaction barrier failed\n";
        return 8;
    }

    compatibility::hoi3::worldbuilder::Hoi3WorldState compatibilityWorld;
    if (!builder.Build(
            contentDefinitions,
            {1936, 1, 1},
            compatibilityWorld,
            report)
        || !compatibilityWorld.Mechanisms().Empty())
    {
        std::cerr << "WorldBuilder compatibility overload failed\n";
        return 9;
    }

    std::cout
        << "Mechanism Instance Store: passed ("
        << committedSize
        << " authoritative instances)\n";
    return 0;
}
