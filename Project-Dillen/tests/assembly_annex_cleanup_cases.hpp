#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <variant>
#include <vector>
#include "assembly_diplomacy_acceptance.hpp"

namespace dillen::tests::assembly_annex_cleanup {

using assembly_diplomacy::Countries;
using assembly_diplomacy::Entity;
using assembly_diplomacy::Require;
using assembly_diplomacy::Scenario;
using assembly_diplomacy::Value;
using Integer = std::int64_t;

inline std::vector<Entity> Related(const Scenario& state, Entity subject, const char* relation, bool incoming = false)
{
    const auto& graph = state.engine.Query().Relations();
    const auto type = kernel::StableRelationTypeId(relation);
    const auto& links = incoming ? graph.Incoming(type, subject) : graph.Outgoing(type, subject);
    std::vector<Entity> result;
    for (const auto link : links)
    {
        const auto* record = graph.Find(link);
        Require(record != nullptr, relation);
        result.push_back(incoming ? record->source : record->target);
    }
    return result;
}

inline void Run(const Scenario& state, const std::string& command, const char* annexerTag, bool competing)
{
    constexpr auto controls = "dillen.country.controls_region";
    constexpr auto titles = "dillen.country.owns_region";
    constexpr auto forces = "dillen.country.force_node";
    constexpr auto parent = "dillen.force.parent";
    constexpr auto effects = "dillen.world.province_effects";
    constexpr auto policy = "dillen.country.occupation_policy";
    constexpr auto spies = "dillen.country.political_pools";
    const auto absorbed = state.countries.at("CDB");
    const auto annexer = state.countries.at(annexerTag);
    const auto partner = state.countries.at("CHI");
    const auto second = state.countries.at("CSC");
    const auto observer = state.countries.at("ENG");
    const auto war = Related(state, absorbed, "dillen.war.attacker", true);
    Require(war.size() == 1 && state.Linked(war.front(), "dillen.war.attacker", partner)
        && Related(state, war.front(), "dillen.war.attacker").size() == 2
        && state.Linked(war.front(), "dillen.war.defender", state.countries.at("CHC")), "1936 common war");
    if (competing) state.Apply("dillen.war.commands::join_attacker", war.front(), {second});
    const auto land = Related(state, absorbed, titles);
    Require(land.size() == 16, "1936 CDB titles");
    for (const auto site : land) Require(state.Linked(absorbed, controls, site), "CDB starting control");

    kernel::WorldTransaction setup;
    const auto area = [](const char* attacker, const char* defender) {
        return Value(Value::Object{{"attacker", Value(attacker)}, {"defender", Value(defender)},
            {"region", Value("western_atlantic_region")}});
    };
    auto regions = std::get<Value::List>(state.Field(state.world, effects, "undeclared_regions").data);
    regions.push_back(area("USA", "GER"));
    const auto retained = regions;
    regions.push_back(area("ENG", "CDB"));
    regions.push_back(area("CDB", "USA"));
    state.TradeField(setup, state.world, effects, "undeclared_regions", Value(regions));

    const auto type = kernel::StableStaticDefinitionTypeId("dillen.occupation_policy.definition");
    const auto choice = kernel::StableStaticDefinitionId(type, "dillen.occupation_policy.military_government");
    Require(state.engine.Catalog().FindStaticDefinition(choice) != nullptr, "occupation policy unavailable");
    auto policies = std::get<Value::Object>(state.Field(observer, policy, "selections").data);
    policies["CHI"] = Value(kernel::MakeStaticDefinitionReference(type, choice));
    policies["CDB"] = Value(kernel::MakeStaticDefinitionReference(type, choice));
    state.TradeField(setup, observer, policy, "selections", Value(policies));
    policies.erase("CDB");

    const auto presence = [&](Entity actor, const char* target) {
        auto placement = std::get<Value::Object>(state.Field(actor, spies, "spy_placement").data);
        auto entries = placement.count("foreign_by_tag")
            ? std::get<Value::Object>(placement.at("foreign_by_tag").data) : Value::Object{};
        auto attributes = entries.count(target) ? std::get<Value::Object>(entries.at(target).data) : Value::Object{};
        attributes["priority"] = Value(Integer{2});
        attributes["level_milli"] = Value(Integer{3000});
        entries[target] = Value(attributes);
        placement["foreign_by_tag"] = Value(entries);
        state.TradeField(setup, actor, spies, "spy_placement", Value(placement));
        if (actor == observer)
        {
            attributes["level_milli"] = Value(Integer{0});
            entries[target] = Value(attributes);
            placement["foreign_by_tag"] = Value(entries);
        }
        return placement;
    };
    const auto expected = presence(observer, "CDB");
    const auto reverse = presence(absorbed, "ENG");
    Require(static_cast<bool>(state.engine.ApplyImmediate(setup, state.engine.Query().Tick())), "annex fixture inputs");

    const bool shared = command == "surrender_inheritance" && annexer != partner;
    const auto stream = kernel::StableRngStreamId("dillen.events.effects");
    const auto* draws = state.engine.RngSnapshot().Find(stream);
    Require(draws != nullptr, "missing event stream");
    const auto before = draws->drawCount;
    std::map<Entity, std::vector<Entity>> components;
    std::map<Entity, Entity> positions;
    std::map<Integer, Entity> openings;
    const auto kind = [&](Entity node) {
        return std::get<std::string>(state.Field(node, "dillen.force.node", "kind").data);
    };
    for (const auto formation : Related(state, absorbed, forces))
    {
        const auto branch = kind(formation);
        if (branch == "manifest" || branch == "regiment" || branch == "wing" || branch == "ship") continue;
        const auto position = state.Target(formation, "dillen.force.location");
        Require(state.Linked(absorbed, titles, position), "formation outside CDB");
        positions.emplace(formation, position);
        const auto& history = std::get<Value::Object>(state.Field(formation, "dillen.source.initialization", "history").data);
        const auto& fields = std::get<Value::Object>(history.at("fields").data);
        const auto& origin = std::get<Value::Object>(fields.at("location").data);
        Require(openings.emplace(std::get<Integer>(origin.at("offset").data), formation).second,
            "non-unique CDB formation position in OOB");
        for (const auto child : Related(state, formation, parent, true))
            if (kind(child) == "regiment") components[formation].push_back(child);
    }
    std::size_t regiments = 0;
    for (const auto& entry : components) regiments += entry.second.size();
    Require(positions.size() == 35 && regiments == 65, "incomplete CDB order of battle");
    std::vector<Entity> chain;
    std::vector<Entity> drawOrder;
    for (const auto& entry : openings)
    {
        while (!chain.empty() && !state.Linked(entry.second, parent, chain.back()))
        {
            drawOrder.push_back(chain.back());
            chain.pop_back();
        }
        Require(!chain.empty() || Related(state, entry.second, parent).empty(), "OOB hierarchy out of source order");
        chain.push_back(entry.second);
    }
    drawOrder.insert(drawOrder.end(), chain.rbegin(), chain.rend());
    std::set<Entity> survivors;
    if (shared)
        for (std::size_t index = 0; index < drawOrder.size(); ++index)
            if ((state.engine.RngSnapshot().Preview(stream, index) & 1U) == 0) survivors.insert(drawOrder[index]);

    constexpr auto officerType = "dillen.country.officers";
    const auto officerSources = [&](Entity country) {
        std::map<Entity, Value> rows;
        const auto& sources = std::get<Value::List>(state.Field(country, officerType, "sources").data);
        for (const auto& entry : sources)
        {
            const auto& row = std::get<Value::Object>(entry.data);
            const Entity part{std::get<kernel::MechanismReference>(row.at("part").data).value};
            Require(rows.emplace(part, entry).second, "duplicate officer source after surrender");
        }
        return rows;
    };
    const auto requirement = [&](Entity country) {
        return std::get<double>(state.Field(country, officerType, "required").data);
    };
    const auto former = officerSources(absorbed);
    Require(former.size() == regiments, "officer sources do not cover the starting regiments");
    std::map<Entity, std::map<Entity, Value>> expectedRoster;
    std::map<Entity, double> expectedOfficers;
    for (const auto receiver : {partner, second})
    {
        expectedRoster.emplace(receiver, officerSources(receiver));
        expectedOfficers.emplace(receiver, requirement(receiver));
    }
    const auto oldCase = state.Field(absorbed, "dillen.country.daily", "surrender_case");
    state.Apply("dillen.diplomacy.settlement::" + command, annexer, {absorbed});
    Require(state.Field(state.world, effects, "undeclared_regions") == Value(retained), "undeclared war directions");
    Require(state.Field(observer, policy, "selections") == Value(policies), "occupation policy scope");
    Require(state.Field(observer, spies, "spy_placement") == Value(expected)
        && state.Field(absorbed, spies, "spy_placement") == Value(reverse), "spy direction, level or priority");
    Require(state.Field(absorbed, "dillen.country.daily", "surrender_case") == oldCase, "temporary geography leaked");
    Require(Related(state, absorbed, titles).empty() && Related(state, absorbed, controls).empty()
        && !state.Linked(war.front(), "dillen.war.attacker", absorbed)
        && state.Linked(war.front(), "dillen.war.attacker", partner), "war or title cleanup");
    const std::set<Integer> nearerToChina{7209, 7417, 7425, 7435, 7486};
    std::map<Entity, Entity> holders;
    for (const auto site : land)
    {
        const auto number = std::get<Integer>(state.Field(site, "dillen.map.geography", "source_id").data);
        const auto holder = !shared ? annexer : competing && !nearerToChina.count(number) ? second : partner;
        Require(state.Linked(annexer, titles, site) && state.Linked(holder, controls, site),
            "owner/controller at " + std::to_string(number));
        holders.emplace(site, holder);
    }
    std::size_t transferred = 0;
    for (const auto& [unit, position] : positions)
    {
        const bool present = state.engine.Query().Entities().Find(unit) != nullptr;
        Require(present == (survivors.count(unit) != 0), "unexpected draw for formation " + std::to_string(unit.value));
        if (!present)
        {
            for (const auto child : components[unit])
                Require(!state.engine.Query().Entities().Find(child), "lost formation left a brigade");
            continue;
        }
        ++transferred;
        const auto receiver = holders.at(position);
        Require(shared && state.Linked(receiver, forces, unit) && !state.Linked(absorbed, forces, unit)
            && Related(state, unit, parent).empty(), "formation went over with its former command");
        for (const auto child : components[unit])
        {
            Require(state.Linked(receiver, forces, child) && state.Linked(child, parent, unit), "brigade transfer");
            const auto& row = former.at(child);
            Require(expectedRoster.at(receiver).emplace(child, row).second, "receiver already accounted for transferred brigade");
            expectedOfficers.at(receiver) += std::get<double>(std::get<Value::Object>(row.data).at("officers").data);
        }
    }
    Require(officerSources(absorbed).empty(), "annexed roster retained officer sources");
    for (const auto& [country, roster] : expectedRoster)
    {
        Require(officerSources(country) == roster, "inherited officer sources do not match surviving parts");
        Require(std::abs(requirement(country) - expectedOfficers.at(country)) < 0.000001,
            "officer requirement not transferred once per surviving part");
    }
    const auto* after = state.engine.RngSnapshot().Find(stream);
    Require(after && after->drawCount - before == (shared ? positions.size() : 0)
        && transferred == survivors.size() && (!shared || (transferred > 0 && transferred < positions.size())),
        "unit draw count or parity");
    std::cout << "ASSEMBLY_ANNEX_CLEANUP command=" << command << " annexer=" << annexerTag << " competing=" << competing
        << " titles=" << land.size() << " transferred=" << transferred << "/" << positions.size() << std::endl;
}

inline bool Check(const runtime::KernelRuntime& authority, const Countries& countries, std::uint64_t worldId,
    const kernel::AlgorithmExecutionPolicy& policy, const kernel::AlgorithmExecutionPolicy& commandPolicy)
{
    try
    {
        const auto run = [&](const char* name, const char* annexer = "CHC", bool competing = false) {
            auto copy = authority.Query().ForkWorld(authority.RngSnapshot(), authority.Query().Tick());
            runtime::KernelRuntime sandbox(copy, authority.Catalog(), runtime::WorldEventRetention::DispatchOnly);
            Run({sandbox, policy, countries, Entity{worldId}, commandPolicy}, name, annexer, competing);
        };
        run("annex");
        run("scripted_inheritance");
        run("surrender_inheritance");
        run("surrender_inheritance", "CHC", true);
        run("surrender_inheritance", "CHI");
        return true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_ANNEX_CLEANUP_FAILED " << error.what() << std::endl;
        return false;
    }
}

}
