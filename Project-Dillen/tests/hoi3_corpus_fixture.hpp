#pragma once

#include <filesystem>
#include <string>
#include <string_view>

// Where the committed HOI3 corpus actually lives.
//
// The slice probes were written against a raw HOI3 install mounted at the
// repository root -- `common/`, `map/`, `units/`, `history/` sitting directly
// in the working directory. The repository has never had that shape in a
// clean checkout: the corpus is committed per domain as
// `<domain>/corpus/hoi3/`, which is the layout apps/hoi3_1936_import mounts
// through its own MountCorpus. The result was that every one of these probes
// failed in fixture creation, before reaching a single assertion, on any
// machine that did not happen to have a game directory copied in beside the
// sources. Nine permanently red tests are worse than nine missing ones: a
// suite with standing failures cannot tell a new regression from its own
// noise, and the next person to see red assumes it was already red.
//
// This maps the raw path a probe asks for onto the file that actually holds
// it, and does nothing else. The copy DESTINATION stays the raw layout, so
// every virtual path the probes assert on is unchanged -- with the one
// exception of filenames whose case differs from what was hardcoded, which
// are fixed in the assertions rather than papered over by renaming on copy.
namespace dillen::testing {

inline std::filesystem::path Hoi3CorpusRoot()
{
    return std::filesystem::current_path() / "Dillen-Game";
}

// `rawRelative` is the path as a raw HOI3 install would have it, e.g.
// "common/countries.txt", "map/definition.csv", "history/wars".
inline std::filesystem::path Hoi3CorpusPath(std::string_view rawRelative)
{
    struct Rewrite
    {
        std::string_view rawPrefix;
        std::string_view actualPrefix;
    };
    // Longest/most specific first: "scenarios/" lives under history's corpus
    // even though it is addressed from the root, so it cannot be left to the
    // bare "history/" rule.
    static constexpr Rewrite kRewrites[] = {
        {"scenarios", "history/corpus/hoi3/scenarios"},
        {"technologies", "technology/corpus/hoi3"},
        {"common", "common/corpus/hoi3"},
        {"units", "units/corpus/hoi3"},
        {"history", "history/corpus/hoi3"},
        // The map importer's own source root, not a corpus mirror.
        {"map", "map/source"},
    };

    for (const Rewrite& rewrite : kRewrites)
    {
        if (rawRelative.size() < rewrite.rawPrefix.size()
            || rawRelative.compare(
                0, rewrite.rawPrefix.size(), rewrite.rawPrefix) != 0)
        {
            continue;
        }
        const std::string_view remainder =
            rawRelative.substr(rewrite.rawPrefix.size());
        if (!remainder.empty() && remainder.front() != '/')
        {
            continue; // "commonwealth" must not match "common"
        }
        std::filesystem::path result =
            Hoi3CorpusRoot() / std::string(rewrite.actualPrefix);
        if (!remainder.empty())
        {
            result /= std::string(remainder.substr(1));
        }
        return result;
    }
    return Hoi3CorpusRoot() / std::string(rawRelative);
}

}
