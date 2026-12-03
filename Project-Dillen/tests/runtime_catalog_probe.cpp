#include <cstdint>
#include <cmath>
#include <iostream>
#include <memory>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "algorithm_registry.hpp"
#include "algorithm_semantic_ir.hpp"
#include "mechanism_command.hpp"
#include "entity_definition_registry.hpp"
#include "component_schema.hpp"
#include "mechanism_definition_registry.hpp"
#include "mechanism_instance.hpp"
#include "mechanism_instance_store.hpp"
#include "mechanism_schema_registry.hpp"
#include "mechanism_spawn_definition_registry.hpp"
#include "package_lock.hpp"
#include "package_manifest.hpp"
#include "ruleset.hpp"
#include "runtime_compiler.hpp"
#include "runtime_catalog_memory.hpp"

namespace {

std::string Digest(char value)
{
    return std::string(64, value);
}

dillen::kernel::PackageVersionRange Versions(
    dillen::kernel::PackageVersion minimum,
    dillen::kernel::PackageVersion maximum
)
{
    dillen::kernel::PackageVersionRange range;
    range.minimumInclusive = minimum;
    range.maximumExclusive = maximum;
    return range;
}

dillen::kernel::PackageManifest CoreManifest(
    dillen::kernel::PackageVersion version,
    char digest
)
{
    using namespace dillen::kernel;
    PackageManifest manifest;
    manifest.canonicalName = "dillen.core.rules";
    manifest.id = StablePackageId(manifest.canonicalName);
    manifest.version = version;
    manifest.contentDigest = Digest(digest);
    manifest.providedCapabilities = {{
        StableCapabilityId("dillen.world.command"),
        "dillen.world.command",
        1
    }};
    return manifest;
}

}

