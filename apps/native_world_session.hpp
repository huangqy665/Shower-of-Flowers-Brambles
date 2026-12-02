#pragma once

#include <charconv>
#include <filesystem>
#include <string_view>

#include "standalone_session.hpp"

namespace dillen::apps {

inline host::WorldClockBinding NativeWorldClockBinding()
{
    return {kernel::StableEntityId(kernel::StableEntityDefinitionId(kernel::StableEntityTypeId("dillen.world.state"), "dillen.world.initial_state")),
        kernel::StableComponentTypeId("dillen.world.clock"), 1, "calendar", "origin_units", "origin_tick", "initialized",
        "units_per_day", "units_per_tick", "month_lengths"};
}

inline bool ParseNativeTickCount(std::string_view text, std::uint64_t& count)
{
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), count);
    return parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size() && count > 0 && count <= 1000000;
}

inline runtime::SemanticTransactionResult InitializeNativePlayer(host::StandaloneSession& session, kernel::EntityId player)
{
    runtime::SemanticEffectArguments arguments;
    const auto binding = NativeWorldClockBinding();
    arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
        kernel::StableEntityTypeId("dillen.world.state").value, binding.entity.value, {}};
    arguments.roles = {std::vector<kernel::MechanismReference>{
        {kernel::MechanismReferenceKind::Entity, kernel::StableEntityTypeId("dillen.country").value, player.value}}};
    kernel::AlgorithmExecutionPolicy policy;
    policy.instructionBudget = 1000000;
    return session.Runtime().ApplyContextProgram(kernel::StableContextProgramId("dillen.ai.session::initialize"),
        std::nullopt, arguments, session.World().Tick(), policy);
}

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

inline host::StandaloneStartOptions NativeWorldStartOptions(parser::NativeStateDate date)
{
    host::StandaloneStartOptions options;
    options.nativeStateDate = date;
    options.worldClock = host::WorldClockConfiguration{NativeWorldClockBinding(), {date.year, date.month, date.day, 0}};
    return options;
}

