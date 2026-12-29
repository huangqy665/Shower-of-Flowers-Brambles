#pragma once

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>
#include "assembly_resistance_intel_cases.hpp"

namespace dillen::tests::assembly_province_intel {

using assembly_diplomacy::Countries;
using assembly_diplomacy::Entity;
using assembly_diplomacy::Require;
using assembly_diplomacy::Save;
using assembly_diplomacy::Scenario;
using assembly_diplomacy::Value;
using Fixture = assembly_resistance_intel::Cases;
using Integer = std::int64_t;
using Object = Value::Object;
using Setup = kernel::WorldTransaction;
using Command = kernel::WorldCommand;

struct Cases
{
    const Scenario& state;
    const Fixture fixture{state};
    const Entity nantong = Fixture::Province(5474);
    const Entity qidong = Fixture::Province(14183);
    const Entity pacific = Fixture::Province(11930);
    static constexpr auto intel = "dillen.map.intelligence";
    static constexpr auto geography = "dillen.map.geography";
    static constexpr auto technology = "dillen.country.technology";
    static constexpr auto mission = "dillen.force.sea_air_mission";
    static constexpr auto alliance = "dillen.diplomacy.alliance";

    void Publish(bool rebuild, bool idle = false) const
    {
        const auto name = rebuild ? "dillen.intelligence.province::rebuild" : "dillen.intelligence.province::raise_hourly";
        auto limits = state.commandPolicy;
        if (rebuild) limits.instructionBudget = 64000000;
        const auto result = state.engine.ApplyContextProgram(kernel::StableContextProgramId(name), std::nullopt,
            state.Arguments(state.world, {}), state.engine.Query().Tick(), limits);
        std::cout << "ASSEMBLY_PROVINCE_INTEL_PASS program=" << name << " instructions="
            << result.budget.instructionsConsumed << " commands=" << result.effects.commands.size() << std::endl;
        Require(static_cast<bool>(result), std::string(name) + " line " + std::to_string(result.effects.sourceSpan.begin.line)
            + ": " + result.precondition.message + " " + result.effects.message);
        Require(!idle || result.effects.commands.empty(), "unchanged hour republished intelligence");
    }

    void Level(Entity site, const char* tag, int expected) const
    {
        const auto observer = state.countries.at(tag);
        try
        {
            for (int threshold = 1; threshold <= 9; ++threshold)
                state.Predicate("dillen.intelligence.province::level_" + std::to_string(threshold), "trigger",
                    site, {observer}, expected >= threshold);
            if (site == pacific)
            {
                state.Predicate("dillen.intelligence.sea::known_presence", "trigger", site, {observer}, expected >= 2);
                state.Predicate("dillen.intelligence.sea::full_observation", "trigger", site, {observer}, expected == 9);
            }
            else fixture.Known(site, tag, expected >= 2);
        }
        catch (const std::exception& error)
        {
            const auto number = std::get<Integer>(state.Field(site, geography, "source_id").data);
            throw std::runtime_error(std::string(tag) + " province=" + std::to_string(number)
                + " expected=" + std::to_string(expected) + " " + error.what());
        }
    }

    void Opening() const
    {
        constexpr Integer day = (1936 - 1) * 365;
        const auto china = state.countries.at("CHI");
        Require(state.Field(state.world, "dillen.world.clock", "origin_units") == Value(day * 24)
            && state.Field(state.world, "dillen.world.clock", "origin_tick") == Value(static_cast<Integer>(state.engine.Query().Tick()))
            && state.Field(state.world, intel, "last_day") == Value(day)
            && !fixture.Fields(state.world, intel, "work").empty(), "expected published 1936.1.1 opening");
        Require(state.Linked(china, Fixture::control, nantong) && state.Linked(china, Fixture::title, nantong)
            && state.Linked(china, Fixture::control, qidong) && state.Linked(china, alliance, state.countries.at("CDB"))
            && state.Linked(china, "dillen.diplomacy.military_access", state.countries.at("CJC")), "opening China links");
        Require(state.Field(pacific, geography, "is_sea") == Value(Integer{1})
            && state.Field(pacific, geography, "has_position") == Value(true)
            && state.Field(nantong, geography, "has_position") == Value(true)
            && fixture.Links(pacific, Fixture::control, true).empty()
            && fixture.Links(pacific, Fixture::location, true).empty(), "expected unoccupied sea 11930");
        Level(qidong, "CHI", 9);
        Level(qidong, "CDB", 9);
        Level(qidong, "CJC", 0);
        Level(state.Target(state.countries.at("ENG"), "dillen.country.acting_capital"), "FRA", 9);
        Level(pacific, "CHI", 0);
        Level(pacific, "ENG", 0);
        fixture.Assign(qidong, state.countries.at("CHC"));
        Level(qidong, "CHC", 9);
        Level(qidong, "CHI", 3);
        Level(qidong, "CDB", 3);
        Level(qidong, "CJC", 0);
        Level(qidong, "ENG", 0);
    }