// A composed Ruleset may select a Component Type at exactly ONE Schema
// version.
//
// Component field Slots are assigned per (type, version) by sorted field name,
// so two versions give the same slot number two different meanings. An
// instruction that reaches a Component through a role carries the type and the
// slot but no version -- it cannot carry one, because the Entity it will write
// is unknown until run time and Entities declare their own versions. Under two
// versions such an instruction is not merely unchecked, it is unanswerable.
//
// The ambiguity is rejected at compile time rather than resolved by an
// invisible rule, exactly as ambiguous Capability providers are.
bool RejectsTwoComponentVersions()
{
    using namespace dillen::kernel;

    const std::string componentName = "dillen.test.two_version_stock";
    const ComponentTypeId componentType =
        StableComponentTypeId(componentName);

    const auto makeSchema = [&](std::uint32_t version)
    {
        ComponentSchema component;
        component.type = componentType;
        component.canonicalName = componentName;
        component.version = version;
        MechanismFieldSchema amount;
        amount.name = "amount";
        amount.kind = MechanismValueKind::Integer;
        amount.required = true;
        amount.defaultValue = MechanismValue(std::int64_t{0});
        component.fields.push_back(amount);
        // v2 adds a field whose name sorts BEFORE "amount", which is what
        // actually moves the slots: slot 0 is `amount` in v1 and `added` in
        // v2. Same type, same slot number, different field.
        if (version == 2)
        {
            MechanismFieldSchema added;
            added.name = "added";
            added.kind = MechanismValueKind::Integer;
            added.required = true;
            added.defaultValue = MechanismValue(std::int64_t{0});
            component.fields.push_back(added);
        }
        return component;
    };

    ComponentSchemaRegistry componentSchemas;
    if (componentSchemas.Register(makeSchema(1))
            != ComponentSchemaRegisterResult::Added
        || componentSchemas.Register(makeSchema(2))
            != ComponentSchemaRegisterResult::Added)
    {
        std::cerr << "component version probe: registration failed" << '\n';
        return false;
    }
    componentSchemas.Freeze();

    // Two Entity Definitions, each declaring a different version of the same
    // Component Type. That is what pulls both versions into the selection.
    EntityDefinitionRegistry entityDefinitions;
    const EntityTypeId placeType = StableEntityTypeId("dillen.test.place");
    for (std::uint32_t version = 1; version <= 2; ++version)
    {
        EntityDefinition entity;
        entity.canonicalName = version == 1
            ? "dillen.test.first_place"
            : "dillen.test.second_place";
        entity.type = placeType;
        entity.id = StableEntityDefinitionId(placeType, entity.canonicalName);
        entity.source.sourceName = "probe";
        entity.source.virtualPath = "tests/two_versions.txt";
        EntityComponentDefinition component;
        component.type = componentType;
        component.schemaVersion = version;
        component.fields["amount"] = MechanismValue(std::int64_t{1});
        if (version == 2)
        {
            component.fields["added"] = MechanismValue(std::int64_t{2});
        }
        entity.components.push_back(component);
        const EntityDefinitionDeclareResult declared =
            entityDefinitions.Declare(entity, componentSchemas);
        if (declared != EntityDefinitionDeclareResult::Added)
        {
            std::cerr << "component version probe: entity " << version
                      << " was refused (" << static_cast<int>(declared)
                      << ")" << '\n';
            return false;
        }
    }
    entityDefinitions.Freeze();

    MechanismSchemaRegistry schemas;
    schemas.Freeze();
    AlgorithmRegistry algorithms;
    algorithms.Freeze();
    MechanismDefinitionRegistry definitions;
    definitions.Freeze();
    MechanismSpawnDefinitionRegistry spawns;
    spawns.Freeze();
    RuntimeCapabilityContractRegistry capabilityContracts;
    capabilityContracts.Freeze();
    PackageManifestRegistry manifests;
    manifests.Freeze();

    RulesetDefinition ruleset;
    ruleset.canonicalName = "dillen.test.two_versions";
    ruleset.id = StableRulesetId(ruleset.canonicalName);
    ruleset.version = 1;
    // Required directly, so both versions enter the selection regardless of
    // what else happens to be reachable. Content reaches the same state by
    // declaring two Entities on different versions; this states it outright.
    ruleset.requiredComponents.push_back({componentType, 1});
    ruleset.requiredComponents.push_back({componentType, 2});
    PackageLock packageLock;
    PackageLockReport lockReport;
    if (!PackageLockBuilder{}.Resolve(
            manifests,
            ruleset,
            packageLock,
            lockReport))
    {
        std::cerr << "component version probe: package lock failed" << '\n';
        return false;
    }

    FrozenRuntimeCatalog catalog;
    RuntimeCompileReport compileReport;
    const bool compiled = RuntimeCompiler{}.Compile(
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
    if (compiled)
    {
        std::cerr << "component version probe: two Schema versions of one "
                     "Component Type were accepted" << '\n';
        return false;
    }
    for (const RuntimeCompileIssue& issue : compileReport.issues)
    {
        if (issue.code
            == RuntimeCompileIssueCode::ComponentSchemaVersionAmbiguous)
        {
            return true;
        }
    }
    std::cerr << "component version probe: rejected for the wrong reason:"
              << '\n';
    for (const RuntimeCompileIssue& issue : compileReport.issues)
    {
        std::cerr << "  " << issue.message << '\n';
    }
    return false;
}

// Creating an instance straight from a Definition must honour required roles.
//
// The Definition registry deliberately lets a Mechanism-Instance role go
// unfilled, because a Definition cannot name an instance that does not exist
// yet; the Spawn registry enforces the minimum instead. That left
// CreateFromDefinition -- a public entry point with no Spawn anywhere near it
// -- as a way to reach a live instance whose required roles are empty, which
// every read path and every directed Capability call would then Fault on.
bool RejectsUnfilledRequiredRole()
{
    using namespace dillen::kernel;

    const std::string typeName = "dillen.test.needs_a_role";
    const MechanismTypeId type = StableMechanismTypeId(typeName);

    MechanismSchema schema;
    schema.type = type;
    schema.canonicalName = typeName;
    schema.version = 1;
    MechanismFieldSchema counter;
    counter.name = "counter";
    counter.kind = MechanismValueKind::Integer;
    counter.required = true;
    counter.defaultValue = MechanismValue(std::int64_t{0});
    schema.fields.push_back(counter);
    // Required, and of the one reference kind a Definition is structurally
    // unable to fill.
    MechanismRoleSchema partner;
    partner.name = "partner";
    partner.referenceKind = MechanismReferenceKind::MechanismInstance;
    partner.referenceType = type.value;
    partner.minimumCount = 1;
    partner.maximumCount = 1;
    schema.roles.push_back(partner);

    MechanismSchemaRegistry schemas;
    if (schemas.Register(std::move(schema))
        != MechanismSchemaRegisterResult::Added)
    {
        return false;
    }
    schemas.Freeze();

    MechanismDefinition definition;
    definition.canonicalName = "dillen.test.unbound_definition";
    definition.type = type;
    definition.schemaVersion = 1;
    definition.id = StableMechanismDefinitionId(
        type,
        definition.canonicalName
    );
    definition.fields["counter"] = MechanismValue(std::int64_t{0});
    definition.source.sourceName = "probe";
    definition.source.virtualPath = "tests/unbound_role.txt";

    MechanismDefinitionRegistry definitions;
    AlgorithmRegistry algorithms;
    algorithms.Freeze();
    // The Definition itself must still be accepted: requiring a Mechanism
    // Instance role here would make every such Schema unregisterable.
    if (definitions.Declare(definition, schemas, algorithms)
        != MechanismDefinitionDeclareResult::Added)
    {
        std::cerr << "unfilled role probe: the Definition was refused, so the "
                     "minimum is being enforced in the wrong place"
                  << '\n';
        return false;
    }
    definitions.Freeze();

    ComponentSchemaRegistry componentSchemas;
    componentSchemas.Freeze();
    EntityDefinitionRegistry entityDefinitions;
    entityDefinitions.Freeze();
    MechanismSpawnDefinitionRegistry spawns;
    spawns.Freeze();
    RuntimeCapabilityContractRegistry capabilityContracts;
    capabilityContracts.Freeze();
    PackageManifestRegistry manifests;
    manifests.Freeze();

    RulesetDefinition ruleset;
    ruleset.canonicalName = "dillen.test.unbound_role";
    ruleset.id = StableRulesetId(ruleset.canonicalName);
    ruleset.version = 1;
    ruleset.requiredSchemas.push_back({type, 1});
    ruleset.requiredDefinitions.push_back(definition.id);
    PackageLock packageLock;
    PackageLockReport lockReport;
    FrozenRuntimeCatalog catalog;
    RuntimeCompileReport compileReport;
    if (!PackageLockBuilder{}.Resolve(
            manifests,
            ruleset,
            packageLock,
            lockReport)
        || !RuntimeCompiler{}.Compile(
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
            compileReport))
    {
        std::cerr << "unfilled role probe: compile failed" << '\n';
        return false;
    }

    MechanismInstanceStore store;
    MechanismInstanceId created;
    const MechanismInstanceCreateResult result = store.CreateFromDefinition(
        definition.id,
        catalog,
        1,
        created
    );
    if (result != MechanismInstanceCreateResult::RoleBindingMissing
        || store.Size() != 0)
    {
        std::cerr << "unfilled role probe: expected RoleBindingMissing, got "
                  << static_cast<int>(result) << " with " << store.Size()
                  << " instances" << '\n';
        return false;
    }
    return true;
}

namespace {

using namespace dillen::kernel;

AlgorithmSourceSpan SharingSpan(std::size_t offset, std::uint32_t line)
{
    return {{2, offset, line, 1}, {2, offset + 20, line, 21}};
}

MechanismFieldSchema SharingField(std::string name)
{
    MechanismFieldSchema field;
    field.name = std::move(name);
    field.kind = MechanismValueKind::Integer;
    field.defaultValue = MechanismValue(std::int64_t{0});
    return field;
}

AlgorithmSemanticExpression SharingConstant(MechanismValue value)
{
    AlgorithmSemanticExpression expression;
    AlgorithmSemanticExpressionNode node;
    node.kind = AlgorithmSemanticExpressionKind::Constant;
    node.constant = std::move(value);
    expression.nodes.push_back(std::move(node));
    expression.root = 0;
    return expression;
}

AlgorithmSemanticExpression SharingConstant(std::int64_t value)
{
    return SharingConstant(MechanismValue(value));
}

struct SharedCompilationFixture
{
    ComponentTypeId component = StableComponentTypeId("dillen.test.shared_stock");
    EntityTypeId entityType = StableEntityTypeId("dillen.test.shared_entity");
    MechanismSchemaRegistry schemas;
    AlgorithmRegistry algorithms;
    MechanismDefinitionRegistry definitions;
    EntityDefinitionRegistry entities;
    RelationSchemaRegistry relations;
    RelationDefinitionRegistry relationDefinitions;
    StaticDefinitionSchemaRegistry staticSchemas;
    StaticDefinitionRegistry staticDefinitions;
    MechanismSpawnDefinitionRegistry spawns;
    RuntimeCapabilityContractRegistry capabilities;
    ContextProgramRegistry contextPrograms;
    RulesetDefinition ruleset;
    PackageLock packages;
    SourceLock sources;
    dillen::source::SourceMap sourceMap;
    std::vector<MechanismDefinition> authoredDefinitions;
    std::vector<std::size_t> layoutSlots;
    MechanismReference roleOnlyStaticReference;
    MechanismReference nestedConstantStaticReference;

    bool Initialize(AlgorithmBackend backend, bool semanticOnly, bool templated)
    {
        using namespace dillen::source;
        const std::string bytes(100, 'x');
        for (SourceId document = 1; document <= 2; ++document)
        {
            if (sourceMap.RegisterDocument({document,
                    document == 1 ? SourceDocumentKind::Authored
                                  : SourceDocumentKind::Generated,
                    document == 1 ? "tests/shared_source.txt"
                                  : "tests/shared_generated.dalgorithm",
                    "sharing-1", ComputeSourceContentDigest(bytes), bytes.size()})
                != SourceDocumentRegisterResult::Added)
                return false;
        }
        if (sourceMap.Add({{{2, 0, 1, 1}, {2, 40, 4, 1}},
                {{{{1, 0, 1, 1}, {1, 40, 4, 1}}, "source"}},
                {"dillen.test.shared_transform", 1, ComputeSourceContentDigest("sharing")}})
                != SourceMapAddResult::Added
            || sourceMap.Add({{{2, 40, 5, 1}, {2, 100, 10, 1}},
                {{{{1, 40, 5, 1}, {1, 100, 10, 1}}, "source"}},
                {"dillen.test.shared_transform", 1, ComputeSourceContentDigest("sharing")}})
                != SourceMapAddResult::Added)
            return false;
        std::string message;
        if (!SourceLockBuilder{}.Build({}, sources, message, &sourceMap)) return false;

        ruleset.canonicalName = "dillen.test.shared_compilation";
        ruleset.id = StableRulesetId(ruleset.canonicalName);
        ruleset.version = 1;
        ruleset.requiredComponents.push_back({component, 1});
        StaticDefinitionId templateStatic;
        PackageManifestRegistry manifests;
        if (templated)
        {
            StaticDefinitionSchema schema;
            schema.canonicalName = "dillen.test.template_static";
            schema.type = StableStaticDefinitionTypeId(schema.canonicalName);
            schema.version = 1;
            StaticDefinitionFieldSchema field;
            field.name = "amount";
            field.value.kind = MechanismValueKind::Integer;
            field.defaultValue = MechanismValue(std::int64_t{1});
            schema.fields.push_back(std::move(field));
            if (staticSchemas.Register(schema) != StaticDefinitionSchemaRegisterResult::Added)
                return false;
            staticSchemas.Freeze();
            StaticDefinition definition;
            definition.type = schema.type;
            definition.canonicalName = "dillen.test.template_record";
            definition.id = StableStaticDefinitionId(definition.type, definition.canonicalName);
            definition.schemaVersion = 1;
            definition.source.sourceName = "shared_compilation";
            if (staticDefinitions.Declare(definition, staticSchemas) != StaticDefinitionDeclareResult::Added)
                return false;
            templateStatic = definition.id;
            definition.canonicalName = "dillen.test.context_template_record";
            definition.id = StableStaticDefinitionId(definition.type, definition.canonicalName);
            if (staticDefinitions.Declare(definition, staticSchemas) != StaticDefinitionDeclareResult::Added)
                return false;
            auto contextTemplate = std::make_shared<AlgorithmSemanticEffectTemplate>();
            contextTemplate->identity = "dillen.test.context_template";
            contextTemplate->body.scope.root = AlgorithmSemanticScopeRootKind::Current;
            AlgorithmSemanticEffectBlock staticBlock;
            staticBlock.scope.root = AlgorithmSemanticScopeRootKind::StaticDefinition;
            staticBlock.scope.staticDefinition = definition.id;
            contextTemplate->body.blocks.push_back(std::move(staticBlock));
            definition.canonicalName = "dillen.test.template_role_only_record";
            definition.id = StableStaticDefinitionId(definition.type, definition.canonicalName);
            if (staticDefinitions.Declare(definition, staticSchemas) != StaticDefinitionDeclareResult::Added)
                return false;
            roleOnlyStaticReference = MakeStaticDefinitionReference(definition.type, definition.id);
            definition.canonicalName = "dillen.test.template_nested_constant_record";
            definition.id = StableStaticDefinitionId(definition.type, definition.canonicalName);
            if (staticDefinitions.Declare(definition, staticSchemas) != StaticDefinitionDeclareResult::Added)
                return false;
            nestedConstantStaticReference = MakeStaticDefinitionReference(definition.type, definition.id);
            ContextProgramDefinition context;
            context.canonicalName = "dillen.test.shared_context::entry";
            context.id = StableContextProgramId(context.canonicalName);
            context.subject.referenceType = entityType.value;
            AlgorithmSemanticContextRole recordRole;
            recordRole.schema.name = "record";
            recordRole.schema.referenceKind = MechanismReferenceKind::StaticDefinition;
            recordRole.schema.referenceType = schema.type.value;
            context.subject.roles.push_back(std::move(recordRole));
            context.precondition.kind = AlgorithmSemanticPredicateKind::Literal;
            context.precondition.literal = true;
            ContextEntryDefinition entry;
            entry.effects.scope.root = AlgorithmSemanticScopeRootKind::Subject;
            AlgorithmSemanticEffectBlock call;
            call.scope.root = AlgorithmSemanticScopeRootKind::Current;
            call.templateCall = std::make_shared<AlgorithmSemanticTemplateCall>();
            call.templateCall->definition = std::move(contextTemplate);
            entry.effects.blocks.push_back(std::move(call));
            context.entries.push_back(std::move(entry));
            ruleset.requiredContextPrograms.push_back(context.id);
            if (contextPrograms.Register(std::move(context)) != ContextProgramRegisterResult::Added)
                return false;
            RuntimeCapabilityContract capability;
            capability.canonicalName = "dillen.world.command";
            capability.id = StableCapabilityId(capability.canonicalName);
            capability.version = 1;
            capability.operations = {"transaction.enqueue"};
            if (capabilities.Register(std::move(capability)) != CapabilityContractRegisterResult::Added)
                return false;
            const auto manifest = CoreManifest({1, 0, 0}, '1');
            if (manifests.Register(manifest) != PackageManifestRegisterResult::Added)
                return false;
            ruleset.packages.push_back({manifest.id, manifest.canonicalName,
                Versions({1, 0, 0}, {2, 0, 0})});
        }
        std::vector<MechanismSchema> layouts;
        for (std::size_t layoutIndex = 0; layoutIndex < 3; ++layoutIndex)
        {
            MechanismSchema schema;
            schema.canonicalName = layoutIndex == 2
                ? "dillen.test.shared_other_layout" : "dillen.test.shared_layout";
            schema.type = StableMechanismTypeId(schema.canonicalName);
            schema.version = layoutIndex == 1 ? 2 : 1;
            schema.fields.push_back(SharingField("value"));
            MechanismRoleSchema role;
            role.name = "target";
            role.referenceType = entityType.value;
            schema.roles.push_back(role);
            for (std::size_t padding = 0; padding < layoutIndex; ++padding)
            {
                schema.fields.push_back(SharingField("padding_" + std::to_string(padding)));
                role.name = "padding_" + std::to_string(padding);
                schema.roles.push_back(role);
            }
            if (schemas.Register(schema) != MechanismSchemaRegisterResult::Added)
                return false;
            layouts.push_back(std::move(schema));
        }
        schemas.Freeze();

        std::vector<AlgorithmDescriptor> descriptors;
        for (std::size_t algorithmIndex = 0; algorithmIndex < 3; ++algorithmIndex)
        {
            AlgorithmDescriptor algorithm;
            algorithm.canonicalName = algorithmIndex == 2
                ? "dillen.test.shared_other_algorithm" : "dillen.test.shared_algorithm";
            algorithm.id = StableAlgorithmId(algorithm.canonicalName);
            algorithm.version = algorithmIndex == 1 ? 2 : 1;
            algorithm.backend = backend;
            algorithm.entryPoints = AlgorithmEntryPoint::Tick;
            algorithm.source.sourceName = "shared_compilation";
            algorithm.source.virtualPath = "tests/shared_generated.dalgorithm";
            algorithm.source.declarationSpan = SharingSpan(0, 1);
            AlgorithmInstructionDefinition instruction;
            instruction.kind = AlgorithmInstructionKind::SetFieldComputed;
            instruction.field = "value";
            instruction.left.root = AlgorithmReadRoot::RoleTarget;
            instruction.left.role = "target";
            instruction.left.terminal = AlgorithmReadTerminal::ComponentField;
            instruction.left.component = component;
            instruction.left.componentField = "amount";
            instruction.hasRight = true;
            instruction.right.root = AlgorithmReadRoot::SelfField;
            instruction.right.selfField = "value";
            instruction.sourceSpan = SharingSpan(20, 3);
            if (semanticOnly)
            {
                algorithm.semanticProgram = std::make_shared<AlgorithmSemanticProgram>();
                AlgorithmSemanticStatement statement;
                statement.sourceSpan = instruction.sourceSpan;
                AlgorithmSemanticEffect effect;
                effect.kind = AlgorithmSemanticEffectKind::SetMechanismField;
                effect.fieldName = "value";
                effect.operand = SharingConstant(static_cast<std::int64_t>(algorithmIndex + 1));
                effect.sourceSpan = instruction.sourceSpan;
                statement.effectBlock.effects.push_back(effect);
                AlgorithmSemanticEffectBlock nested;
                nested.scope.root = AlgorithmSemanticScopeRootKind::Role;
                nested.scope.role = "target";
                nested.scope.sourceSpan = SharingSpan(40, 5);
                effect.kind = AlgorithmSemanticEffectKind::SetComponentField;
                effect.component = component;
                effect.fieldName = "amount";
                effect.sourceSpan = SharingSpan(40, 5);
                nested.effects.push_back(std::move(effect));
                statement.effectBlock.blocks.push_back(std::move(nested));
                if (templated)
                {
                    AlgorithmSemanticEffectBlock staticScope;
                    staticScope.scope.root = AlgorithmSemanticScopeRootKind::StaticDefinition;
                    staticScope.scope.staticDefinition = templateStatic;
                    statement.effectBlock.blocks.push_back(std::move(staticScope));
                    AlgorithmSemanticEffect capability;
                    capability.kind = AlgorithmSemanticEffectKind::InvokeCapability;
                    capability.capabilityName = "dillen.world.command";
                    capability.capabilityVersions = {1, 2};
                    MechanismValue::Object record{{"definition", MechanismValue(nestedConstantStaticReference)}};
                    MechanismValue::List records{MechanismValue(std::move(record))};
                    capability.operand = SharingConstant(MechanismValue(
                        MechanismValue::Object{{"records", MechanismValue(std::move(records))}}));
                    statement.effectBlock.effects.push_back(std::move(capability));
                    AlgorithmSemanticEffect invocation;
                    invocation.kind = AlgorithmSemanticEffectKind::InvokeContext;
                    invocation.contextNamespace = "dillen.test.shared_context";
                    invocation.operand = SharingConstant(MechanismValue("entry"));
                    invocation.invocationRoles.emplace("record",
                        SharingConstant(MechanismValue(roleOnlyStaticReference)));
                    statement.effectBlock.blocks.front().effects.push_back(std::move(invocation));
                    auto effectTemplate = std::make_shared<AlgorithmSemanticEffectTemplate>();
                    effectTemplate->identity = algorithm.canonicalName + ".v" + std::to_string(algorithm.version);
                    effectTemplate->body = std::move(statement.effectBlock);
                    effectTemplate->body.scope.root = AlgorithmSemanticScopeRootKind::Current;
                    statement.effectBlock = {};
                    AlgorithmSemanticEffectBlock call;
                    call.scope.root = AlgorithmSemanticScopeRootKind::Current;
                    call.templateCall = std::make_shared<AlgorithmSemanticTemplateCall>();
                    call.templateCall->definition = std::move(effectTemplate);
                    statement.effectBlock.blocks.push_back(std::move(call));
                }
                algorithm.semanticProgram->stages[AlgorithmEntryPoint::Tick].push_back(
                    std::move(statement));
            }
            else if (backend == AlgorithmBackend::Script)
            {
                algorithm.script.state = {
                    {"zeta", MechanismValue(static_cast<std::int64_t>(algorithmIndex + 1))},
                    {"alpha", MechanismValue(std::int64_t{0})}
                };
                ControlledScriptInstructionDefinition transact;
                transact.kind = ControlledScriptInstructionKind::Transact;
                transact.action = instruction;
                transact.sourceSpan = instruction.sourceSpan;
                ControlledScriptInstructionDefinition state;
                state.kind = ControlledScriptInstructionKind::AddState;
                state.state = "zeta";
                state.operand = MechanismValue(std::int64_t{1});
                ControlledScriptInstructionDefinition halt;
                halt.kind = ControlledScriptInstructionKind::Halt;
                algorithm.script.stages[AlgorithmEntryPoint::Tick] = {transact, state, halt};
            }
            else
            {
                algorithm.program.stages[AlgorithmEntryPoint::Tick].push_back(instruction);
            }
            if (algorithms.Register(algorithm) != AlgorithmRegisterResult::Added)
                return false;
            descriptors.push_back(std::move(algorithm));
        }
        algorithms.Freeze();
        for (const auto& algorithm : descriptors)
        {
            for (std::size_t layoutIndex = 0; layoutIndex < layouts.size(); ++layoutIndex)
            {
                const auto& layout = layouts[layoutIndex];
                for (std::size_t replica = 0; replica < 3; ++replica)
                {
                    MechanismDefinition definition;
                    definition.canonicalName = "dillen.test.shared_definition_"
                        + std::to_string(authoredDefinitions.size());
                    definition.type = layout.type;
                    definition.id = StableMechanismDefinitionId(definition.type, definition.canonicalName);
                    definition.schemaVersion = layout.version;
                    definition.algorithm = algorithm.id;
                    definition.algorithmVersion = algorithm.version;
                    definition.fields["value"] = MechanismValue(static_cast<std::int64_t>(replica + 10));
                    definition.roles["target"] = {{MechanismReferenceKind::Entity,
                        entityType.value, replica + 1}};
                    definition.source.sourceName = "shared_compilation";
                    definition.source.virtualPath = "tests/shared_definitions.ddefinition";
                    if (definitions.Declare(definition, schemas, algorithms)
                        != MechanismDefinitionDeclareResult::Added)
                        return false;
                    ruleset.requiredDefinitions.push_back(definition.id);
                    authoredDefinitions.push_back(std::move(definition));
                    layoutSlots.push_back(layoutIndex);
                }
            }
        }
        definitions.Freeze();
        entities.Freeze();
        relations.Freeze();
        relationDefinitions.Freeze();
        staticSchemas.Freeze();
        StaticDefinitionFreezeReport staticReport;
        if (!staticDefinitions.Freeze(staticReport)) return false;
        spawns.Freeze();
        capabilities.Freeze();
        contextPrograms.Freeze();
        manifests.Freeze();
        PackageLockReport packageReport;
        return PackageLockBuilder{}.Resolve(manifests, ruleset, packages, packageReport);
    }

    bool Compile(const RuntimeCompiler& compiler, FrozenRuntimeCatalog& catalog,
        RuntimeCompileReport& report, bool shifted = false, bool missing = false) const
    {
        ComponentSchema schema;
        schema.type = component;
        schema.canonicalName = "dillen.test.shared_stock";
        schema.version = 1;
        schema.fields.push_back(SharingField(missing ? "unrelated" : "amount"));
        if (shifted) schema.fields.push_back(SharingField("added"));
        ComponentSchemaRegistry components;
        if (components.Register(std::move(schema)) != ComponentSchemaRegisterResult::Added)
            return false;
        components.Freeze();
        return compiler.Compile(ruleset, packages, sources, schemas, components,
            relations, staticSchemas, algorithms, definitions, entities,
            relationDefinitions, staticDefinitions, spawns, capabilities,
            catalog, report, &sourceMap, &contextPrograms);
    }
};

const AlgorithmSemanticEffectBlock& SharingBlock(const CompiledAlgorithmProgram& program)
{
    const auto& block = program.semanticProgram->stages.at(AlgorithmEntryPoint::Tick).front().effectBlock;
    return !block.blocks.empty() && block.blocks.front().templateCall
        ? block.blocks.front().templateCall->program->body : block;
}

std::string MemoryReportSnapshot(const RuntimeCatalogMemoryReport& report)
{
    std::ostringstream snapshot;
    snapshot << report.knownPayloadBytes << ':' << report.knownCapacityBytes;
    for (const auto& section : report.sections)
    {
        snapshot << '\n' << section.name << ':' << section.records
            << ':' << section.knownPayloadBytes << ':' << section.knownCapacityBytes
            << ':' << section.vectorElements << ':' << section.vectorCapacity
            << ':' << section.mapNodes << ':' << section.stringCharacters
            << ':' << section.mapContainers << ':' << section.emptyMaps
            << ':' << section.valueNodes << ':' << section.objectCount << ':' << section.listCount
            << ':' << section.expressionNodes
            << ':' << section.scopeNodes << ':' << section.predicateNodes
            << ':' << section.effectNodes << ':' << section.blockNodes
            << ':' << section.sharedReferences << ':' << section.uniqueSharedObjects
            << ':' << section.repeatedSharedReferences << ':' << section.uninspectedContainers;
    }
    for (const auto& component : report.entityComponents)
        snapshot << '\n' << component.component << ':' << component.schemaVersion
            << ':' << component.initialValueSlots << ':' << component.initialValueCapacity
            << ':' << component.storage.records << ':' << component.storage.knownPayloadBytes
            << ':' << component.storage.knownCapacityBytes << ':' << component.storage.valueNodes
            << ':' << component.storage.mapNodes << ':' << component.storage.objectCount
            << ':' << component.storage.listCount << ':' << component.storage.emptyMaps;
    return snapshot.str();
}

bool ChecksCatalogMemoryInspection(const FrozenRuntimeCatalog& catalog,
    const SharedCompilationFixture& fixture, bool templated)
{
    const auto fingerprint = catalog.Fingerprint();
    std::string provenanceDigest;
    std::string message;
    if (!dillen::source::ComputeSourceMapDigest(
            catalog.SourceProvenance(), provenanceDigest, message)) return false;
    std::vector<const AlgorithmSemanticProgram*> identities;
    std::vector<long> owners;
    std::vector<MechanismValue> constants;
    for (const auto& definition : fixture.authoredDefinitions)
    {
        const auto* program = catalog.FindAlgorithmProgram(definition.id);
        if (!program || !program->semanticProgram) return false;
        identities.push_back(program->semanticProgram.get());
        owners.push_back(program->semanticProgram.use_count());
        constants.push_back(SharingBlock(*program).effects.front().operand->nodes.front().constant);
    }
    const auto first = InspectRuntimeCatalogMemory(catalog);
    const auto second = InspectRuntimeCatalogMemory(catalog);
    if (MemoryReportSnapshot(first) != MemoryReportSnapshot(second)) return false;
    std::uint64_t payload = 0;
    std::uint64_t capacity = 0;
    bool compiledSeen = false;
    bool sourceSeen = false;
    bool preconditionSeen = false;
    bool sourceTemplatesSeen = false;
    for (const auto& section : first.sections)
    {
        payload += section.knownPayloadBytes;
        capacity += section.knownCapacityBytes;
        if (section.knownCapacityBytes < section.knownPayloadBytes
            || section.sharedReferences != section.uniqueSharedObjects + section.repeatedSharedReferences)
            return false;
        if (section.name == "compiled_ir")
        {
            compiledSeen = true;
            if (section.records != 9 || section.sharedReferences != 27
                || section.uniqueSharedObjects != 9 || section.repeatedSharedReferences != 18
                || (!templated && section.expressionNodes != 18)) return false;
        }
        if (section.name == "source_ir")
        {
            sourceSeen = true;
        }
        if (section.name == "source_templates")
        {
            sourceTemplatesSeen = true;
            if (!templated || section.records != 4 || section.uniqueSharedObjects != 4
                || section.sharedReferences != 10 || section.repeatedSharedReferences != 6)
                return false;
        }
        if (section.name == "shared_preconditions")
        {
            preconditionSeen = true;
            if (!templated || section.records != 1 || section.sharedReferences != 2
                || section.uniqueSharedObjects != 1 || section.repeatedSharedReferences != 1
                || section.predicateNodes != 1) return false;
        }
    }
    if (!compiledSeen || sourceSeen || preconditionSeen != templated
        || sourceTemplatesSeen != templated || payload != first.knownPayloadBytes
        || capacity != first.knownCapacityBytes || !catalog.IsFrozen()
        || catalog.Fingerprint() != fingerprint) return false;
    std::string afterDigest;
    if (!dillen::source::ComputeSourceMapDigest(catalog.SourceProvenance(), afterDigest, message)
        || provenanceDigest != afterDigest) return false;
    for (std::size_t index = 0; index < fixture.authoredDefinitions.size(); ++index)
    {
        const auto* program = catalog.FindAlgorithmProgram(fixture.authoredDefinitions[index].id);
        if (!program || program->semanticProgram.get() != identities[index]
            || program->semanticProgram.use_count() != owners[index]
            || SharingBlock(*program).effects.front().operand->nodes.front().constant != constants[index])
            return false;
    }
    return true;
}

bool ChecksValueMemoryInspection()
{
    MechanismValue::List nested;
    nested.reserve(5);
    nested.emplace_back(std::int64_t{7});
    nested.emplace_back(std::string(64, 'n'));
    MechanismValue::Object object;
    object.emplace(std::string(80, 'k'), MechanismValue(std::move(nested)));
    MechanismValue::List outer;
    outer.reserve(8);
    outer.emplace_back(std::string(128, 's'));
    outer.emplace_back(std::move(object));
    const MechanismValue value(std::move(outer));
    const auto copy = value;
    const auto& elements = std::get<MechanismValue::List>(value.data);
    const auto& member = *std::get<MechanismValue::Object>(elements[1].data).begin();
    const auto& inner = std::get<MechanismValue::List>(member.second.data);
    const auto& firstText = std::get<std::string>(elements[0].data);
    const auto& innerText = std::get<std::string>(inner[1].data);
    const std::uint64_t expectedPayload = sizeof(value)
        + (elements.size() + inner.size()) * sizeof(MechanismValue)
        + sizeof(MechanismValue::Object::value_type)
        + firstText.size() + member.first.size() + innerText.size() + 3;
    std::uint64_t mapCapacity = 0;
    std::get<MechanismValue::Object>(elements[1].data).InspectStorage(
        [&](const auto&, const PersistentStorageVisit& node) { mapCapacity += node.bytes; });
    const std::uint64_t expectedCapacity = sizeof(value) + 2 * MechanismValue::List::HeaderBytes()
        + (elements.capacity() + inner.capacity()) * sizeof(MechanismValue)
        + mapCapacity
        + firstText.capacity() + member.first.capacity() + innerText.capacity() + 3;
    const auto measured = InspectMechanismValueMemory(value);
    if (measured.records != 1 || measured.valueNodes != 6 || measured.mapNodes != 1
        || measured.mapContainers != 1 || measured.emptyMaps != 0
        || measured.objectCount != 1 || measured.listCount != 2
        || measured.vectorElements != 4
        || measured.vectorCapacity != elements.capacity() + inner.capacity()
        || measured.stringCharacters != 272 || measured.sharedReferences != 0
        || measured.uniqueSharedObjects != 0 || measured.repeatedSharedReferences != 0
        || measured.knownPayloadBytes != expectedPayload
        || measured.knownCapacityBytes != expectedCapacity || value != copy) return false;
    const auto empty = InspectMechanismValueMemory(MechanismValue{});
    const auto emptyObject = InspectMechanismValueMemory(MechanismValue(MechanismValue::Object{}));
    MechanismValue::List reserved;
    reserved.reserve(17);
    MechanismValue::List sharedEmpty;
    sharedEmpty.emplace_back(reserved);
    sharedEmpty.emplace_back(reserved);
    const auto reservedCapacity = reserved.capacity() + sharedEmpty.capacity();
    const auto reservedMemory = InspectMechanismValueMemory(MechanismValue(std::move(sharedEmpty)));
    if (reservedMemory.valueNodes != 3 || reservedMemory.listCount != 3
        || reservedMemory.vectorCapacity != reservedCapacity
        || reservedMemory.knownCapacityBytes != sizeof(MechanismValue)
            + 2 * MechanismValue::List::HeaderBytes() + reservedCapacity * sizeof(MechanismValue))
        return false;
    MechanismValue::List versions;
    versions.emplace_back(reserved);
    reserved.emplace_back(std::int64_t{11});
    versions.emplace_back(reserved);
    const auto versionsCapacity = versions.capacity() + reserved.capacity();
    const auto versionMemory = InspectMechanismValueMemory(MechanismValue(std::move(versions)));
    if (versionMemory.valueNodes != 4 || versionMemory.vectorCapacity != versionsCapacity
        || versionMemory.knownCapacityBytes != sizeof(MechanismValue)
            + 2 * MechanismValue::List::HeaderBytes() + versionsCapacity * sizeof(MechanismValue))
        return false;
    return empty.valueNodes == 1 && empty.knownPayloadBytes == sizeof(MechanismValue)
        && empty.knownCapacityBytes == sizeof(MechanismValue) && empty.mapContainers == 0
        && emptyObject.emptyMaps == 1 && emptyObject.mapContainers == 1
        && emptyObject.mapNodes == 0 && emptyObject.objectCount == 1;
}

bool ChecksEntityComponentMemory(const FrozenRuntimeCatalog& catalog)
{
    struct Expected
    {
        std::uint64_t records = 0, slots = 0, capacity = 0;
        std::uint64_t references = 0, unique = 0, minimumBytes = 0;
    };
    std::map<std::pair<std::uint64_t, std::uint32_t>, Expected> expected;
    std::set<const void*> arrays, payloads;
    for (const auto& entity : catalog.EntityDefinitions())
        for (const auto& component : entity.components)
        {
            auto& count = expected[{component.type.value, component.schemaVersion}];
            ++count.records;
            count.slots += component.initialValues.size();
            count.capacity += component.initialValues.capacity();
            count.minimumBytes += sizeof(component);
            const auto* identity = component.initialValues.StorageIdentity();
            if (!identity) continue;
            ++count.references;
            if (!arrays.insert(identity).second) continue;
            ++count.unique;
            count.minimumBytes += component.initialValues.StorageBytes()
                + component.initialValues.size() * sizeof(SharedMechanismValue);
            if (component.initialValues.MaterializedValues()) return false;
            for (const auto& handle : component.initialValues.ReadHandles())
                if (const auto* owned = handle.OwnedValue())
                {
                    ++count.references;
                    if (payloads.insert(owned).second)
                    {
                        ++count.unique;
                        count.minimumBytes += sizeof(*owned);
                    }
                }
        }
    const auto report = InspectRuntimeCatalogMemory(catalog);
    if (report.entityComponents.size() != expected.size()) return false;
    std::uint64_t componentPayload = 0, componentCapacity = 0;
    for (const auto& detail : report.entityComponents)
    {
        const auto found = expected.find({detail.component, detail.schemaVersion});
        if (found == expected.end()) return false;
        const auto& count = found->second;
        if (detail.storage.records != count.records || count.records == 0
            || detail.initialValueSlots != count.slots || detail.initialValueCapacity != count.capacity
            || detail.storage.sharedReferences != count.references
            || detail.storage.uniqueSharedObjects != count.unique
            || detail.storage.repeatedSharedReferences != count.references - count.unique
            || detail.storage.knownPayloadBytes < count.minimumBytes
            || detail.storage.knownCapacityBytes < detail.storage.knownPayloadBytes)
            return false;
        componentPayload += detail.storage.knownPayloadBytes;
        componentCapacity += detail.storage.knownCapacityBytes;
    }
    std::uint64_t totalPayload = 0, totalCapacity = 0;
    for (const auto& section : report.sections)
    {
        totalPayload += section.knownPayloadBytes;
        totalCapacity += section.knownCapacityBytes;
        if (section.name == "entity_definitions"
            && (section.knownPayloadBytes < componentPayload || section.knownCapacityBytes < componentCapacity))
            return false;
    }
    for (const auto& entity : catalog.EntityDefinitions())
        for (const auto& component : entity.components)
            if (component.initialValues.MaterializedValues()) return false;
    return totalPayload == report.knownPayloadBytes && totalCapacity == report.knownCapacityBytes;
}

bool ChecksSharedValueSemantics()
{
    static_assert(std::is_same_v<decltype(std::declval<SharedMechanismValues&>()[0]),
        const MechanismValue&>);
    SharedMechanismValues first{MechanismValue(MechanismValue::Object{
        {"nested", MechanismValue(MechanismValue::List{MechanismValue(0.0)})}})};
    auto second = first;
    const auto* original = first.StorageIdentity();
    if (!original || second.StorageIdentity() != original || first.StorageUseCount() != 2) return false;
    second.Set(0, MechanismValue(MechanismValue::Object{
        {"nested", MechanismValue(MechanismValue::List{MechanismValue(-0.0)})}}));
    const auto negative = [](const SharedMechanismValues& values)
    {
        const auto& object = std::get<MechanismValue::Object>(values[0].data);
        const auto& list = std::get<MechanismValue::List>(object.at("nested").data);
        return std::signbit(std::get<double>(list[0].data));
    };
    if (first.StorageIdentity() != original || second.StorageIdentity() == original
        || first.StorageUseCount() != 1 || negative(first) || !negative(second)) return false;
    auto unchanged = first;
    bool rejected = false;
    try { unchanged.Set(unchanged.size(), MechanismValue(std::int64_t{1})); }
    catch (const std::out_of_range&) { rejected = true; }
    if (!rejected || unchanged.StorageIdentity() != original || first.StorageUseCount() != 2)
        return false;
    const auto* movedStorage = second.StorageIdentity();
    const auto moved = std::move(second);
    return moved.StorageIdentity() == movedStorage && negative(moved)
        && second.empty() && second.StorageIdentity() == nullptr;
}

bool ChecksCompiledEntityDefaults()
{
    ComponentSchema primary;
    primary.canonicalName = "dillen.test.shared_defaults";
    primary.type = StableComponentTypeId(primary.canonicalName);
    primary.version = 1;
    MechanismFieldSchema amount;
    amount.name = "amount";
    amount.kind = MechanismValueKind::Decimal;
    amount.defaultValue = MechanismValue(0.0);
    primary.fields.push_back(amount);
    MechanismFieldSchema nested;
    nested.name = "nested";
    nested.kind = MechanismValueKind::Object;
    nested.defaultValue = MechanismValue(MechanismValue::Object{
        {"value", MechanismValue(MechanismValue::List{MechanismValue(0.0)})}});
    primary.fields.push_back(nested);
    MechanismFieldSchema unset;
    unset.name = "unset";
    unset.kind = MechanismValueKind::String;
    primary.fields.push_back(unset);
    auto other = primary;
    other.canonicalName = "dillen.test.other_defaults";
    other.type = StableComponentTypeId(other.canonicalName);
    ComponentSchemaRegistry components;
    if (components.Register(primary) != ComponentSchemaRegisterResult::Added
        || components.Register(other) != ComponentSchemaRegisterResult::Added) return false;
    components.Freeze();
    EntityDefinitionRegistry entities;
    std::vector<EntityDefinitionId> identities;
    for (std::size_t index = 0; index < 6; ++index)
    {
        EntityDefinition entity;
        entity.canonicalName = "dillen.test.defaults_entity_" + std::to_string(index);
        entity.type = StableEntityTypeId("dillen.test.defaults_entity_type");
        entity.id = StableEntityDefinitionId(entity.type, entity.canonicalName);
        entity.instantiateInitially = index != 1;
        entity.source.sourceName = "shared_defaults";
        entity.source.virtualPath = "tests/entity_" + std::to_string(index) + ".dentity";
        EntityComponentDefinition component;
        component.type = primary.type;
        component.schemaVersion = 1;
        if (index == 2) component.fields.emplace("amount", MechanismValue(-0.0));
        if (index == 3) component.fields.emplace("nested", MechanismValue(MechanismValue::Object{
            {"value", MechanismValue(MechanismValue::List{MechanismValue(-0.0)})}}));
        if (index >= 4) component.fields.emplace("amount", MechanismValue(5.0));
        entity.components.push_back(std::move(component));
        entity.components.push_back({other.type, 1, {}});
        if (entities.Declare(entity, components) != EntityDefinitionDeclareResult::Added) return false;
        identities.push_back(entity.id);
    }
    entities.Freeze();
    MechanismSchemaRegistry schemas;
    schemas.Freeze();
    AlgorithmRegistry algorithms;
    algorithms.Freeze();
    MechanismDefinitionRegistry definitions;
    definitions.Freeze();
    MechanismSpawnDefinitionRegistry spawns;
    spawns.Freeze();
    RuntimeCapabilityContractRegistry capabilities;
    capabilities.Freeze();
    PackageManifestRegistry manifests;
    manifests.Freeze();
    RulesetDefinition ruleset;
    ruleset.canonicalName = "dillen.test.defaults_ruleset";
    ruleset.id = StableRulesetId(ruleset.canonicalName);
    ruleset.version = 1;
    ruleset.requireAllEntityDefinitions = true;
    PackageLock packages;
    PackageLockReport packageReport;
    if (!PackageLockBuilder{}.Resolve(manifests, ruleset, packages, packageReport)) return false;
    const auto compile = [&](FrozenRuntimeCatalog& catalog)
    {
        RuntimeCompileReport report;
        return RuntimeCompiler{}.Compile(ruleset, packages, schemas, components, algorithms,
            definitions, entities, spawns, capabilities, catalog, report) && report.Success();
    };
    FrozenRuntimeCatalog catalog;
    FrozenRuntimeCatalog independent;
    if (!compile(catalog) || !compile(independent) || !ChecksEntityComponentMemory(catalog)) return false;
    const auto values = [&](const FrozenRuntimeCatalog& target, std::size_t index, ComponentTypeId type)
        -> const SharedMechanismValues*
    {
        const auto* entity = target.FindEntityDefinition(identities[index]);
        if (!entity) return nullptr;
        for (const auto& component : entity->components)
            if (component.type == type) return &component.initialValues;
        return nullptr;
    };
    const auto* first = values(catalog, 0, primary.type);
    const auto* deferred = values(catalog, 1, primary.type);
    const auto* otherDefault = values(catalog, 0, other.type);
    const auto* independentDefault = values(independent, 0, primary.type);
    if (!first || !deferred || !otherDefault || !independentDefault
        || first->StorageIdentity() != deferred->StorageIdentity()
        || first->StorageIdentity() == otherDefault->StorageIdentity()
        || first->StorageIdentity() == independentDefault->StorageIdentity()
        || first->StorageUseCount() != 2 || otherDefault->StorageUseCount() != 6
        || catalog.FindEntityDefinition(identities[1])->instantiateInitially
        || catalog.Fingerprint() != independent.Fingerprint()) return false;
    const auto amountSlot = catalog.ResolveComponentFieldSlot(primary.type, 1, "amount");
    const auto nestedSlot = catalog.ResolveComponentFieldSlot(primary.type, 1, "nested");
    const auto unsetSlot = catalog.ResolveComponentFieldSlot(primary.type, 1, "unset");
    if (!amountSlot || !nestedSlot || !unsetSlot) return false;
    for (std::size_t index = 0; index < identities.size(); ++index)
    {
        const auto* current = values(catalog, index, primary.type);
        if (!current || (*current)[unsetSlot->value].Kind() != MechanismValueKind::Null) return false;
        if (index >= 2 && current->StorageIdentity() == first->StorageIdentity()) return false;
        if (std::signbit(std::get<double>((*current)[amountSlot->value].data)) != (index == 2)) return false;
        const auto& object = std::get<MechanismValue::Object>((*current)[nestedSlot->value].data);
        const auto& list = std::get<MechanismValue::List>(object.at("value").data);
        if (std::signbit(std::get<double>(list[0].data)) != (index == 3)) return false;
        const auto* authored = entities.Find(identities[index]);
        if (!authored || authored->source.virtualPath != "tests/entity_" + std::to_string(index) + ".dentity")
            return false;
    }
    return values(catalog, 4, primary.type)->StorageIdentity() != values(catalog, 5, primary.type)->StorageIdentity();
}

bool ChecksQueuedContextDependencies()
{
    MechanismSchema schema;
    schema.canonicalName = "dillen.test.queued_schema";
    schema.type = StableMechanismTypeId(schema.canonicalName);
    schema.version = 1;
    schema.fields.push_back(SharingField("value"));
    MechanismSchemaRegistry schemas;
    if (schemas.Register(schema) != MechanismSchemaRegisterResult::Added) return false;
    schemas.Freeze();
    ComponentSchema component;
    component.canonicalName = "dillen.test.queued_component";
    component.type = StableComponentTypeId(component.canonicalName);
    component.version = 1;
    component.fields.push_back(SharingField("value"));
    ComponentSchemaRegistry components;
    if (components.Register(component) != ComponentSchemaRegisterResult::Added) return false;
    components.Freeze();
    EntityDefinition entity;
    entity.canonicalName = "dillen.test.queued_entity";
    entity.type = StableEntityTypeId("dillen.test.queued_entity_type");
    entity.id = StableEntityDefinitionId(entity.type, entity.canonicalName);
    entity.source.sourceName = "queued_dependencies";
    entity.components.push_back({component.type, 1, {}});
    EntityDefinitionRegistry entities;
    if (entities.Declare(entity, components) != EntityDefinitionDeclareResult::Added) return false;
    entities.Freeze();
    const auto firstSpawn = StableMechanismSpawnDefinitionId(
        StableMechanismDefinitionId(schema.type, "dillen.test.queued_definition_0"),
        "dillen.test.queued_spawn_first");
    const auto secondSpawn = StableMechanismSpawnDefinitionId(
        StableMechanismDefinitionId(schema.type, "dillen.test.queued_definition_1"),
        "dillen.test.queued_spawn_second");
    AlgorithmRegistry algorithms;
    std::vector<AlgorithmDescriptor> descriptors;
    for (std::size_t index = 0; index < 3; ++index)
    {
        AlgorithmDescriptor algorithm;
        algorithm.canonicalName = "dillen.test.queued_algorithm_" + std::to_string(index);
        algorithm.id = StableAlgorithmId(algorithm.canonicalName);
        algorithm.version = 1;
        algorithm.entryPoints = AlgorithmEntryPoint::Tick;
        algorithm.source.sourceName = "queued_dependencies";
        AlgorithmInstructionDefinition instruction;
        instruction.kind = index == 0 ? AlgorithmInstructionKind::SpawnMechanism
                                     : AlgorithmInstructionKind::CreateEntity;
        instruction.spawn = secondSpawn;
        instruction.entityDefinition = entity.id;
        instruction.sourceSpan = SharingSpan(20, 3);
        algorithm.program.stages[AlgorithmEntryPoint::Tick].push_back(instruction);
        if (algorithms.Register(algorithm) != AlgorithmRegisterResult::Added) return false;
        descriptors.push_back(std::move(algorithm));
    }
    algorithms.Freeze();
    MechanismDefinitionRegistry definitions;
    std::vector<MechanismDefinitionId> definitionIds;
    for (std::size_t index = 0; index < descriptors.size(); ++index)
    {
        MechanismDefinition definition;
        definition.canonicalName = "dillen.test.queued_definition_" + std::to_string(index);
        definition.type = schema.type;
        definition.id = StableMechanismDefinitionId(schema.type, definition.canonicalName);
        definition.schemaVersion = 1;
        definition.algorithm = descriptors[index].id;
        definition.algorithmVersion = 1;
        definition.source.sourceName = "queued_dependencies";
        if (definitions.Declare(definition, schemas, algorithms) != MechanismDefinitionDeclareResult::Added)
            return false;
        definitionIds.push_back(definition.id);
    }
    definitions.Freeze();
    MechanismSpawnDefinitionRegistry spawns;
    for (std::size_t index = 0; index < 2; ++index)
    {
        MechanismSpawnDefinition spawn;
        spawn.canonicalName = index == 0 ? "dillen.test.queued_spawn_first" : "dillen.test.queued_spawn_second";
        spawn.id = index == 0 ? firstSpawn : secondSpawn;
        spawn.definition = definitionIds[index];
        spawn.source.sourceName = "queued_dependencies";
        if (spawns.Declare(spawn, definitions, schemas) != MechanismSpawnDeclareResult::Added) return false;
    }
    spawns.Freeze();
    ContextProgramDefinition context;
    context.canonicalName = "dillen.test.queued_context::entry";
    context.id = StableContextProgramId(context.canonicalName);
    context.subject.referenceType = entity.type.value;
    context.precondition.kind = AlgorithmSemanticPredicateKind::Literal;
    ContextEntryDefinition entry;
    entry.effects.scope.root = AlgorithmSemanticScopeRootKind::Subject;
    AlgorithmSemanticEffect effect;
    effect.kind = AlgorithmSemanticEffectKind::SpawnMechanism;
    effect.spawn = firstSpawn;
    effect.sourceSpan = SharingSpan(0, 1);
    entry.effects.effects = {effect, effect};
    context.entries.push_back(entry);
    RulesetDefinition ruleset;
    ruleset.canonicalName = "dillen.test.queued_ruleset";
    ruleset.id = StableRulesetId(ruleset.canonicalName);
    ruleset.version = 1;
    ruleset.requiredContextPrograms.push_back(context.id);
    PackageManifestRegistry manifests;
    manifests.Freeze();
    PackageLock packages;
    PackageLockReport packageReport;
    if (!PackageLockBuilder{}.Resolve(manifests, ruleset, packages, packageReport)) return false;
    SourceLock sources;
    std::string message;
    if (!SourceLockBuilder{}.Build({}, sources, message)) return false;
    RelationSchemaRegistry relations;
    relations.Freeze();
    RelationDefinitionRegistry relationDefinitions;
    relationDefinitions.Freeze();
    StaticDefinitionSchemaRegistry staticSchemas;
    staticSchemas.Freeze();
    StaticDefinitionRegistry staticDefinitions;
    StaticDefinitionFreezeReport staticReport;
    if (!staticDefinitions.Freeze(staticReport)) return false;
    RuntimeCapabilityContractRegistry capabilities;
    capabilities.Freeze();
    const auto compile = [&](const ContextProgramDefinition& source, FrozenRuntimeCatalog& catalog,
                             RuntimeCompileReport& report)
    {
        ContextProgramRegistry contexts;
        if (contexts.Register(source) != ContextProgramRegisterResult::Added) return false;
        contexts.Freeze();
        return RuntimeCompiler{}.Compile(ruleset, packages, sources, schemas, components, relations,
            staticSchemas, algorithms, definitions, entities, relationDefinitions, staticDefinitions,
            spawns, capabilities, catalog, report, nullptr, &contexts);
    };
    FrozenRuntimeCatalog catalog;
    RuntimeCompileReport report;
    if (!compile(context, catalog, report) || !report.Success()
        || report.statistics.dependencyContextScans != 1
        || report.statistics.dependencyAlgorithmScans != 2 || report.statistics.semanticBuildCount != 2
        || report.statistics.semanticResolveCount != 2 || catalog.DefinitionCount() != 2
        || catalog.SpawnDefinitionCount() != 2 || catalog.EntityDefinitionCount() != 1
        || catalog.AlgorithmCount() != 2 || catalog.FindDefinition(definitionIds[2])
        || !catalog.FindEntityDefinition(entity.id) || !ChecksEntityComponentMemory(catalog)) return false;
    context.entries.front().effects.effects.front().spawn =
        StableMechanismSpawnDefinitionId(definitionIds.front(), "dillen.test.queued_missing");
    FrozenRuntimeCatalog rejected;
    if (compile(context, rejected, report) || rejected.IsFrozen() || report.issues.empty()) return false;
    return report.issues.front().code == RuntimeCompileIssueCode::AlgorithmProgramOperandInvalid
        && report.issues.front().subject == context.canonicalName
        && report.issues.front().sourceSpan.begin.line == 1;
}

bool ChecksSharedCompilation(AlgorithmBackend backend, bool semanticOnly = false, bool templated = false)
{
    static_assert(std::is_same_v<decltype(CompiledAlgorithmProgram{}.semanticProgram),
        std::shared_ptr<const AlgorithmSemanticProgram>>);
    SharedCompilationFixture fixture;
    if (!fixture.Initialize(backend, semanticOnly, templated)) return false;
    const RuntimeCompiler compiler;
    FrozenRuntimeCatalog catalog;
    RuntimeCompileReport report;
    const auto countsMatch = [&]
    {
        return report.statistics.semanticBuildCount == 3
            && report.statistics.dependencyAlgorithmScans == 3
            && report.statistics.dependencyContextScans == (templated ? 1 : 0)
            && report.statistics.semanticResolveCount == 9
            && report.statistics.legacyLowerCount == (semanticOnly ? 0 : 9)
            && report.statistics.programReuseCount == 18;
    };
    if (!fixture.Compile(compiler, catalog, report) || !report.Success()
        || !catalog.IsFrozen() || !countsMatch()
        || catalog.DefinitionCount() != 27
        || catalog.StaticDefinitionCount() != (templated ? 4 : 0)
        || catalog.CapabilityCount() != (templated ? 1 : 0)
        || catalog.ContextProgramCount() != (templated ? 1 : 0)
        || catalog.AlgorithmProgramCount() != (backend == AlgorithmBackend::Script ? 0 : 27)
        || catalog.ControlledScriptProgramCount() != (backend == AlgorithmBackend::Script ? 27 : 0))
        return false;
    if (templated && (!fixture.ruleset.requiredStaticDefinitions.empty()
        || !catalog.FindStaticDefinition(StaticDefinitionId{fixture.roleOnlyStaticReference.value})
        || !catalog.FindStaticDefinition(StaticDefinitionId{fixture.nestedConstantStaticReference.value})))
        return false;
    if (semanticOnly && !ChecksCatalogMemoryInspection(catalog, fixture, templated))
    {
        std::cerr << "Catalog memory inspection changed content or double-counted shared IR\n";
        return false;
    }
    const RuntimeCompileStatistics initialStatistics = report.statistics;
    const auto spanMatches = [](const AlgorithmSourceSpan& span, const AlgorithmSourceSpan& expected)
    {
        return span.begin.source == expected.begin.source
            && span.begin.offset == expected.begin.offset
            && span.begin.line == expected.begin.line
            && span.end.offset == expected.end.offset;
    };
    const auto traceMatches = [&](const AlgorithmSourceSpan& span)
    {
        const auto traces = catalog.SourceProvenance().TraceToRoots(span);
        return traces.size() == 1 && traces.front().size() == 2
            && traces.front().front().span.begin.source == 2
            && traces.front().back().span.begin.source == 1
            && catalog.SourceProvenance().FindDocument(1)->canonicalPath == "tests/shared_source.txt";
    };
    std::vector<const void*> identities;
    for (std::size_t index = 0; index < fixture.authoredDefinitions.size(); ++index)
    {
        const auto& authored = fixture.authoredDefinitions[index];
        const auto* definition = catalog.FindDefinition(authored.id);
        const auto slot = fixture.layoutSlots[index];
        if (!definition || definition->id != authored.id
            || definition->type != authored.type || definition->schemaVersion != authored.schemaVersion
            || definition->algorithm != authored.algorithm || definition->algorithmVersion != authored.algorithmVersion
            || definition->initialValues.at(slot) != authored.fields.at("value")
            || definition->initialRoles.at(slot) != authored.roles.at("target"))
            return false;
        const AlgorithmBytecodeInstruction* bytecode = nullptr;
        if (backend == AlgorithmBackend::Script)
        {
            const auto* program = catalog.FindControlledScriptProgram(authored.id);
            if (!program || program->definition != authored.id
                || program->algorithm != authored.algorithm || program->algorithmVersion != authored.algorithmVersion
                || program->stateSlotsByName.at("zeta") != 0 || program->stateSlotsByName.at("alpha") != 1
                || program->initialState.at(0) != MechanismValue(static_cast<std::int64_t>(index / 9 + 1)))
                return false;
            const auto* stage = program->FindStage(AlgorithmEntryPoint::Tick);
            if (!stage || stage->size() != 3 || !stage->front().semanticEffectBlock
                || stage->at(1).stateSlot != 0)
                return false;
            identities.push_back(stage->front().semanticEffectBlock.get());
            bytecode = &stage->front().transact;
            if (!spanMatches(stage->front().semanticEffectBlock->effects.front().sourceSpan, SharingSpan(20, 3)))
                return false;
        }
        else
        {
            const auto* program = catalog.FindAlgorithmProgram(authored.id);
            if (!program || program->definition != authored.id
                || program->algorithm != authored.algorithm || program->algorithmVersion != authored.algorithmVersion
                || !program->semanticProgram || !program->semanticProgram->resolved
                || program->semanticProgram->algorithm != authored.algorithm
                || program->semanticProgram->version != authored.algorithmVersion
                || program->semanticProgram->source.virtualPath != "tests/shared_generated.dalgorithm")
                return false;
            identities.push_back(program->semanticProgram.get());
            const auto& root = program->semanticProgram->stages.at(AlgorithmEntryPoint::Tick).front().effectBlock;
            if (templated && (root.blocks.empty() || !root.blocks.front().templateCall
                || !root.blocks.front().templateCall->program)) return false;
            const auto& block = SharingBlock(*program);
            if (!spanMatches(block.effects.front().sourceSpan, SharingSpan(20, 3))
                || !traceMatches(block.effects.front().sourceSpan))
                return false;
            if (semanticOnly)
            {
                const auto& nested = block.blocks.front();
                if (!program->stages.empty() || block.effects.front().mechanismField.value != slot
                    || nested.scope.roleSlot.value != slot || nested.effects.front().componentField.value != 0
                    || !spanMatches(nested.effects.front().sourceSpan, SharingSpan(40, 5))
                    || !traceMatches(nested.effects.front().sourceSpan))
                    return false;
            }
            else
            {
                const auto* stage = program->FindStage(AlgorithmEntryPoint::Tick);
                if (!stage || stage->size() != 1) return false;
                bytecode = &stage->front();
            }
        }
        if (bytecode && (bytecode->field.value != slot || bytecode->left.role.value != slot
            || bytecode->left.componentField.value != 0 || bytecode->right.selfField.value != slot
            || !spanMatches(bytecode->sourceSpan, SharingSpan(20, 3)) || !traceMatches(bytecode->sourceSpan)))
            return false;
        for (std::size_t previous = 0; previous < index; ++previous)
        {
            const auto& other = fixture.authoredDefinitions[previous];
            const bool sameKey = authored.algorithm == other.algorithm
                && authored.algorithmVersion == other.algorithmVersion
                && authored.type == other.type && authored.schemaVersion == other.schemaVersion;
            if ((identities[previous] == identities.back()) != sameKey) return false;
        }
    }
    if (backend == AlgorithmBackend::Script)
    {
        MechanismInstanceStore store;
        MechanismInstanceId first;
        MechanismInstanceId second;
        if (store.CreateFromDefinition(fixture.authoredDefinitions[0].id, catalog, 0, first)
                != MechanismInstanceCreateResult::Created
            || store.CreateFromDefinition(fixture.authoredDefinitions[1].id, catalog, 0, second)
                != MechanismInstanceCreateResult::Created)
            return false;
        auto state = store.Find(first)->algorithmState;
        state.at(0) = MechanismValue(std::int64_t{99});
        if (!store.ApplyTransaction({MechanismCommand::ReplaceAlgorithmState(first, state, {})}, catalog, 1)
            || store.Find(first)->algorithmState.at(0) != MechanismValue(std::int64_t{99})
            || store.Find(second)->algorithmState.at(0) != MechanismValue(std::int64_t{1})
            || catalog.FindControlledScriptProgram(fixture.authoredDefinitions[0].id)->initialState.at(0)
                != MechanismValue(std::int64_t{1}))
            return false;
    }
    FrozenRuntimeCatalog otherCatalog;
    if (!fixture.Compile(compiler, otherCatalog, report, true) || !countsMatch()) return false;
    for (std::size_t index = 0; index < fixture.authoredDefinitions.size(); ++index)
    {
        const auto id = fixture.authoredDefinitions[index].id;
        if (backend == AlgorithmBackend::Script)
        {
            const auto& instruction = otherCatalog.FindControlledScriptProgram(id)->FindStage(AlgorithmEntryPoint::Tick)->front();
            if (instruction.semanticEffectBlock.get() == identities[index]
                || instruction.transact.left.componentField.value != 1) return false;
        }
        else
        {
            const auto* program = otherCatalog.FindAlgorithmProgram(id);
            if (program->semanticProgram.get() == identities[index]) return false;
            if (semanticOnly)
            {
                if (SharingBlock(*program).blocks.front().effects.front().componentField.value != 1) return false;
            }
            else if (program->FindStage(AlgorithmEntryPoint::Tick)->front().left.componentField.value != 1)
                return false;
        }
    }
    if (semanticOnly)
    {
        if (fixture.Compile(compiler, otherCatalog, report, false, true)
            || otherCatalog.IsFrozen() || otherCatalog.DefinitionCount() != 0
            || report.issues.empty() || report.statistics.semanticBuildCount != 3
            || report.statistics.semanticResolveCount != 1 || report.statistics.programReuseCount != 0
            || report.issues.front().code != RuntimeCompileIssueCode::AlgorithmProgramOperandInvalid
            || !spanMatches(report.issues.front().sourceSpan, SharingSpan(40, 5))
            || !traceMatches(report.issues.front().sourceSpan))
            return false;
        if (!fixture.Compile(compiler, otherCatalog, report) || !countsMatch()) return false;
    }
    const char* mode = templated ? "declarative-template"
        : semanticOnly ? "declarative-semantic"
        : backend == AlgorithmBackend::Script ? "script-legacy" : "declarative-legacy";
    std::cout << "Compilation sharing [" << mode << ", initial catalog]: definitions="
        << catalog.DefinitionCount()
        << " build=" << initialStatistics.semanticBuildCount
        << " resolve=" << initialStatistics.semanticResolveCount
        << " lower=" << initialStatistics.legacyLowerCount
        << " reuse=" << initialStatistics.programReuseCount << '\n';
    return true;
}

}

int main()
{
    using namespace dillen::kernel;

    static_assert(std::is_same_v<
        decltype(MechanismSetFieldOperation{}.field),
        MechanismFieldSlotId
    >);
    static_assert(std::is_same_v<
        decltype(MechanismInstance{}.values),
        std::vector<MechanismValue>
    >);

    PackageManifestRegistry manifests;
    PackageManifest coreOne = CoreManifest({1, 0, 0}, '1');
    PackageManifest coreTwo = CoreManifest({2, 0, 0}, '2');
    PackageManifest addon;
    addon.canonicalName = "dillen.test.addon";
    addon.id = StablePackageId(addon.canonicalName);
    addon.version = {1, 1, 0};
    addon.contentDigest = Digest('a');
    addon.loadPriority = -10;
    addon.dependencies.push_back({
        coreOne.id,
        coreOne.canonicalName,
        Versions({1, 0, 0}, {3, 0, 0}),
        true
    });
    if (manifests.Register(coreOne)
            != PackageManifestRegisterResult::Added
        || manifests.Register(coreTwo)
            != PackageManifestRegisterResult::Added
        || manifests.Register(addon)
            != PackageManifestRegisterResult::Added
        || manifests.Register(addon)
            != PackageManifestRegisterResult::DuplicateVersion)
    {
        std::cerr << "Package Manifest registration mismatch\n";
        return 1;
    }
    manifests.Freeze();

    const std::string typeName = "dillen.test.compiled_counter";
    const MechanismTypeId type = StableMechanismTypeId(typeName);
    const std::string algorithmName = "dillen.algorithm.compiled_counter";
    const AlgorithmId algorithmId = StableAlgorithmId(algorithmName);
    const std::string capabilityName = "dillen.world.command";
    const CapabilityId capabilityId = StableCapabilityId(capabilityName);

    RuntimeCapabilityContract capability;
    capability.id = capabilityId;
    capability.canonicalName = capabilityName;
    capability.version = 1;
    capability.operations = {"transaction.enqueue"};
    RuntimeCapabilityContractRegistry capabilityContracts;
    if (capabilityContracts.Register(std::move(capability))
        != CapabilityContractRegisterResult::Added)
    {
        std::cerr << "Capability Contract registration failed\n";
        return 2;
    }
    capabilityContracts.Freeze();

    MechanismSchema schema;
    schema.type = type;
    schema.canonicalName = typeName;
    schema.version = 1;
    MechanismFieldSchema zeta;
    zeta.name = "zeta";
    zeta.kind = MechanismValueKind::Integer;
    zeta.defaultValue = MechanismValue(std::int64_t{9});
    schema.fields.push_back(zeta);
    MechanismFieldSchema alpha;
    alpha.name = "alpha";
    alpha.kind = MechanismValueKind::Integer;
    alpha.defaultValue = MechanismValue(std::int64_t{1});
    alpha.minimumNumber = 0;
    alpha.maximumNumber = 10;
    schema.fields.push_back(alpha);

    MechanismSchemaRegistry schemas;
    if (schemas.Register(std::move(schema))
        != MechanismSchemaRegisterResult::Added)
    {
        std::cerr << "Schema registration failed\n";
        return 2;
    }
    schemas.Freeze();

    AlgorithmDescriptor algorithm;
    algorithm.id = algorithmId;
    algorithm.canonicalName = algorithmName;
    algorithm.version = 1;
    algorithm.entryPoints = AlgorithmEntryPoint::Tick
        | AlgorithmEntryPoint::Command;
    algorithm.program.stages[AlgorithmEntryPoint::Tick] = {
        AlgorithmInstructionDefinition::AddField(
            "alpha",
            MechanismValue(std::int64_t{1})
        )
    };
    algorithm.program.stages[AlgorithmEntryPoint::Command] = {
        AlgorithmInstructionDefinition::SetField(
            "zeta",
            MechanismValue(std::int64_t{10})
        )
    };
    algorithm.requiredCapabilities = {{
        capabilityId,
        capabilityName,
        {1, 2}
    }};
    AlgorithmRegistry algorithms;
    if (algorithms.Register(std::move(algorithm))
        != AlgorithmRegisterResult::Added)
    {
        std::cerr << "Algorithm registration failed\n";
        return 3;
    }
    algorithms.Freeze();

    MechanismDefinition definition;
    definition.type = type;
    definition.canonicalName = "compiled_counter";
    definition.id = StableMechanismDefinitionId(
        type,
        definition.canonicalName
    );
    definition.schemaVersion = 1;
    definition.algorithm = algorithmId;
    definition.algorithmVersion = 1;
    definition.source.sourceName = "runtime_catalog_probe";
    definition.source.virtualPath = "tests/runtime_catalog.txt";
    MechanismDefinitionRegistry definitions;
    if (definitions.Declare(definition, schemas, algorithms)
        != MechanismDefinitionDeclareResult::Added)
    {
        std::cerr << "Definition registration failed\n";
        return 4;
    }
    definitions.Freeze();

    ComponentSchemaRegistry componentSchemas;
    EntityDefinitionRegistry entityDefinitions;
    componentSchemas.Freeze();
    entityDefinitions.Freeze();
    MechanismSpawnDefinition spawn;
    spawn.canonicalName = "compiled_counter_initial";
    spawn.definition = definition.id;
    spawn.id = StableMechanismSpawnDefinitionId(
        spawn.definition,
        spawn.canonicalName
    );
    spawn.initialFields["alpha"] = MechanismValue(std::int64_t{4});
    spawn.source.sourceName = "runtime_catalog_probe";
    MechanismSpawnDefinitionRegistry spawns;
    if (spawns.Declare(spawn, definitions, schemas)
        != MechanismSpawnDeclareResult::Added)
    {
        std::cerr << "Spawn registration failed\n";
        return 5;
    }
    spawns.Freeze();

    RulesetDefinition ruleset;
    ruleset.canonicalName = "dillen.test.runtime_catalog";
    ruleset.id = StableRulesetId(ruleset.canonicalName);
    ruleset.version = 1;
    ruleset.packages.push_back({
        addon.id,
        addon.canonicalName,
        Versions({1, 0, 0}, {2, 0, 0})
    });
    ruleset.requiredSchemas.push_back({type, 1});
    ruleset.requiredDefinitions.push_back(definition.id);
    ruleset.requiredMechanismSpawns.push_back(spawn.id);
    ruleset.requiredAlgorithms.push_back({algorithmId, 1});
    ruleset.requiredCapabilities.push_back({
        capabilityId,
        capabilityName,
        {1, 2}
    });

    RulesetRegistry rulesets;
    if (rulesets.Register(ruleset) != RulesetRegisterResult::Added
        || rulesets.Register(ruleset)
            != RulesetRegisterResult::DuplicateVersion)
    {
        std::cerr << "Ruleset registration mismatch\n";
        return 5;
    }
    rulesets.Freeze();

    PackageLock packageLock;
    PackageLockReport lockReport;
    if (!PackageLockBuilder{}.Resolve(
            manifests,
            ruleset,
            packageLock,
            lockReport)
        || packageLock.Size() != 2
        || packageLock.Entries()[0].package != coreOne.id
        || packageLock.Entries()[0].version != PackageVersion{2, 0, 0}
        || packageLock.Entries()[1].package != addon.id)
    {
        std::cerr << "Package Lock resolution mismatch\n";
        return 6;
    }

    RulesetDefinition impossible = ruleset;
    impossible.packages.push_back({
        coreOne.id,
        coreOne.canonicalName,
        Versions({3, 0, 0}, {4, 0, 0})
    });
    PackageLock rejectedLock;
    PackageLockReport rejectedReport;
    if (PackageLockBuilder{}.Resolve(
            manifests,
            impossible,
            rejectedLock,
            rejectedReport)
        || rejectedReport.issues.empty()
        || rejectedLock.IsResolved())
    {
        std::cerr << "Package version conflict was not rejected\n";
        return 7;
    }

    RuntimeCompileReport compileReport;
    FrozenRuntimeCatalog catalog;
    if (!RuntimeCompiler{}.Compile(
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
            compileReport)
        || !catalog.IsFrozen()
        || catalog.DefinitionCount() != 1
        || catalog.SpawnDefinitionCount() != 1
        || catalog.LayoutCount() != 1
        || catalog.CapabilityCount() != 1
        || catalog.AlgorithmProgramCount() != 1
        || catalog.AlgorithmCapabilities(algorithmId, 1).size() != 1
        || catalog.FindCapability(
            catalog.AlgorithmCapabilities(algorithmId, 1).front()) == nullptr
        || !catalog.Fingerprint()
        || catalog.Fingerprint()
            != ComputeRulesetFingerprint(ruleset, packageLock))
    {
        std::cerr << "Frozen Runtime Catalog compilation failed\n";
        return 8;
    }

    const auto alphaSlot = catalog.ResolveDefinitionFieldSlot(
        definition.id,
        "alpha"
    );
    const auto zetaSlot = catalog.ResolveDefinitionFieldSlot(
        definition.id,
        "zeta"
    );
    const CompiledMechanismDefinition* compiled =
        catalog.FindDefinition(definition.id);
    const CompiledAlgorithmProgram* compiledProgram =
        catalog.FindAlgorithmProgram(definition.id);
    const std::vector<AlgorithmBytecodeInstruction>* tickProgram =
        compiledProgram == nullptr
            ? nullptr
            : compiledProgram->FindStage(AlgorithmEntryPoint::Tick);
    const std::vector<AlgorithmBytecodeInstruction>* commandProgram =
        compiledProgram == nullptr
            ? nullptr
            : compiledProgram->FindStage(AlgorithmEntryPoint::Command);
    if (!alphaSlot
        || !zetaSlot
        || alphaSlot->value != 0
        || zetaSlot->value != 1
        || compiled == nullptr
        || compiled->initialValues[alphaSlot->value]
            != MechanismValue(std::int64_t{1})
        || compiled->initialValues[zetaSlot->value]
            != MechanismValue(std::int64_t{9})
        || tickProgram == nullptr
        || tickProgram->size() != 1
        || tickProgram->front().opcode
            != AlgorithmBytecodeOpcode::AddIntegerConstant
        || tickProgram->front().field != *alphaSlot
        || commandProgram == nullptr
        || commandProgram->size() != 1
        || commandProgram->front().opcode
            != AlgorithmBytecodeOpcode::SetFieldConstant
        || commandProgram->front().field != *zetaSlot)
    {
        std::cerr << "Stable Field Slot compilation mismatch\n";
        return 9;
    }

    MechanismInstanceStore store;
    MechanismInstanceId instance;
    const CompiledMechanismSpawnDefinition* compiledSpawn =
        catalog.FindSpawnDefinition(spawn.id);
    if (compiledSpawn == nullptr
        || store.CreateFromSpawn(
            compiledSpawn->id,
            catalog,
            0,
            instance) != MechanismInstanceCreateResult::Created)
    {
        std::cerr << "Compiled instance creation failed\n";
        return 10;
    }
    const MechanismTransactionResult updated = store.ApplyTransaction(
        {MechanismCommand::SetField(
            instance,
            *alphaSlot,
            MechanismValue(std::int64_t{7}))},
        catalog,
        1
    );
    if (!updated
        || store.Find(instance)->values[alphaSlot->value]
            != MechanismValue(std::int64_t{7})
        || !std::holds_alternative<MechanismFieldChange>(
            updated.changes.front())
        || std::get<MechanismFieldChange>(updated.changes.front()).field
            != *alphaSlot)
    {
        std::cerr << "Slot-only Runtime transaction mismatch\n";
        return 11;
    }

    RulesetDefinition missingCapability = ruleset;
    missingCapability.requiredCapabilities.push_back({
        StableCapabilityId("dillen.missing.capability"),
        "dillen.missing.capability",
        {1, 2}
    });
    FrozenRuntimeCatalog rejectedCatalog;
    RuntimeCompileReport integrityFailure;
    if (RuntimeCompiler{}.Compile(
            missingCapability,
            packageLock,
            schemas,
            componentSchemas,
            algorithms,
            definitions,
            entityDefinitions,
            spawns,
            capabilityContracts,
            rejectedCatalog,
            integrityFailure)
        || integrityFailure.integrity.Success()
        || rejectedCatalog.IsFrozen())
    {
        std::cerr << "Ruleset integrity barrier mismatch\n";
        return 12;
    }

    if (!RejectsTwoComponentVersions())
    {
        return 13;
    }
    if (!RejectsUnfilledRequiredRole())
    {
        return 14;
    }
    const std::pair<const char*, bool> checks[] = {
        {"value memory", ChecksValueMemoryInspection()},
        {"shared values", ChecksSharedValueSemantics()},
        {"compiled defaults", ChecksCompiledEntityDefaults()},
        {"component memory", ChecksEntityComponentMemory(catalog)},
        {"dependency queue", ChecksQueuedContextDependencies()},
        {"declarative sharing", ChecksSharedCompilation(AlgorithmBackend::Declarative)},
        {"script sharing", ChecksSharedCompilation(AlgorithmBackend::Script)},
        {"semantic sharing", ChecksSharedCompilation(AlgorithmBackend::Declarative, true)},
        {"template sharing", ChecksSharedCompilation(AlgorithmBackend::Declarative, true, true)}
    };
    bool passed = true;
    for (const auto& check : checks)
    {
        if (!check.second) { passed = false; std::cerr << "Catalog check failed: " << check.first << '\n'; }
    }
    if (!passed) return 15;

    std::cout
        << "Ruleset lock and Runtime Catalog: passed (fingerprint "
        << catalog.Fingerprint().ToHex()
        << ", Component version ambiguity and unfilled required roles both "
           "rejected)" << '\n';
    std::cout << "Semantic IR sizes (bytes): sizeof(ExpressionNode)="
        << sizeof(AlgorithmSemanticExpressionNode)
        << " sizeof(Effect)=" << sizeof(AlgorithmSemanticEffect) << '\n';
    return 0;
}