inline host::StandaloneSessionConfig NativeWorldSessionConfig(const std::filesystem::path& root, parser::NativeStateDate date,
    bool withPresentation = true)
{
    host::StandaloneSessionConfig config;
    config.sources = {
        {"world_map_contracts", root / "map/contracts", 0, {}, "", {}},
        {"area_contracts", root / "map/area_contracts", 1, {}, "", {}},
        {"country_contracts", root / "country/contracts", 10, {}, "", {}},
        {"unit_contracts", root / "units/contracts", 11, {}, "", {}},
        {"diplomacy_contracts", root / "diplomacy/contracts", 12, {}, "", {}},
        {"common_static_contracts", root / "common/static_contracts", 20, {}, "", {}},
        {"common_contracts", root / "common/contracts", 25, {}, "", {}},
        {"world_map_mechanisms", root / "production/map_world", 50, {}, "", {}},
        {"country_mechanisms", root / "country/mechanisms", 51, {}, "",
            {"**/*.dalgorithm", "**/*.dmechanism", "packages/*.dpackage"}},
        {"world_map_content", root / "map/world", 100, {}, "", {}},
        {"area_content", root / "map", 106, {}, "",
            {"packages/areas.dpackage", "source/region.txt", "source/region.dsource",
                "entities/areas.dentitytable", "relations/definitions/area_members.drelationtable",
                "source/adjacencies.csv", "source/adjacencies.dsource", "relations/definitions/connections.drelationtable",
                "relations/definitions/land_connections.drelationtable", "source/port_links.csv", "source/ports.dsource",
                "relations/definitions/ports.drelationtable", "source/continent.txt", "source/supply_continents.dsource",
                "entities/supply_continents.dentitytable", "relations/definitions/supply_continents.drelationtable"}},
        {"common_static_content", root / "common", 105, {}, "",
            {"packages/common_static_content.dpackage", "rulesets/common_static.druleset", "static_content/**/*.dsource", "static/definitions/**/*.dstatic",
                "buildings.txt", "cb_types.txt", "ideologies.txt", "governments.txt", "government_positions.txt", "minister_types.txt", "laws.txt", "countries.txt", "countries/*.txt", "event_modifiers.txt", "triggered_modifiers.txt", "static_modifiers.txt", "strategic_resources.txt", "technology.txt", "occupation_policies.txt", "rebel_types.txt", "traits.txt", "unit_upgrades.txt"}},
        {"native_country_content", root / "country/native", 110, {}, "", {}},
        {"native_unit_content", root / "units", 109, {}, "",
            {"*.txt", "native/*.dsource", "native/*.txt",
                "native/*.dstatic", "models/*.txt", "entities/*.dentity", "static/definitions/*.dstatic", "native/packages/*.dpackage"}},
        {"native_war_content", root / "diplomacy/native", 109, {}, "", {}},
        {"native_technology", root / "technology", 109, {}, "technology",
            {"*.txt", "native/**/*.dsource", "native/**/*.dstatic", "native/algorithms/requests.txt", "native/packages/*.dpackage"}},
        {"native_rhineland_events", root / "events", 113, {}, "",
            {"ReoccupationOfTheRhineland.txt", "rhineland.dsource", "source_layout.dsource",
                "SF_Introduction.txt", "chi_opening.dsource", "packages/rhineland_events.dpackage"}},
        {"native_flag_events", root / "events", 111, {}, "",
            {"NewCoreNativeEffectProbe.txt", "global_flags.dsource", "packages/global_flag_events.dpackage"}},
        {"native_flag_decisions", root / "decisions", 112, {}, "decisions",
            {"NewCoreNativeEffectProbe.txt", "global_flags.dsource", "packages/global_flag_decisions.dpackage"}},
        {"native_new_deal", root / "decisions", 114, {}, "decisions",
            {"USA.txt", "new_deal.dsource", "Specials.txt", "Soviet.txt", "history_effects.dsource",
                "SF_Beginning.txt", "chi_opening.dsource", "SF_kmt_revolution.txt", "chi_opening_army_reforms.dsource",
                "SF_Anti_koumingtang.txt", "chi_opening_nanchang.dsource", "packages/new_deal.dpackage"}},
        {"native_province_notification", root / "events", 115, {}, "",
            {"nuke_events.txt", "province_notification.dsource", "packages/province_notification.dpackage"}},
        {"native_history", root / "history", 120, {}, "",
            {"packages/native_history.dpackage", "countries/source_layout.dsource", "provinces/source_layout.dsource",
                "units/source_layout.dsource", "leaders/source_layout.dsource", "wars/source_layout.dsource", "diplomacy/source_layout.dsource",
                "diplomacy/Alliances.txt", "diplomacy/PuppetStates.txt", "diplomacy/Guarantees.txt",
                "diplomacy/relation.txt", "diplomacy/NAPs.txt",
                "diplomacy/opening_evidence.txt", "entities/**/*.dentitytable",
                "countries/**/*.txt", "provinces/**/*.txt", "units/**/*.txt", "leaders/**/*.txt", "wars/*.txt"}}
    };
    if (withPresentation)
    {
        config.rulesets.nativeCommandGroups = {
            {"game.production", "dillen.production", "game.production",
                {"append_composite", "begin_composite", "cancel_production", "deploy_building", "deploy_unit",
                    "queue_composite", "queue_reserve", "queue_unit"}},
            {"game.production", "dillen.production", "game.events", {"cancel_project", "queue_building", "queue_research"}},
            {"game.production", "dillen.production", "game.technology.algorithms", {"reorder_research", "set_research_leadership"}},
            {"game.production", "dillen.production", "game.production.ic_budget", {"set_distribution", "set_locks"}},
            {"game.diplomacy.licence", "dillen.diplomacy.licence.purchase", "game.diplomacy.licence", {"model_price", "runs_post"}}
        };
        config.sources.push_back({"world_map_presentation", root / "presentation/map_world", 200, {}, "", {}});
        config.sources.push_back({"world_map_pattern", root / "map/source", 201, {}, "",
            {"occupation_stripes.dasset", "packages/occupation_stripes.dpackage"}});
    }
    config.rulesets.root = {kernel::StableRulesetId("dillen.native_world_root"), "dillen.native_world_root", 1};
    config.rulesets.requireExplicitPackageRoles = true;
    // Players and viewers only open interaction documents after Start.
    config.nativeSourceRetention = host::NativeSourceRetention::Interactions;
    const auto launch = NativeWorldStartOptions(date);
    config.nativeStateDate = launch.nativeStateDate;
    config.worldClock = launch.worldClock;
    return config;
}

}