    void Member(Setup& setup, Entity entity, const char* component, const char* field,
        const char* key, Value value) const
    {
        auto fields = fixture.Fields(entity, component, field);
        fields[key] = std::move(value);
        state.TradeField(setup, entity, component, field, Value(std::move(fields)));
    }

    void Treaty(Setup& setup, const char* tag, bool add) const
    {
        const auto partner = state.countries.at(tag), other = state.countries.at("USA");
        const auto type = kernel::StableRelationTypeId(alliance);
        for (const auto source : {partner, other})
        {
            const auto target = source == partner ? other : partner;
            Require(state.Linked(source, alliance, target) != add, std::string("unexpected alliance USA/") + tag);
            if (add) setup.commands.push_back(Command::AddRelation(type, source, target));
            else setup.commands.push_back(Command::RemoveRelation(kernel::StableRelationId(type, source, target)));
        }
    }

    void Install() const
    {
        const auto china = state.countries.at("CHI");
        Setup setup;
        Treaty(setup, "CDB", true);
        Member(setup, nantong, Fixture::buildings, "levels", "radar_station", Value(Integer{1}));
        Member(setup, nantong, "dillen.map.damage", "effective_raw", "radar_station", Value(Integer{1000}));
        Member(setup, china, technology, "flags", "listening_station", Value(true));
        Member(setup, china, technology, "scalars", "decryption", Value(0.30));
        Member(setup, state.countries.at("ENG"), technology, "scalars", "decryption", Value(0.30));
        Member(setup, state.countries.at("CHC"), technology, "scalars", "encryption", Value(0.0));
        fixture.Commit(setup, "Nantong radar and CDB-USA alliance");
        Level(pacific, "CHI", 0);
        Publish(true);
        Radar();
        Level(pacific, "ENG", 0);
        Level(pacific, "FRA", 0);
        Level(nantong, "ENG", 0);
        Level(qidong, "ENG", 0);
    }

    void Radar() const
    {
        const auto& origins = fixture.Fields(pacific, intel, "radar");
        Require(origins.count("CHI") && !origins.count("CDB") && !origins.count("USA"), "radar origin attribution");
        const auto& sighting = std::get<Object>(origins.at("CHI").data);
        Require(sighting.at("level") == Value(Integer{5}) && sighting.at("site") == Value(Integer{5474}),
            "expected level 5 from Nantong alone");
        Level(pacific, "CHI", 5);
        Level(pacific, "CDB", 5);
        Level(pacific, "CJC", 0);
        Level(pacific, "USA", 0);
    }

    Entity Formation(const char* kind, const char* part) const
    {
        auto units = fixture.Links(state.countries.at("ENG"), Fixture::forces);
        std::sort(units.begin(), units.end(), [](Entity first, Entity second) { return first.value < second.value; });
        for (const auto unit : units)
        {
            if (state.Field(unit, "dillen.force.node", "kind") != Value(kind)
                || fixture.Links(unit, Fixture::location).size() != 1
                || !fixture.Fields(unit, "dillen.force.intelligence", "observations").empty()) continue;
            const auto home = state.Target(unit, Fixture::location);
            if (home == nantong || home == qidong || home == pacific) continue;
            if (std::string(kind) == "navy" && (state.Field(unit, mission, "enabled") != Value(false)
                || !fixture.Fields(unit, mission, "station").empty())) continue;
            const auto members = fixture.Links(unit, "dillen.force.parent", true);
            if (members.empty() || !std::all_of(members.begin(), members.end(), [&](Entity member) {
                const auto sites = fixture.Links(member, Fixture::location);
                return state.Field(member, "dillen.force.node", "kind") == Value(part)
                    && (sites.empty() || sites == std::vector<Entity>{home});
            })) continue;
            std::cout << "ASSEMBLY_PROVINCE_INTEL_FIXTURE ENG " << kind << "=" << unit.value << " from="
                << std::get<Integer>(state.Field(home, geography, "source_id").data) << std::endl;
            return unit;
        }
        throw std::runtime_error(std::string("missing located ENG ") + kind);
    }

    void Deploy(Setup& setup, Setup& undo, Entity unit, Entity target) const
    {
        auto members = fixture.Links(unit, "dillen.force.parent", true);
        members.push_back(unit);
        const auto type = kernel::StableRelationTypeId(Fixture::location);
        for (const auto member : members)
        {
            const auto previous = fixture.Links(member, Fixture::location);
            if (previous.empty()) continue;
            setup.commands.push_back(Command::RemoveRelation(kernel::StableRelationId(type, member, previous.front())));
            setup.commands.push_back(Command::AddRelation(type, member, target));
            undo.commands.push_back(Command::RemoveRelation(kernel::StableRelationId(type, member, target)));
            undo.commands.push_back(Command::AddRelation(type, member, previous.front()));
        }
    }

