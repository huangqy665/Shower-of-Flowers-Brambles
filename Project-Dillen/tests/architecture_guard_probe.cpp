#include <algorithm>
#include <cctype>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <string>
#include <utility>
#include <vector>

// Architecture guard for Demo 0.2 (Kernel Contract Freeze, memo section 4.2:
// "architectural diagnostics can block illegal dependencies and missing
// contracts"). Until now "kernel headers contain no HOI3 types" and "world
// never includes runtime" were only true by manual grep. This probe walks the
// native modules under src/ and lib/, resolves includes to their owning
// modules, and fails when run if an include crosses a layer the CMake targets
// do not permit, or names a non-standalone subsystem (HOI3 / oracle /
// compatibility). It links no engine library on purpose -- it reads source.

namespace fs = std::filesystem;

namespace
{

struct Module
{
    std::string name;
    std::string relRoot;              // relative to Project-Dillen
    std::set<std::string> mayInclude; // module names this one is allowed to reach
    std::vector<std::string> includeSubdirectories = {};
    std::vector<std::string> additionalRoots = {};
};

const std::vector<Module>& Modules()
{
    static const std::vector<Module> modules = {
        // The bottom of the graph: the engine's identity arithmetic, and
        // nothing it could reach would not become something everything
        // depends on. Its allowed-include set is empty and must stay empty.
        {"hash_register", "src/hash_register", {}},
        {"source", "src/source", {}},
        {"syntax", "src/syntax", {"source"}},
        {"kernel", "src/kernel", {"hash_register", "source"}},
        {"presentation_contract", "src/presentation_contract",
         {"hash_register", "kernel", "source"}},
        {"world", "src/world", {"kernel", "source"}},
        {"runtime", "src/runtime", {"kernel", "world", "source"}},
        {"persistence", "src/persistence", {"kernel", "world", "runtime", "source"}},
        {"parser", "src/parser",
        {"hash_register", "source", "syntax"}},{"frontend", "src/parser/frontend",
        {"parser", "hash_register", "source", "syntax"}},{"connector", "src/parser/connector",
        {"parser", "frontend", "kernel","presentation_contract", "source", "syntax"}},
        {"map_adapter", "src/map", {"kernel", "syntax"}},
        {"desktop", "lib/desktop", {"presentation", "presentation_gui", "presentation_gl", "presentation_contract",
         "interaction_adapter", "host", "frontend", "runtime", "world", "kernel", "map_adapter", "source"}},
        {"interaction_adapter", "lib/interaction",
        {"hash_register", "parser", "frontend", "runtime", "kernel", "host", "presentation_gui", "presentation_contract","source", "syntax"}},
        // Presentation reads the authoritative layers; the authoritative
        // modules never include its implementation headers. The GL backend
        // may include Presentation, as declared explicitly below. These
        // rules apply across src/ and lib/ regardless of the build options.
        {"presentation", "lib/presentation",
         {"hash_register", "kernel", "presentation_contract", "world",
          "runtime", "presentation_gui", "source", "map_adapter"},
         {"asset", "interaction"},
         {"lib/map/asset", "lib/map/geometry", "lib/map/interaction"}},
        // The GUI interpreter reaches only the shared structured-text syntax
        // frontend, never simulation or presentation runtime state.
        //
        // Presentation consumes this through the Package-facing GUI asset
        // catalog above. The interpreter still cannot reach Query, Kernel or
        // a graphics API.
        {"presentation_gui", "lib/presentation/gui", {"syntax"}},
        {"map_contract", "lib/map/contracts", {}},
        {"map_native", "lib/map/native", {"map_contract", "desktop", "host", "initialization", "frontend", "runtime",
         "kernel", "presentation", "presentation_gui", "presentation_contract", "interaction_adapter"}},
        {"map_desktop", "lib/map/desktop", {"map_contract", "presentation", "presentation_gl", "presentation_gui"}},
        {"presentation_gl",
         "lib/presentation/gl",
         {"kernel", "world", "runtime", "presentation", "presentation_gui", "source", "map_contract"},
         {}, {"lib/map/gl"}},
        {"initialization", "src/Initialization_Layer",
         {"kernel", "world", "runtime", "persistence", "parser", "frontend", "connector", "source", "syntax"}},
        {"host", "src/host",
         {"initialization", "kernel", "world", "runtime", "persistence", "parser", "frontend", "connector", "source"}},
    };
    return modules;
}

struct ModuleRoot
{
    const Module& module;
    std::string path;
};

const std::vector<ModuleRoot>& ModuleRoots()
{
    static const auto roots = [] {
        std::vector<ModuleRoot> result;
        for (const Module& module : Modules())
        {
            result.push_back({module, module.relRoot});
            for (const auto& root : module.additionalRoots)
                result.push_back({module, root});
        }
        return result;
    }();
    return roots;
}

std::string LowerCopy(std::string text)
{
    std::transform(
        text.begin(),
        text.end(),
        text.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

std::string IncludeTarget(const std::string& line, bool& quoted)
{
    quoted = false;
    std::size_t cursor = line.find_first_not_of(" \t");
    if (cursor == std::string::npos || line[cursor] != '#')
    {
        return {};
    }
    cursor = line.find_first_not_of(" \t", cursor + 1);
    if (cursor == std::string::npos || line.compare(cursor, 7, "include") != 0)
    {
        return {};
    }
    cursor += 7;
    if (cursor < line.size()
        && (std::isalnum(static_cast<unsigned char>(line[cursor]))
            || line[cursor] == '_'))
    {
        return {};
    }
    const std::size_t open = line.find_first_not_of(" \t", cursor);
    if (open == std::string::npos || (line[open] != '"' && line[open] != '<'))
    {
        return {};
    }
    quoted = line[open] == '"';
    const std::size_t close = line.find(quoted ? '"' : '>', open + 1);
    if (close == std::string::npos)
    {
        return {};
    }
    return line.substr(open + 1, close - open - 1);
}

bool IsHeader(const fs::path& path)
{
    const std::string ext = LowerCopy(path.extension().string());
    return ext == ".h" || ext == ".hh" || ext == ".hpp" || ext == ".hxx"
        || ext == ".inl" || ext == ".ipp" || ext == ".tpp" || ext == ".inc";
}

bool IsBuildableSource(const fs::path& path)
{
    const std::string ext = LowerCopy(path.extension().string());
    return IsHeader(path) || ext == ".c" || ext == ".cc" || ext == ".cpp"
        || ext == ".cxx" || ext == ".ixx";
}

const Module* OwningModule(const fs::path& project, const fs::path& path)
{
    const std::string relative = path.lexically_normal()
        .lexically_relative(project.lexically_normal()).generic_string();
    const ModuleRoot* owner = nullptr;
    for (const ModuleRoot& root : ModuleRoots())
    {
        const std::string prefix = root.path + "/";
        if (relative.compare(0, prefix.size(), prefix) == 0
            && (owner == nullptr || root.path.size() > owner->path.size()))
        {
            owner = &root;
        }
    }
    return owner ? &owner->module : nullptr;
}

bool MayInclude(const Module& origin, const Module& target)
{
    return origin.name == target.name || origin.mayInclude.count(target.name) != 0;
}

bool AllCandidatesAllowed(
    const fs::path& project,
    const Module& origin,
    const std::set<fs::path>& candidates
)
{
    return !candidates.empty() && std::all_of(candidates.begin(), candidates.end(),
        [&](const fs::path& candidate)
        {
            const Module* owner = OwningModule(project, candidate);
            return owner != nullptr && MayInclude(origin, *owner);
        });
}

std::set<fs::path> ResolveIncludePaths(
    const fs::path& project,
    const fs::path& origin,
    std::string target,
    bool quoted
)
{
    std::replace(target.begin(), target.end(), '\\', '/');
    const fs::path includePath(target);
    if (quoted && fs::is_regular_file(origin.parent_path() / includePath))
    {
        return {fs::weakly_canonical(origin.parent_path() / includePath)};
    }
    const Module* originModule = OwningModule(project, origin);
    std::set<fs::path> visible;
    std::set<fs::path> other;
    for (const auto& [module, rootPath] : ModuleRoots())
    {
        std::vector<fs::path> roots{project / rootPath};
        if (rootPath == module.relRoot)
        {
            for (const auto& subdirectory : module.includeSubdirectories)
                roots.push_back(project / rootPath / subdirectory);
        }
        auto& candidates = originModule != nullptr && MayInclude(*originModule, module)
            ? visible : other;
        for (const auto& root : roots)
        {
            const fs::path candidate = root / includePath;
            if (fs::is_regular_file(candidate))
            {
                candidates.insert(fs::weakly_canonical(candidate));
            }
        }
    }
    return visible.empty() ? other : visible;
}

bool CheckGuardRules(const fs::path& project)
{
    bool quoted = false;
    if (IncludeTarget(" # include \"source_lock.hpp\"", quoted) != "source_lock.hpp" || !quoted
        || IncludeTarget("#include <kernel_runtime.hpp>", quoted) != "kernel_runtime.hpp" || quoted
        || !IncludeTarget("#include_next \"kernel_runtime.hpp\"", quoted).empty()
        || !IncludeTarget("// #include \"kernel_runtime.hpp\"", quoted).empty())
    {
        return false;
    }
    const Module* kernel = OwningModule(project, project / "src/kernel/detail/future.inl");
    const Module* gui = OwningModule(project, project / "lib/presentation/gui/future.hpp");
    const Module* desktop = OwningModule(project, project / "lib/desktop/future.hpp");
    const Module* host = OwningModule(project, project / "src/host/future.hpp");
    const Module* initialization = OwningModule(project, project / "src/Initialization_Layer/future.hpp");
    const Module* runtime = OwningModule(project, project / "src/runtime/future.hpp");
    if (kernel == nullptr || kernel->name != "kernel"
        || gui == nullptr || gui->name != "presentation_gui"
        || !desktop || !host || !MayInclude(*desktop, *host) || MayInclude(*host, *desktop)
        || !initialization || !runtime || !MayInclude(*host, *initialization)
        || MayInclude(*runtime, *initialization) || MayInclude(*initialization, *host)
        || MayInclude(*kernel, *desktop) || MayInclude(*gui, *desktop)
        || OwningModule(project, project / "src/kernel_extra/future.hpp") != nullptr
        || OwningModule(project, project / "Launcher/future.hpp") != nullptr
        || OwningModule(project, project / "lib/SDL/include/future.h") != nullptr
        || !IsBuildableSource("future.h") || !IsBuildableSource("future.inl")
        || !IsBuildableSource("future.cxx") || IsBuildableSource("future.md"))
    {
        return false;
    }
    if (!AllCandidatesAllowed(project, *kernel,
            {project / "src/kernel/detail/shared.hpp", project / "src/source/shared.hpp"})
        || AllCandidatesAllowed(project, *kernel,
            {project / "src/source/shared.hpp", project / "src/runtime/shared.hpp"})
        || AllCandidatesAllowed(project, *kernel,
            {project / "src/kernel/detail/shared.hpp", project / "foreign/shared.hpp"}))
    {
        return false;
    }
    const Module* frontend = OwningModule(
    project,
    project / "src/parser/frontend/future.hpp"
    );

    const Module* connector = OwningModule(
    project,
    project / "src/parser/connector/future.hpp"
    );

    if (frontend == nullptr
    || frontend->name != "frontend"
    || connector == nullptr
    || connector->name != "connector"
    || !MayInclude(*connector, *frontend)
    || MayInclude(*frontend, *connector)
    || MayInclude(*frontend, *kernel)
    || MayInclude(*kernel, *frontend)
    || MayInclude(*kernel, *connector))
    {
         return false;
    }
    const fs::path origin = project / "src/kernel/source_lock.cpp";
    for (const auto& target : {
        std::string("../runtime/kernel_runtime.hpp"),
        std::string("..\\runtime\\kernel_runtime.hpp"),
        std::string("kernel_runtime.hpp")
    })
    {
        for (bool useQuotes : {false, true})
        {
            const auto candidates = ResolveIncludePaths(project, origin, target, useQuotes);
            if (candidates.size() != 1) return false;
            const Module* owner = OwningModule(project, *candidates.begin());
            if (owner == nullptr || owner->name != "runtime" || MayInclude(*kernel, *owner))
            {
                return false;
            }
        }
    }
    for (const auto& target : {
        std::string("../../lib/presentation/presentation_view.hpp"),
        std::string("..\\..\\lib\\presentation\\presentation_view.hpp"),
        std::string("presentation_view.hpp")
    })
    {
        for (bool useQuotes : {false, true})
        {
            const auto candidates = ResolveIncludePaths(project, origin, target, useQuotes);
            if (candidates.size() != 1) return false;
            const Module* owner = OwningModule(project, *candidates.begin());
            if (owner == nullptr || owner->name != "presentation" || MayInclude(*kernel, *owner))
            {
                return false;
            }
        }
    }
    const auto sourcePaths = ResolveIncludePaths(project, origin, "../source/source_provenance.hpp", true);
    const auto localPaths = ResolveIncludePaths(project, origin, "./source_lock.hpp", true);
    const auto centroids = project / "lib/map/geometry/province_centroids.hpp";
    const auto presentationPaths = ResolveIncludePaths(project, centroids, "map_index_raster.hpp", true);
    const auto relativePaths = ResolveIncludePaths(project, centroids, "../asset/map_index_raster.hpp", true);
    const auto adapterPaths = ResolveIncludePaths(project,
        project / "lib/map/geometry/province_centroids.cpp", "raster_province_centroids.hpp", true);
    if (sourcePaths.size() != 1 || localPaths.size() != 1
        || presentationPaths.size() != 1 || relativePaths != presentationPaths
        || adapterPaths.size() != 1) return false;
    const Module* source = OwningModule(project, *sourcePaths.begin());
    const Module* local = OwningModule(project, *localPaths.begin());
    const Module* presentation = OwningModule(project, *presentationPaths.begin());
    const Module* adapter = OwningModule(project, *adapterPaths.begin());
    const Module* gl = OwningModule(project, project / "lib/map/gl/surface_device.hpp");
    const Module* snapshot = OwningModule(project, project / "lib/map/contracts/map_snapshot.hpp");
    const Module* bridge = OwningModule(project, project / "lib/map/native/dillen_map_bridge.cpp");
    return source != nullptr && MayInclude(*kernel, *source)
        && local == kernel && MayInclude(*kernel, *local)
        && presentation != nullptr && adapter != nullptr
        && presentation->name == "presentation" && adapter->name == "map_adapter"
        && OwningModule(project, centroids) == presentation
        && OwningModule(project, project / "lib/map/interaction/gpu_picking.hpp") == presentation
        && gl != nullptr && gl->name == "presentation_gl"
        && snapshot && bridge && MayInclude(*gl, *snapshot) && !MayInclude(*gl, *bridge)
        && !MayInclude(*snapshot, *gl) && !MayInclude(*bridge, *gl)
        && MayInclude(*gl, *presentation) && !MayInclude(*presentation, *gl)
        && !MayInclude(*gui, *presentation) && !MayInclude(*kernel, *presentation)
        && MayInclude(*presentation, *adapter) && !MayInclude(*adapter, *presentation)
        && !MayInclude(*kernel, *adapter) && !MayInclude(*gui, *adapter)
        && ResolveIncludePaths(project, origin, "missing_boundary_guard_header.hpp", true).empty()
        && ResolveIncludePaths(project, origin, "missing_boundary_guard/source_lock.hpp", true).empty();
}

} // namespace

int main()
{
    const fs::path project = fs::weakly_canonical(fs::path("Project-Dillen"));
    const fs::path src = project / "src";
    if (!fs::is_directory(src))
    {
        std::cerr << "architecture guard probe: cannot find " << src.string()
                  << " -- run from the repository root\n";
        return 1;
    }
    if (!CheckGuardRules(project))
    {
        std::cerr << "architecture guard probe: include ownership regression\n";
        return 5;
    }

    for (const fs::path& removedRoot : {
        project / "lib/map/godot",
        src / "compatibility",
        src / "parser/parsers/hoi3",
        src / "external",
        src / "import_pipeline",
        src / "presentation",
        src / "adapter",
        project / "apps/hoi3_1936_import",
        src / "parser/parsers/dillen"
    })
    {
        if (!fs::is_directory(removedRoot))
        {
            continue;
        }
        for (const auto& entry : fs::recursive_directory_iterator(removedRoot))
        {
            if (entry.is_regular_file())
            {
                std::cerr << "architecture guard probe: removed layer returned: "
                          << entry.path().string() << '\n';
                return 6;
            }
        }
    }
    std::size_t scannedHeaders = 0;
    for (const auto& [module, rootPath] : ModuleRoots())
    {
        const fs::path dir = project / rootPath;
        if (!fs::is_directory(dir))
        {
            std::cerr << "architecture guard probe: missing module directory "
                      << dir.string() << '\n';
            return 2;
        }
        for (const auto& entry : fs::recursive_directory_iterator(dir))
        {
            if (!entry.is_regular_file()
                || !IsHeader(entry.path())
                || OwningModule(project, entry.path()) != &module)
            {
                continue;
            }
            ++scannedHeaders;
        }
    }

    std::vector<std::string> violations;
    std::vector<std::string> warnings;
    std::size_t scannedFiles = 0;

    for (const auto& [module, rootPath] : ModuleRoots())
    {
        const fs::path dir = project / rootPath;
        for (const auto& entry : fs::recursive_directory_iterator(dir))
        {
            if (!entry.is_regular_file() || !IsBuildableSource(entry.path())
                || OwningModule(project, entry.path()) != &module)
            {
                continue;
            }
            std::ifstream input(entry.path());
            if (!input)
            {
                violations.push_back("cannot read " + entry.path().string());
                continue;
            }
            ++scannedFiles;
            const std::string origin = entry.path().lexically_relative(project).generic_string();

            std::string line;
            int lineNo = 0;
            while (std::getline(input, line))
            {
                ++lineNo;
                bool quoted = false;
                const std::string target = IncludeTarget(line, quoted);
                if (target.empty())
                {
                    continue;
                }
                const std::string where = origin + ":" + std::to_string(lineNo);
                const std::string lowered = LowerCopy(target);

                if (lowered.find("hoi3") != std::string::npos
                    || lowered.find("oracle") != std::string::npos
                    || lowered.find("compatibility") != std::string::npos)
                {
                    violations.push_back(
                        where + " includes non-standalone header \"" + target
                        + "\"");
                    continue;
                }

                const auto candidates = ResolveIncludePaths(project, entry.path(), target, quoted);
                if (candidates.size() > 1)
                {
                    std::string message = where + " has an ambiguous include \"" + target + "\":";
                    for (const auto& candidate : candidates)
                    {
                        message += " " + candidate.generic_string();
                    }
                    const bool allowed = AllCandidatesAllowed(project, module, candidates);
                    if (allowed) message += " (all candidates obey dependency rules)";
                    auto& diagnostics = allowed ? warnings : violations;
                    diagnostics.push_back(std::move(message));
                    continue;
                }
                const fs::path resolved = candidates.empty() ? fs::path{} : *candidates.begin();
                if (resolved.empty() && !quoted)
                {
                    continue;
                }
                const Module* owner = resolved.empty() ? nullptr : OwningModule(project, resolved);
                if (owner == nullptr)
                {
                    auto& diagnostics = module.name == "kernel" ? violations : warnings;
                    diagnostics.push_back(
                        where + " includes \"" + target
                        + "\" which resolves to no standalone module");
                    continue;
                }
                if (!MayInclude(module, *owner))
                {
                    violations.push_back(
                        where + " reaches module '" + owner->name
                        + "', which is not an allowed dependency of '"
                        + module.name + "'");
                }
            }
        }
    }

    for (const std::string& warning : warnings)
    {
        std::cerr << "architecture guard probe: note: " << warning << '\n';
    }

    if (!violations.empty())
    {
        std::cerr << "architecture guard probe: " << violations.size()
                  << " layering violation(s):\n";
        for (const std::string& violation : violations)
        {
            std::cerr << "  " << violation << '\n';
        }
        return 4;
    }

    std::cout << "architecture guard probe: passed (" << scannedFiles
              << " sources, " << scannedHeaders << " headers across "
              << Modules().size()
              << " native modules; no cross-layer or HOI3/oracle include"
                 " into the engine)\n";
    return 0;
}
