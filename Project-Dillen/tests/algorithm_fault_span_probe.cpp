// A runtime Algorithm fault names the line it was written on.
//
// This closes the last leg of the Source Map. A Query Binding fault already
// carried its declaration's span (query_fault_span_probe); an Algorithm fault
// did not, and it is the harder of the two: between the authored statement and
// the failure there is a Semantic IR build, a resolve pass, a lowering to
// Frozen Bytecode, and a VM that holds nothing but slot ids and opcodes. Every
// one of those steps is a place the location can be dropped, and dropping it is
// silent -- the fault still has a code and a message, it just cannot say where.
//
// Three things are checked, and the first is the one that makes the rest mean
// anything:
//
//   * the FROZEN side: the bytecode in the FrozenRuntimeCatalog -- the artifact
//     that outlives the parser, the document and the compiler -- carries the
//     authored span. Checked against the real text by searching it for the
//     statement, so the expected line is the document's rather than a number
//     this probe invented.
//   * the RUNTIME side: executing that bytecode to a fault produces an
//     AlgorithmInvocationResult whose span is that same line.
//   * DISCRIMINATION: the stage holds two instructions on two different lines
//     and only the second one faults. An implementation that stamped the
//     program's first span, the stage's span, or anything constant would pass
//     a single-instruction probe and fail this one. That is the whole reason
//     for the decoy.
//
// What is deliberately NOT checked: kernel::AlgorithmFaultState on the
// instance. It has no span and should not get one -- see the comment on
// AlgorithmInvocationResult::sourceSpan. The fault the world carries forward
// says what failed; the line belongs to the run that saw it fail.
#include <cstdint>
#include <iostream>
#include <limits>
#include <sstream>
#include <string>
#include <variant>

#include "algorithm_semantic_ir.hpp"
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
#include "relation_definition_registry.hpp"
#include "relation_schema.hpp"
#include "ruleset.hpp"
#include "runtime_capability_contract.hpp"
#include "runtime_compiler.hpp"
#include "source_buffer.hpp"
#include "source_lock.hpp"
#include "static_definition_registry.hpp"
#include "static_definition_schema.hpp"

namespace {

using namespace dillen;

// The SourceId the probe hands the parser. Asserted on the way out, because a
// span whose document is wrong is worse than no span: it points confidently at
// the wrong file.
constexpr source::SourceId kProbeSource = 1;

// Two instructions in `tick`, on two different lines.
//
//   * `add_field = { field = decoy ... }` always succeeds.
//   * `add_field = { field = value ... }` overflows once `value` sits at
//     int64 max, which is a failure no compiler can catch: it depends on
//     world state at the moment of execution, which is exactly the kind of
//     fault that has nothing but a span to locate it.
const std::string kText = R"(
algorithm_descriptor = {
    name = dillen.test.fault_span
    version = 1
    backend = declarative
    entry_points = { create tick }
    execution_policy = { instruction_budget = 32  failure_policy = fail_instance }
    program = {
        create = {
            transition_lifecycle = active
        }
        tick = {
            add_field = { field = decoy  value = 1 }
            add_field = { field = value  value = 1 }
        }
    }
}
)";

// The 1-based line of the instruction that writes `field`.
//
// Read off the same text the parser read, so the expectation moves when the
// text is edited and breaks when the plumbing does -- not the other way round.
std::uint32_t LineOfField(const std::string& text, const std::string& field)
{
    std::istringstream stream(text);
    std::string line;
    std::uint32_t at = 0;
    while (std::getline(stream, line))
    {
        ++at;
        if ((line.find("add_field") != std::string::npos || line.find("add_mechanism_field") != std::string::npos)
            && line.find("field = " + field) != std::string::npos)
        {
            return at;
        }
    }
    return 0;
}