    void Observations(bool stationed) const
    {
        Level(pacific, "ENG", 2);
        Level(pacific, "FRA", 0);
        Level(nantong, "ENG", 9);
        Level(nantong, "FRA", 0);
        Level(qidong, "ENG", 6);
        Level(qidong, "FRA", 0);
        for (const auto site : {nantong, qidong, pacific})
        {
            const auto& levels = fixture.Fields(site, intel, "retained");
            const Integer expected = site == nantong ? 9 : site == qidong ? 6 : 2;
            Require(levels.count("ENG") && levels.at("ENG") == Value(expected) && !levels.count("FRA"),
                "foreign observation absent or shared");
        }
        Require(fixture.Fields(pacific, intel, "traces").empty() != stationed, "fleet trace not updated");
        Radar();
    }

    void Sortie() const
    {
        const auto division = Formation("division", "regiment"), fleet = Formation("navy", "ship");
        Setup land, sea, undo;
        Deploy(land, undo, division, nantong);
        fixture.Commit(land, "ENG division to Nantong");
        Publish(false);
        Level(nantong, "ENG", 9);
        Level(qidong, "ENG", 4);
        Level(qidong, "FRA", 0);
        Deploy(sea, undo, fleet, pacific);
        for (const auto field : {"enabled", "mode"})
            state.TradeField(undo, fleet, mission, field, state.Field(fleet, mission, field));
        state.TradeField(sea, fleet, mission, "enabled", Value(true));
        state.TradeField(sea, fleet, mission, "mode", Value("naval_intercept"));
        fixture.Commit(sea, "ENG interception without live target");
        Level(pacific, "ENG", 2);
        Setup patrol;
        state.TradeField(patrol, fleet, mission, "mode", Value("naval_patrol"));
        fixture.Commit(patrol, "ENG patrol without live target");
        Level(pacific, "ENG", 2);
        Publish(true);
        Observations(true);
        fixture.Commit(undo, "withdraw ENG division and fleet");
        Publish(false);
        Observations(false);
        state.Reload(state.Checkpoint());
        Observations(false);
        Publish(false, true);
    }

    void Revoke() const
    {
        Setup join;
        Treaty(join, "CHI", true);
        fixture.Commit(join, "add direct CHI-USA alliance");
        Level(pacific, "USA", 5);
        Setup leave;
        Treaty(leave, "CHI", false);
        fixture.Commit(leave, "remove direct CHI-USA alliance");
        Require(state.Linked(state.countries.at("USA"), alliance, state.countries.at("CDB")), "lost second hop");
        Radar();
        Setup outage;
        Member(outage, nantong, "dillen.map.damage", "effective_raw", "radar_station", Value(Integer{0}));
        fixture.Commit(outage, "Nantong disabled, nameplate unchanged");
        Publish(true);
        Require(fixture.Fields(nantong, Fixture::buildings, "levels").at("radar_station") == Value(Integer{1})
            && !fixture.Fields(pacific, intel, "radar").count("CHI"), "disabled radar still publishes");
        for (const auto tag : {"CHI", "CDB", "USA", "ENG"}) Level(pacific, tag, 0);
        for (const auto site : {nantong, qidong, pacific})
            Require(!fixture.Fields(site, intel, "retained").count("ENG"), "stale ENG observation after rebuild");
        Level(qidong, "ENG", 0);
        Level(nantong, "ENG", 0);
        Level(qidong, "CHI", 3);
    }
};

inline bool Check(host::StandaloneSession& session, const Countries& countriesToCheck, std::uint64_t worldId,
    const kernel::AlgorithmExecutionPolicy& policy, const kernel::AlgorithmExecutionPolicy& commandPolicy, const Save& opening)
{
    const char* stage = "opening";
    try
    {
        world::AuthoritativeWorld branch;
        runtime::KernelRuntime sandbox(branch, session.Runtime().Catalog(), runtime::WorldEventRetention::DispatchOnly);
        const Scenario state{sandbox, policy, countriesToCheck, Entity{worldId}, commandPolicy};
        const Cases cases{state};
        cases.fixture.Load(opening);
        cases.Opening();
        stage = "radar";
        cases.Install();
        stage = "sortie";
        cases.Sortie();
        stage = "revoke";
        cases.Revoke();
        stage = "rollback";
        cases.fixture.Load(opening);
        cases.Level(cases.qidong, "CHI", 9);
        cases.Level(cases.pacific, "CHI", 0);
        cases.Level(cases.pacific, "ENG", 0);
        state.Pair(countriesToCheck.at("CDB"), countriesToCheck.at("USA"), Cases::alliance, false, false);
        std::cout << "ASSEMBLY_PROVINCE_INTEL sea=2 radar=5 sharing=direct neighbor_hour=4 neighbor_day=6 "
            "withdrawal=ok reload=ok revoke=ok rollback=ok" << std::endl;
        return true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_PROVINCE_INTEL_FAILED " << stage << " " << error.what() << std::endl;
        return false;
    }
}

}
