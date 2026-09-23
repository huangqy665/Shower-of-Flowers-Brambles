#include <algorithm>
#include <cctype>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <string>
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
};

// The allowed edges mirror the PUBLIC_LINKS in each src/<module>/CMakeLists.txt.
// A module may always include its own headers; every other edge must be listed.
const std::vector<Module>& Modules()
{
    static const std::vector<Module> modules = {
        // The bottom of the graph: the engine's identity arithmetic, and
        // nothing it could reach would not become something everything
        // depends on. Its allowed-include set is empty and must stay empty.
        {"hash_register", "hash_register", {}},
        {"source", "source", {}},
        {"external", "external", {"source"}},
        {"kernel", "kernel", {"hash_register", "source"}},
        {"presentation_contract", "presentation_contract",
         {"hash_register", "kernel", "source"}},
        {"world", "world", {"kernel", "source"}},
        {"runtime", "runtime", {"kernel", "world", "source"}},
        {"persistence", "persistence", {"kernel", "world", "runtime", "source"}},
        {"parser", "parser", {"source"}},
        {"authoring", "parser/parsers/dillen",
         {"parser", "kernel", "presentation_contract", "source"}},
        {"adapter", "adapter", {"kernel", "source", "external"}},
        {"map_adapter", "adapter/map", {"kernel"}},
        {"import_pipeline", "import_pipeline",
         {"parser", "adapter", "source"}},
        // Presentation reads the authoritative layers and nothing reads it.
        //
        // The edge list is the whole boundary: because no other module names
        // "presentation" in its mayInclude set, any include of a presentation
        // header from kernel, world, runtime, persistence, parser, authoring,
        // adapter or host fails this probe. That is what makes "delete
        // src/presentation and everything still passes" a structural property
        // rather than a promise -- src/CMakeLists.txt keeps it out of
        // dillen::standalone for the same reason.
        {"presentation", "presentation",
         {"hash_register", "kernel", "presentation_contract", "world",
          "runtime", "presentation_gui", "source"}},
        // The GUI interpreter, with an EMPTY edge set -- the strictest entry in
        // this table, stricter than the Kernel's own.
        //
        // It says the interpreter may include nothing but its own headers: not
        // a Kernel type, not a World snapshot, not the rest of presentation.
        // That is what it was measured to be when it moved here from
        // hoi3oracle, and an empty set is the only way to keep it that way,
        // because the useful direction of drift is obvious and cheap -- one
        // `#include "read_path.hpp"` to let a widget fetch its own value and
        // the interpreter would know about the simulation forever.
        //
        // Presentation consumes this through the Package-facing GUI asset
        // catalog above. The empty set here is the important half: the
        // interpreter still cannot reach Query, Kernel or a graphics API.
        {"presentation_gui", "presentation/gui", {}},
        // The GL backend. It may reach the rest of presentation and the
        // authoritative layers below it; nothing may reach it. Listed even
        // though it is only built with DILLEN_BUILD_MAP_RENDERER, because the
        // guard walks the source tree rather than the build graph -- the files
        // are there either way, and so is the rule.
        // The GL backend may now also reach the GUI interpreter's own target
        // -- it draws the vertex buffer that layer builds. The edge runs
        // exactly one way: presentation_gui's set stays empty, so the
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

// The import side, which the module graph above deliberately excludes.
//
// `src/CMakeLists.txt` keeps these directories out of dillen::standalone, and
// the scan above enforces that from one end: no standalone module may include
// a header whose name carries hoi3/oracle/compatibility. That rule says the
// engine does not know about the importer.
//
// These modules carry the converse rule, and it is the one memo section 4.8
// states directly: "Importer 不引用目标 Gameplay Contract；Mapping Profile 不读
// 取原始文件". The importer must not know what it is being imported INTO, and
// the projection must not know what the corpus looked like. Keeping those two
// apart is what makes the Normalized Source IR a real boundary instead of a
// naming convention -- once an importer can see the target contract, every
// awkward corpus detail has somewhere convenient to leak to, and unwinding
// that later is a rewrite rather than a fix.
//
// All three rules below already hold. They are written down here so the first
// drift fails a probe instead of being found years later.
struct ImportModule
{
    std::string name;
    std::string relRoot;
    std::set<std::string> mayInclude;
};

const std::vector<ImportModule>& ImportModules()
{
    static const std::vector<ImportModule> modules = {
        // Normalized HOI3 Source IR. Verified self-contained: it includes
        // nothing but its own headers, so it describes what HOI3 said without
        // reference to anything Dillen intends to do about it.
        {"hoi3_source_ir", "compatibility/hoi3/content", {"hash_register"}},
        // The importer proper. It may use the parser infrastructure and write
        // into the Source IR; it may not name a Kernel type, which is what
        // "Importer 不引用目标 Gameplay Contract" means concretely.
        {"hoi3_parser",
         "parser/parsers/hoi3",
         {"parser", "hoi3_source_ir"}},
        // The projection side -- where a Mapping Profile will live. It reads
        // the Source IR and targets the Kernel, and it is deliberately NOT
        // allowed to reach the parser or the HOI3 parser: a projection that
        // can re-read the corpus stops being a projection of the normalized
        // form, and the normalized form stops being the contract.
        {"hoi3_worldbuilder",
         "compatibility/hoi3/worldbuilder",
         {"kernel", "world", "adapter", "hoi3_source_ir"}},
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

// Returns the target of a quoted #include ("foo.hpp"), or "" when the line is
// not a quoted include (blank, code, comment, or <system> include).
std::string QuotedIncludeTarget(const std::string& line)
{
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
    const std::size_t open = line.find('"', cursor + 7);
    if (open == std::string::npos)
    {
        return {}; // <system> include -- not our concern
    }
    const std::size_t close = line.find('"', open + 1);
    if (close == std::string::npos)
    {
        return {};
    }
    return line.substr(open + 1, close - open - 1);
}

bool IsBuildableSource(const fs::path& path)
{
    const std::string ext = path.extension().string();
    return ext == ".hpp" || ext == ".cpp";
}

} // namespace

int main()
{
    const fs::path src = fs::path("Project-Dillen") / "src";
    if (!fs::is_directory(src))
    {
        std::cerr << "architecture guard probe: cannot find " << src.string()
                  << " -- run from the repository root\n";
        return 1;
    }

    // Header basename -> owning module. Every module publishes its own directory
    // as an include root, so includes are flat and a basename must be unique.
    std::map<std::string, std::string> headerOwner;
    for (const Module& module : Modules())
    {
        const fs::path dir = src / module.relRoot;
        if (!fs::is_directory(dir))
        {
            std::cerr << "architecture guard probe: missing module directory "
                      << dir.string() << '\n';
            return 2;
        }
        for (const auto& entry : fs::directory_iterator(dir))
        {
            if (!entry.is_regular_file()
                || entry.path().extension() != ".hpp")
            {
                continue;
            }
            const std::string base = entry.path().filename().string();
            const auto [it, inserted] = headerOwner.emplace(base, module.name);
            if (!inserted && it->second != module.name)
            {
                std::cerr << "architecture guard probe: header basename '" << base
                          << "' exists in both '" << it->second << "' and '"
                          << module.name
                          << "' -- flat include roots make the include ambiguous\n";
                return 3;
            }
        }
    }

    std::map<std::string, std::set<std::string>> mayInclude;
    for (const Module& module : Modules())
    {
        mayInclude.emplace(module.name, module.mayInclude);
    }

    std::vector<std::string> violations;
    std::vector<std::string> warnings;
    std::size_t scannedFiles = 0;

    for (const Module& module : Modules())
    {
        const fs::path dir = src / module.relRoot;
        for (const auto& entry : fs::directory_iterator(dir))
        {
            if (!entry.is_regular_file() || !IsBuildableSource(entry.path()))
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
            const std::string origin = module.name + "/"
                + entry.path().filename().string();

            std::string line;
            int lineNo = 0;
            while (std::getline(input, line))
            {
                ++lineNo;
                const std::string target = QuotedIncludeTarget(line);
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

                // Same-directory include: always legal, no module hop.
                if (fs::exists(dir / target))
                {
                    continue;
                }

                const std::string base = fs::path(target).filename().string();
                const auto owner = headerOwner.find(base);
                if (owner == headerOwner.end())
                {
                    warnings.push_back(
                        where + " includes \"" + target
                        + "\" which resolves to no standalone module");
                    continue;
                }
                if (owner->second == module.name)
                {
                    continue;
                }
                if (mayInclude[module.name].count(owner->second) == 0)
                {
                    violations.push_back(
                        where + " reaches module '" + owner->second
                        + "', which is not an allowed dependency of '"
                        + module.name + "'");
                }
            }
        }
    }

    // ---- the import side ---------------------------------------------------
    //
    // Same resolution, opposite rule. Header ownership is extended with the
    // import modules first so a cross-reference between them resolves to a
    // module rather than falling through as an unknown.
    for (const ImportModule& module : ImportModules())
    {
        const fs::path dir = src / module.relRoot;
        if (!fs::is_directory(dir))
        {
            std::cerr << "architecture guard probe: missing import module "
                      << dir.string() << '\n';
            return 4;
        }
        for (const auto& entry : fs::directory_iterator(dir))
        {
            if (!entry.is_regular_file()
                || entry.path().extension() != ".hpp")
            {
                continue;
            }
            const std::string base = entry.path().filename().string();
            const auto [it, inserted] = headerOwner.emplace(base, module.name);
            if (!inserted && it->second != module.name)
            {
                std::cerr << "architecture guard probe: header basename '"
                          << base << "' exists in both '" << it->second
                          << "' and '" << module.name << "'\n";
                return 5;
            }
        }
        mayInclude.emplace(module.name, module.mayInclude);
    }

    for (const ImportModule& module : ImportModules())
    {
        const fs::path dir = src / module.relRoot;
        for (const auto& entry : fs::directory_iterator(dir))
        {
            if (!entry.is_regular_file() || !IsBuildableSource(entry.path()))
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
            const std::string origin = module.name + "/"
                + entry.path().filename().string();

            std::string line;
            int lineNo = 0;
            while (std::getline(input, line))
            {
                ++lineNo;
                const std::string target = QuotedIncludeTarget(line);
                if (target.empty())
                {
                    continue;
                }
                // No hoi3/oracle/compatibility name check here: naming those
                // is exactly what these modules are for. The edge list is the
                // whole rule.
                if (fs::exists(dir / target))
                {
                    continue;
                }
                const std::string base = fs::path(target).filename().string();
                const auto owner = headerOwner.find(base);
                const std::string where = origin + ":"
                    + std::to_string(lineNo);
                if (owner == headerOwner.end())
                {
                    warnings.push_back(
                        where + " includes \"" + target
                        + "\" which resolves to no known module");
                    continue;
                }
                if (owner->second == module.name)
                {
                    continue;
                }
                if (mayInclude[module.name].count(owner->second) == 0)
                {
                    violations.push_back(
                        where + " reaches module '" + owner->second
                        + "', which is not an allowed dependency of '"
                        + module.name
                        + "' (memo 4.8: the Importer may not name the target"
                          " Gameplay Contract, and the projection may not"
                          " re-read the corpus)");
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
              << " sources, " << headerOwner.size() << " headers across "
              << Modules().size() << " standalone + "
              << ImportModules().size()
              << " import modules; no cross-layer or HOI3/oracle include into"
                 " the engine, and no Gameplay Contract or corpus re-read"
                 " from the import side)\n";
    return 0;
}
