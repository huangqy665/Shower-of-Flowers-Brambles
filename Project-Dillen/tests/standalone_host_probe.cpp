#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "cli_inspector.hpp"
#include "mechanism_ids.hpp"
#include "mechanism_value.hpp"
#include "package_content_digest.hpp"
#include "standalone_session.hpp"
#include "declared_session.hpp"

namespace {

std::string Hex(std::uint64_t value)
{
    std::ostringstream output;
    output << "0x" << std::hex << value;
    return output.str();
}

bool CheckDeclaredSession()
{
    using namespace dillen;
    host::DeclaredSession host;
    host::StandaloneSessionReport report;
    const auto fail = [&]() {
        std::cerr << "Declared session: " << report.message << '\n';
        for (const auto& issue : report.diagnostics) std::cerr << issue << '\n';
        return false;
    };
    if (!host.Prepare("Project-Dillen/tests/fixtures/declared_session.dsession", report)
        || host.Session() || !host.Select({}, report) || !host.Begin(report)) return fail();
    const auto* catalog = &host.Session()->Catalog();
    std::vector<std::uint8_t> bytes;
    std::string message;
    if (!host.Save(bytes, message) || bytes.empty()) return fail();
    if (!host.Select(parser::NativeStateDate{2, 1, 1}, report)
        || &host.Session()->Catalog() != catalog || !host.Begin(report)
        || !host.Load(bytes, message) || !host.IsPaused()) return fail();
    host.ReturnToSelection();
    if (host.Session() || !host.Select({}, report) || &host.Session()->Catalog() != catalog) return fail();
    if (!host.Prepare("Project-Dillen/tests/fixtures/declared_static_session.dsession", report)
        || !host.Select(parser::NativeStateDate{1, 1, 1}, report) || !host.Begin(report)
        || host.Declaration().root.name != "sample.static.root") return fail();
    if (host.Load(bytes, message)) return false;
    if (host.Prepare("Project-Dillen/tests/fixtures/not_a_session.dsession", report)
        || !host.Session() || !host.Session()->IsReady()) return false;
    if (!host.Prepare("Project-Dillen/tests/fixtures/declared_clock_session.dsession", report)
        || host.HasBegun() || host.SelectedDate() || host.Select({}, report)) return fail();
    const auto* preparedAssets = &host.PresentationAssets();
    if (!host.Select(parser::NativeStateDate{2, 1, 2}, report)) return fail();
    const auto* originalPreview = host.Session();
    if (!host.Select(parser::NativeStateDate{2, 1, 2}, report) || host.Session() != originalPreview
        || &host.Session()->PresentationAssets() != preparedAssets || !host.SelectedDate()
        || host.SelectedDate()->day != 2 || !host.Begin(report) || !host.HasBegun()) return fail();
    std::uint64_t completed = 0;
    if (!host.Advance(4, completed, message) || completed || host.Session()->World().Tick()) return false;
    host.SetPaused(false);
    if (!host.Advance(4, completed, message) || completed != 4 || host.Session()->World().Tick() != 4
        || !host.Save(bytes, message)) return false;
    catalog = &host.Session()->Catalog();
    return host.Select(parser::NativeStateDate{3, 1, 1}, report) && &host.Session()->Catalog() == catalog
        && host.Begin(report) && host.Load(bytes, message) && host.Session()->World().Tick() == 4 && host.IsPaused();
}

bool CheckInitializerRuntimeLifetime()
{
    using namespace dillen;
    host::StandaloneSession session;
    host::StandaloneSessionConfig config;
    config.contentRoot = "Project-Dillen/tests/fixtures/native_static_definition";
    config.rulesets.root = {kernel::StableRulesetId("sample.static.root"), "sample.static.root", 1};
    config.nativeStateDate = parser::NativeStateDate{1, 1, 1};
    bool buildDataReleased = false;
    bool initializerObserved = false;
    bool valid = true;
    std::vector<std::string> memoryRecords;
    config.memoryProfile = [&](const std::string& record) { memoryRecords.push_back(record); };
    const kernel::FrozenRuntimeCatalog* catalog = nullptr;
    const kernel::StaticDefinitionRegistry* definitions = nullptr;
    config.progress = [&](const std::string& phase) {
        if (phase == "build_data_released") buildDataReleased = true;
        if (phase == "build_world" || phase == "initialize_history") valid = valid && buildDataReleased;
        if (phase.rfind("initialize_program:", 0) != 0) return;
        initializerObserved = true;
        if (!buildDataReleased || !session.IsReady())
        {
            valid = false;
            return;
        }
        if (!catalog)
        {
            catalog = &session.Catalog();
            definitions = &session.StaticDefinitions();
        }
        valid = valid && catalog == &session.Catalog()
            && catalog == &session.Runtime().Catalog()
            && definitions == &session.StaticDefinitions()
            && definitions->Size() != 0 && definitions->IsFrozen()
            && !session.NativeSources().empty()
            && !session.AuthoringSourceMap().Documents().empty();
        for (const auto& document : session.NativeSources())
            valid = valid && document && session.AuthoringSourceMap().FindDocument(document->source->Id());
    };
    host::StandaloneSessionReport report;
    if (!session.Start(config, report) || !valid || !initializerObserved
        || catalog != &session.Catalog() || definitions != &session.StaticDefinitions())
    {
        std::cerr << "Initializer lifetime: " << report.message << " valid=" << valid
            << " initializer=" << initializerObserved << '\n';
        for (const auto& diagnostic : report.diagnostics) std::cerr << diagnostic << '\n';
        return false;
    }
    for (const auto* prefix : {"owner=catalog.total ", "owner=world.total phase=world_built ",
            "owner=world.total phase=history_loaded ", "owner=source_map ", "owner=static_registry "})
        if (std::none_of(memoryRecords.begin(), memoryRecords.end(), [&](const auto& record) {
            return record.rfind(prefix, 0) == 0;
        }))
        {
            std::cerr << "Missing memory accounting record: " << prefix << '\n';
            return false;
        }
    session.Reset();
    if (session.IsReady()) return false;
    catalog = nullptr;
    definitions = nullptr;
    buildDataReleased = false;
    initializerObserved = false;
    const bool restarted = session.Start(config, report);
    if (!restarted || !valid || !initializerObserved)
    {
        std::cerr << "Restart lifetime: " << report.message << " valid=" << valid
            << " initializer=" << initializerObserved << '\n';
        for (const auto& diagnostic : report.diagnostics) std::cerr << diagnostic << '\n';
        return false;
    }
    return catalog == &session.Catalog() && definitions == &session.StaticDefinitions();
}

bool CheckDeepEffectRoundTrip()
{
    using namespace dillen;
    namespace fs = std::filesystem;
    struct Scratch
    {
        fs::path path = fs::temp_directory_path() / "dillen_effect_depth_1024_probe";
        ~Scratch() { std::error_code error; fs::remove_all(path, error); }
    } scratch;
    std::map<std::string, std::string> files = {
        {"mechanisms/depth.dmechanism", R"(
mechanism_template = {
 name = audit.depth version = 1
 fields = { field = { name = count kind = integer default = 0 } }
}
)"},
        {"definitions/depth.ddefinition", R"(
mechanism_definition = {
 name = audit.depth.instance mechanism = audit.depth schema_version = 1
 algorithm = audit.depth.algorithm algorithm_version = 1
}
)"},
        {"spawns/depth.dspawn", R"(
mechanism_spawn = {
 name = audit.depth.spawn mechanism = audit.depth definition = audit.depth.instance count = 1
}
)"},
        {"rulesets/depth.druleset", R"(
root_ruleset = {
 name = audit.depth.root version = 1
 required_packages = { requirement = {
  name = audit.depth.package minimum_major = 1 minimum_minor = 0 minimum_patch = 0
  maximum_major = 2 maximum_minor = 0 maximum_patch = 0
 } }
 required_schemas = { audit.depth = 1 }
 required_algorithms = { audit.depth.algorithm = 1 }
 required_definitions = { requirement = { mechanism = audit.depth name = audit.depth.instance } }
 required_spawns = { requirement = { mechanism = audit.depth definition = audit.depth.instance name = audit.depth.spawn } }
}
)"}
    };
    std::string algorithm = R"(
algorithm_descriptor = {
 name = audit.depth.algorithm version = 1 backend = declarative
 entry_points = { create tick } deterministic = yes
 execution_policy = { instruction_budget = 100000 wall_clock_warning_microseconds = 10000000 failure_policy = fail_instance }
 semantic_program = {
 create = { effect_block = { scope = { root = invocation name = self } effects = { transition_lifecycle = { target = self state = active } } } }
 tick = {
)";
    for (int depth = 1; depth < 1024; ++depth)
        algorithm += "effect_block = { scope = { root = invocation } blocks = {\n";
    algorithm += "effect_block = { scope = { root = invocation name = deep } effects = { add_mechanism_field = { target = deep field = count value = 1 } } }\n";
    for (int depth = 1; depth < 1024; ++depth) algorithm += "} }\n";
    algorithm += "} } }\n";
    files.emplace("algorithms/depth.dalgorithm", std::move(algorithm));
    std::vector<kernel::PackageContentSource> sources;
    for (const auto& file : files) sources.push_back({file.first, file.second});
    const auto digest = kernel::ComputePackageContentDigest(std::move(sources));
    files.emplace("packages/depth.dpackage", "package_manifest = { name = audit.depth.package "
        "version_major = 1 version_minor = 0 version_patch = 0 content_digest = \""
        + digest + "\" load_priority = 0 }\n");
    for (const auto& file : files)
    {
        const auto path = scratch.path / file.first;
        fs::create_directories(path.parent_path());
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        output << file.second;
        if (!output) return false;
    }
    host::StandaloneSession session;
    host::StandaloneSessionConfig config;
    config.contentRoot = scratch.path;
    config.rulesets.root = {kernel::StableRulesetId("audit.depth.root"), "audit.depth.root", 1};
    host::StandaloneSessionReport report;
    if (!session.Start(config, report))
    {
        std::cerr << "Deep effect startup: " << report.message << '\n';
        for (const auto& diagnostic : report.diagnostics) std::cerr << diagnostic << '\n';
        return false;
    }
    const auto definition = kernel::StableMechanismDefinitionId(
        kernel::StableMechanismTypeId("audit.depth"), "audit.depth.instance");
    const auto instance = kernel::StableMechanismInstanceId(definition, 0);
    const auto slot = session.Catalog().ResolveDefinitionFieldSlot(definition, "count");
    if (!slot) return false;
    const auto hasCount = [&](std::int64_t expected) {
        const auto* value = session.Runtime().Query().Mechanisms().FindField(instance, *slot);
        return value && *value == kernel::MechanismValue(expected);
    };
    host::CliInspector inspector(session.Runtime(), session.Catalog());
    std::ostringstream output;
    std::ostringstream errors;
    const auto save = (scratch.path / "depth.runtime").generic_string();
    if (!session.Runtime().RunTick(1) || !hasCount(1)
        || !inspector.ExecuteLine("save \"" + save + "\"", output, errors).success
        || !session.Runtime().RunTick(2) || !hasCount(2)
        || !inspector.ExecuteLine("load \"" + save + "\"", output, errors).success
        || !hasCount(1) || session.Runtime().Query().Tick() != 1
        || !session.Runtime().RunTick(2) || !hasCount(2) || !errors.str().empty())
    {
        std::cerr << "Deep effect persistence: " << errors.str() << output.str();
        return false;
    }
    std::cout << "1024 EffectBlocks: parse/compile/execute/save/reload/continue passed\n";
    return true;
}

}

int main()
{
    using namespace dillen;
    const std::string rootName = "dillen.demo.root";
    const std::string extensionName = "dillen.demo.audit_extension";
    host::StandaloneSessionConfig config;
    config.sources.push_back({
        "standalone_host_base",
        "Project-Dillen/tests/fixtures/dillen_authoring",
        0,
        {},
        {},
        {}
    });
    config.sources.push_back({
        "standalone_host_overlay",
        "Project-Dillen/tests/fixtures/dillen_authoring_overlay",
        100,
        {},
        {},
        {}
    });
    config.rulesets.root = {
        kernel::StableRulesetId(rootName), rootName, 1
    };
    config.rulesets.extensions.push_back({
        kernel::StableRulesetId(extensionName), extensionName, 1
    });

    host::StandaloneSession session;
    std::vector<std::string> phases;
    config.progress = [&](const std::string& phase) { phases.push_back(phase); };
    host::StandaloneSessionReport startReport;
    if (!session.Start(config, startReport)
        || !session.IsReady()
        || session.Catalog().LockedPackages().Size() != 2
        || session.Catalog().LockedSources().Size() != 14
        || session.Runtime().Query().Mechanisms().Size() != 2)
    {
        std::cerr << "Standalone Host session bootstrap failed\n";
        return 1;
    }
    const auto parsed = std::find(phases.begin(), phases.end(), "parse_workspace_released");
    const auto built = std::find(phases.begin(), phases.end(), "build_world");
    const auto released = std::find(phases.begin(), phases.end(), "build_data_released");
    const auto* catalog = &session.Catalog();
    if (parsed == phases.end() || built == phases.end() || released == phases.end()
        || !(parsed < released && released < built)
        || catalog != &session.Runtime().Catalog())
    {
        std::cerr << "Standalone Host build data lifetime boundary failed\n";
        return 10;
    }

    const kernel::MechanismTypeId counterType =
        kernel::StableMechanismTypeId("dillen.demo.counter");
    const kernel::MechanismDefinitionId counterDefinition =
        kernel::StableMechanismDefinitionId(
            counterType, "dillen.demo.default_counter"
        );
    const kernel::MechanismInstanceId counter =
        kernel::StableMechanismInstanceId(counterDefinition, 0);
    const auto valueSlot = session.Catalog().ResolveDefinitionFieldSlot(
        counterDefinition, "value"
    );
    if (!valueSlot)
    {
        std::cerr << "Standalone Host fixture field is missing\n";
        return 2;
    }

    host::CliInspector inspector(session.Runtime(), session.Catalog());
    std::ostringstream output;
    std::ostringstream errors;
    const std::string counterId = Hex(counter.value);
    if (!inspector.ExecuteLine("status", output, errors).success
        || !inspector.ExecuteLine("list mechanisms", output, errors).success
        || !inspector.ExecuteLine(
            "show mechanism " + counterId, output, errors
        ).success
        || !inspector.ExecuteLine(
            "set mechanism " + counterId + " value 42",
            output,
            errors
        ).success)
    {
        std::cerr << "Standalone Host Query or immediate Command failed\n";
        return 3;
    }
    const kernel::MechanismValue* value =
        session.Runtime().Query().Mechanisms().FindField(counter, *valueSlot);
    if (value == nullptr
        || *value != kernel::MechanismValue(std::int64_t{42}))
    {
        std::cerr << "Standalone Host immediate Command did not commit\n";
        return 4;
    }

    const std::filesystem::path savePath =
        "Project-Dillen/standalone_host_probe.runtime";
    std::error_code fileError;
    std::filesystem::remove(savePath, fileError);
    std::filesystem::remove(savePath.string() + ".tmp", fileError);
    if (!inspector.ExecuteLine(
            "save \"" + savePath.string() + "\"", output, errors
        ).success
        || !std::filesystem::is_regular_file(savePath)
        || !inspector.ExecuteLine(
            "set mechanism " + counterId + " value 99",
            output,
            errors
        ).success
        || !inspector.ExecuteLine(
            "load \"" + savePath.string() + "\"", output, errors
        ).success)
    {
        std::filesystem::remove(savePath, fileError);
        std::cerr << "Standalone Host file persistence failed: "
                  << errors.str() << output.str() << '\n';
        return 5;
    }
    std::filesystem::remove(savePath, fileError);
    value = session.Runtime().Query().Mechanisms().FindField(
        counter, *valueSlot
    );
    if (value == nullptr
        || *value != kernel::MechanismValue(std::int64_t{42}))
    {
        std::cerr << "Standalone Host restore did not replace state\n";
        return 6;
    }

    if (!inspector.ExecuteLine(
            "enqueue mechanism " + counterId + " value 17 1 5",
            output,
            errors
        ).success
        || session.Runtime().Commands().Size() != 1
        || !inspector.ExecuteLine("tick 1", output, errors).success
        || session.Runtime().Commands().Size() != 0
        || session.Runtime().Query().Tick() != 1)
    {
        std::cerr << "Standalone Host queued Command or Tick failed\n";
        return 7;
    }

    std::istringstream script(
        "# script mode\nstatus\nshow mechanism " + counterId
        + "\nquit\n"
    );
    const host::CliRunReport runReport = inspector.Run(
        script, output, errors, false
    );
    if (!runReport
        || runReport.commands != 3
        || !runReport.exitRequested
        || output.str().find("fingerprint=") == std::string::npos
        || output.str().find("lifecycle=active") == std::string::npos
        || !errors.str().empty())
    {
        std::cerr << "Standalone Host scripted Inspector failed\n";
        return 8;
    }

    const host::CliCommandResult unknown = inspector.ExecuteLine(
        "unknown", output, errors
    );
    if (unknown.recognized || unknown.success)
    {
        std::cerr << "Standalone Host unknown command isolation failed\n";
        return 9;
    }

    if (catalog != &session.Catalog() || catalog != &session.Runtime().Catalog()
        || !CheckInitializerRuntimeLifetime() || !CheckDeepEffectRoundTrip() || !CheckDeclaredSession())
    {
        std::cerr << "Standalone Host runtime ownership changed across initialization or reload\n";
        return 10;
    }

    std::cout
        << "Standalone Host: passed (tick "
        << session.Runtime().Query().Tick()
        << ", commands/query/persistence verified)\n";
    return 0;
}
