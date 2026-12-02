#include <iostream>
#include <set>

#include "standalone_session.hpp"
#include "runtime_persistence.hpp"

int main()
{
    using namespace dillen;
    host::StandaloneSessionConfig config;
    config.contentRoot = "Project-Dillen/tests/fixtures/native_assembly";
    config.rulesets.root = {kernel::StableRulesetId("sample.assembly.root"), "sample.assembly.root", 1};
    config.workerThreads = 1;
    host::StandaloneSession session;
    host::StandaloneSessionReport report;
    host::StandaloneSession::Prepared prepared;
    const auto launch = [&](host::StandaloneSession& target) {
        if (!prepared) return target.Start(config, report);
        host::StandaloneStartOptions options;
        options.nativeStateDate = config.nativeStateDate;
        options.workerThreads = config.workerThreads;
        return target.StartPrepared(prepared, options, report);
    };
    const auto start = [&]()
    {
        if (launch(session)) return true;
        std::cerr << report.message << '\n';
        for (const auto& diagnostic : report.diagnostics) std::cerr << diagnostic << '\n';
        return false;
    };
    if (!start() || session.World().Entities().Size() != 1) return 1;
    config.nativeStateDate = parser::NativeStateDate{1, 1, 1};
    if (!start() || session.World().Entities().Size() != 5) return 2;
    const auto fingerprint = session.Catalog().Fingerprint();
    const auto component = kernel::StableComponentTypeId("sample.assembly.data");
    const auto values = session.Catalog().ResolveComponentFieldSlot(component, 1, "values");
    const auto origin = session.Catalog().ResolveComponentFieldSlot(component, 1, "origin");
    if (!values || !origin) return 3;
    std::set<kernel::EntityId> duplicates;
    using Value = kernel::MechanismValue;
    for (const auto entity : session.World().Entities().FindByType(kernel::StableEntityTypeId("sample.assembly.node")))
    {
        const auto* record = session.World().Components().Find(entity, component);
        if (!record) return 4;
        const auto* fields = std::get_if<Value::Object>(&record->values[values->value].data);
        const auto* provenance = std::get_if<Value::Object>(&record->values[origin->value].data);
        if (!fields || !provenance || provenance->at("path") != Value("trees/old.txt")) return 5;
        const auto name = fields->find("name");
        if (name != fields->end() && name->second == Value("same")) duplicates.insert(entity);
    }
    if (duplicates.size() != 3
        || session.World().Relations().FindByType(kernel::StableRelationTypeId("sample.assembly.parent")).size() != 3
        || session.World().Relations().FindByType(kernel::StableRelationTypeId("sample.assembly.owns")).size() != 4
        || session.World().Relations().FindByType(kernel::StableRelationTypeId("sample.assembly.target")).size() != 1) return 6;
    persistence::RuntimePersistenceService persistence;
    std::vector<std::uint8_t> saved, restored;
    if (!persistence.Save(session.Runtime(), saved)) return 7;
    prepared = host::StandaloneSession::Prepare(config, report);
    host::StandaloneSession sibling;
    if (!prepared || !launch(sibling) || !start() || &session.Catalog() != &sibling.Catalog()
        || !persistence.Save(session.Runtime(), restored) || restored != saved) return 7;
    config.nativeStateDate = parser::NativeStateDate{2, 1, 1};
    if (!start() || session.World().Entities().Size() != 3
        || session.Catalog().Fingerprint() != fingerprint) return 8;
    if (!persistence.Load(session.Runtime(), saved) || session.World().Entities().Size() != 5
        || !persistence.Save(session.Runtime(), restored) || restored != saved) return 9;
    config.nativeStateDate = parser::NativeStateDate{3, 1, 1};
    if (launch(session) || session.IsReady()
        || report.status != host::StandaloneSessionStatus::NativeStateBindFailed) return 10;
    config.nativeStateDate = parser::NativeStateDate{1, 1, 1};
    if (!start() || !persistence.Save(session.Runtime(), restored) || restored != saved
        || !persistence.Save(sibling.Runtime(), restored) || restored != saved) return 20;
    sibling.Reset();
    config.nativeStateDate = parser::NativeStateDate{4, 1, 1};
    if (!start() || session.World().Entities().Size() != 1) return 11;
    const auto owner = kernel::StableEntityId(kernel::StableEntityDefinitionId(
        kernel::StableEntityTypeId("sample.assembly.actor"), "sample.assembly.owner"));
    const auto* record = session.World().Components().Find(owner, component);
    if (!record) return 12;
    const auto& metadata = std::get<Value::Object>(record->values[origin->value].data);
    const auto& fields = std::get<Value::Object>(metadata.at("fields").data);
    const auto& selected = std::get<Value::Object>(fields.at("file").data);
    if (selected.at("status") != Value("unresolved") || selected.at("assembly_status") != Value("missing_source")) return 13;
    if (!persistence.Save(session.Runtime(), saved) || !persistence.Load(session.Runtime(), saved)
        || !persistence.Save(session.Runtime(), restored) || restored != saved) return 14;
    authoring::NativeAssemblySelection strict;
    for (const auto& document : session.NativeSources())
        if (document->bindingName == "sample.assembly.history") strict.selector = document;
    strict.layout.selectorField = "file";
    strict.layout.directory = "trees";
    std::vector<authoring::BoundNativeStateWrite> rejected;
    parser::DiagnosticBag diagnostics;
    if (authoring::AppendNativeAssemblyWrites({strict}, session.Catalog(), *config.nativeStateDate, rejected, diagnostics)
        || !diagnostics.HasErrors() || !rejected.empty()) return 15;
    runtime::SemanticEffectArguments arguments;
    const auto actorType = kernel::StableEntityTypeId("sample.assembly.actor");
    arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity, actorType.value, owner.value};
    arguments.roles = {std::vector<kernel::MechanismReference>{{kernel::MechanismReferenceKind::Entity, actorType.value, owner.value}}};
    kernel::AlgorithmExecutionPolicy policy;
    policy.instructionBudget = 10000;
    const auto invoke = [&](const char* name) {
        return session.Runtime().ApplyContextProgram(kernel::StableContextProgramId(std::string("sample.assembly.commands::") + name),
            std::nullopt, arguments, 0, policy);
    };
    if (invoke("fail") || session.World().Entities().Size() != 1
        || !persistence.Save(session.Runtime(), restored) || saved != restored) return 16;
    if (!invoke("load") || !invoke("load") || session.World().Entities().Size() != 5
        || session.World().Relations().FindByType(kernel::StableRelationTypeId("sample.assembly.target")).size() != 2
        || !persistence.Save(session.Runtime(), restored)) return 17;
    std::vector<std::uint8_t> continued, replayed;
    for (const auto node : session.World().Entities().FindByType(kernel::StableEntityTypeId("sample.assembly.node")))
    {
        const auto* state = session.World().Components().Find(node, component);
        const auto* members = state ? std::get_if<Value::Object>(&state->values[values->value].data) : nullptr;
        if (!members || members->find("initialized") == members->end() || members->at("initialized") != Value(true)) return 19;
    }
    if (!invoke("load") || session.World().Entities().Size() != 7 || !persistence.Save(session.Runtime(), continued)
        || !persistence.Load(session.Runtime(), restored) || !invoke("load")
        || !persistence.Save(session.Runtime(), replayed) || replayed != continued) return 18;
    std::cout << "Native assembly: initialization, repeated transactional instantiation, rollback and reload passed\n";
    return 0;
}