kernel::AlgorithmDescriptor ParseAlgorithm(const std::string& text = kText)
{
    parser::SourceBuffer source(
        kProbeSource,
        "tests/algorithm_fault_span.dalgorithm",
        "tests/algorithm_fault_span.dalgorithm",
        text
    );
    parser::DiagnosticBag diagnostics;
    parser::ParserCursor cursor(source, diagnostics);
    parser::ParseArtifact artifact;
    if (!authoring::ParseAlgorithmDescriptor(cursor, artifact)
        || !cursor.AtEnd()
        || diagnostics.HasErrors())
    {
        for (const parser::Diagnostic& diagnostic : diagnostics.All())
        {
            std::cerr << parser::FormatDiagnostic(diagnostic) << '\n';
        }
        return {};
    }
    const auto* document = artifact.As<
        authoring::AlgorithmDescriptorDocument>();
    return document == nullptr
        ? kernel::AlgorithmDescriptor{}
        : document->value;
}

kernel::MechanismFieldSchema Field(std::string name)
{
    kernel::MechanismFieldSchema field;
    field.name = std::move(name);
    field.kind = kernel::MechanismValueKind::Integer;
    field.defaultValue = kernel::MechanismValue(std::int64_t{0});
    return field;
}

int failures = 0;

void Check(bool condition, const std::string& what)
{
    if (!condition)
    {
        std::cerr << "algorithm fault span: " << what << '\n';
        ++failures;
    }
}

}

