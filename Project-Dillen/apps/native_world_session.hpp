#pragma once

#include <charconv>
#include <filesystem>
#include <string_view>

#include "standalone_session.hpp"

namespace dillen::apps {

inline bool ParseNativeWorldDate(std::string_view text, parser::NativeStateDate& output)
{
    parser::NativeStateDate date;
    for (auto* part : {&date.year, &date.month, &date.day})
    {
        const auto separator = text.find('.');
        const auto token = text.substr(0, separator);
        const auto parsed = std::from_chars(token.data(), token.data() + token.size(), *part);
        if (parsed.ec != std::errc{} || parsed.ptr != token.data() + token.size() || *part == 0) return false;
        if (part == &date.day)
        {
            if (separator != std::string_view::npos) return false;
        }
        else
        {
            if (separator == std::string_view::npos) return false;
            text.remove_prefix(separator + 1);
        }
    }
    output = date;
    return true;
}

inline host::StandaloneSessionConfig NativeWorldSessionConfig(const std::filesystem::path& root, parser::NativeStateDate date,
    bool withPresentation = true)
{
    host::StandaloneSessionConfig config;
    config.sources = {
        {"world_map_contracts", root / "map/contracts", 0, {}, "", {}},
        {"country_contracts", root / "country/contracts", 10, {}, "", {}},
        {"common_static_contracts", root / "common/static_contracts", 20, {}, "", {}},
        {"common_contracts", root / "common/contracts", 25, {}, "", {}},
        {"world_map_mechanisms", root / "production/map_world", 50, {}, "", {}},
        {"world_map_content", root / "map/world", 100, {}, "", {}},
        {"common_static_content", root / "common", 105, {}, "",
            {"packages/common_static_content.dpackage", "rulesets/common_static.druleset", "static_content/**/*.dsource",
                "buildings.txt", "ideologies.txt", "governments.txt", "government_positions.txt", "minister_types.txt", "countries.txt", "countries/*.txt"}},
        {"native_country_content", root / "country/native", 110, {}, "", {}},
        {"native_flag_events", root / "events", 111, {}, "",
            {"NewCoreNativeEffectProbe.txt", "global_flags.dsource", "packages/global_flag_events.dpackage"}},
        {"native_flag_decisions", root / "decisions", 112, {}, "decisions",
            {"NewCoreNativeEffectProbe.txt", "global_flags.dsource", "packages/global_flag_decisions.dpackage"}},
        {"native_history", root / "history", 120, {}, "",
            {"packages/native_history.dpackage", "countries/source_layout.dsource", "provinces/source_layout.dsource",
                "units/source_layout.dsource", "leaders/source_layout.dsource", "entities/**/*.dentitytable",
                "countries/**/*.txt", "provinces/**/*.txt", "units/**/*.txt", "leaders/**/*.txt"}}
    };
    if (withPresentation)
    {
        config.sources.push_back({"world_map_presentation", root / "presentation/map_world", 200, {}, "", {}});
        config.sources.push_back({"country_presentation", root / "presentation/hoi3_1936", 210, {}, "", {}});
    }
    config.rulesets.root = {kernel::StableRulesetId("dillen.native_world_root"), "dillen.native_world_root", 1};
    config.rulesets.requireExplicitPackageRoles = true;
    config.nativeStateDate = date;
    return config;
}

}
