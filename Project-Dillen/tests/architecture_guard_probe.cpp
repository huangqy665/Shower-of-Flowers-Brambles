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
// standalone source tree, resolves every quoted #include to an owning module,
// and fails the build if an include crosses a layer the module CMake targets
// do not permit, or names a non-standalone subsystem (HOI3 / oracle /
// compatibility). It links no engine library on purpose -- it reads source.

namespace fs = std::filesystem;

namespace
{

struct Module
{
    std::string name;
    std::string relRoot;              // relative to Project-Dillen/src
    std::set<std::string> mayInclude; // module names this one is allowed to reach
    std::vector<std::string> includeSubdirectories = {};
};

const std::vector<Module>& Modules()
{
    static const std::vector<Module> modules = {
        // The bottom of the graph: the engine's identity arithmetic, and
        // nothing it could reach would not become something everything
        // depends on. Its allowed-include set is empty and must stay empty.
        {"hash_register", "hash_register", {}},
        {"source", "source", {}},
        {"syntax", "syntax", {}},
        {"kernel", "kernel", {"hash_register", "source"}},
        {"presentation_contract", "presentation_contract",
         {"hash_register", "kernel", "source"}},
        {"world", "world", {"kernel", "source"}},
        {"runtime", "runtime", {"kernel", "world", "source"}},
        {"persistence", "persistence", {"kernel", "world", "runtime", "source"}},
        {"parser", "parser", {"hash_register", "source", "syntax"}},
        {"authoring", "parser/parsers/dillen",
         {"parser", "kernel", "presentation_contract", "source"}},
        {"map_adapter", "adapter/map", {"kernel"}},
        {"interaction_adapter", "adapter/interaction",
           {"parser", "runtime", "kernel", "presentation_gui", "presentation_contract", "source", "syntax"}},
        // Presentation reads the authoritative layers and nothing reads it.
        //
        // The edge list is the whole boundary: because no other module names
        // "presentation" in its mayInclude set, any include of a presentation
        // header from kernel, world, runtime, persistence, parser, authoring,
        // map adapter or host fails this probe. That is what makes "delete
        // src/presentation and everything still passes" a structural property
        // rather than a promise -- src/CMakeLists.txt keeps it out of
        // dillen::standalone for the same reason.
        {"presentation", "presentation",
         {"hash_register", "kernel", "presentation_contract", "world",
          "runtime", "presentation_gui", "source", "map_adapter"},
         {"asset", "geometry", "interaction"}},
        // The GUI interpreter reaches only the shared structured-text syntax
        // frontend, never simulation or presentation runtime state.
        //
        // Presentation consumes this through the Package-facing GUI asset
        // catalog above. The interpreter still cannot reach Query, Kernel or
        // a graphics API.
        {"presentation_gui", "presentation/gui", {"syntax"}},
        // The GL backend. It may reach the rest of presentation and the
        // authoritative layers below it; nothing may reach it. Listed even
        // though it is only built with DILLEN_BUILD_MAP_RENDERER, because the
        // guard walks the source tree rather than the build graph -- the files
        // are there either way, and so is the rule.
        // The GL backend may now also reach the GUI interpreter's own target
        // -- it draws the vertex buffer that layer builds. The edge runs
        // exactly one way: presentation_gui only reaches syntax, so the
        // interpreter still cannot see a graphics API, a window, or the
        // simulation. That asymmetry is the point of listing it here rather
        // than letting both sides link each other.
        {"presentation_gl",
         "presentation/gl",
         {"kernel", "world", "runtime", "presentation", "presentation_gui", "source"}},
        {"host",
         "host",
         {"kernel", "world", "runtime", "persistence", "parser", "authoring", "source"}},
    };
    return modules;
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

const Module* OwningModule(const fs::path& src, const fs::path& path)
{
    const std::string relative = path.lexically_normal()
        .lexically_relative(src.lexically_normal()).generic_string();
    const Module* owner = nullptr;
    for (const Module& module : Modules())
    {
        const std::string prefix = module.relRoot + "/";
        if (relative.compare(0, prefix.size(), prefix) == 0
            && (owner == nullptr || module.relRoot.size() > owner->relRoot.size()))
        {
            owner = &module;
        }
    }
    return owner;
}

bool MayInclude(const Module& origin, const Module& target)
{
    return origin.name == target.name || origin.mayInclude.count(target.name) != 0;
}

bool AllCandidatesAllowed(
    const fs::path& src,
    const Module& origin,
    const std::set<fs::path>& candidates
)
{
    return !candidates.empty() && std::all_of(candidates.begin(), candidates.end(),
        [&](const fs::path& candidate)
        {
            const Module* owner = OwningModule(src, candidate);
            return owner != nullptr && MayInclude(origin, *owner);
        });
}

std::set<fs::path> ResolveIncludePaths(
    const fs::path& src,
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
    const Module* originModule = OwningModule(src, origin);
    std::set<fs::path> visible;
    std::set<fs::path> other;
    for (const Module& module : Modules())
    {
        std::vector<fs::path> roots{src / module.relRoot};
        for (const auto& subdirectory : module.includeSubdirectories)
        {
            roots.push_back(src / module.relRoot / subdirectory);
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

bool CheckGuardRules(const fs::path& src)
{
    bool quoted = false;
    if (IncludeTarget(" # include \"source_lock.hpp\"", quoted) != "source_lock.hpp" || !quoted
        || IncludeTarget("#include <kernel_runtime.hpp>", quoted) != "kernel_runtime.hpp" || quoted
        || !IncludeTarget("#include_next \"kernel_runtime.hpp\"", quoted).empty()
        || !IncludeTarget("// #include \"kernel_runtime.hpp\"", quoted).empty())
    {
        return false;
    }
    const Module* kernel = OwningModule(src, src / "kernel/detail/future.inl");
    const Module* gui = OwningModule(src, src / "presentation/gui/future.hpp");
    if (kernel == nullptr || kernel->name != "kernel"
        || gui == nullptr || gui->name != "presentation_gui"
        || OwningModule(src, src / "kernel_extra/future.hpp") != nullptr
        || OwningModule(src, src / "../apps/future.hpp") != nullptr
        || !IsBuildableSource("future.h") || !IsBuildableSource("future.inl")
        || !IsBuildableSource("future.cxx") || IsBuildableSource("future.md"))
    {
        return false;
    }
    if (!AllCandidatesAllowed(src, *kernel,
            {src / "kernel/detail/shared.hpp", src / "source/shared.hpp"})
        || AllCandidatesAllowed(src, *kernel,
            {src / "source/shared.hpp", src / "runtime/shared.hpp"})
        || AllCandidatesAllowed(src, *kernel,
            {src / "kernel/detail/shared.hpp", src / "../foreign/shared.hpp"}))
    {
        return false;
    }
    const fs::path origin = src / "kernel/source_lock.cpp";
    for (const auto& target : {
        std::string("../runtime/kernel_runtime.hpp"),
        std::string("..\\runtime\\kernel_runtime.hpp"),
        std::string("kernel_runtime.hpp")
    })
    {
        for (bool useQuotes : {false, true})
        {
            const auto candidates = ResolveIncludePaths(src, origin, target, useQuotes);
            if (candidates.size() != 1) return false;
            const Module* owner = OwningModule(src, *candidates.begin());
            if (owner == nullptr || owner->name != "runtime" || MayInclude(*kernel, *owner))
            {
                return false;
            }
        }
    }
    const auto sourcePaths = ResolveIncludePaths(src, origin, "../source/source_provenance.hpp", true);
    const auto localPaths = ResolveIncludePaths(src, origin, "./source_lock.hpp", true);
    const auto presentationPaths = ResolveIncludePaths(src,
        src / "presentation/geometry/province_centroids.cpp", "map_index_raster.hpp", true);
    const auto relativePaths = ResolveIncludePaths(src,
        src / "presentation/geometry/province_centroids.cpp", "../asset/map_index_raster.hpp", true);
    const auto adapterPaths = ResolveIncludePaths(src,
        src / "presentation/geometry/province_centroids.cpp", "raster_province_centroids.hpp", true);
    if (sourcePaths.size() != 1 || localPaths.size() != 1
        || presentationPaths.size() != 1 || relativePaths != presentationPaths
        || adapterPaths.size() != 1) return false;
    const Module* source = OwningModule(src, *sourcePaths.begin());
    const Module* local = OwningModule(src, *localPaths.begin());
    const Module* presentation = OwningModule(src, *presentationPaths.begin());
    const Module* adapter = OwningModule(src, *adapterPaths.begin());
    return source != nullptr && MayInclude(*kernel, *source)
        && local == kernel && MayInclude(*kernel, *local)
        && presentation != nullptr && adapter != nullptr
        && presentation->name == "presentation" && adapter->name == "map_adapter"
        && MayInclude(*presentation, *adapter) && !MayInclude(*adapter, *presentation)
        && !MayInclude(*kernel, *adapter) && !MayInclude(*gui, *adapter)
        && ResolveIncludePaths(src, origin, "missing_boundary_guard_header.hpp", true).empty()
        && ResolveIncludePaths(src, origin, "missing_boundary_guard/source_lock.hpp", true).empty();
}

} // namespace

int main()
{
    const fs::path src = fs::weakly_canonical(fs::path("Project-Dillen") / "src");
    if (!fs::is_directory(src))
    {
        std::cerr << "architecture guard probe: cannot find " << src.string()
                  << " -- run from the repository root\n";
        return 1;
    }
    if (!CheckGuardRules(src))
    {
        std::cerr << "architecture guard probe: include ownership regression\n";
        return 5;
    }

    const fs::path project = src.parent_path();
    for (const fs::path& removedRoot : {
        src / "compatibility",
        src / "parser/parsers/hoi3",
        src / "external",
        src / "import_pipeline",
        project / "apps/hoi3_1936_import"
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
    for (const auto& entry : fs::directory_iterator(src / "adapter"))
    {
        if (entry.is_regular_file())
        {
            std::cerr << "architecture guard probe: legacy adapter returned: "
                      << entry.path().string() << '\n';
            return 6;
        }
    }

    std::size_t scannedHeaders = 0;
    for (const Module& module : Modules())
    {
        const fs::path dir = src / module.relRoot;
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
                || OwningModule(src, entry.path()) != &module)
            {
                continue;
            }
            ++scannedHeaders;
        }
    }

    std::vector<std::string> violations;
    std::vector<std::string> warnings;
    std::size_t scannedFiles = 0;

    for (const Module& module : Modules())
    {
        const fs::path dir = src / module.relRoot;
        for (const auto& entry : fs::recursive_directory_iterator(dir))
        {
            if (!entry.is_regular_file() || !IsBuildableSource(entry.path())
                || OwningModule(src, entry.path()) != &module)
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
            const std::string origin = entry.path().lexically_relative(src).generic_string();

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

                const auto candidates = ResolveIncludePaths(src, entry.path(), target, quoted);
                if (candidates.size() > 1)
                {
                    std::string message = where + " has an ambiguous include \"" + target + "\":";
                    for (const auto& candidate : candidates)
                    {
                        message += " " + candidate.generic_string();
                    }
                    const bool allowed = AllCandidatesAllowed(src, module, candidates);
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
                const Module* owner = resolved.empty() ? nullptr : OwningModule(src, resolved);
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