int main()
{
    using namespace dillen::kernel;

    const std::uint32_t decoyLine = LineOfField(kText, "decoy");
    const std::uint32_t faultLine = LineOfField(kText, "value");
    if (decoyLine == 0 || faultLine == 0 || decoyLine == faultLine)
    {
        std::cerr << "algorithm fault span: the probe text no longer holds "
                     "two distinguishable add_field instructions\n";
        return 1;
    }

    AlgorithmDescriptor algorithm = ParseAlgorithm();
    if (!algorithm.id)
    {
        std::cerr << "algorithm fault span: the descriptor did not parse\n";
        return 2;
    }
    const AlgorithmId algorithmId = algorithm.id;
    AlgorithmRegistry algorithms;
    if (algorithms.Register(std::move(algorithm))
        != AlgorithmRegisterResult::Added)
    {
        std::cerr << "algorithm fault span: registration failed\n";
        return 3;
    }
    algorithms.Freeze();

    const MechanismTypeId mechanismType =
        StableMechanismTypeId("dillen.test.fault_span_counter");
    MechanismSchema mechanism;
    mechanism.type = mechanismType;
    mechanism.canonicalName = "dillen.test.fault_span_counter";
    mechanism.version = 1;
    mechanism.fields.push_back(Field("decoy"));
    mechanism.fields.push_back(Field("value"));
    MechanismSchemaRegistry mechanismSchemas;
    if (mechanismSchemas.Register(std::move(mechanism))
        != MechanismSchemaRegisterResult::Added)
    {
        return 4;
    }
    mechanismSchemas.Freeze();

    MechanismDefinition definition;
    definition.type = mechanismType;
    definition.canonicalName = "dillen.test.fault_span_counter.main";
    definition.id = StableMechanismDefinitionId(
        mechanismType, definition.canonicalName);
    definition.schemaVersion = 1;
    definition.algorithm = algorithmId;
    definition.algorithmVersion = 1;
    definition.source.sourceName = "algorithm_fault_span_probe";
    const MechanismDefinitionId definitionId = definition.id;
    MechanismDefinitionRegistry definitions;
    if (definitions.Declare(definition, mechanismSchemas, algorithms)
        != MechanismDefinitionDeclareResult::Added)
    {
        return 5;
    }
    definitions.Freeze();

    MechanismSpawnDefinition spawn;
    spawn.canonicalName = "dillen.test.fault_span_counter.initial";
    spawn.definition = definitionId;
    spawn.id = StableMechanismSpawnDefinitionId(
        definitionId, spawn.canonicalName);
    spawn.source.sourceName = "algorithm_fault_span_probe";
    const MechanismSpawnDefinitionId spawnId = spawn.id;
    MechanismSpawnDefinitionRegistry spawns;
    if (spawns.Declare(spawn, definitions, mechanismSchemas)
        != MechanismSpawnDeclareResult::Added)
    {
        return 6;
    }
    spawns.Freeze();

    ComponentSchemaRegistry components;
    components.Freeze();
    RelationSchemaRegistry relationSchemas;
    relationSchemas.Freeze();
    StaticDefinitionSchemaRegistry staticSchemas;
    staticSchemas.Freeze();
    EntityDefinitionRegistry entities;
    entities.Freeze();
    RelationDefinitionRegistry relations;
    relations.Freeze();
    StaticDefinitionRegistry staticDefinitions;
    StaticDefinitionFreezeReport staticReport;
    if (!staticDefinitions.Freeze(staticReport)) return 7;
    RuntimeCapabilityContractRegistry capabilities;
    capabilities.Freeze();

    RulesetDefinition ruleset;
    ruleset.id = StableRulesetId("dillen.test.fault_span_ruleset");
    ruleset.canonicalName = "dillen.test.fault_span_ruleset";
    ruleset.version = 1;
    ruleset.requiredSchemas.push_back({mechanismType, 1});
    ruleset.requiredAlgorithms.push_back({algorithmId, 1});
    ruleset.requiredDefinitions.push_back(definitionId);
    ruleset.requiredMechanismSpawns.push_back(spawnId);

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
    const std::string invalidText = R"(
algorithm_descriptor = {
    name = dillen.test.fault_span version = 1 backend = declarative deterministic = yes
    entry_points = { create tick }
    semantic_program = {
        create = { effect_block = { scope = { root = invocation } effects = { transition_lifecycle = { state = active } } } }
        tick = { effect_block = { scope = { root = invocation name = self } effects = {
            add_mechanism_field = { target = self field = missing value = 1 }
        } } }
    }
}
)";
    AlgorithmRegistry invalidAlgorithms;
    if (invalidAlgorithms.Register(ParseAlgorithm(invalidText)) != AlgorithmRegisterResult::Added) return 10;
    invalidAlgorithms.Freeze();
    FrozenRuntimeCatalog rejectedCatalog;
    RuntimeCompileReport rejectedReport;
    if (RuntimeCompiler{}.Compile(ruleset, packageLock, sourceLock, mechanismSchemas,
            components, relationSchemas, staticSchemas, invalidAlgorithms, definitions,
            entities, relations, staticDefinitions, spawns, capabilities, rejectedCatalog, rejectedReport)
        || rejectedReport.issues.empty()
        || rejectedReport.issues.front().sourceSpan.begin.source != kProbeSource
        || rejectedReport.issues.front().sourceSpan.begin.line != LineOfField(invalidText, "missing"))
    {
        std::cerr << "algorithm fault span: compile rejection lost the offending source location\n";
        return 10;
    }
    if (!RuntimeCompiler{}.Compile(
            ruleset,
            packageLock,
            sourceLock,
            mechanismSchemas,
            components,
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
        std::cerr << "algorithm fault span: compilation failed";
        if (!compileReport.issues.empty())
        {
            std::cerr << ": " << compileReport.issues.front().message;
        }
        std::cerr << '\n';
        return 10;
    }

    // --- the frozen side ----------------------------------------------------
    //
    // The catalog is what survives the build. If the span is not here, nothing
    // downstream can invent it, and every runtime assertion below would be
    // testing a value that happens to be right for some other reason.
    const CompiledAlgorithmProgram* program =
        catalog.FindAlgorithmProgram(definitionId);
    if (program == nullptr)
    {
        std::cerr << "algorithm fault span: the catalog has no program\n";
        return 11;
    }
    const auto stage = program->stages.find(AlgorithmEntryPoint::Tick);
    if (stage == program->stages.end() || stage->second.size() != 2)
    {
        std::cerr << "algorithm fault span: the frozen tick stage is not the "
                     "two instructions the text declares\n";
        return 12;
    }
    const AlgorithmBytecodeInstruction& frozenDecoy = stage->second[0];
    const AlgorithmBytecodeInstruction& frozenFault = stage->second[1];
    Check(frozenDecoy.sourceSpan.begin.source == kProbeSource
            && frozenFault.sourceSpan.begin.source == kProbeSource,
        "the frozen bytecode does not name the document it was written in");
    Check(frozenDecoy.sourceSpan.begin.line == decoyLine,
        "frozen instruction 0 says line "
            + std::to_string(frozenDecoy.sourceSpan.begin.line)
            + ", the text declares it on line " + std::to_string(decoyLine));
    Check(frozenFault.sourceSpan.begin.line == faultLine,
        "frozen instruction 1 says line "
            + std::to_string(frozenFault.sourceSpan.begin.line)
            + ", the text declares it on line " + std::to_string(faultLine));
    Check(frozenFault.sourceSpan.begin.column > 0,
        "the frozen bytecode has a line but no column");

    // --- the runtime side ---------------------------------------------------
    world::AuthoritativeWorld world;
    world::InitialWorldBuildReport initialReport;
    if (!world::InitialWorldBuilder{}.Build(catalog, world, initialReport))
    {
        return 13;
    }
    runtime::KernelRuntime runtime(world, catalog);
    if (!runtime.RunTick(1)
        || runtime.LastCreateAlgorithms().FailedCount() != 0
        || runtime.LastTickAlgorithms().FailedCount() != 0)
    {
        std::cerr << "algorithm fault span: the healthy tick already failed, "
                     "so the fault below would prove nothing\n";
        return 14;
    }

    const MechanismInstanceId instanceId =
        StableMechanismInstanceId(definitionId, 0);
    const auto valueSlot =
        catalog.ResolveDefinitionFieldSlot(definitionId, "value");
    if (!valueSlot) return 15;
    // Pushed to the edge, so the NEXT add overflows. Nothing about the
    // program changes -- only the world does, which is the point: this fault
    // exists at 03:00 in a save nobody can reproduce, and a line number is the
    // only thing that makes it actionable.
    if (!runtime.ApplyMechanismImmediate(
            {MechanismCommand::SetField(
                instanceId,
                *valueSlot,
                MechanismValue(std::numeric_limits<std::int64_t>::max())
            )},
            1))
    {
        std::cerr << "algorithm fault span: could not arm the overflow\n";
        return 16;
    }

    runtime.RunTick(2);
    const runtime::AlgorithmStageReport& tick = runtime.LastTickAlgorithms();
    if (tick.invocations.size() != 1)
    {
        std::cerr << "algorithm fault span: expected exactly one tick "
                     "invocation\n";
        return 17;
    }
    const runtime::AlgorithmInvocationResult& faulted = tick.invocations[0];
    Check(!faulted,
        "the armed overflow did not fault, so there is no fault to locate");
    Check(faulted.status
            == runtime::AlgorithmInvocationStatus::DeclarativeExecutionFailed,
        "the fault is not the declarative execution failure this probe arms");
    Check(faulted.sourceSpan.begin.source == kProbeSource,
        "the runtime fault names no document");
    Check(faulted.sourceSpan.begin.line == faultLine,
        "the runtime fault says line "
            + std::to_string(faulted.sourceSpan.begin.line)
            + ", the failing instruction is written on line "
            + std::to_string(faultLine));
    // The decoy's whole purpose. A span taken from the program, the stage or
    // the first instruction would land here and look correct in a probe that
    // only had one statement to check.
    Check(faulted.sourceSpan.begin.line != decoyLine,
        "the runtime fault points at the instruction that SUCCEEDED, which is "
        "what a constant or first-wins span looks like");

    if (failures != 0)
    {
        std::cerr << "algorithm fault span: " << failures << " failure(s)\n";
        return 18;
    }
    std::cout << "algorithm fault span: passed (frozen bytecode and the "
                 "runtime fault both name line " << faultLine << ")\n";
    return 0;
}
